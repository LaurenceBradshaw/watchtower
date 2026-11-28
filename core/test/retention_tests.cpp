// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#include <watchtower/registry.h>

#include <doctest/doctest.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

using namespace std::chrono_literals;

namespace
{

using watchtower::check_function;
using watchtower::outcome;
using watchtower::registration;
using watchtower::registry;
using watchtower::registry_options;
using watchtower::result;
using watchtower::retention;
using watchtower::rule_id;
using watchtower::rule_status;
using watchtower::verdict;

registration add_rule( registry& reg, std::string name, check_function check, std::string category = {} )
{
    auto added = reg.add( { .name = std::move( name ), .category = std::move( category ), .check = std::move( check ) } );
    REQUIRE( added.has_value() );
    return std::move( added ).value();
}

result run( registry& reg, rule_id id )
{
    auto ran = reg.run( id );
    REQUIRE( ran.has_value() );
    return std::move( ran ).value();
}

std::vector<result> history_of( const registry& reg, rule_id id )
{
    auto got = reg.history( id );
    REQUIRE( got.has_value() );
    return std::move( got ).value();
}

std::vector<std::uint64_t> sequences_of( const std::vector<result>& results )
{
    std::vector<std::uint64_t> sequences;
    for( const result& r : results )
    {
        sequences.push_back( r.sequence );
    }
    return sequences;
}

std::vector<std::uint64_t> newest( const std::vector<std::uint64_t>& all, std::size_t count )
{
    const std::size_t keep = std::min( count, all.size() );
    return { all.end() - static_cast<std::ptrdiff_t>( keep ), all.end() };
}

// Cycles through pass, fail, error, so every retention case sees every outcome.
struct cycling
{
    int calls = 0;

    check_function check()
    {
        return [this]
        {
            switch( calls++ % 3 )
            {
            case 0:
                return verdict::pass();
            case 1:
                return verdict::fail( "f" );
            default:
                return verdict::error( "e" );
            }
        };
    }
};

registry_options keep( std::size_t capacity, retention mode = retention::all )
{
    return { .history_capacity = capacity, .history_retention = mode };
}

} // namespace

TEST_CASE( "11.2 registry_options has history_capacity and history_retention with the documented defaults" )
{
    static_assert( std::is_same_v<decltype( registry_options::history_capacity ), std::size_t> );
    static_assert( std::is_same_v<decltype( registry_options::history_retention ), retention> );
    static_assert( std::is_enum_v<retention> && !std::is_convertible_v<retention, int> );

    const registry_options defaults;
    CHECK( defaults.history_capacity == 32 );
    CHECK( defaults.history_retention == retention::all );
    CHECK( retention::all != retention::non_pass );

    // the history members come first, so they can be given alongside the clocks in this order
    const registry_options all_members {
        .history_capacity  = 4,
        .history_retention = retention::non_pass,
        .steady_now        = [] { return std::chrono::steady_clock::time_point {}; },
        .wall_now          = [] { return std::chrono::system_clock::time_point {}; },
    };
    CHECK( all_members.history_capacity == 4 );
}

TEST_CASE( "14 a default registry keeps 32 results" )
{
    registry           reg;
    const registration handle = add_rule( reg, "a", [] { return true; } );

    for( int i = 0; i < 40; ++i )
    {
        run( reg, handle.id() );
    }

    CHECK( history_of( reg, handle.id() ).size() == 32 );
}

TEST_CASE( "14 a capacity of N keeps the newest N results, oldest first" )
{
    for( const std::size_t capacity :
         { std::size_t { 1 }, std::size_t { 2 }, std::size_t { 3 }, std::size_t { 5 }, std::size_t { 100 } } )
    {
        for( const std::size_t runs : { capacity - 1, capacity, capacity + 1, 3 * capacity + 2 } )
        {
            CAPTURE( capacity );
            CAPTURE( runs );
            registry                   reg( keep( capacity ) );
            const registration         handle = add_rule( reg, "a", [] { return true; } );
            std::vector<std::uint64_t> returned;
            for( std::size_t i = 0; i < runs; ++i )
            {
                returned.push_back( run( reg, handle.id() ).sequence );
            }
            CHECK( sequences_of( history_of( reg, handle.id() ) ) == newest( returned, capacity ) );
        }
    }
}

