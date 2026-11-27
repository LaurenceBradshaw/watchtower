// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

// Drives the warehouse service through one shift: customer orders, a payment provider that
// slows down and then fails, and a customer return afterwards. See README.md.
#include "fulfilment.h"
#include "health_monitor.h"
#include "inventory.h"
#include "orders.h"
#include "payments.h"
#include "reconciliation.h"

#include <watchtower/registry.h>
#include <watchtower/text_reporter.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <vector>

namespace
{

using namespace std::chrono_literals;

// Simulated provider: the driver decides when it is slow or down.
class simulated_provider : public warehouse::payment_api
{
public:
    enum class mode
    {
        healthy,
        slow,
        down
    };

    void set( mode m )
    {
        mode_ = m;
    }

    void ping() override
    {
        if( mode_ == mode::down )
        {
            throw std::runtime_error( "connect: connection refused (payments.internal:443)" );
        }
    }

    void charge( int /*order_number*/, int /*amount_cents*/ ) override
    {
        ping();
        if( mode_ == mode::slow )
        {
            std::this_thread::sleep_for( 40ms );
        }
    }

private:
    std::atomic<mode> mode_ { mode::healthy };
};

void print( watchtower::registry& checks, const std::vector<watchtower::result>& results )
{
    std::fputs( watchtower::report( results, checks.snapshot() ).c_str(), stdout );
}

struct catalog_item
{
    const char* sku;
    int         unit_price_cents;
};

constexpr catalog_item catalog[] = { { "widget.red", 1299 }, { "widget.blue", 1299 }, { "gadget", 4999 } };

// reconciliation is left out: it is only meaningful when nothing is moving
constexpr std::string_view monitored[] = { "inventory", "payments", "orders" };

} // namespace

int main()
{
    using mode = simulated_provider::mode;

    watchtower::registry checks( watchtower::registry_options { .wall_now = std::chrono::system_clock::now } );

    simulated_provider        provider;
    warehouse::inventory      stock( checks );
    warehouse::payment_client payments( checks, provider );
    warehouse::order_book     orders( checks, stock, 6 );
    warehouse::reconciliation books( checks, stock, orders );

    stock.receive( "widget.red", 60 );
    stock.receive( "widget.blue", 60 );
    stock.receive( "gadget", 30 );

    std::printf( "startup:\n" );
    print( checks, checks.run_all() );

    std::printf( "\nshift (outcome changes seen by the health monitor):\n" );
    {
        const warehouse::health_monitor monitor( checks, monitored, 5ms );
        warehouse::fulfilment           floor( orders, payments, 3, 25ms );

        for( int i = 0; i < 90; ++i )
        {
            provider.set( i < 30 ? mode::healthy : i < 50 ? mode::slow : i < 65 ? mode::down : mode::healthy );
            const catalog_item& item = catalog[i % 3];
            static_cast<void>( orders.place( item.sku, 1 + i % 2, item.unit_price_cents ) );
            std::this_thread::sleep_for( 3ms );
        }
        floor.drain();

        orders.accept_return( 2 ); // customer service, after the shift
        std::this_thread::sleep_for( 20ms );
    }

    const warehouse::order_stats shown = orders.stats();
    std::printf(
        "\ndashboard: placed %d, shipped %d, failed %d, returned %d\n",
        shown.placed,
        shown.shipped,
        shown.failed,
        shown.returned
    );

    std::printf( "\nend of shift:\n" );
    const std::vector<watchtower::result> final = [&checks]
    {
        std::vector<watchtower::result> all;
        for( const std::string_view category : monitored )
        {
            const std::vector<watchtower::result> results = checks.run_category( category );
            all.insert( all.end(), results.begin(), results.end() );
        }
        return all;
    }();
    print( checks, final );

    std::printf( "\nreconciliation:\n" );
    const std::vector<watchtower::result> audit = books.run();
    print( checks, audit );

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
