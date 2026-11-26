// Copyright 2026 Laurence Bradshaw

// A small fulfilment service. Workers ship orders while a monitor thread evaluates every
// invariant concurrently, the way a health endpoint or watchdog would. See README.md.
#include "inventory.h"
#include "orders.h"
#include "payments.h"

#include <watchtower/registry.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <map>
#include <string>
#include <thread>
#include <vector>

namespace
{

using namespace std::chrono_literals;
using steady = std::chrono::steady_clock;

const char* outcome_text( watchtower::outcome o )
{
    switch( o )
    {
    case watchtower::outcome::pass:
        return "pass";
    case watchtower::outcome::fail:
        return "FAIL";
    case watchtower::outcome::error:
        return "ERROR";
    case watchtower::outcome::disabled:
        return "disabled";
    default:
        return "unknown"; // the outcome set is open (spec section 10.1)
    }
}

const char* severity_text( watchtower::severity s )
{
    switch( s )
    {
    case watchtower::severity::info:
        return "info";
    case watchtower::severity::warning:
        return "warning";
    case watchtower::severity::error:
        return "error";
    case watchtower::severity::critical:
        return "critical";
    default:
        return "unknown";
    }
}

std::string details( const watchtower::result& r )
{
    std::string text = r.message;
    if( !r.context.empty() )
    {
        text += " {";
        for( std::size_t i = 0; i < r.context.size(); ++i )
        {
            text += ( i ? ", " : "" ) + r.context[i].first + "=" + watchtower::to_string( r.context[i].second );
        }
        text += "}";
    }
    if( r.exception )
    {
        text += " (threw: " + *r.exception + ")";
    }
    return text;
}

void print( const std::vector<watchtower::result>& results )
{
    for( const watchtower::result& r : results )
    {
        std::printf(
            "  %-8s %-8s %-34s %s\n",
            outcome_text( r.outcome ),
            severity_text( r.severity ),
            r.name.c_str(),
            details( r ).c_str()
        );
    }
}

// Prints only changes of outcome, like an alerting observer would (observers arrive in M4).
class monitor
{
public:
    explicit monitor( watchtower::registry& checks )
        : checks_( checks ),
          started_( steady::now() ),
          thread_( [this]( std::stop_token stop ) { watch( stop ); } )
    {
    }

private:
    void watch( const std::stop_token& stop )
    {
        while( !stop.stop_requested() )
        {
            for( const watchtower::result& r : checks_.run_all() )
            {
                const auto previous = last_.find( r.name );
                if( previous != last_.end() && previous->second != r.outcome )
                {
                    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>( steady::now() - started_ );
                    std::printf(
                        "  t+%4lldms  %-34s %s -> %s  %s\n",
                        static_cast<long long>( ms.count() ),
                        r.name.c_str(),
                        outcome_text( previous->second ),
                        outcome_text( r.outcome ),
                        details( r ).c_str()
                    );
                }
                last_[r.name] = r.outcome;
            }
            std::this_thread::sleep_for( 5ms );
        }
    }

    watchtower::registry&                      checks_;
    steady::time_point                         started_;
    std::map<std::string, watchtower::outcome> last_;
    std::jthread                               thread_; // last: stopped and joined before the rest goes
};

void work( warehouse::order_book& orders, const warehouse::payment_gateway& payments )
{
    while( const auto job = orders.take() )
    {
        try
        {
            payments.charge( job->number );
        }
        catch( const std::exception& )
        {
            orders.fail( job->number );
            continue;
        }
        orders.complete( job->number );
    }
}

watchtower::verdict books_balance( const warehouse::inventory& stock, const warehouse::order_book& orders )
{
    const int reserved = stock.reserved_units();
    const int open     = orders.open_units();
    const int shipped  = stock.shipped_units();
    const int sold     = orders.shipped_units();
    if( reserved == open && shipped == sold )
    {
        return watchtower::verdict::pass();
    }
    return watchtower::verdict::fail(
        "books do not balance",
        { { "reserved_in_inventory", std::to_string( reserved ) },
          { "units_in_open_orders", std::to_string( open ) },
          { "shipped_by_inventory", std::to_string( shipped ) },
          { "shipped_by_orders", std::to_string( sold ) } }
    );
}

watchtower::rule books_rule( const warehouse::inventory& stock, const warehouse::order_book& orders )
{
    return {
        .name        = "audit.books_balance",
        .category    = "audit",
        .severity    = watchtower::severity::critical,
        .description = "Reserved and shipped units agree between inventory and the order book.",
        .check       = [&stock, &orders] { return books_balance( stock, orders ); },
        .enabled     = false,
    };
}

} // namespace

int main()
{
    using health = warehouse::payment_gateway::health;

    watchtower::registry       checks( watchtower::registry_options { .wall_now = std::chrono::system_clock::now } );
    warehouse::inventory       stock( checks );
    warehouse::payment_gateway payments( checks );
    warehouse::order_book      orders( checks, stock, 6 );

    // Spans two components and only means something when the floor is quiet,
    // so it is registered disabled and enabled after the shift.
    const watchtower::registration books_check = checks.add( books_rule( stock, orders ) ).value();

    stock.receive( "widget.red", 60 );
    stock.receive( "widget.blue", 60 );
    stock.receive( "gadget", 30 );

    std::printf( "startup:\n" );
    print( checks.run_all() );

    std::printf( "\nshift (outcome changes seen by the monitor):\n" );
    {
        const monitor             watching( checks );
        std::vector<std::jthread> workers;
        for( int i = 0; i < 3; ++i )
        {
            workers.emplace_back( [&] { work( orders, payments ); } );
        }

        const char* skus[] = { "widget.red", "widget.blue", "gadget" };
        for( int i = 0; i < 90; ++i )
        {
            payments.set_health( i < 30 ? health::up : i < 50 ? health::slow : i < 65 ? health::down : health::up );
            orders.requeue_stalled( 25ms );
            static_cast<void>( orders.place( skus[i % 3], 1 + i % 2 ) );
            std::this_thread::sleep_for( 3ms );
        }
        while( !orders.idle() )
        {
            orders.requeue_stalled( 25ms );
            std::this_thread::sleep_for( 5ms );
        }
        orders.close();
        workers.clear();

        orders.refund( 2 ); // customer service, after the shift
        std::this_thread::sleep_for( 20ms );
    }

    std::printf( "\nend of shift:\n" );
    const std::vector<watchtower::result> final = checks.run_all();
    print( final );

    std::printf( "\nreconciliation:\n" );
    static_cast<void>( checks.enable( books_check.id() ) );
    const std::vector<watchtower::result> audit = checks.run_category( "audit" );
    print( audit );

    int critical = 0;
    for( const auto* results : { &final, &audit } )
    {
        for( const watchtower::result& r : *results )
        {
            if( r.severity == watchtower::severity::critical && r.outcome != watchtower::outcome::pass )
            {
                ++critical;
            }
        }
    }
    std::printf( "\n%d critical invariant(s) broken\n", critical );
    return critical == 0 ? 0 : 1;
}
