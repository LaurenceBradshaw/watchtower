// Copyright 2026 Laurence Bradshaw

#include <watchtower/registry.h>
#include <watchtower/result.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <numeric>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace std::chrono_literals;

namespace
{

using watchtower::check_function;
using watchtower::outcome;
using watchtower::registration;
using watchtower::registry;
using watchtower::result;
using watchtower::rule;
using watchtower::rule_id;

rule make_rule( std::string name, check_function check, std::string category = {} )
{
    return { .name = std::move( name ), .category = std::move( category ), .check = std::move( check ) };
}

registration add_rule( registry& reg, rule definition )
{
    auto added = reg.add( std::move( definition ) );
    REQUIRE( added.has_value() );
    return std::move( added ).value();
}

template <typename Predicate>
bool eventually( Predicate done )
{
    const auto deadline = std::chrono::steady_clock::now() + 10s;
    while( !done() )
    {
        if( std::chrono::steady_clock::now() > deadline )
        {
            return false;
        }
        std::this_thread::yield();
    }
    return true;
}

bool wait_for( const std::atomic<bool>& flag )
{
    return eventually( [&flag] { return flag.load(); } );
}

bool strictly_increasing( const std::vector<std::uint64_t>& values )
{
    return std::adjacent_find( values.begin(), values.end(), []( std::uint64_t a, std::uint64_t b ) { return a >= b; } ) ==
           values.end();
}

} // namespace

TEST_CASE( "17.2 concurrent runs of one rule each get a distinct sequence number" )
{
    constexpr std::size_t threads = 8;
    constexpr std::size_t runs    = 250;

    registry           reg;
    std::atomic<int>   calls { 0 };
    const registration handle = add_rule(
        reg,
        make_rule(
            "a",
            [&calls]
            {
                ++calls;
                return true;
            }
        )
    );

    std::vector<std::vector<std::uint64_t>> seen( threads );
    std::vector<int>                        failures( threads, 0 );
    {
        std::vector<std::jthread> workers;
        for( std::size_t t = 0; t < threads; ++t )
        {
            workers.emplace_back(
                [&, t]
                {
                    for( std::size_t i = 0; i < runs; ++i )
                    {
                        const auto r = reg.run( handle.id() );
                        if( !r.has_value() || r.value().outcome != outcome::pass )
                        {
                            ++failures[t];
                            continue;
                        }
                        seen[t].push_back( r.value().sequence );
                    }
                }
            );
        }
    }

    std::vector<std::uint64_t> all;
    for( std::size_t t = 0; t < threads; ++t )
    {
        CHECK( failures[t] == 0 );
        CHECK( strictly_increasing( seen[t] ) );
        all.insert( all.end(), seen[t].begin(), seen[t].end() );
    }
    std::ranges::sort( all );
    std::vector<std::uint64_t> expected( threads * runs );
    std::iota( expected.begin(), expected.end(), std::uint64_t { 1 } );
    CHECK( all == expected );
    CHECK( calls == static_cast<int>( threads * runs ) );
}

TEST_CASE( "17.2 the same rule can be evaluated on two threads at once" )
{
    registry           reg;
    std::atomic<int>   inside { 0 };
    std::atomic<int>   saw_both { 0 };
    const registration handle = add_rule(
        reg,
        make_rule(
            "a",
            [&]
            {
                ++inside;
                if( eventually( [&] { return inside.load() == 2; } ) )
                {
                    ++saw_both;
                }
                return true;
            }
        )
    );

    std::optional<result> first;
    std::optional<result> second;
    {
        std::jthread a( [&] { first = reg.run( handle.id() ).value(); } );
        std::jthread b( [&] { second = reg.run( handle.id() ).value(); } );
    }

    CHECK( saw_both == 2 );
    REQUIRE( first.has_value() );
    REQUIRE( second.has_value() );
    CHECK( first->outcome == outcome::pass );
    CHECK( second->outcome == outcome::pass );
    CHECK( first->sequence != second->sequence );
}

TEST_CASE( "17.1 the registry stays usable from other threads while a check runs" )
{
    registry          reg;
    std::atomic<bool> others_done { false };
    bool              saw_others   = false;
    bool              other_passed = false;
    bool              added        = false;
    bool              found        = false;
    bool              toggled      = false;
    bool              removed      = false;

    const registration other = add_rule( reg, make_rule( "other", [] { return true; } ) );
    const registration busy  = add_rule(
        reg,
        make_rule(
            "busy",
            [&]
            {
                std::jthread worker(
                    [&]
                    {
                        other_passed = reg.run( other.id() ).value().outcome == outcome::pass;
                        found        = reg.find( "other" ).has_value();
                        toggled      = reg.disable( other.id() ).has_value() && reg.enable( other.id() ).has_value();
                        auto extra   = reg.add( make_rule( "extra", [] { return true; } ) );
                        added        = extra.has_value();
                        if( added )
                        {
                            removed = reg.remove( extra.value().release() ).has_value();
                        }
                        others_done = true;
                    }
                );
                saw_others = wait_for( others_done );
                return true;
            }
        )
    );

    CHECK( reg.run( busy.id() ).value().outcome == outcome::pass );
    CHECK( saw_others );
    CHECK( other_passed );
    CHECK( found );
    CHECK( toggled );
    CHECK( added );
    CHECK( removed );
}