TEST_CASE( "14 a large capacity holds every result without filling up" )
{
    registry           reg( keep( 1'000'000 ) );
    const registration handle = add_rule( reg, "a", [] { return true; } );

    for( int i = 0; i < 100; ++i )
    {
        run( reg, handle.id() );
    }

    CHECK( history_of( reg, handle.id() ).size() == 100 );
}

TEST_CASE( "14 the capacity applies to each rule separately" )
{
    registry           reg( keep( 2 ) );
    const registration a = add_rule( reg, "a", [] { return true; } );
    const registration b = add_rule( reg, "b", [] { return false; } );

    for( int i = 0; i < 5; ++i )
    {
        static_cast<void>( reg.run_all() );
    }

    CHECK( history_of( reg, a.id() ).size() == 2 );
    CHECK( history_of( reg, b.id() ).size() == 2 );
}

TEST_CASE( "14 a capacity of 0 stores nothing, while the aggregates still count every result" )
{
    cycling            outcomes;
    registry           reg( keep( 0 ) );
    const registration handle = add_rule( reg, "a", outcomes.check(), "net" );

    for( int i = 0; i < 4; ++i )
    {
        run( reg, handle.id() );
    }
    static_cast<void>( reg.run_all() );
    static_cast<void>( reg.run_category( "net" ) );

    const auto got = reg.history( handle.id() );
    REQUIRE( got.has_value() );
    CHECK( got.value().empty() );

    const rule_status status = reg.snapshot().at( 0 );
    CHECK( status.evaluations == 6 );
    CHECK( status.passes == 2 );
    CHECK( status.failures == 2 );
    CHECK( status.errors == 2 );
    CHECK( status.last_outcome == outcome::error );
}

TEST_CASE( "14 a capacity of 0 still numbers results" )
{
    registry           reg( keep( 0 ) );
    const registration handle = add_rule( reg, "a", [] { return true; } );

    const result first  = run( reg, handle.id() );
    const result second = run( reg, handle.id() );

    CHECK( first.sequence == 1 );
    CHECK( second.sequence == 2 );
}

TEST_CASE( "14 non_pass stores only fail and error results, in order" )
{
    cycling            outcomes;
    registry           reg( keep( 32, retention::non_pass ) );
    const registration handle = add_rule( reg, "a", outcomes.check() );

    std::vector<std::uint64_t> non_pass;
    for( int i = 0; i < 9; ++i )
    {
        const result r = run( reg, handle.id() );
        if( r.outcome != outcome::pass )
        {
            non_pass.push_back( r.sequence );
        }
    }

    const std::vector<result> got = history_of( reg, handle.id() );
    CHECK( sequences_of( got ) == non_pass );
    for( const result& r : got )
    {
        CHECK( r.outcome != outcome::pass );
    }
}

TEST_CASE( "14 non_pass keeps the newest N failures, and passes in between evict nothing" )
{
    registry           reg( keep( 3, retention::non_pass ) );
    int                calls  = 0;
    const registration handle = add_rule( reg, "a", [&calls] { return ++calls % 4 == 0; } );

    std::vector<std::uint64_t> non_pass;
    for( int i = 0; i < 20; ++i )
    {
        const result r = run( reg, handle.id() );
        if( r.outcome != outcome::pass )
        {
            non_pass.push_back( r.sequence );
        }
    }
    for( int i = 0; i < 10; ++i )
    {
        calls = 3; // the next call passes
        CHECK( run( reg, handle.id() ).outcome == outcome::pass );
    }

    CHECK( sequences_of( history_of( reg, handle.id() ) ) == newest( non_pass, 3 ) );
}

