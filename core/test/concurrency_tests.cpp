// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#include <watchtower/registry.h>
#include <watchtower/result.h>
#include <watchtower/rule_status.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace std::chrono_literals;

namespace
{

using watchtower::check_function;
using watchtower::errc;
using watchtower::observer_registration;
using watchtower::outcome;
using watchtower::registration;
using watchtower::registry;
using watchtower::result;
using watchtower::rule;
using watchtower::rule_id;
using watchtower::rule_status;
using watchtower::verdict;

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

TEST_CASE( "17.2 concurrent runs leave exact final aggregates and history" )
{
    constexpr std::size_t threads  = 8;
    constexpr std::size_t runs     = 300;
    constexpr std::size_t total    = threads * runs;
    constexpr std::size_t capacity = 32;

    // each call gets a distinct n, so the outcome counts are fixed even though the order is not
    registry                   reg;
    std::atomic<std::uint64_t> calls { 0 };
    const registration         handle = add_rule(
        reg,
        make_rule(
            "a",
            [&calls]() -> verdict
            {
                const std::uint64_t n = calls++;
                if( n % 5 == 0 )
                {
                    return verdict::error( "e" );
                }
                return n % 3 != 0;
            }
        )
    );
    const rule_id id = handle.id();

    std::vector<std::vector<result>> per_thread( threads );
    {
        std::vector<std::jthread> workers;
        for( std::size_t t = 0; t < threads; ++t )
        {
            workers.emplace_back(
                [&reg, &per_thread, id, t]
                {
                    for( std::size_t i = 0; i < runs; ++i )
                    {
                        per_thread[t].push_back( reg.run( id ).value() );
                    }
                }
            );
        }
    }

    std::vector<result> all;
    for( const std::vector<result>& results : per_thread )
    {
        all.insert( all.end(), results.begin(), results.end() );
    }
    std::ranges::sort( all, {}, &result::sequence );
    REQUIRE( all.size() == total );

    std::uint64_t            want_errors   = 0;
    std::uint64_t            want_failures = 0;
    std::chrono::nanoseconds want_total {};
    std::chrono::nanoseconds want_max {};
    for( std::uint64_t n = 0; n < total; ++n )
    {
        want_errors += n % 5 == 0 ? 1 : 0;
        want_failures += n % 5 != 0 && n % 3 == 0 ? 1 : 0;
    }
    for( const result& r : all )
    {
        want_total += r.duration;
        want_max = std::max( want_max, r.duration );
    }
    const auto          last_pass   = std::ranges::find( all.rbegin(), all.rend(), outcome::pass, &result::outcome );
    const std::uint64_t want_streak = static_cast<std::uint64_t>( last_pass - all.rbegin() );

    const rule_status status = reg.snapshot().at( 0 );
    CHECK( status.evaluations == total );
    CHECK( status.errors == want_errors );
    CHECK( status.failures == want_failures );
    CHECK( status.passes == total - want_errors - want_failures );
    CHECK( status.failure_streak == want_streak );
    CHECK( status.last_outcome == all.back().outcome );
    CHECK( status.total_duration == want_total );
    CHECK( status.max_duration == want_max );

    // recording happens in sequence order, so history is exactly the newest 32 results
    const std::vector<result> history = reg.history( id ).value();
    REQUIRE( history.size() == capacity );
    for( std::size_t i = 0; i < capacity; ++i )
    {
        const result& want = all[total - capacity + i];
        CAPTURE( i );
        CHECK( history[i].sequence == want.sequence );
        CHECK( history[i].outcome == want.outcome );
        CHECK( history[i].duration == want.duration );
    }
}

TEST_CASE( "17.1 snapshot and history stay consistent while other threads evaluate, add and remove" )
{
    constexpr int         stable_rules = 4;
    constexpr int         writers      = 3;
    constexpr int         batches      = 200;
    constexpr int         churns       = 100;
    constexpr std::size_t capacity     = 32;

    registry          reg;
    std::atomic<bool> stop { false };
    std::atomic<int>  failures { 0 };
    const auto        expect = [&failures]( bool ok )
    {
        if( !ok )
        {
            ++failures;
        }
    };

    std::atomic<std::uint64_t> calls { 0 };
    std::vector<registration>  stable;
    for( int i = 0; i < stable_rules; ++i )
    {
        stable.push_back( add_rule(
            reg,
            { .name     = "s" + std::to_string( i ),
              .check    = [&calls] { return calls++ % 2 == 0; },
              .diagnose = [] { return std::string( "d" ); } }
        ) );
    }

    const auto read_consistently = [&]
    {
        std::map<std::string, std::uint64_t> last_evaluations;
        std::map<std::string, std::uint64_t> last_sequence;
        while( !stop )
        {
            for( const rule_status& st : reg.snapshot() )
            {
                const bool is_stable = st.name.starts_with( "s" );
                expect( st.evaluations == st.passes + st.failures + st.errors );
                expect( st.failure_streak <= st.evaluations );
                if( is_stable )
                {
                    expect( st.evaluations >= last_evaluations[st.name] );
                    last_evaluations[st.name] = st.evaluations;
                }

                const auto got = reg.history( st.id );
                if( !got.has_value() )
                {
                    expect( !is_stable && got.error().code == errc::unknown_rule );
                    continue;
                }
                const std::vector<result>& h = got.value();
                expect( h.size() <= capacity );
                expect( h.size() >= std::min<std::uint64_t>( st.evaluations, capacity ) );
                std::vector<std::uint64_t> sequences;
                for( const result& r : h )
                {
                    expect( r.id == st.id && r.name == st.name && r.sequence != 0 );
                    expect( !is_stable || ( r.outcome == outcome::pass ) != r.diagnostics.has_value() );
                    sequences.push_back( r.sequence );
                }
                expect( strictly_increasing( sequences ) );
                if( is_stable && !h.empty() )
                {
                    expect( h.back().sequence >= last_sequence[st.name] );
                    last_sequence[st.name] = h.back().sequence;
                }
            }
        }
    };

    {
        std::vector<std::jthread> readers;
        readers.emplace_back( read_consistently );
        readers.emplace_back( read_consistently );
        {
            std::vector<std::jthread> threads;
            for( int w = 0; w < writers; ++w )
            {
                threads.emplace_back(
                    [&]
                    {
                        for( int b = 0; b < batches; ++b )
                        {
                            for( const result& r : reg.run_all() )
                            {
                                expect( r.sequence != 0 );
                            }
                        }
                    }
                );
            }
            threads.emplace_back(
                [&]
                {
                    for( int i = 0; i < churns; ++i )
                    {
                        auto added = reg.add( make_rule( "churn." + std::to_string( i ), [] { return false; } ) );
                        expect( added.has_value() );
                        if( added.has_value() )
                        {
                            const registration handle = std::move( added ).value();
                            expect( reg.run( handle.id() ).has_value() );
                        }
                    }
                }
            );
        }
        stop = true;
    }

    CHECK( failures == 0 );
    const std::vector<rule_status> final_state = reg.snapshot();
    REQUIRE( final_state.size() == stable_rules );
    for( const rule_status& st : final_state )
    {
        CAPTURE( st.name );
        CHECK( st.evaluations == writers * batches );
        CHECK( reg.history( st.id ).value().size() == capacity );
    }
}

TEST_CASE( "17.2 diagnose callbacks on several threads each land in their own result" )
{
    constexpr std::size_t threads = 4;
    constexpr std::size_t runs    = 200;

    registry           reg;
    std::atomic<int>   calls { 0 };
    const registration handle = add_rule(
        reg,
        { .name  = "a",
          .check = [] { return false; },
          .diagnose =
              [&]
          {
              static_cast<void>( reg.snapshot() ); // no lock is held, so this cannot deadlock
              return "d" + std::to_string( calls++ );
          } }
    );
    const rule_id id = handle.id();

    std::vector<std::vector<result>> per_thread( threads );
    {
        std::vector<std::jthread> workers;
        for( std::size_t t = 0; t < threads; ++t )
        {
            workers.emplace_back(
                [&reg, &per_thread, id, t]
                {
                    for( std::size_t i = 0; i < runs; ++i )
                    {
                        per_thread[t].push_back( reg.run( id ).value() );
                    }
                }
            );
        }
    }

    std::set<std::string>                seen;
    std::map<std::uint64_t, std::string> by_sequence;
    for( const std::vector<result>& results : per_thread )
    {
        for( const result& r : results )
        {
            REQUIRE( r.diagnostics.has_value() );
            seen.insert( *r.diagnostics );
            by_sequence[r.sequence] = *r.diagnostics;
        }
    }
    CHECK( seen.size() == threads * runs );
    CHECK( calls == static_cast<int>( threads * runs ) );
    const std::vector<result> history = reg.history( id ).value();
    for( const result& r : history )
    {
        CHECK( r.diagnostics == by_sequence.at( r.sequence ) );
    }
}

TEST_CASE( "17.3 remove from another thread waits for a running diagnose to finish" )
{
    registry          reg;
    std::atomic<bool> entered { false };
    std::atomic<bool> release { false };
    std::atomic<bool> diagnose_done { false };
    std::atomic<bool> remove_returned { false };
    bool              diagnose_done_by_then = false;

    const registration handle = add_rule(
        reg,
        { .name  = "a",
          .check = [] { return false; },
          .diagnose =
              [&]
          {
              entered = true;
              static_cast<void>( wait_for( release ) );
              diagnose_done = true;
              return std::string( "d" );
          } }
    );
    const rule_id id = handle.id();

    std::optional<result> ran;
    std::thread           runner( [&] { ran = reg.run( id ).value(); } );
    const bool            started = wait_for( entered );

    std::thread remover(
        [&]
        {
            static_cast<void>( reg.remove( id ) );
            diagnose_done_by_then = diagnose_done.load();
            remove_returned       = true;
        }
    );
    const bool unlinked = eventually( [&] { return !reg.find( "a" ).has_value(); } );
    std::this_thread::sleep_for( 20ms );
    const bool returned_early = remove_returned.load();

    release = true;
    runner.join();
    remover.join();

    CHECK( started );
    CHECK( unlinked );
    CHECK_FALSE( returned_early );
    CHECK( diagnose_done_by_then );
    REQUIRE( ran.has_value() );
    CHECK( ran->diagnostics == "d" );
}

TEST_CASE( "14 clear and clear_all race run_all, snapshot and history, and counts still add up" )
{
    constexpr int         stable_rules = 4;
    constexpr int         batches      = 200;
    constexpr int         clears       = 300;
    constexpr int         churns       = 100;
    constexpr std::size_t capacity     = 5;
    constexpr int         final_runs   = 3;

    registry          reg( { .history_capacity = capacity } );
    std::atomic<bool> stop { false };
    std::atomic<int>  failures { 0 };
    const auto        expect = [&failures]( bool ok )
    {
        if( !ok )
        {
            ++failures;
        }
    };

    std::atomic<std::uint64_t> calls { 0 };
    std::vector<registration>  stable;
    std::vector<rule_id>       stable_ids;
    for( int i = 0; i < stable_rules; ++i )
    {
        stable.push_back( add_rule( reg, make_rule( "s" + std::to_string( i ), [&calls] { return calls++ % 3 != 0; } ) ) );
        stable_ids.push_back( stable.back().id() );
    }

    const auto read_consistently = [&]
    {
        while( !stop )
        {
            for( const rule_status& st : reg.snapshot() )
            {
                expect( st.evaluations == st.passes + st.failures + st.errors );
                expect( st.failure_streak <= st.evaluations );
                expect( st.max_duration <= st.total_duration );
                expect( ( st.evaluations == 0 ) == !st.last_outcome.has_value() );
                expect( ( st.evaluations == 0 ) == !st.last_evaluated.has_value() );

                const auto got = reg.history( st.id );
                if( !got.has_value() )
                {
                    expect( st.name.starts_with( "churn" ) && got.error().code == errc::unknown_rule );
                    continue;
                }
                std::vector<std::uint64_t> sequences;
                for( const result& r : got.value() )
                {
                    expect( r.id == st.id && r.sequence != 0 );
                    sequences.push_back( r.sequence );
                }
                expect( sequences.size() <= capacity );
                expect( strictly_increasing( sequences ) );
            }
        }
    };

    {
        std::vector<std::jthread> readers;
        readers.emplace_back( read_consistently );
        readers.emplace_back( read_consistently );
        {
            std::vector<std::jthread> threads;
            for( int w = 0; w < 2; ++w )
            {
                threads.emplace_back(
                    [&]
                    {
                        for( int b = 0; b < batches; ++b )
                        {
                            for( const result& r : reg.run_all() )
                            {
                                expect( r.sequence != 0 );
                            }
                        }
                    }
                );
            }
            threads.emplace_back(
                [&]
                {
                    for( int i = 0; i < clears; ++i )
                    {
                        if( i % 4 == 0 )
                        {
                            reg.clear_all();
                        }
                        else
                        {
                            expect( reg.clear( stable_ids[static_cast<std::size_t>( i ) % stable_ids.size()] ).has_value() );
                        }
                    }
                }
            );
            threads.emplace_back(
                [&]
                {
                    for( int i = 0; i < churns; ++i )
                    {
                        auto added = reg.add( make_rule( "churn." + std::to_string( i ), [] { return false; } ) );
                        expect( added.has_value() );
                        if( !added.has_value() )
                        {
                            continue;
                        }
                        registration  handle = std::move( added ).value();
                        const rule_id id     = handle.id();
                        expect( reg.run( id ).has_value() );
                        expect( reg.clear( id ).has_value() );
                        expect( reg.remove( handle.release() ).has_value() );
                        const auto gone = reg.clear( id );
                        expect( !gone.has_value() && gone.error().code == errc::unknown_rule );
                    }
                }
            );
        }
        stop = true;
    }

    CHECK( failures == 0 );

    reg.clear_all();
    for( int i = 0; i < final_runs; ++i )
    {
        static_cast<void>( reg.run_all() );
    }
    const std::vector<rule_status> final_state = reg.snapshot();
    REQUIRE( final_state.size() == stable_rules );
    for( const rule_status& st : final_state )
    {
        CAPTURE( st.name );
        CHECK( st.evaluations == final_runs );
        CHECK( reg.history( st.id ).value().size() == final_runs );
    }
}

TEST_CASE( "14 clear on another thread does not wait for an evaluation in flight, which is recorded afterwards" )
{
    registry          reg;
    std::atomic<bool> entered { false };
    std::atomic<bool> release { false };
    std::atomic<bool> cleared { false };
    int               calls = 0;

    const registration handle = add_rule(
        reg,
        make_rule(
            "a",
            [&]
            {
                if( calls++ == 0 )
                {
                    return true;
                }
                entered = true;
                static_cast<void>( wait_for( release ) );
                return false;
            }
        )
    );
    const rule_id id = handle.id();
    CHECK( reg.run( id ).value().outcome == outcome::pass );

    std::optional<result> in_flight;
    bool                  started      = false;
    bool                  did_not_wait = false;
    {
        std::jthread runner( [&] { in_flight = reg.run( id ).value(); } );
        started = wait_for( entered );
        std::jthread clearer(
            [&]
            {
                static_cast<void>( reg.clear( id ) );
                reg.clear_all();
                cleared = true;
            }
        );
        did_not_wait = wait_for( cleared );
        release      = true;
    }

    CHECK( started );
    CHECK( did_not_wait );
    REQUIRE( in_flight.has_value() );
    const rule_status status = reg.snapshot().at( 0 );
    CHECK( status.evaluations == 1 );
    CHECK( status.failures == 1 );
    CHECK( status.passes == 0 );
    CHECK( status.last_outcome == outcome::fail );
    const std::vector<result> history = reg.history( id ).value();
    REQUIRE( history.size() == 1 );
    CHECK( history[0].sequence == in_flight->sequence );
}

TEST_CASE(
    "16 destroying an observer_registration waits for a pass running it on another thread, and destroys the observer first"
)
{
    registry                             reg;
    std::atomic<bool>                    entered { false };
    std::atomic<bool>                    release { false };
    std::atomic<bool>                    returned { false };
    auto                                 token             = std::make_shared<int>( 0 );
    const std::weak_ptr<int>             watch             = token;
    bool                                 destroyed_by_then = false;
    std::optional<observer_registration> handle;
    const registration                   a = add_rule( reg, make_rule( "a", [] { return true; } ) );
    handle.emplace( reg.add_observer(
        [&, token = std::move( token )]( const result& )
        {
            entered = true;
            static_cast<void>( wait_for( release ) );
        }
    ) );

    std::thread runner( [&] { static_cast<void>( reg.run( a.id() ) ); } );
    const bool  started = wait_for( entered );
    std::thread remover(
        [&]
        {
            handle.reset();
            destroyed_by_then = watch.expired();
            returned          = true;
        }
    );
    std::this_thread::sleep_for( 20ms );
    const bool returned_early = returned.load();

    release = true;
    runner.join();
    remover.join();

    CHECK( started );
    CHECK_FALSE( returned_early );
    CHECK( destroyed_by_then );
}

TEST_CASE( "16 the wait covers the whole pass, including the observers after the one removed" )
{
    registry                             reg;
    std::atomic<bool>                    in_later { false };
    std::atomic<bool>                    release { false };
    std::atomic<bool>                    returned { false };
    const registration                   a     = add_rule( reg, make_rule( "a", [] { return true; } ) );
    std::optional<observer_registration> first = reg.add_observer( []( const result& ) {} );
    const observer_registration          later = reg.add_observer(
        [&]( const result& )
        {
            in_later = true;
            static_cast<void>( wait_for( release ) );
        }
    );

    std::thread runner( [&] { static_cast<void>( reg.run( a.id() ) ); } );
    const bool  started = wait_for( in_later );
    std::thread remover(
        [&]
        {
            first.reset();
            returned = true;
        }
    );
    std::this_thread::sleep_for( 20ms );
    const bool returned_early = returned.load();

    release = true;
    runner.join();
    remover.join();

    CHECK( started );
    CHECK_FALSE( returned_early );
}

TEST_CASE( "16 a pass that starts while a removal waits does not include the removed observer" )
{
    registry                             reg;
    std::atomic<int>                     removed_calls { 0 };
    std::atomic<int>                     blocker_calls { 0 };
    std::atomic<bool>                    release { false };
    std::atomic<bool>                    returned { false };
    const registration                   a       = add_rule( reg, make_rule( "a", [] { return true; } ) );
    std::optional<observer_registration> removed = reg.add_observer( [&]( const result& ) { ++removed_calls; } );
    const observer_registration          blocker = reg.add_observer(
        [&]( const result& )
        {
            if( blocker_calls++ == 0 )
            {
                static_cast<void>( wait_for( release ) );
            }
        }
    );

    std::thread runner( [&] { static_cast<void>( reg.run( a.id() ) ); } );
    const bool  started = eventually( [&] { return blocker_calls.load() == 1; } );
    std::thread remover(
        [&]
        {
            removed.reset();
            returned = true;
        }
    );
    std::this_thread::sleep_for( 20ms ); // the remover has swapped the list and is waiting
    static_cast<void>( reg.run( a.id() ) );
    const bool returned_early = returned.load();

    release = true;
    runner.join();
    remover.join();

    CHECK( started );
    CHECK_FALSE( returned_early );
    CHECK( blocker_calls == 2 );
    CHECK( removed_calls == 1 );
}

TEST_CASE( "16 an observer that removes itself returns at once, while a pass on another thread still runs it" )
{
    registry                             reg;
    std::atomic<bool>                    blocked { false };
    std::atomic<bool>                    release { false };
    std::atomic<bool>                    self_removed { false };
    std::atomic<bool>                    blocker_done { false };
    auto                                 token = std::make_shared<int>( 0 );
    const std::weak_ptr<int>             watch = token;
    std::optional<observer_registration> handle;

    const registration a = add_rule( reg, make_rule( "a", [] { return true; } ) );
    const registration b = add_rule( reg, make_rule( "b", [] { return true; } ) );
    handle.emplace( reg.add_observer(
        [&, token = std::move( token )]( const result& r )
        {
            if( r.name == "a" )
            {
                blocked = true;
                static_cast<void>( wait_for( release ) );
                blocker_done = true;
            }
            else if( !self_removed )
            {
                handle.reset(); // deferred: this thread is in a pass holding it, and must not wait for the other
                self_removed = true;
            }
        }
    ) );

    std::thread blocker( [&] { static_cast<void>( reg.run( a.id() ) ); } );
    const bool  started                = wait_for( blocked );
    bool        finished_while_blocked = false;
    std::thread remover(
        [&]
        {
            static_cast<void>( reg.run( b.id() ) );
            finished_while_blocked = !blocker_done.load();
        }
    );
    remover.join();
    const bool alive_while_blocked = !watch.expired();

    release = true;
    blocker.join();

    CHECK( started );
    CHECK( self_removed );
    CHECK( finished_while_blocked );
    CHECK( alive_while_blocked );
    CHECK( watch.expired() );
}

TEST_CASE( "16 an observer that removes another observer running on another thread does not wait, since its own pass holds it" )
{
    registry                             reg;
    std::atomic<bool>                    blocked { false };
    std::atomic<bool>                    release { false };
    std::atomic<bool>                    blocker_done { false };
    std::optional<observer_registration> victim;
    const registration                   a       = add_rule( reg, make_rule( "a", [] { return true; } ) );
    const registration                   b       = add_rule( reg, make_rule( "b", [] { return true; } ) );
    const observer_registration          remover = reg.add_observer(
        [&]( const result& r )
        {
            if( r.name == "b" && victim )
            {
                victim.reset();
            }
        }
    );
    victim.emplace( reg.add_observer(
        [&]( const result& r )
        {
            if( r.name == "a" )
            {
                blocked = true;
                static_cast<void>( wait_for( release ) );
                blocker_done = true;
            }
        }
    ) );

    std::thread blocker( [&] { static_cast<void>( reg.run( a.id() ) ); } );
    const bool  started                = wait_for( blocked );
    bool        finished_while_blocked = false;
    std::thread other(
        [&]
        {
            static_cast<void>( reg.run( b.id() ) );
            finished_while_blocked = !blocker_done.load();
        }
    );
    other.join();

    release = true;
    blocker.join();

    CHECK( started );
    CHECK( finished_while_blocked );
    CHECK_FALSE( victim.has_value() );
}

TEST_CASE( "16 an observer that removes itself from a nested pass does not deadlock, and is gone once the outer pass ends" )
{
    registry                             reg;
    auto                                 token = std::make_shared<int>( 0 );
    const std::weak_ptr<int>             watch = token;
    std::optional<observer_registration> handle;
    int                                  calls             = 0;
    const registration                   inner             = add_rule( reg, make_rule( "inner", [] { return true; } ) );
    const registration                   outer             = add_rule( reg, make_rule( "outer", [] { return true; } ) );
    bool                                 alive_after_inner = false;
    handle.emplace( reg.add_observer(
        [&, token = std::move( token )]( const result& r )
        {
            ++calls;
            if( r.name == "outer" )
            {
                static_cast<void>( reg.run( inner.id() ) );
                alive_after_inner = !watch.expired();
            }
            else
            {
                handle.reset(); // this thread is in two passes that hold it
            }
        }
    ) );

    static_cast<void>( reg.run( outer.id() ) );

    CHECK( calls == 2 );
    CHECK( alive_after_inner );
    CHECK( watch.expired() );
    static_cast<void>( reg.run( outer.id() ) );
    CHECK( calls == 2 );
}

TEST_CASE( "17.3 remove from another thread waits for the rule's observers to finish" )
{
    registry          reg;
    std::atomic<bool> entered { false };
    std::atomic<bool> release { false };
    std::atomic<bool> returned { false };
    bool              observer_done_by_then = false;
    std::atomic<bool> observer_done { false };

    const registration          a        = add_rule( reg, make_rule( "a", [] { return true; } ) );
    const rule_id               id       = a.id();
    const observer_registration watching = reg.add_observer(
        [&]( const result& )
        {
            entered = true;
            static_cast<void>( wait_for( release ) );
            observer_done = true;
        }
    );

    std::thread runner( [&] { static_cast<void>( reg.run( id ) ); } );
    const bool  started = wait_for( entered );
    std::thread remover(
        [&]
        {
            static_cast<void>( reg.remove( id ) );
            observer_done_by_then = observer_done.load();
            returned              = true;
        }
    );
    std::this_thread::sleep_for( 20ms );
    const bool returned_early = returned.load();

    release = true;
    runner.join();
    remover.join();

    CHECK( started );
    CHECK_FALSE( returned_early );
    CHECK( observer_done_by_then );
}

TEST_CASE( "17.2 observer registrations created, released and destroyed while other threads run rules" )
{
    constexpr int runners = 3;
    constexpr int churns  = 300;

    // owned here, not by the observers, so a call after removal can be seen rather than crash
    struct watched
    {
        std::atomic<bool> removed { false };
        std::atomic<int>  calls { 0 };
    };

    registry                  reg;
    std::atomic<bool>         stop { false };
    std::atomic<int>          late_calls { 0 };
    std::vector<registration> rules;
    for( int i = 0; i < 4; ++i )
    {
        rules.push_back( add_rule( reg, make_rule( "r" + std::to_string( i ), [] { return true; } ) ) );
    }
    std::vector<std::unique_ptr<watched>> states;
    states.reserve( churns );

    {
        std::vector<std::jthread> threads;
        for( int t = 0; t < runners; ++t )
        {
            threads.emplace_back(
                [&]
                {
                    while( !stop )
                    {
                        static_cast<void>( reg.run_all() );
                    }
                }
            );
        }
        threads.emplace_back(
            [&]
            {
                for( int i = 0; i < churns; ++i )
                {
                    states.push_back( std::make_unique<watched>() );
                    watched* w      = states.back().get();
                    auto     handle = reg.add_observer(
                        [w, &late_calls]( const result& )
                        {
                            ++w->calls;
                            if( w->removed )
                            {
                                ++late_calls;
                            }
                        }
                    );
                    if( i % 10 == 0 )
                    {
                        handle.release(); // stays until the registry goes; never marked removed
                        continue;
                    }
                    std::this_thread::yield();
                    {
                        const observer_registration dying = std::move( handle );
                    }
                    w->removed = true;
                }
                stop = true;
            }
        );
        threads.emplace_back(
            [&]
            {
                // an observer that removes itself on its first call, from whichever thread gets there
                for( int i = 0; i < 50 && !stop; ++i )
                {
                    auto once  = std::make_shared<std::optional<observer_registration>>();
                    auto done  = std::make_shared<std::atomic<bool>>( false );
                    auto ready = std::make_shared<std::atomic<bool>>( false ); // set once the handle is stored
                    once->emplace( reg.add_observer(
                        [once, done, ready]( const result& )
                        {
                            if( ready->load() && !done->exchange( true ) )
                            {
                                once->reset();
                            }
                        }
                    ) );
                    *ready = true;
                    static_cast<void>( eventually( [&] { return done->load() || stop.load(); } ) );
                    if( !done->exchange( true ) ) // nobody called it in time: remove it from here instead
                    {
                        once->reset();
                    }
                }
            }
        );
    }

    CHECK( late_calls == 0 );
    int called = 0;
    for( const auto& w : states )
    {
        called += w->calls > 0 ? 1 : 0;
    }
    CHECK( called > 0 );
}
