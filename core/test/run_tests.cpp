// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#include <watchtower/registry.h>
#include <watchtower/result.h>

#include <doctest/doctest.h>

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

using namespace std::chrono_literals;

namespace
{

using std::chrono::steady_clock;
using std::chrono::system_clock;
using watchtower::check_function;
using watchtower::errc;
using watchtower::outcome;
using watchtower::registration;
using watchtower::registry;
using watchtower::registry_options;
using watchtower::result;
using watchtower::rule;
using watchtower::rule_id;
using watchtower::severity;
using watchtower::verdict;

rule make_rule( std::string name, std::string category = {}, check_function check = [] { return true; } )
{
    return { .name = std::move( name ), .category = std::move( category ), .check = std::move( check ) };
}

registration add_rule( registry& reg, rule definition )
{
    auto added = reg.add( std::move( definition ) );
    REQUIRE( added.has_value() );
    return std::move( added ).value();
}

result run_ok( registry& reg, rule_id id )
{
    auto ran = reg.run( id );
    REQUIRE( ran.has_value() );
    return std::move( ran ).value();
}

result run_check( check_function check )
{
    registry           reg;
    const registration handle = add_rule( reg, make_rule( "a", {}, std::move( check ) ) );
    return run_ok( reg, handle.id() );
}

std::vector<std::string> names_of( const std::vector<result>& results )
{
    std::vector<std::string> names;
    for( const result& r : results )
    {
        names.push_back( r.name );
    }
    return names;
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

bool contains( std::string_view text, std::string_view part )
{
    return text.find( part ) != std::string_view::npos;
}

check_function counting( int& calls )
{
    return [&calls]
    {
        ++calls;
        return true;
    };
}

} // namespace

TEST_CASE( "10.3 result has the documented member types" )
{
    static_assert( std::is_same_v<decltype( result::id ), rule_id> );
    static_assert( std::is_same_v<decltype( result::name ), std::string> );
    static_assert( std::is_same_v<decltype( result::category ), std::string> );
    static_assert( std::is_same_v<decltype( result::outcome ), outcome> );
    static_assert( std::is_same_v<decltype( result::severity ), severity> );
    static_assert( std::is_same_v<decltype( result::sequence ), std::uint64_t> );
    static_assert( std::is_same_v<decltype( result::started_at ), std::optional<system_clock::time_point>> );
    static_assert( std::is_same_v<decltype( result::duration ), std::chrono::nanoseconds> );
    static_assert( std::is_same_v<decltype( result::message ), std::string> );
    static_assert( std::is_same_v<decltype( result::context ), watchtower::context> );
    static_assert( std::is_same_v<decltype( result::exception ), std::optional<std::string>> );
    static_assert( std::is_same_v<decltype( result::diagnostics ), std::optional<std::string>> );
    static_assert( std::is_same_v<decltype( result::diagnostics_error ), std::optional<std::string>> );
}

TEST_CASE( "11.2 registry_options holds the clocks and the constructor is explicit" )
{
    static_assert( std::is_same_v<decltype( registry_options::steady_now ), std::function<steady_clock::time_point()>> );
    static_assert( std::is_same_v<decltype( registry_options::wall_now ), std::function<system_clock::time_point()>> );
    static_assert( std::is_default_constructible_v<registry> );
    static_assert( std::is_constructible_v<registry, registry_options> );
    static_assert( !std::is_convertible_v<registry_options, registry> );

    const registry_options defaults;
    CHECK_FALSE( defaults.steady_now );
    CHECK_FALSE( defaults.wall_now );
}

TEST_CASE( "12.1 run copies the rule's identity into the result" )
{
    registry           reg;
    const registration handle = add_rule(
        reg, { .name = "net.limit", .category = "net", .severity = severity::warning, .check = [] { return true; } }
    );

    const result r = run_ok( reg, handle.id() );

    CHECK( r.id == handle.id() );
    CHECK( r.name == "net.limit" );
    CHECK( r.category == "net" );
    CHECK( r.severity == severity::warning );
}

TEST_CASE( "12.1 run calls the check exactly once" )
{
    registry           reg;
    int                calls  = 0;
    const registration handle = add_rule( reg, make_rule( "a", {}, counting( calls ) ) );

    static_cast<void>( run_ok( reg, handle.id() ) );
    CHECK( calls == 1 );
    static_cast<void>( run_ok( reg, handle.id() ) );
    CHECK( calls == 2 );
}

TEST_CASE( "10.2 a true bool check passes with nothing else set" )
{
    const result r = run_check( [] { return true; } );

    CHECK( r.outcome == outcome::pass );
    CHECK( r.message.empty() );
    CHECK( r.context.empty() );
    CHECK_FALSE( r.exception.has_value() );
    CHECK_FALSE( r.diagnostics.has_value() );
    CHECK_FALSE( r.diagnostics_error.has_value() );
}

TEST_CASE( "10.2 a false bool check fails with an empty message" )
{
    const result r = run_check( [] { return false; } );

    CHECK( r.outcome == outcome::fail );
    CHECK( r.message.empty() );
    CHECK( r.context.empty() );
    CHECK_FALSE( r.exception.has_value() );
}

TEST_CASE( "10.2 a verdict's outcome, message and context are copied into the result" )
{
    const watchtower::context ctx = {
        { "limit", "10" },
        { "seen", "12" },
        { "limit", "11" },
    };

    SUBCASE( "pass" )
    {
        const result r = run_check( [] { return verdict::pass(); } );
        CHECK( r.outcome == outcome::pass );
        CHECK( r.message.empty() );
    }
    SUBCASE( "fail" )
    {
        const result r = run_check( [ctx] { return verdict::fail( "over limit", ctx ); } );
        CHECK( r.outcome == outcome::fail );
        CHECK( r.message == "over limit" );
        CHECK( r.context == ctx );
    }
    SUBCASE( "error" )
    {
        const result r = run_check( [ctx] { return verdict::error( "state unavailable", ctx ); } );
        CHECK( r.outcome == outcome::error );
        CHECK( r.message == "state unavailable" );
        CHECK( r.context == ctx );
        CHECK_FALSE( r.exception.has_value() );
    }
}

TEST_CASE( "10.2 a default verdict is recorded as error with no verdict set" )
{
    const result r = run_check( [] { return verdict {}; } );

    CHECK( r.outcome == outcome::error );
    CHECK( r.message == "no verdict set" );
}

TEST_CASE( "10.2 an outcome other than pass, fail or error is recorded as an invalid outcome" )
{
    for( const outcome bad : { outcome::disabled, static_cast<outcome>( 42 ) } )
    {
        CAPTURE( static_cast<int>( bad ) );
        const result r = run_check(
            [bad]
            {
                verdict v = verdict::fail( "ignored" );
                v.outcome = bad;
                return v;
            }
        );

        CHECK( r.outcome == outcome::error );
        CHECK( r.message == "invalid outcome from check" );
        CHECK( r.sequence == 1 );
    }
}

TEST_CASE( "12.1 run of an unknown id returns unknown_rule naming run" )
{
    registry reg;
    int      calls = 0;
    rule_id  removed;
    {
        const registration handle = add_rule( reg, make_rule( "old", {}, counting( calls ) ) );
        removed                   = handle.id();
    }
    const registration reused = add_rule( reg, make_rule( "new" ) );

    for( const rule_id id : { rule_id {}, removed } )
    {
        const auto ran = reg.run( id );
        REQUIRE_FALSE( ran.has_value() );
        CHECK( ran.error().code == errc::unknown_rule );
        CHECK( contains( ran.error().message, "run" ) );
    }
    CHECK( calls == 0 );
}

TEST_CASE( "12.1 a disabled rule returns an unrecorded disabled result without calling the check" )
{
    int                steady_reads = 0;
    int                wall_reads   = 0;
    registry           reg( registry_options {
                  .steady_now =
            [&]
        {
            ++steady_reads;
            return steady_clock::time_point {};
        },
                  .wall_now =
            [&]
        {
            ++wall_reads;
            return system_clock::time_point {};
        },
    } );
    int                calls = 0;
    const registration handle =
        add_rule( reg, { .name = "a", .category = "net", .severity = severity::critical, .check = counting( calls ) } );
    REQUIRE( reg.disable( handle.id() ).has_value() );

    const result r = run_ok( reg, handle.id() );

    CHECK( r.outcome == outcome::disabled );
    CHECK( r.id == handle.id() );
    CHECK( r.name == "a" );
    CHECK( r.category == "net" );
    CHECK( r.severity == severity::critical );
    CHECK( r.sequence == 0 );
    CHECK( r.duration == 0ns );
    CHECK_FALSE( r.started_at.has_value() );
    CHECK_FALSE( r.exception.has_value() );
    CHECK( calls == 0 );
    CHECK( steady_reads == 0 );
    CHECK( wall_reads == 0 );
}

TEST_CASE( "12.1 a rule disabled at add time is not evaluated" )
{
    registry           reg;
    int                calls  = 0;
    const registration handle = add_rule( reg, { .name = "a", .check = counting( calls ), .enabled = false } );

    CHECK( run_ok( reg, handle.id() ).outcome == outcome::disabled );
    CHECK( calls == 0 );
}

TEST_CASE( "12.1 a re-enabled rule is evaluated again" )
{
    registry           reg;
    int                calls  = 0;
    const registration handle = add_rule( reg, make_rule( "a", {}, counting( calls ) ) );
    REQUIRE( reg.disable( handle.id() ).has_value() );
    REQUIRE( reg.enable( handle.id() ).has_value() );

    CHECK( run_ok( reg, handle.id() ).outcome == outcome::pass );
    CHECK( calls == 1 );
}

TEST_CASE( "10.3 the first recorded result has sequence 1" )
{
    CHECK( run_check( [] { return true; } ).sequence == 1 );
}

TEST_CASE( "10.3 sequence numbers are registry-wide and strictly increasing" )
{
    registry           reg;
    const registration a = add_rule( reg, make_rule( "a" ) );
    const registration b = add_rule( reg, make_rule( "b", {}, [] { return false; } ) );

    CHECK( run_ok( reg, a.id() ).sequence == 1 );
    CHECK( run_ok( reg, b.id() ).sequence == 2 );
    CHECK( run_ok( reg, a.id() ).sequence == 3 );
    CHECK( sequences_of( reg.run_all() ) == std::vector<std::uint64_t> { 4, 5 } );
    CHECK( run_ok( reg, b.id() ).sequence == 6 );
}

TEST_CASE( "10.3 disabled runs and unknown ids do not consume sequence numbers" )
{
    registry           reg;
    const registration handle = add_rule( reg, make_rule( "a" ) );

    CHECK( run_ok( reg, handle.id() ).sequence == 1 );
    REQUIRE( reg.disable( handle.id() ).has_value() );
    CHECK( run_ok( reg, handle.id() ).sequence == 0 );
    CHECK_FALSE( reg.run( rule_id {} ).has_value() );
    REQUIRE( reg.enable( handle.id() ).has_value() );
    CHECK( run_ok( reg, handle.id() ).sequence == 2 );
}

TEST_CASE( "10.3 sequence numbers survive removal of the rule that used them" )
{
    registry reg;
    {
        const registration first = add_rule( reg, make_rule( "a" ) );
        CHECK( run_ok( reg, first.id() ).sequence == 1 );
    }
    const registration second = add_rule( reg, make_rule( "a" ) );

    CHECK( run_ok( reg, second.id() ).sequence == 2 );
}

TEST_CASE( "10.3 each registry numbers its own results" )
{
    registry           first_reg;
    registry           second_reg;
    const registration first  = add_rule( first_reg, make_rule( "a" ) );
    const registration second = add_rule( second_reg, make_rule( "a" ) );

    CHECK( run_ok( first_reg, first.id() ).sequence == 1 );
    CHECK( run_ok( first_reg, first.id() ).sequence == 2 );
    CHECK( run_ok( second_reg, second.id() ).sequence == 1 );
}

TEST_CASE( "12.1 duration is the injected steady clock across the check only" )
{
    steady_clock::time_point now = steady_clock::time_point {} + 1h;
    registry                 reg( registry_options { .steady_now = [&now] { return now; } } );
    std::chrono::nanoseconds check_takes = 7ms;
    const registration       handle      = add_rule(
        reg,
        make_rule(
            "a",
            {},
            [&]
            {
                now += check_takes;
                return true;
            }
        )
    );

    CHECK( run_ok( reg, handle.id() ).duration == 7ms );

    now += 1h;
    check_takes = 3ms;
    CHECK( run_ok( reg, handle.id() ).duration == 3ms );
}

TEST_CASE( "12.1 without an injected clock the duration comes from steady_clock" )
{
    const result r = run_check(
        []
        {
            std::this_thread::sleep_for( 2ms );
            return true;
        }
    );

    CHECK( r.duration >= 2ms );
    CHECK( r.duration < 1h );
}

TEST_CASE( "10.3 started_at is empty without a wall clock" )
{
    const result r = run_check( [] { return true; } );

    CHECK_FALSE( r.started_at.has_value() );
}

TEST_CASE( "10.3 started_at is the wall clock read before the check, on every run" )
{
    system_clock::time_point wall = system_clock::time_point {} + 1000h;
    registry                 reg( registry_options { .wall_now = [&wall] { return wall; } } );
    const registration       handle = add_rule(
        reg,
        make_rule(
            "a",
            {},
            [&wall]
            {
                wall += 1min;
                return true;
            }
        )
    );

    const result first = run_ok( reg, handle.id() );
    REQUIRE( first.started_at.has_value() );
    CHECK( *first.started_at == system_clock::time_point {} + 1000h );

    wall += 1h;
    const result second = run_ok( reg, handle.id() );
    REQUIRE( second.started_at.has_value() );
    CHECK( *second.started_at == system_clock::time_point {} + 1000h + 1min + 1h );
}

TEST_CASE( "10.3 a wall clock alone does not affect the duration source" )
{
    registry           reg( registry_options { .wall_now = [] { return system_clock::time_point {}; } } );
    const registration handle = add_rule(
        reg,
        make_rule(
            "a",
            {},
            []
            {
                std::this_thread::sleep_for( 2ms );
                return true;
            }
        )
    );

    const result r = run_ok( reg, handle.id() );

    CHECK( r.duration >= 2ms );
    CHECK( r.started_at.has_value() );
}

#if defined( __cpp_exceptions )

TEST_CASE( "12.2 a std::exception from a check is recorded as error with its what()" )
{
    registry           reg;
    const registration handle =
        add_rule( reg, { .name = "a", .category = "net", .severity = severity::info, .check = []() -> verdict {
                            throw std::runtime_error( "boom" );
                        } } );

    const result r = run_ok( reg, handle.id() );

    CHECK( r.outcome == outcome::error );
    REQUIRE( r.exception.has_value() );
    CHECK( *r.exception == "boom" );
    CHECK( r.sequence == 1 );
    CHECK( r.name == "a" );
    CHECK( r.category == "net" );
    CHECK( r.severity == severity::info );
}

TEST_CASE( "12.2 any other exception is recorded as unknown exception" )
{
    const result r = run_check( []() -> verdict { throw 42; } );

    CHECK( r.outcome == outcome::error );
    REQUIRE( r.exception.has_value() );
    CHECK( *r.exception == "unknown exception" );
    CHECK( r.sequence == 1 );
}

TEST_CASE( "12.2 the duration of a throwing check still covers the check" )
{
    steady_clock::time_point now = steady_clock::time_point {};
    registry                 reg( registry_options { .steady_now = [&now] { return now; } } );
    const registration       handle = add_rule(
        reg,
        make_rule(
            "a",
            {},
            [&now]() -> verdict
            {
                now += 4ms;
                throw std::runtime_error( "late" );
            }
        )
    );

    CHECK( run_ok( reg, handle.id() ).duration == 4ms );
}

TEST_CASE( "12.2 a throwing rule does not stop the other rules in a batch" )
{
    registry           reg;
    const registration a = add_rule( reg, make_rule( "a", "net" ) );
    const registration b = add_rule( reg, make_rule( "b", "net", []() -> verdict { throw std::logic_error( "bad" ); } ) );
    const registration c = add_rule( reg, make_rule( "c", "net", [] { return false; } ) );

    for( const std::vector<result>& results : { reg.run_all(), reg.run_category( "net" ) } )
    {
        REQUIRE( results.size() == 3 );
        CHECK( names_of( results ) == std::vector<std::string> { "a", "b", "c" } );
        CHECK( results[0].outcome == outcome::pass );
        CHECK( results[1].outcome == outcome::error );
        CHECK( results[1].exception == std::optional<std::string>( "bad" ) );
        CHECK( results[2].outcome == outcome::fail );
        CHECK_FALSE( results[2].exception.has_value() );
    }
}

TEST_CASE( "12.2 a rule that threw can run cleanly afterwards" )
{
    bool               should_throw = true;
    registry           reg;
    const registration handle = add_rule(
        reg,
        make_rule(
            "a",
            {},
            [&should_throw]() -> verdict
            {
                if( should_throw )
                {
                    throw std::runtime_error( "once" );
                }
                return true;
            }
        )
    );

    CHECK( run_ok( reg, handle.id() ).outcome == outcome::error );
    should_throw   = false;
    const result r = run_ok( reg, handle.id() );
    CHECK( r.outcome == outcome::pass );
    CHECK_FALSE( r.exception.has_value() );
    CHECK( r.sequence == 2 );
}

#endif

TEST_CASE( "11.2 run_all on an empty registry returns nothing" )
{
    registry reg;

    CHECK( reg.run_all().empty() );
}

TEST_CASE( "11.2 run_all runs every enabled rule once, in registration order" )
{
    registry           reg;
    int                c_calls = 0;
    int                a_calls = 0;
    int                b_calls = 0;
    const registration c       = add_rule( reg, make_rule( "c", "x", counting( c_calls ) ) );
    const registration a       = add_rule( reg, make_rule( "a", {}, counting( a_calls ) ) );
    const registration b       = add_rule( reg, make_rule( "b", "y", counting( b_calls ) ) );

    const std::vector<result> results = reg.run_all();

    CHECK( names_of( results ) == std::vector<std::string> { "c", "a", "b" } );
    REQUIRE( results.size() == 3 );
    CHECK( results[0].id == c.id() );
    CHECK( results[1].id == a.id() );
    CHECK( results[2].id == b.id() );
    CHECK( c_calls == 1 );
    CHECK( a_calls == 1 );
    CHECK( b_calls == 1 );
}

TEST_CASE( "11.2 run_all keeps registration order when a removed rule's slot is reused" )
{
    registry                    reg;
    std::optional<registration> a = add_rule( reg, make_rule( "a" ) );
    std::optional<registration> b = add_rule( reg, make_rule( "b" ) );
    const registration          c = add_rule( reg, make_rule( "c" ) );

    b.reset();
    const registration d = add_rule( reg, make_rule( "d" ) );
    CHECK( names_of( reg.run_all() ) == std::vector<std::string> { "a", "c", "d" } );

    a.reset();
    const registration e = add_rule( reg, make_rule( "e" ) );
    CHECK( names_of( reg.run_all() ) == std::vector<std::string> { "c", "d", "e" } );
}

TEST_CASE( "11.2 run_all skips disabled rules and produces no entry for them" )
{
    registry           reg;
    int                calls = 0;
    const registration a     = add_rule( reg, make_rule( "a" ) );
    const registration b     = add_rule( reg, make_rule( "b", {}, counting( calls ) ) );
    const registration c     = add_rule( reg, make_rule( "c" ) );
    REQUIRE( reg.disable( b.id() ).has_value() );

    const std::vector<result> results = reg.run_all();

    CHECK( names_of( results ) == std::vector<std::string> { "a", "c" } );
    CHECK( sequences_of( results ) == std::vector<std::uint64_t> { 1, 2 } );
    CHECK( calls == 0 );
}

TEST_CASE( "11.2 run_category runs only rules whose category matches exactly" )
{
    registry                  reg;
    int                       other_calls = 0;
    std::vector<registration> handles;
    handles.push_back( add_rule( reg, make_rule( "n1", "net" ) ) );
    handles.push_back( add_rule( reg, make_rule( "tcp", "net.tcp", counting( other_calls ) ) ) );
    handles.push_back( add_rule( reg, make_rule( "upper", "Net", counting( other_calls ) ) ) );
    handles.push_back( add_rule( reg, make_rule( "short", "ne", counting( other_calls ) ) ) );
    handles.push_back( add_rule( reg, make_rule( "none", {}, counting( other_calls ) ) ) );
    handles.push_back( add_rule( reg, make_rule( "n2", "net" ) ) );

    const std::vector<result> results = reg.run_category( "net" );

    CHECK( names_of( results ) == std::vector<std::string> { "n1", "n2" } );
    CHECK( sequences_of( results ) == std::vector<std::uint64_t> { 1, 2 } );
    CHECK( other_calls == 0 );
    CHECK( names_of( reg.run_category( "net.tcp" ) ) == std::vector<std::string> { "tcp" } );
}

TEST_CASE( "11.2 run_category with an empty or unknown category returns nothing" )
{
    registry           reg;
    int                calls = 0;
    const registration a     = add_rule( reg, make_rule( "a", {}, counting( calls ) ) );
    const registration b     = add_rule( reg, make_rule( "b", "net", counting( calls ) ) );

    CHECK( reg.run_category( "" ).empty() );
    CHECK( reg.run_category( "nope" ).empty() );
    CHECK( reg.run_category( "net " ).empty() );
    CHECK( calls == 0 );
}

TEST_CASE( "11.2 run_category uses only the characters inside the string_view" )
{
    registry           reg;
    const registration a = add_rule( reg, make_rule( "a", "net" ) );
    const registration b = add_rule( reg, make_rule( "b", "netx" ) );

    const std::string_view prefix( "netx", 3 );

    CHECK( names_of( reg.run_category( prefix ) ) == std::vector<std::string> { "a" } );
}

TEST_CASE( "11.2 run_category skips disabled rules" )
{
    registry           reg;
    int                calls = 0;
    const registration a     = add_rule( reg, make_rule( "a", "net", counting( calls ) ) );
    const registration b     = add_rule( reg, make_rule( "b", "net" ) );
    REQUIRE( reg.disable( a.id() ).has_value() );

    CHECK( names_of( reg.run_category( "net" ) ) == std::vector<std::string> { "b" } );
    CHECK( calls == 0 );
}

TEST_CASE( "11.2 removed rules are not run by run_all or run_category" )
{
    registry                    reg;
    int                         calls = 0;
    std::optional<registration> a     = add_rule( reg, make_rule( "a", "net", counting( calls ) ) );
    const registration          b     = add_rule( reg, make_rule( "b", "net" ) );
    a.reset();

    CHECK( names_of( reg.run_all() ) == std::vector<std::string> { "b" } );
    CHECK( names_of( reg.run_category( "net" ) ) == std::vector<std::string> { "b" } );
    CHECK( calls == 0 );
}

TEST_CASE( "11.2 a batch result carries the same fields as run" )
{
    steady_clock::time_point now  = steady_clock::time_point {};
    system_clock::time_point wall = system_clock::time_point {} + 5h;
    registry                 reg( registry_options {
                        .steady_now = [&now] { return now; },
                        .wall_now   = [&wall] { return wall; },
    } );
    const registration       handle = add_rule(
        reg,
        { .name     = "a",
                .category = "net",
                .severity = severity::warning,
                .check =
                    [&now]
                {
              now += 5ms;
              return verdict::fail( "bad", { { "k", "v" } } );
          } }
    );

    const std::vector<result> results = reg.run_category( "net" );

    REQUIRE( results.size() == 1 );
    const result& r = results[0];
    CHECK( r.id == handle.id() );
    CHECK( r.severity == severity::warning );
    CHECK( r.outcome == outcome::fail );
    CHECK( r.message == "bad" );
    CHECK( r.context == watchtower::context { { "k", "v" } } );
    CHECK( r.duration == 5ms );
    CHECK( r.started_at == std::optional<system_clock::time_point>( system_clock::time_point {} + 5h ) );
    CHECK( r.sequence == 1 );
}

TEST_CASE( "10.1 a rule of any severity can have any outcome, and keeps its severity in the result" )
{
    for( const severity level : { severity::info, severity::warning, severity::error, severity::critical } )
    {
        for( const outcome wanted : { outcome::pass, outcome::fail, outcome::error } )
        {
            registry           reg;
            const registration handle = add_rule(
                reg,
                { .name     = "a",
                  .severity = level,
                  .check    = [wanted]() -> verdict
                  {
                      if( wanted == outcome::pass )
                      {
                          return verdict::pass();
                      }
                      return wanted == outcome::fail ? verdict::fail() : verdict::error();
                  } }
            );

            const result r = run_ok( reg, handle.id() );
            CHECK( r.outcome == wanted );
            CHECK( r.severity == level );
            CHECK( reg.snapshot().at( 0 ).severity == level );
        }
    }
}
