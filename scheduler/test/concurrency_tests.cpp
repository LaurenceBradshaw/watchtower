// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#include <watchtower/scheduler.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <thread>
#include <unordered_set>
#include <utility>
#include <vector>

using namespace std::chrono_literals;

namespace
{

using watchtower::outcome;
using watchtower::registration;
using watchtower::registry;
using watchtower::result;
using watchtower::rule_id;
using watchtower::scheduler;
using time_point = std::chrono::steady_clock::time_point;

registration add_rule( registry& reg, std::string name, std::atomic<int>& calls )
{
    auto added = reg.add(
        { .name = std::move( name ),
          .check =
              [&calls]
          {
              ++calls;
              return true;
          } }
    );
    REQUIRE( added.has_value() );
    return std::move( added ).value();
}

} // namespace

TEST_CASE( "13 one thread drives the scheduler while others disable, enable, remove and run its rules" )
{
    constexpr int stable_rules = 4;
    constexpr int doomed_rules = 8;
    constexpr int batches      = 600;

    registry          reg;
    scheduler         s( reg, 1 );
    std::atomic<int>  calls { 0 };
    std::atomic<bool> stop { false };
    std::atomic<int>  failures { 0 };
    const auto        expect = [&failures]( bool ok )
    {
        if( !ok )
        {
            ++failures;
        }
    };

    std::vector<registration>                stable;
    std::vector<std::optional<registration>> doomed;
    std::unordered_set<rule_id>              scheduled;
    for( int i = 0; i < stable_rules + doomed_rules; ++i )
    {
        registration  handle = add_rule( reg, "r" + std::to_string( i ), calls );
        const rule_id id     = handle.id();
        REQUIRE( s.on_signal( id, "go" ).has_value() );
        REQUIRE( s.every_ticks( id, 1 + static_cast<std::uint64_t>( i % 3 ) ).has_value() );
        REQUIRE( s.every( id, 1s ).has_value() );
        REQUIRE( s.sample( id, i % 2 == 0 ? 1.0 : 0.5 ).has_value() );
        scheduled.insert( id );
        if( i < stable_rules )
        {
            stable.push_back( std::move( handle ) );
        }
        else
        {
            doomed.emplace_back( std::move( handle ) );
        }
    }
    std::vector<rule_id> stable_ids;
    for( const registration& handle : stable )
    {
        stable_ids.push_back( handle.id() );
    }

    {
        std::vector<std::jthread> others;
        others.emplace_back(
            [&]
            {
                for( std::size_t i = 0; !stop; ++i )
                {
                    const rule_id id = stable_ids[i % stable_ids.size()];
                    expect( reg.disable( id ).has_value() );
                    std::this_thread::yield();
                    expect( reg.enable( id ).has_value() );
                }
            }
        );
        others.emplace_back(
            [&]
            {
                for( std::size_t i = 0; !stop; ++i )
                {
                    const auto r = reg.run( stable_ids[i % stable_ids.size()] );
                    expect( r.has_value() && ( r.value().outcome == outcome::pass || r.value().outcome == outcome::disabled ) );
                }
            }
        );
        others.emplace_back(
            [&]
            {
                // remove the doomed rules one by one, and add unscheduled rules that reuse their slots
                std::vector<registration> newcomers;
                for( std::size_t i = 0; i < doomed.size() && !stop; ++i )
                {
                    std::this_thread::sleep_for( 1ms );
                    doomed[i].reset();
                    newcomers.push_back( add_rule( reg, "new" + std::to_string( i ), calls ) );
                }
                while( !stop )
                {
                    std::this_thread::yield();
                }
            }
        );

        time_point    now {};
        std::uint64_t last_sequence = 0;
        for( int b = 0; b < batches; ++b )
        {
            std::vector<result> results;
            switch( b % 3 )
            {
            case 0:
                results = s.signal( "go" );
                break;
            case 1:
                results = s.tick();
                break;
            default:
                results = s.poll( now += 1s );
                break;
            }
            for( const result& r : results )
            {
                expect( scheduled.contains( r.id ) ); // never a newcomer in a removed rule's slot
                expect( r.outcome == outcome::pass );
                expect( r.sequence > last_sequence );
                last_sequence = r.sequence;
            }
        }
        stop = true;
    }

    CHECK( failures == 0 );

    // with the churn over, the next signal runs only stable rules, and always the ones sampled at 1
    std::vector<rule_id> ran;
    for( const result& r : s.signal( "go" ) )
    {
        CHECK( std::ranges::find( stable_ids, r.id ) != stable_ids.end() );
        ran.push_back( r.id );
    }
    CHECK( std::ranges::find( ran, stable_ids[0] ) != ran.end() );
    CHECK( std::ranges::find( ran, stable_ids[2] ) != ran.end() );
}