TEST_CASE( "14 under non_pass a rule that always passes has an empty history and full counts" )
{
    registry           reg( keep( 32, retention::non_pass ) );
    const registration handle = add_rule( reg, "a", [] { return true; } );

    for( int i = 0; i < 50; ++i )
    {
        run( reg, handle.id() );
    }

    CHECK( history_of( reg, handle.id() ).empty() );
    const rule_status status = reg.snapshot().at( 0 );
    CHECK( status.evaluations == 50 );
    CHECK( status.passes == 50 );
    CHECK( status.last_outcome == outcome::pass );
}

TEST_CASE( "14 under non_pass the aggregates count passes the history leaves out" )
{
    cycling            outcomes;
    registry           reg( keep( 32, retention::non_pass ) );
    const registration handle = add_rule( reg, "a", outcomes.check() );

    for( int i = 0; i < 7; ++i )
    {
        run( reg, handle.id() );
    }

    const rule_status status = reg.snapshot().at( 0 );
    CHECK( status.evaluations == 7 );
    CHECK( status.passes == 3 );
    CHECK( status.failures == 2 );
    CHECK( status.errors == 2 );
    CHECK( status.last_outcome == outcome::pass );
    CHECK( status.failure_streak == 0 );
    CHECK( history_of( reg, handle.id() ).size() == 4 );
}

TEST_CASE( "14 non_pass stores errors from invalid outcomes" )
{
    registry           reg( keep( 32, retention::non_pass ) );
    const registration handle = add_rule(
        reg,
        "a",
        []
        {
            verdict v = verdict::pass();
            v.outcome = static_cast<outcome>( 77 );
            return v;
        }
    );

    const result returned = run( reg, handle.id() );

    const auto got = history_of( reg, handle.id() );
    REQUIRE( got.size() == 1 );
    CHECK( got[0].outcome == outcome::error );
    CHECK( got[0].sequence == returned.sequence );
}

#if defined( __cpp_exceptions )
TEST_CASE( "14 non_pass stores the error of a check that threw, with its exception text" )
{
    registry           reg( keep( 32, retention::non_pass ) );
    const registration handle = add_rule( reg, "a", []() -> verdict { throw std::runtime_error( "boom" ); } );

    run( reg, handle.id() );

    const auto got = history_of( reg, handle.id() );
    REQUIRE( got.size() == 1 );
    CHECK( got[0].exception == "boom" );
}
#endif

TEST_CASE( "14 non_pass with a capacity of 0 stores nothing" )
{
    registry           reg( keep( 0, retention::non_pass ) );
    const registration handle = add_rule( reg, "a", [] { return false; } );

    for( int i = 0; i < 5; ++i )
    {
        run( reg, handle.id() );
    }

    CHECK( history_of( reg, handle.id() ).empty() );
    CHECK( reg.snapshot().at( 0 ).failures == 5 );
}

TEST_CASE( "14 a stored result under non_pass is the result run returned" )
{
    std::chrono::steady_clock::time_point now = std::chrono::steady_clock::time_point {} + 1h;
    registry                              reg( registry_options {
                                     .history_capacity  = 2,
                                     .history_retention = retention::non_pass,
                                     .steady_now        = [&now] { return now; },
                                     .wall_now =
            [&now]
        {
            return std::chrono::system_clock::time_point {} +
                   std::chrono::duration_cast<std::chrono::system_clock::duration>( now.time_since_epoch() );
        },
    } );
    const registration                    handle = reg.add( {
                                                                .name = "a",
                                                                .check =
                                                 [&now]
                                             {
                                                 now += 3ms;
                                                 return verdict::fail( "over", { { "n", "9" } } );
                                             },
                                                                .diagnose = [] { return std::string( "state" ); },
                                         } )
                                    .value();

    const result returned = run( reg, handle.id() );

    const auto got = history_of( reg, handle.id() );
    REQUIRE( got.size() == 1 );
    CHECK( got[0].sequence == returned.sequence );
    CHECK( got[0].duration == 3ms );
    CHECK( got[0].started_at == returned.started_at );
    CHECK( got[0].message == "over" );
    CHECK( got[0].context == returned.context );
    CHECK( got[0].diagnostics == "state" );
}
