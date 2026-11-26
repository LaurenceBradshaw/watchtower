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
        .name        = "orders.stats_match_ledger",
        .category    = "orders",
        .severity    = watchtower::severity::error,
        .description = "The dashboard statistics agree with the order ledger.",
        .check       = [this] { return stats_match_ledger(); },
    };
}

std::optional<int> order_book::place( const std::string& sku, int quantity, int unit_price_cents )
{
    if( !stock_.reserve( sku, quantity ) )
    {
        return std::nullopt;
    }

    const std::lock_guard lock( mutex_ );
    const int             number = next_number_++;
    ledger_.emplace( number, entry { .details = { number, sku, quantity, unit_price_cents } } );
    queue_.push_back( number );
    ++stats_.placed;
    work_.notify_one();
    return number;
}

std::optional<order> order_book::take()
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
        ++stats_.shipped;
        details = e.details;
    }
    stock_.ship( details.sku, details.quantity );
}

void order_book::fail( int number )
{
    const std::lock_guard lock( mutex_ );
    ledger_.at( number ).state = status::failed;
    ++stats_.failed;
}

void order_book::accept_return( int number )
{
    order details;
    {
        const std::lock_guard lock( mutex_ );
        entry&                e = ledger_.at( number );
        if( e.state != status::shipped )
        {
            return;
        }
        e.state = status::returned;
        ++stats_.returned;
        details = e.details;
    }
    stock_.restock( details.sku, details.quantity );
}

// A worker that holds an order past its visibility timeout is presumed dead.
void order_book::redeliver_stalled( std::chrono::milliseconds visibility_timeout )
{
    const auto            now = std::chrono::steady_clock::now();
    const std::lock_guard lock( mutex_ );
    for( auto& [number, e] : ledger_ )
    {
        if( e.state == status::in_progress && now - e.taken > visibility_timeout )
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
    return units_in( status::pending, status::in_progress ) == 0;
}

order_stats order_book::stats() const
{
    const std::lock_guard lock( mutex_ );
    return stats_;
}

int order_book::open_units() const
{
    return units_in( status::pending, status::in_progress );
}

int order_book::shipped_units() const
{
    return units_in( status::shipped, status::returned );
}

int order_book::returned_units() const
{
    return units_in( status::returned, status::returned );
}

int order_book::units_in( status a, status b ) const
{
    const std::lock_guard lock( mutex_ );
    int                   units = 0;
    for( const auto& [number, e] : ledger_ )
    {
        if( e.state == a || e.state == b )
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

watchtower::verdict order_book::stats_match_ledger() const
{
    const std::lock_guard lock( mutex_ );
    const auto            count = [this]( status s ) {
        return static_cast<int>( std::ranges::count_if( ledger_, [s]( const auto& item ) { return item.second.state == s; } ) );
    };
    const int returned = count( status::returned );
    const int shipped  = count( status::shipped ) + returned;
    const int failed   = count( status::failed );
    const int placed   = static_cast<int>( ledger_.size() );
    if( stats_.placed != placed || stats_.shipped != shipped || stats_.failed != failed || stats_.returned != returned )
    {
        return watchtower::verdict::fail(
            "dashboard statistics drifted from the ledger",
            { { "shipped_shown", std::to_string( stats_.shipped ) },
              { "shipped_in_ledger", std::to_string( shipped ) },
              { "failed_shown", std::to_string( stats_.failed ) },
              { "failed_in_ledger", std::to_string( failed ) } }
        );
    }
    return watchtower::verdict::pass();
}

} // namespace warehouse
