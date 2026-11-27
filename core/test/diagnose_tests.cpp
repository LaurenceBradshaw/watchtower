// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#include <watchtower/registry.h>

#include <doctest/doctest.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace std::chrono_literals;

namespace
{

using std::chrono::steady_clock;
using watchtower::check_function;
using watchtower::diagnose_function;
using watchtower::errc;
using watchtower::outcome;
using watchtower::registration;
using watchtower::registry;
using watchtower::registry_options;
using watchtower::result;
using watchtower::rule;
using watchtower::rule_id;
using watchtower::verdict;

rule make_rule( std::string name, check_function check, diagnose_function diagnose )
{
    return { .name = std::move( name ), .check = std::move( check ), .diagnose = std::move( diagnose ) };
}

registration add_rule( registry& reg, rule definition )
{
    auto added = reg.add( std::move( definition ) );
    REQUIRE( added.has_value() );
    return std::move( added ).value();
}

result run( registry& reg, rule_id id )
{
    auto ran = reg.run( id );
    REQUIRE( ran.has_value() );
    return std::move( ran ).value();
}

// Counts its calls and returns "state <n>", so a stale or repeated value shows.
struct counting_diagnose
{
    int calls = 0;

    diagnose_function callback()
    {
        return [this] { return "state " + std::to_string( ++calls ); };
    }
};

} // namespace

TEST_CASE( "12.1 diagnose output is stored in diagnostics on a fail" )
{
    registry           reg;
    counting_diagnose  diagnose;
    const registration handle =
        add_rule( reg, make_rule( "a", [] { return verdict::fail( "over", { { "n", "9" } } ); }, diagnose.callback() ) );

    const result r = run( reg, handle.id() );

    CHECK( diagnose.calls == 1 );
    CHECK( r.outcome == outcome::fail );
    CHECK( r.message == "over" );
    CHECK( r.context == watchtower::context { { "n", "9" } } );
    CHECK( r.diagnostics == "state 1" );
    CHECK_FALSE( r.diagnostics_error.has_value() );
    CHECK_FALSE( r.exception.has_value() );
}

TEST_CASE( "12.1 diagnose is called when the check returns false" )
{
    registry           reg;
    counting_diagnose  diagnose;
    const registration handle = add_rule( reg, make_rule( "a", [] { return false; }, diagnose.callback() ) );

    const result r = run( reg, handle.id() );

    CHECK( r.outcome == outcome::fail );
    CHECK( r.diagnostics == "state 1" );
}

TEST_CASE( "12.1 diagnose is called on an error verdict" )
{
    registry           reg;
    counting_diagnose  diagnose;
    const registration handle =
        add_rule( reg, make_rule( "a", [] { return verdict::error( "unavailable" ); }, diagnose.callback() ) );

    const result r = run( reg, handle.id() );

    CHECK( r.outcome == outcome::error );
    CHECK( r.message == "unavailable" );
    CHECK( r.diagnostics == "state 1" );
}

TEST_CASE( "12.1 diagnose is called when an invalid outcome becomes an error" )
{
    registry           reg;
    counting_diagnose  diagnose;
    const registration handle = add_rule(
        reg,
        make_rule(
            "a",
            []
            {
                verdict v = verdict::pass();
                v.outcome = static_cast<outcome>( 77 );
                return v;
            },
            diagnose.callback()
        )
    );

    const result r = run( reg, handle.id() );

    CHECK( r.outcome == outcome::error );
    CHECK( r.diagnostics == "state 1" );
}

TEST_CASE( "12.1 diagnose is not called on a pass" )
{
    registry           reg;
    counting_diagnose  diagnose;
    const registration handle = add_rule( reg, make_rule( "a", [] { return true; }, diagnose.callback() ) );

    const result r = run( reg, handle.id() );
    static_cast<void>( reg.run_all() );

    CHECK( diagnose.calls == 0 );
    CHECK( r.outcome == outcome::pass );
    CHECK_FALSE( r.diagnostics.has_value() );
    CHECK_FALSE( r.diagnostics_error.has_value() );
}

TEST_CASE( "12.1 diagnose is not called on a disabled result" )
{
    registry          reg;
    counting_diagnose diagnose;
    rule              definition = make_rule( "a", [] { return false; }, diagnose.callback() );
    definition.enabled           = false;
    const registration handle    = add_rule( reg, std::move( definition ) );

    const result r = run( reg, handle.id() );
    static_cast<void>( reg.run_all() );

    CHECK( diagnose.calls == 0 );
    CHECK( r.outcome == outcome::disabled );
    CHECK_FALSE( r.diagnostics.has_value() );
    CHECK_FALSE( r.diagnostics_error.has_value() );
}

