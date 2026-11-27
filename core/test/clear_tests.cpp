// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#include <watchtower/registry.h>

#include <doctest/doctest.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

using namespace std::chrono_literals;

namespace
{

using watchtower::check_function;
using watchtower::errc;
using watchtower::outcome;
using watchtower::registration;
using watchtower::registry;
using watchtower::registry_options;
using watchtower::result;
using watchtower::retention;
using watchtower::rule;
using watchtower::rule_id;
using watchtower::rule_status;
using watchtower::severity;
using watchtower::verdict;

registration add_rule( registry& reg, rule definition )
{
    auto added = reg.add( std::move( definition ) );
    REQUIRE( added.has_value() );
    return std::move( added ).value();
}

registration add_rule( registry& reg, std::string name, check_function check )
{
    return add_rule( reg, { .name = std::move( name ), .check = std::move( check ) } );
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

rule_status status_of( const registry& reg, std::string_view name )
{
    for( const rule_status& st : reg.snapshot() )
    {
        if( st.name == name )
        {
            return st;
        }
    }
    FAIL( "no rule named " << name );
    return {};
}

bool contains( std::string_view text, std::string_view part )
{
    return text.find( part ) != std::string_view::npos;
}

// every aggregate as a rule that has never run has it
void check_never_run( const rule_status& st )
{
    CHECK( st.evaluations == 0 );
    CHECK( st.passes == 0 );
    CHECK( st.failures == 0 );
    CHECK( st.errors == 0 );
    CHECK( st.failure_streak == 0 );
    CHECK_FALSE( st.last_outcome.has_value() );
    CHECK_FALSE( st.last_evaluated.has_value() );
    CHECK_FALSE( st.last_passed.has_value() );
    CHECK_FALSE( st.last_failed.has_value() );
    CHECK( st.max_duration == 0ns );
    CHECK( st.total_duration == 0ns );
    CHECK( st.mean_duration() == 0ns );
}

// Passes, fails and errors in turn, taking a little time on the fake clock.
struct cycling
{
    std::chrono::steady_clock::time_point now   = std::chrono::steady_clock::time_point {} + 1h;
    int                                   calls = 0;

    check_function check()
    {
        return [this]
        {
            now += 2ms;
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

    registry_options clocks( std::size_t capacity = 32 )
    {
        return { .history_capacity = capacity, .steady_now = [this] { return now; } };
    }
};

} // namespace

TEST_CASE( "14 clear and clear_all have the documented signatures" )
{
    static_assert( std::is_same_v<decltype( std::declval<registry&>().clear( rule_id {} ) ), watchtower::expected<void>> );
    static_assert( std::is_same_v<decltype( std::declval<registry&>().clear_all() ), void> );
}

TEST_CASE( "14 clear resets every aggregate, so the rule looks as if it never ran" )
{
    cycling            outcomes;
    registry           reg( outcomes.clocks() );
    const registration handle = add_rule( reg, "a", outcomes.check() );
    for( int i = 0; i < 5; ++i )
    {
        run( reg, handle.id() );
    }
    REQUIRE( status_of( reg, "a" ).evaluations == 5 );

    REQUIRE( reg.clear( handle.id() ).has_value() );

    check_never_run( status_of( reg, "a" ) );
}

TEST_CASE( "14 clear empties history, and history still succeeds" )
{
    registry           reg;
    const registration handle = add_rule( reg, "a", [] { return false; } );
    run( reg, handle.id() );
    run( reg, handle.id() );

    REQUIRE( reg.clear( handle.id() ).has_value() );

    const auto got = reg.history( handle.id() );
    REQUIRE( got.has_value() );
    CHECK( got.value().empty() );
}

TEST_CASE( "14 clear keeps the definition and the enabled flag" )
{
    registry           reg;
    int                diagnosed = 0;
    const registration on        = add_rule(
        reg,
        { .name     = "on",
                 .category = "net",
                 .severity = severity::critical,
                 .check    = [] { return false; },
                 .diagnose =
                     [&diagnosed]
                 {
              ++diagnosed;
              return std::string( "d" );
          } }
    );
    const registration off = add_rule( reg, { .name = "off", .check = [] { return true; }, .enabled = false } );
    run( reg, on.id() );

    REQUIRE( reg.clear( on.id() ).has_value() );
    REQUIRE( reg.clear( off.id() ).has_value() );

    CHECK( reg.find( "on" ) == std::optional<rule_id>( on.id() ) );
    CHECK( reg.find( "off" ) == std::optional<rule_id>( off.id() ) );
    const rule_status st = status_of( reg, "on" );
    CHECK( st.category == "net" );
    CHECK( st.severity == severity::critical );
    CHECK( st.enabled );
    CHECK_FALSE( status_of( reg, "off" ).enabled );
    CHECK( run( reg, off.id() ).outcome == outcome::disabled );

    const result again = run( reg, on.id() );
    CHECK( again.outcome == outcome::fail );
    CHECK( again.category == "net" );
    CHECK( again.diagnostics == "d" );
    CHECK( diagnosed == 2 );
}

TEST_CASE( "14 sequence numbering continues across clear" )
{
    registry           reg;
    const registration a     = add_rule( reg, "a", [] { return true; } );
    const registration b     = add_rule( reg, "b", [] { return true; } );
    const result       first = run( reg, a.id() );
    run( reg, b.id() );

    REQUIRE( reg.clear( a.id() ).has_value() );
    const result after_clear = run( reg, a.id() );
    reg.clear_all();
    const result after_clear_all = run( reg, b.id() );

    CHECK( first.sequence == 1 );
    CHECK( after_clear.sequence == 3 );
    CHECK( after_clear_all.sequence == 4 );
}

TEST_CASE( "14 recording starts afresh after clear" )
{
    cycling            outcomes;
    registry           reg( outcomes.clocks() );
    const registration handle = add_rule( reg, "a", outcomes.check() );
    for( int i = 0; i < 4; ++i )
    {
        run( reg, handle.id() );
    }

    REQUIRE( reg.clear( handle.id() ).has_value() );
    const std::chrono::steady_clock::time_point started = outcomes.now;
    outcomes.calls                                      = 1; // the next run fails
    const result r                                      = run( reg, handle.id() );

    const rule_status st = status_of( reg, "a" );
    CHECK( st.evaluations == 1 );
    CHECK( st.failures == 1 );
    CHECK( st.failure_streak == 1 );
    CHECK( st.last_outcome == outcome::fail );
    CHECK( st.last_evaluated == started );
    CHECK( st.last_failed == started );
    CHECK_FALSE( st.last_passed.has_value() );
    CHECK( st.max_duration == 2ms );
    CHECK( st.total_duration == 2ms );
    CHECK( sequences_of( history_of( reg, handle.id() ) ) == std::vector<std::uint64_t> { r.sequence } );
}

TEST_CASE( "14 a wrapped history refills in order after clear" )
{
    // a full ring part way round, then cleared, then filled past capacity again
    for( const std::size_t before : { std::size_t { 3 }, std::size_t { 4 }, std::size_t { 5 }, std::size_t { 7 } } )
    {
        for( const std::size_t after : { std::size_t { 1 }, std::size_t { 2 }, std::size_t { 3 }, std::size_t { 5 } } )
        {
            CAPTURE( before );
            CAPTURE( after );
            registry           reg( registry_options { .history_capacity = 3 } );
            const registration handle = add_rule( reg, "a", [] { return true; } );
            for( std::size_t i = 0; i < before; ++i )
            {
                run( reg, handle.id() );
            }
            REQUIRE( reg.clear( handle.id() ).has_value() );

            std::vector<std::uint64_t> returned;
            for( std::size_t i = 0; i < after; ++i )
            {
                returned.push_back( run( reg, handle.id() ).sequence );
            }
            const std::size_t                kept = std::min<std::size_t>( after, 3 );
            const std::vector<std::uint64_t> want( returned.end() - static_cast<std::ptrdiff_t>( kept ), returned.end() );
            CHECK( sequences_of( history_of( reg, handle.id() ) ) == want );
        }
    }
}

TEST_CASE( "14 clear under non_pass refills with failures only" )
{
    registry           reg( registry_options { .history_capacity = 2, .history_retention = retention::non_pass } );
    int                calls  = 0;
    const registration handle = add_rule( reg, "a", [&calls] { return ++calls % 2 == 0; } );
    for( int i = 0; i < 6; ++i )
    {
        run( reg, handle.id() );
    }

    REQUIRE( reg.clear( handle.id() ).has_value() );
    std::vector<std::uint64_t> failures;
    for( int i = 0; i < 4; ++i )
    {
        const result r = run( reg, handle.id() );
        if( r.outcome == outcome::fail )
        {
            failures.push_back( r.sequence );
        }
    }

    CHECK( sequences_of( history_of( reg, handle.id() ) ) == failures );
    CHECK( status_of( reg, "a" ).evaluations == 4 );
}

TEST_CASE( "14 clear affects only the rule it names" )
{
    registry           reg;
    const registration a = add_rule( reg, "a", [] { return false; } );
    const registration b = add_rule( reg, "b", [] { return false; } );
    static_cast<void>( reg.run_all() );
    static_cast<void>( reg.run_all() );

    REQUIRE( reg.clear( a.id() ).has_value() );

    CHECK( status_of( reg, "a" ).evaluations == 0 );
    CHECK( status_of( reg, "b" ).evaluations == 2 );
    CHECK( status_of( reg, "b" ).failure_streak == 2 );
    CHECK( history_of( reg, b.id() ).size() == 2 );
}

TEST_CASE( "14 clearing a rule that never ran changes nothing" )
{
    registry           reg;
    const registration handle = add_rule( reg, "a", [] { return true; } );

    REQUIRE( reg.clear( handle.id() ).has_value() );
    reg.clear_all();

    check_never_run( status_of( reg, "a" ) );
    CHECK( history_of( reg, handle.id() ).empty() );
    CHECK( run( reg, handle.id() ).sequence == 1 );
}

TEST_CASE( "14 clear of an unknown id returns unknown_rule naming clear" )
{
    registry reg;
    rule_id  removed;
    {
        const registration old = add_rule( reg, "old", [] { return true; } );
        removed                = old.id();
        run( reg, removed );
    }
    const registration reused = add_rule( reg, "new", [] { return true; } );
    run( reg, reused.id() );

    for( const rule_id id : { rule_id {}, removed } )
    {
        const auto got = reg.clear( id );
        REQUIRE_FALSE( got.has_value() );
        CHECK( got.error().code == errc::unknown_rule );
        CHECK( contains( got.error().message, "clear" ) );
    }
    CHECK( status_of( reg, "new" ).evaluations == 1 );
}

TEST_CASE( "14 clear_all resets every rule and keeps every definition" )
{
    cycling            outcomes;
    registry           reg( outcomes.clocks() );
    const registration a   = add_rule( reg, "a", outcomes.check() );
    const registration b   = add_rule( reg, "b", outcomes.check() );
    const registration off = add_rule( reg, { .name = "off", .check = [] { return true; }, .enabled = false } );
    for( int i = 0; i < 4; ++i )
    {
        static_cast<void>( reg.run_all() );
    }

    reg.clear_all();

    const std::vector<rule_status> snapshot = reg.snapshot();
    REQUIRE( snapshot.size() == 3 );
    CHECK( snapshot[0].name == "a" );
    CHECK( snapshot[1].name == "b" );
    CHECK( snapshot[2].name == "off" );
    CHECK( snapshot[0].enabled );
    CHECK_FALSE( snapshot[2].enabled );
    for( const rule_status& st : snapshot )
    {
        CAPTURE( st.name );
        check_never_run( st );
        CHECK( history_of( reg, st.id ).empty() );
    }
    CHECK( reg.run_all().size() == 2 );
}

TEST_CASE( "14 clear_all on an empty registry does nothing" )
{
    registry reg;

    reg.clear_all();

    CHECK( reg.snapshot().empty() );
}

TEST_CASE( "17.1 a check that clears its own rule still records its own evaluation" )
{
    registry           reg;
    rule_id            self;
    bool               use_clear_all = false;
    const registration handle        = add_rule(
        reg,
        "a",
        [&]
        {
            if( use_clear_all )
            {
                reg.clear_all();
            }
            else
            {
                static_cast<void>( reg.clear( self ) );
            }
            return false;
        }
    );
    self = handle.id();

    for( const bool all : { false, true } )
    {
        CAPTURE( all );
        use_clear_all = all;
        run( reg, self );
        run( reg, self );
        const result last = run( reg, self );

        const rule_status st = status_of( reg, "a" );
        CHECK( st.evaluations == 1 );
        CHECK( st.failure_streak == 1 );
        CHECK( sequences_of( history_of( reg, self ) ) == std::vector<std::uint64_t> { last.sequence } );
    }
}

TEST_CASE( "17.1 a diagnose that clears its own rule still records its own evaluation" )
{
    registry           reg;
    rule_id            self;
    const registration handle = add_rule(
        reg,
        { .name  = "a",
          .check = [] { return false; },
          .diagnose =
              [&]
          {
              static_cast<void>( reg.clear( self ) );
              return std::string( "d" );
          } }
    );
    self = handle.id();

    run( reg, self );
    const result last = run( reg, self );

    CHECK( status_of( reg, "a" ).evaluations == 1 );
    const auto got = history_of( reg, self );
    REQUIRE( got.size() == 1 );
    CHECK( got[0].sequence == last.sequence );
    CHECK( got[0].diagnostics == "d" );
}

TEST_CASE( "17.1 a check may clear a later rule in the same batch, which then records afresh" )
{
    registry           reg;
    rule_id            later;
    const registration first = add_rule(
        reg,
        "first",
        [&]
        {
            static_cast<void>( reg.clear( later ) );
            return true;
        }
    );
    const registration second = add_rule( reg, "second", [] { return false; } );
    later                     = second.id();

    static_cast<void>( reg.run_all() );
    static_cast<void>( reg.run_all() );

    CHECK( status_of( reg, "first" ).evaluations == 2 );
    CHECK( status_of( reg, "second" ).evaluations == 1 );
    CHECK( history_of( reg, later ).size() == 1 );
}

TEST_CASE( "17.1 a snapshot taken before clear is not changed by it" )
{
    registry           reg;
    const registration handle = add_rule( reg, "a", [] { return true; } );
    run( reg, handle.id() );
    const std::vector<rule_status> before  = reg.snapshot();
    const std::vector<result>      history = history_of( reg, handle.id() );

    REQUIRE( reg.clear( handle.id() ).has_value() );

    CHECK( before.at( 0 ).evaluations == 1 );
    CHECK( history.size() == 1 );
}
