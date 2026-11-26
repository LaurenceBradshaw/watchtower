// Copyright 2026 Laurence Bradshaw

#include "orders.h"

#include <algorithm>

namespace warehouse
{

order_book::order_book( watchtower::registry& checks, inventory& stock, std::size_t backlog_limit )
    : stock_( stock ),
      backlog_limit_( backlog_limit ),
      backlog_check_ { checks.add( backlog_rule() ).value() },
      ledger_check_ { checks.add( ledger_rule() ).value() }
{
}

watchtower::rule order_book::backlog_rule()
{
    return {
        .name        = "orders.backlog_within_limit",
        .category    = "orders",
        .severity    = watchtower::severity::warning,
        .description = "Orders waiting to ship stay under the backlog limit.",
        .check       = [this] { return backlog_within_limit(); },
    };
}

watchtower::rule order_book::ledger_rule()
{
    return {
        .name        = "orders.counters_match_ledger",
        .category    = "orders",
        .severity    = watchtower::severity::error,
        .description = "The dashboard counters agree with the order ledger.",
        .check       = [this] { return counters_match_ledger(); },
    };
}

std::optional<int> order_book::place( const std::string& sku, int quantity )
{
    if( !stock_.reserve( sku, quantity ) )
    {
        return std::nullopt;
    }

    const std::lock_guard lock( mutex_ );
    const int             number = next_number_++;
    ledger_.emplace( number, entry { .details = { number, sku, quantity } } );
    queue_.push_back( number );
    work_.notify_one();
    return number;
}

std::optional<order_book::order> order_book::take()
{
    std::unique_lock lock( mutex_ );
    work_.wait( lock, [this] { return closed_ || !queue_.empty(); } );
    if( queue_.empty() )
    {
        return std::nullopt;
    }

    entry& e = ledger_.at( queue_.front() );
    queue_.pop_front();
    e.state = status::in_progress;
    e.taken = std::chrono::steady_clock::now();
    return e.details;
}

void order_book::complete( int number )
{
    order details;
    {
        const std::lock_guard lock( mutex_ );
        entry&                e = ledger_.at( number );
        e.state                 = status::shipped;
        ++shipped_count_;
        details = e.details;
    }
    stock_.ship( details.sku, details.quantity );
}

void order_book::fail( int number )
{
    const std::lock_guard lock( mutex_ );
    ledger_.at( number ).state = status::failed;
    ++failed_count_;
}

void order_book::refund( int number )
{
    order details;
    {
        const std::lock_guard lock( mutex_ );
        entry&                e = ledger_.at( number );
        e.state                 = status::refunded;
        --shipped_count_;
        details = e.details;
    }
    stock_.refund( details.sku, details.quantity );
}

// At-least-once delivery: an order a worker has held too long goes back on the queue.
void order_book::requeue_stalled( std::chrono::milliseconds timeout )
{
    const auto            now = std::chrono::steady_clock::now();
    const std::lock_guard lock( mutex_ );
    for( auto& [number, e] : ledger_ )
    {
        if( e.state == status::in_progress && now - e.taken > timeout )
        {
            e.state = status::pending;
            queue_.push_back( number );
            work_.notify_one();
        }
    }
}

void order_book::close()
{
    const std::lock_guard lock( mutex_ );
    closed_ = true;
    work_.notify_all();
}

bool order_book::idle() const
{
    const std::lock_guard lock( mutex_ );
    return std::ranges::none_of(
        ledger_,
        []( const auto& item ) { return item.second.state == status::pending || item.second.state == status::in_progress; }
    );
}

int order_book::open_units() const
{
    const std::lock_guard lock( mutex_ );
    int                   units = 0;
    for( const auto& [number, e] : ledger_ )
    {
        if( e.state == status::pending || e.state == status::in_progress )
        {
            units += e.details.quantity;
        }
    }
    return units;
}

int order_book::shipped_units() const
{
    const std::lock_guard lock( mutex_ );
    int                   units = 0;
    for( const auto& [number, e] : ledger_ )
    {
        if( e.state == status::shipped )
        {
            units += e.details.quantity;
        }
    }
    return units;
}

watchtower::verdict order_book::backlog_within_limit() const
{
    const std::lock_guard lock( mutex_ );
    if( queue_.size() > backlog_limit_ )
    {
        return watchtower::verdict::fail(
            "backlog over limit",
            { { "waiting", std::to_string( queue_.size() ) }, { "limit", std::to_string( backlog_limit_ ) } }
        );
    }
    return watchtower::verdict::pass();
}

watchtower::verdict order_book::counters_match_ledger() const
{
    const std::lock_guard lock( mutex_ );
    const auto            count = [this]( status s ) {
        return static_cast<int>( std::ranges::count_if( ledger_, [s]( const auto& item ) { return item.second.state == s; } ) );
    };
    const int shipped = count( status::shipped );
    const int failed  = count( status::failed );
    if( shipped != shipped_count_ || failed != failed_count_ )
    {
        return watchtower::verdict::fail(
            "dashboard counters drifted from the ledger",
            { { "shipped_counter", std::to_string( shipped_count_ ) },
              { "shipped_in_ledger", std::to_string( shipped ) },
              { "failed_counter", std::to_string( failed_count_ ) },
              { "failed_in_ledger", std::to_string( failed ) } }
        );
    }
    return watchtower::verdict::pass();
}

} // namespace warehouse