TEST_CASE( "12.3 diagnose is not called on a recursion rejection" )
{
    registry              reg;
    counting_diagnose     diagnose;
    rule_id               self;
    std::optional<result> rejected;
    bool                  fail_outer = false;
    const registration    handle     = add_rule(
        reg,
        make_rule(
            "a",
            [&]
            {
                rejected = reg.run( self ).value();
                return !fail_outer;
            },
            diagnose.callback()
        )
    );
    self = handle.id();

    run( reg, self );
    REQUIRE( rejected.has_value() );
    CHECK( rejected->outcome == outcome::error );
    CHECK_FALSE( rejected->diagnostics.has_value() );
    CHECK( diagnose.calls == 0 );

    fail_outer     = true;
    const result r = run( reg, self );
    CHECK( diagnose.calls == 1 );
    CHECK( r.diagnostics == "state 1" );
    CHECK_FALSE( rejected->diagnostics.has_value() );
}

TEST_CASE( "12.1 a failing rule without a diagnose callback has no diagnostics" )
{
    registry           reg;
    const registration handle = add_rule( reg, make_rule( "a", [] { return false; }, {} ) );

    const result r = run( reg, handle.id() );

    CHECK( r.outcome == outcome::fail );
    CHECK_FALSE( r.diagnostics.has_value() );
    CHECK_FALSE( r.diagnostics_error.has_value() );
}

TEST_CASE( "12.1 an empty diagnose output is stored, not dropped" )
{
    registry           reg;
    const registration handle = add_rule( reg, make_rule( "a", [] { return false; }, [] { return std::string(); } ) );

    const result r = run( reg, handle.id() );

    CHECK( r.diagnostics == std::string() );
    CHECK_FALSE( r.diagnostics_error.has_value() );
}

TEST_CASE( "12.1 long diagnose output is stored intact" )
{
    registry           reg;
    const std::string  dump( 100000, 'x' );
    const registration handle = add_rule( reg, make_rule( "a", [] { return false; }, [&dump] { return dump; } ) );

    CHECK( run( reg, handle.id() ).diagnostics == dump );
}

TEST_CASE( "12.1 diagnose runs once per failing evaluation, after the check" )
{
    registry                 reg;
    std::vector<std::string> calls;
    int                      evaluation = 0;
    const registration       handle     = add_rule(
        reg,
        make_rule(
            "a",
            [&]
            {
                calls.push_back( "check" );
                return ++evaluation % 2 == 0;
            },
            [&]
            {
                calls.push_back( "diagnose" );
                return std::string( "d" );
            }
        )
    );

    for( int i = 0; i < 4; ++i )
    {
        run( reg, handle.id() );
    }

    CHECK( calls == std::vector<std::string> { "check", "diagnose", "check", "check", "diagnose", "check" } );
}

TEST_CASE( "12.1 diagnose time is excluded from the duration and the aggregates" )
{
    steady_clock::time_point now = steady_clock::time_point {} + 1h;
    registry                 reg( registry_options { .steady_now = [&now] { return now; } } );
    const registration       handle = add_rule(
        reg,
        make_rule(
            "a",
            [&now]
            {
                now += 2ms;
                return false;
            },
            [&now]
            {
                now += 50ms;
                return std::string( "slow" );
            }
        )
    );

    const steady_clock::time_point started = now;
    const result                   r       = run( reg, handle.id() );

    CHECK( r.duration == 2ms );
    CHECK( r.diagnostics == "slow" );
    CHECK( now == started + 52ms );
    const auto status = reg.snapshot().at( 0 );
    CHECK( status.max_duration == 2ms );
    CHECK( status.total_duration == 2ms );
    CHECK( status.last_evaluated == started );
    CHECK( status.last_failed == started );
}

TEST_CASE( "12.1 diagnostics are recorded in history and match the returned result" )
{
    registry           reg;
    counting_diagnose  diagnose;
    int                evaluation = 0;
    const registration handle     = add_rule( reg, make_rule( "a", [&] { return ++evaluation == 2; }, diagnose.callback() ) );

    std::vector<result> returned;
    for( int i = 0; i < 3; ++i )
    {
        returned.push_back( run( reg, handle.id() ) );
    }

    const auto got = reg.history( handle.id() ).value();
    REQUIRE( got.size() == 3 );
    for( std::size_t i = 0; i < got.size(); ++i )
    {
        CAPTURE( i );
        CHECK( got[i].sequence == returned[i].sequence );
        CHECK( got[i].diagnostics == returned[i].diagnostics );
        CHECK( got[i].diagnostics_error == returned[i].diagnostics_error );
    }
    CHECK( got[0].diagnostics == "state 1" );
    CHECK_FALSE( got[1].diagnostics.has_value() );
    CHECK( got[2].diagnostics == "state 2" );
}