TEST_CASE( "17.2 results are numbered in the order evaluations complete" )
{
    registry          reg;
    std::atomic<bool> slow_entered { false };
    std::atomic<bool> fast_done { false };

    const registration slow = add_rule(
        reg,
        make_rule(
            "slow",
            [&]
            {
                slow_entered = true;
                static_cast<void>( wait_for( fast_done ) );
                return true;
            }
        )
    );
    const registration fast = add_rule( reg, make_rule( "fast", [] { return true; } ) );

    std::optional<result> slow_result;
    std::optional<result> fast_result;
    {
        std::jthread slow_thread( [&] { slow_result = reg.run( slow.id() ).value(); } );
        static_cast<void>( wait_for( slow_entered ) );
        fast_result = reg.run( fast.id() ).value();
        fast_done   = true;
    }

    REQUIRE( slow_result.has_value() );
    REQUIRE( fast_result.has_value() );
    CHECK( fast_result->sequence == 1 );
    CHECK( slow_result->sequence == 2 );
}

TEST_CASE( "17.1 disabling a rule mid-evaluation affects only evaluations that start afterwards" )
{
    registry          reg;
    std::atomic<bool> entered { false };
    std::atomic<bool> release { false };

    const registration handle = add_rule(
        reg,
        make_rule(
            "a",
            [&]
            {
                entered = true;
                static_cast<void>( wait_for( release ) );
                return true;
            }
        )
    );

    std::optional<result> in_flight;
    bool                  started = false;
    {
        std::jthread runner( [&] { in_flight = reg.run( handle.id() ).value(); } );
        started = wait_for( entered );
        CHECK( reg.disable( handle.id() ).has_value() );
        release = true;
    }

    CHECK( started );
    REQUIRE( in_flight.has_value() );
    CHECK( in_flight->outcome == outcome::pass );
    CHECK( in_flight->sequence == 1 );
    CHECK( reg.run( handle.id() ).value().outcome == outcome::disabled );
}

TEST_CASE( "17.2 concurrent add, run, enable, disable, find and remove stay consistent" )
{
    constexpr int workers    = 4;
    constexpr int iterations = 100;

    registry          reg;
    std::atomic<bool> stop { false };
    std::atomic<int>  failures { 0 };
    std::atomic<int>  batch_failures { 0 };

    const auto expect = [&failures]( bool ok )
    {
        if( !ok )
        {
            ++failures;
        }
    };

    {
        std::vector<std::jthread> batchers;
        for( int b = 0; b < 2; ++b )
        {
            batchers.emplace_back(
                [&, b]
                {
                    std::vector<std::uint64_t> seen;
                    while( !stop )
                    {
                        const std::vector<result> results = b == 0 ? reg.run_all() : reg.run_category( "even" );
                        for( const result& r : results )
                        {
                            if( r.outcome != outcome::pass || r.sequence == 0 )
                            {
                                ++batch_failures;
                            }
                            seen.push_back( r.sequence );
                        }
                    }
                    if( !strictly_increasing( seen ) )
                    {
                        ++batch_failures;
                    }
                }
            );
        }

        {
            std::vector<std::jthread> threads;
            for( int w = 0; w < workers; ++w )
            {
                threads.emplace_back(
                    [&, w]
                    {
                        const std::string category = w % 2 == 0 ? "even" : "odd";
                        for( int i = 0; i < iterations; ++i )
                        {
                            const std::string name  = "w" + std::to_string( w ) + "." + std::to_string( i );
                            auto              added = reg.add( make_rule( name, [] { return true; }, category ) );
                            expect( added.has_value() );
                            if( !added.has_value() )
                            {
                                continue;
                            }
                            registration  handle = std::move( added ).value();
                            const rule_id id     = handle.id();

                            expect( reg.find( name ) == std::optional<rule_id>( id ) );
                            const auto first = reg.run( id );
                            expect( first.has_value() && first.value().outcome == outcome::pass );
                            expect( reg.disable( id ).has_value() );
                            const auto disabled = reg.run( id );
                            expect( disabled.has_value() && disabled.value().outcome == outcome::disabled );
                            expect( reg.enable( id ).has_value() );
                            expect( reg.remove( handle.release() ).has_value() );
                            expect( !reg.find( name ).has_value() );
                            expect( !reg.run( id ).has_value() );
                        }
                    }
                );
            }
        }
        stop = true;
    }

    CHECK( failures == 0 );
    CHECK( batch_failures == 0 );
    CHECK( reg.run_all().empty() );
}