TEST_CASE( "12.1 batch runs call diagnose for each failing rule" )
{
    registry           reg;
    counting_diagnose  a_diagnose;
    counting_diagnose  b_diagnose;
    const registration a = add_rule( reg, make_rule( "a", [] { return false; }, a_diagnose.callback() ) );
    const registration b = add_rule( reg, make_rule( "b", [] { return true; }, b_diagnose.callback() ) );

    const auto all = reg.run_all();

    REQUIRE( all.size() == 2 );
    CHECK( all[0].diagnostics == "state 1" );
    CHECK_FALSE( all[1].diagnostics.has_value() );
    CHECK( a_diagnose.calls == 1 );
    CHECK( b_diagnose.calls == 0 );
}

#if defined( __cpp_exceptions )
TEST_CASE( "12.2 a diagnose exception keeps the outcome and stores what() in diagnostics_error" )
{
    registry           reg;
    const registration handle = add_rule(
        reg,
        make_rule(
            "a",
            [] { return verdict::fail( "over", { { "n", "9" } } ); },
            []() -> std::string { throw std::runtime_error( "dump failed" ); }
        )
    );

    const result r = run( reg, handle.id() );

    CHECK( r.outcome == outcome::fail );
    CHECK( r.message == "over" );
    CHECK( r.context == watchtower::context { { "n", "9" } } );
    CHECK_FALSE( r.exception.has_value() );
    CHECK_FALSE( r.diagnostics.has_value() );
    CHECK( r.diagnostics_error == "dump failed" );
}

TEST_CASE( "12.2 a diagnose exception not derived from std::exception is stored as unknown exception" )
{
    registry           reg;
    const registration handle =
        add_rule( reg, make_rule( "a", [] { return verdict::error( "x" ); }, []() -> std::string { throw 7; } ) );

    const result r = run( reg, handle.id() );

    CHECK( r.outcome == outcome::error );
    CHECK_FALSE( r.diagnostics.has_value() );
    CHECK( r.diagnostics_error == "unknown exception" );
}

TEST_CASE( "12.2 diagnose is called when the check threw, and each exception keeps its own field" )
{
    registry           reg;
    counting_diagnose  diagnose;
    bool               diagnose_throws = false;
    const registration handle          = add_rule(
        reg,
        make_rule(
            "a",
            []() -> verdict { throw std::runtime_error( "check failed" ); },
            [&]() -> std::string
            {
                if( diagnose_throws )
                {
                    throw std::runtime_error( "dump failed" );
                }
                return diagnose.callback()();
            }
        )
    );

    const result first = run( reg, handle.id() );
    CHECK( first.outcome == outcome::error );
    CHECK( first.exception == "check failed" );
    CHECK( first.diagnostics == "state 1" );
    CHECK_FALSE( first.diagnostics_error.has_value() );

    diagnose_throws     = true;
    const result second = run( reg, handle.id() );
    CHECK( second.outcome == outcome::error );
    CHECK( second.exception == "check failed" );
    CHECK_FALSE( second.diagnostics.has_value() );
    CHECK( second.diagnostics_error == "dump failed" );
}

TEST_CASE( "12.2 an evaluation whose diagnose threw is still recorded" )
{
    registry           reg;
    const registration handle = add_rule(
        reg,
        make_rule(
            "a", [] { return false; }, []() -> std::string { throw std::runtime_error( "dump failed" ); }
        )
    );

    const result r = run( reg, handle.id() );

    CHECK( r.sequence != 0 );
    const auto status = reg.snapshot().at( 0 );
    CHECK( status.evaluations == 1 );
    CHECK( status.failures == 1 );
    CHECK( status.errors == 0 );
    CHECK( status.last_outcome == outcome::fail );
    const auto got = reg.history( handle.id() ).value();
    REQUIRE( got.size() == 1 );
    CHECK( got[0].sequence == r.sequence );
    CHECK( got[0].diagnostics_error == "dump failed" );
}

TEST_CASE( "12.2 run_all continues past a diagnose that throws" )
{
    registry           reg;
    counting_diagnose  diagnose;
    const registration a = add_rule(
        reg,
        make_rule(
            "a", [] { return false; }, []() -> std::string { throw std::runtime_error( "dump failed" ); }
        )
    );
    const registration b = add_rule( reg, make_rule( "b", [] { return false; }, diagnose.callback() ) );

    const auto all = reg.run_all();

    REQUIRE( all.size() == 2 );
    CHECK( all[0].diagnostics_error == "dump failed" );
    CHECK( all[1].diagnostics == "state 1" );
}

TEST_CASE( "17.3 a remove waiting on an evaluation whose diagnose threw is not stranded" )
{
    registry           reg;
    const registration handle = add_rule(
        reg,
        make_rule(
            "a",
            [] { return false; },
            [&]() -> std::string
            {
                static_cast<void>( reg.snapshot() );
                throw std::runtime_error( "dump failed" );
            }
        )
    );

    run( reg, handle.id() );

    CHECK( reg.remove( handle.id() ).has_value() );
}
#endif

TEST_CASE( "17.1 diagnose runs without the registry lock held" )
{
    registry                    reg;
    rule_id                     self;
    std::optional<registration> added;
    const registration          handle = add_rule(
        reg,
        make_rule(
            "a",
            [] { return false; },
            [&]
            {
                std::string seen = std::to_string( reg.snapshot().size() );
                seen += reg.find( "a" ) == self ? " found" : " missing";
                seen += " " + std::to_string( reg.history( self ).value().size() );
                added.emplace( reg.add( make_rule( "b", [] { return true; }, {} ) ).value() );
                static_cast<void>( reg.disable( added->id() ) );
                return seen;
            }
        )
    );
    self = handle.id();

    const result r = run( reg, self );

    CHECK( r.diagnostics == "1 found 0" );
    CHECK( reg.snapshot().size() == 2 );
}

TEST_CASE( "17.1 diagnose sees the aggregates from before its own evaluation is recorded" )
{
    registry                   reg;
    rule_id                    self;
    std::uint64_t              seen_evaluations = 99;
    std::vector<std::uint64_t> seen_history;
    const registration         handle = add_rule(
        reg,
        make_rule(
            "a",
            [] { return false; },
            [&]
            {
                seen_evaluations                  = reg.snapshot().at( 0 ).evaluations;
                const std::vector<result> history = reg.history( self ).value();
                for( const result& r : history )
                {
                    seen_history.push_back( r.sequence );
                }
                return std::string( "d" );
            }
        )
    );
    self = handle.id();

    const result first = run( reg, self );
    CHECK( seen_evaluations == 0 );
    CHECK( seen_history.empty() );

    run( reg, self );
    CHECK( seen_evaluations == 1 );
    CHECK( seen_history == std::vector<std::uint64_t> { first.sequence } );
}

TEST_CASE( "12.3 a diagnose that runs its own rule gets a recursion rejection" )
{
    registry              reg;
    rule_id               self;
    std::optional<result> inner;
    const registration    handle = add_rule(
        reg,
        make_rule(
            "a",
            [] { return false; },
            [&]
            {
                inner = reg.run( self ).value();
                return std::string( "d" );
            }
        )
    );
    self = handle.id();

    const result r = run( reg, self );

    REQUIRE( inner.has_value() );
    CHECK( inner->outcome == outcome::error );
    CHECK( inner->message == "recursive evaluation" );
    CHECK( inner->sequence == 0 );
    CHECK( r.diagnostics == "d" );
    CHECK( reg.snapshot().at( 0 ).evaluations == 1 );
}

TEST_CASE( "12.1 a diagnose may run another rule, which is recorded first" )
{
    registry              reg;
    std::optional<result> inner;
    const registration    other  = add_rule( reg, make_rule( "other", [] { return true; }, {} ) );
    const registration    handle = add_rule(
        reg,
        make_rule(
            "a",
            [] { return false; },
            [&]
            {
                inner = reg.run( other.id() ).value();
                return std::string( "d" );
            }
        )
    );

    const result r = run( reg, handle.id() );

    REQUIRE( inner.has_value() );
    CHECK( inner->outcome == outcome::pass );
    CHECK( inner->sequence != 0 );
    CHECK( inner->sequence < r.sequence );
}

TEST_CASE( "17.1 a rule disabled by its own diagnose still records that evaluation" )
{
    registry           reg;
    rule_id            self;
    const registration handle = add_rule(
        reg,
        make_rule(
            "a",
            [] { return false; },
            [&]
            {
                static_cast<void>( reg.disable( self ) );
                return std::string( "d" );
            }
        )
    );
    self = handle.id();

    const result r = run( reg, self );

    CHECK( r.outcome == outcome::fail );
    CHECK( r.diagnostics == "d" );
    const auto status = reg.snapshot().at( 0 );
    CHECK_FALSE( status.enabled );
    CHECK( status.evaluations == 1 );
}

TEST_CASE( "17.3 a diagnose may remove its own rule" )
{
    registry                    reg;
    std::optional<registration> handle;
    handle.emplace( add_rule(
        reg,
        make_rule(
            "a",
            [] { return false; },
            [&]
            {
                handle.reset();
                return std::string( "d" );
            }
        )
    ) );
    const rule_id id = handle->id();

    const result r = run( reg, id );

    CHECK( r.outcome == outcome::fail );
    CHECK( r.diagnostics == "d" );
    const auto again = reg.run( id );
    REQUIRE_FALSE( again.has_value() );
    CHECK( again.error().code == errc::unknown_rule );
    CHECK( reg.snapshot().empty() );
}
