// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#include <watchtower/registry.h>
#include <watchtower/rule_status.h>

#include <doctest/doctest.h>

#include <chrono>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

using namespace std::chrono_literals;

namespace
{

using std::chrono::steady_clock;
using watchtower::check_function;
using watchtower::outcome;
using watchtower::registration;
using watchtower::registry;
using watchtower::registry_options;
using watchtower::rule;
using watchtower::rule_id;
using watchtower::rule_status;
using watchtower::severity;
using watchtower::verdict;

rule make_rule( std::string name, check_function check = [] { return true; }, std::string category = {} )
{
    return { .name = std::move( name ), .category = std::move( category ), .check = std::move( check ) };
}

registration add_rule( registry& reg, rule definition )
{
    auto added = reg.add( std::move( definition ) );
    REQUIRE( added.has_value() );
    return std::move( added ).value();
}

void run( registry& reg, rule_id id )
{
    REQUIRE( reg.run( id ).has_value() );
}

rule_status status_of( const registry& reg, rule_id id )
{
    for( const rule_status& s : reg.snapshot() )
    {
        if( s.id == id )
        {
            return s;
        }
    }
    FAIL( "rule not in snapshot" );
    return {};
}

std::vector<std::string> names_of( const std::vector<rule_status>& statuses )
{
    std::vector<std::string> names;
    for( const rule_status& s : statuses )
    {
        names.push_back( s.name );
    }
    return names;
}

// A check whose outcome and duration the test sets before each run.
struct scripted
{
    steady_clock::time_point now = steady_clock::time_point {} + 1h;
    verdict                  next;
    std::chrono::nanoseconds takes = 1ms;

    check_function check()
    {
        return [this]
        {
            now += takes;
            return next;
        };
    }
};

} // namespace

TEST_CASE( "14 rule_status has the documented member types" )
{
    using time_point = std::optional<steady_clock::time_point>;
    static_assert( std::is_same_v<decltype( rule_status::id ), rule_id> );
    static_assert( std::is_same_v<decltype( rule_status::name ), std::string> );
    static_assert( std::is_same_v<decltype( rule_status::category ), std::string> );
    static_assert( std::is_same_v<decltype( rule_status::description ), std::string> );
    static_assert( std::is_same_v<decltype( rule_status::severity ), severity> );
    static_assert( std::is_same_v<decltype( rule_status::enabled ), bool> );
    static_assert( std::is_same_v<decltype( rule_status::evaluations ), std::uint64_t> );
    static_assert( std::is_same_v<decltype( rule_status::passes ), std::uint64_t> );
    static_assert( std::is_same_v<decltype( rule_status::failures ), std::uint64_t> );
    static_assert( std::is_same_v<decltype( rule_status::errors ), std::uint64_t> );
    static_assert( std::is_same_v<decltype( rule_status::failure_streak ), std::uint64_t> );
    static_assert( std::is_same_v<decltype( rule_status::last_outcome ), std::optional<outcome>> );
    static_assert( std::is_same_v<decltype( rule_status::last_evaluated ), time_point> );
    static_assert( std::is_same_v<decltype( rule_status::last_passed ), time_point> );
    static_assert( std::is_same_v<decltype( rule_status::last_failed ), time_point> );
    static_assert( std::is_same_v<decltype( rule_status::max_duration ), std::chrono::nanoseconds> );
    static_assert( std::is_same_v<decltype( rule_status::total_duration ), std::chrono::nanoseconds> );
    static_assert( std::is_same_v<decltype( std::declval<const rule_status&>().mean_duration() ), std::chrono::nanoseconds> );
    static_assert( std::is_same_v<decltype( std::declval<const registry&>().snapshot() ), std::vector<rule_status>> );
}

TEST_CASE( "14 mean_duration is the total over the count, and zero with no evaluations" )
{
    CHECK( rule_status {}.mean_duration() == 0ns );

    rule_status s;
    s.evaluations    = 3;
    s.total_duration = 10ns;
    CHECK( s.mean_duration() == 3ns );

    s.evaluations    = 4;
    s.total_duration = 12ms;
    CHECK( s.mean_duration() == 3ms );
}

TEST_CASE( "14 the snapshot of an empty registry is empty" )
{
    const registry reg;

    CHECK( reg.snapshot().empty() );
}

TEST_CASE( "14 the snapshot lists every rule's identity in registration order" )
{
    registry           reg;
    const registration c =
        add_rule( reg, { .name = "c", .category = "x", .severity = severity::critical, .description = "c holds", .check = [] {
                            return true;
                        } } );
    const registration a = add_rule( reg, { .name = "a", .check = [] { return true; }, .enabled = false } );
    const registration b =
        add_rule( reg, { .name = "b", .category = "y", .severity = severity::info, .check = [] { return true; } } );

    const std::vector<rule_status> statuses = reg.snapshot();

    REQUIRE( statuses.size() == 3 );
    CHECK( names_of( statuses ) == std::vector<std::string> { "c", "a", "b" } );
    CHECK( statuses[0].id == c.id() );
    CHECK( statuses[0].category == "x" );
    CHECK( statuses[0].description == "c holds" );
    CHECK( statuses[0].severity == severity::critical );
    CHECK( statuses[0].enabled );
    CHECK( statuses[1].id == a.id() );
    CHECK( statuses[1].category.empty() );
    CHECK( statuses[1].description.empty() );
    CHECK( statuses[1].severity == severity::error );
    CHECK_FALSE( statuses[1].enabled );
    CHECK( statuses[2].id == b.id() );
    CHECK( statuses[2].severity == severity::info );
}

TEST_CASE( "14 a rule that has never run has empty aggregates" )
{
    registry           reg;
    const registration handle = add_rule( reg, make_rule( "a" ) );

    const rule_status s = status_of( reg, handle.id() );

    CHECK( s.evaluations == 0 );
    CHECK( s.passes == 0 );
    CHECK( s.failures == 0 );
    CHECK( s.errors == 0 );
    CHECK( s.failure_streak == 0 );
    CHECK_FALSE( s.last_outcome.has_value() );
    CHECK_FALSE( s.last_evaluated.has_value() );
    CHECK_FALSE( s.last_passed.has_value() );
    CHECK_FALSE( s.last_failed.has_value() );
    CHECK( s.max_duration == 0ns );
    CHECK( s.total_duration == 0ns );
    CHECK( s.mean_duration() == 0ns );
}

TEST_CASE( "14 each recorded outcome is counted once, in the right counter" )
{
    scripted           script;
    registry           reg( registry_options { .steady_now = [&script] { return script.now; } } );
    const registration handle = add_rule( reg, make_rule( "a", script.check() ) );

    script.next = verdict::pass();
    run( reg, handle.id() );
    script.next = verdict::fail( "f" );
    run( reg, handle.id() );
    script.next = verdict::fail();
    run( reg, handle.id() );
    script.next = verdict::error( "e" );
    run( reg, handle.id() );
    script.next = verdict {};
    run( reg, handle.id() );

    const rule_status s = status_of( reg, handle.id() );
    CHECK( s.evaluations == 5 );
    CHECK( s.passes == 1 );
    CHECK( s.failures == 2 );
    CHECK( s.errors == 2 );
    CHECK( s.last_outcome == std::optional<outcome>( outcome::error ) );
}

TEST_CASE( "14 an invalid outcome from a check is counted as an error" )
{
    registry           reg;
    const registration handle = add_rule(
        reg,
        make_rule(
            "a",
            []
            {
                verdict v = verdict::pass();
                v.outcome = static_cast<outcome>( 42 );
                return v;
            }
        )
    );

    run( reg, handle.id() );

    const rule_status s = status_of( reg, handle.id() );
    CHECK( s.errors == 1 );
    CHECK( s.passes == 0 );
    CHECK( s.last_outcome == std::optional<outcome>( outcome::error ) );
}

#if defined( __cpp_exceptions )

TEST_CASE( "14 a check that throws is counted as an error" )
{
    registry           reg;
    const registration handle = add_rule( reg, make_rule( "a", []() -> verdict { throw std::runtime_error( "x" ); } ) );

    run( reg, handle.id() );
    run( reg, handle.id() );

    const rule_status s = status_of( reg, handle.id() );
    CHECK( s.evaluations == 2 );
    CHECK( s.errors == 2 );
    CHECK( s.failure_streak == 2 );
}

#endif

TEST_CASE( "14 the failure streak counts consecutive fails and errors and resets on a pass" )
{
    scripted           script;
    registry           reg( registry_options { .steady_now = [&script] { return script.now; } } );
    const registration handle = add_rule( reg, make_rule( "a", script.check() ) );
    const auto         streak = [&] { return status_of( reg, handle.id() ).failure_streak; };

    script.next = verdict::fail();
    run( reg, handle.id() );
    CHECK( streak() == 1 );
    script.next = verdict::error();
    run( reg, handle.id() );
    CHECK( streak() == 2 );
    script.next = verdict::fail();
    run( reg, handle.id() );
    CHECK( streak() == 3 );
    script.next = verdict::pass();
    run( reg, handle.id() );
    CHECK( streak() == 0 );
    run( reg, handle.id() );
    CHECK( streak() == 0 );
    script.next = verdict::error();
    run( reg, handle.id() );
    CHECK( streak() == 1 );
}

TEST_CASE( "14 the last times are the steady clock at the start of each evaluation" )
{
    scripted           script;
    registry           reg( registry_options { .steady_now = [&script] { return script.now; } } );
    const registration handle = add_rule( reg, make_rule( "a", script.check() ) );
    const auto         start  = script.now;
    script.takes              = 5ms;

    script.next = verdict::pass();
    run( reg, handle.id() );
    rule_status s = status_of( reg, handle.id() );
    CHECK( s.last_evaluated == std::optional( start ) );
    CHECK( s.last_passed == std::optional( start ) );
    CHECK_FALSE( s.last_failed.has_value() );

    script.now += 1s;
    script.next = verdict::fail();
    run( reg, handle.id() );
    s = status_of( reg, handle.id() );
    CHECK( s.last_evaluated == std::optional( start + 5ms + 1s ) );
    CHECK( s.last_passed == std::optional( start ) );
    CHECK( s.last_failed == std::optional( start + 5ms + 1s ) );

    script.now += 1s;
    script.next = verdict::error();
    run( reg, handle.id() );
    s = status_of( reg, handle.id() );
    CHECK( s.last_evaluated == std::optional( start + 10ms + 2s ) );
    CHECK( s.last_passed == std::optional( start ) );
    CHECK( s.last_failed == std::optional( start + 10ms + 2s ) );
}

TEST_CASE( "14 the last times use the steady clock even when a wall clock is configured" )
{
    scripted           script;
    registry           reg( registry_options {
                  .steady_now = [&script] { return script.now; },
                  .wall_now   = [] { return std::chrono::system_clock::time_point {} + 99h; },
    } );
    const registration handle = add_rule( reg, make_rule( "a", script.check() ) );
    const auto         start  = script.now;

    script.next = verdict::pass();
    run( reg, handle.id() );

    CHECK( status_of( reg, handle.id() ).last_evaluated == std::optional( start ) );
}

TEST_CASE( "14 durations keep the maximum, the total and the mean" )
{
    scripted           script;
    registry           reg( registry_options { .steady_now = [&script] { return script.now; } } );
    const registration handle = add_rule( reg, make_rule( "a", script.check() ) );
    script.next               = verdict::pass();

    for( const auto takes : { 3ms, 7ms, 2ms } )
    {
        script.takes = takes;
        run( reg, handle.id() );
    }

    const rule_status s = status_of( reg, handle.id() );
    CHECK( s.max_duration == 7ms );
    CHECK( s.total_duration == 12ms );
    CHECK( s.mean_duration() == 4ms );
}

TEST_CASE( "14 disabled runs change no aggregate" )
{
    scripted           script;
    registry           reg( registry_options { .steady_now = [&script] { return script.now; } } );
    const registration handle = add_rule( reg, make_rule( "a", script.check() ) );
    script.next               = verdict::fail();
    run( reg, handle.id() );
    const rule_status before = status_of( reg, handle.id() );

    REQUIRE( reg.disable( handle.id() ).has_value() );
    run( reg, handle.id() );
    static_cast<void>( reg.run_all() );
    script.now += 1h;
    run( reg, handle.id() );

    const rule_status after = status_of( reg, handle.id() );
    CHECK_FALSE( after.enabled );
    CHECK( after.evaluations == before.evaluations );
    CHECK( after.failures == before.failures );
    CHECK( after.failure_streak == before.failure_streak );
    CHECK( after.last_evaluated == before.last_evaluated );
    CHECK( after.last_failed == before.last_failed );
    CHECK( after.total_duration == before.total_duration );
}

TEST_CASE( "14 recursion rejections change no aggregate" )
{
    registry           reg;
    rule_id            self;
    const registration handle = add_rule(
        reg,
        make_rule(
            "a",
            [&]
            {
                static_cast<void>( reg.run( self ) );
                return true;
            }
        )
    );
    self = handle.id();

    run( reg, self );
    run( reg, self );

    const rule_status s = status_of( reg, self );
    CHECK( s.evaluations == 2 );
    CHECK( s.passes == 2 );
    CHECK( s.errors == 0 );
    CHECK( s.failure_streak == 0 );
}

TEST_CASE( "14 the enabled flag in the snapshot follows enable and disable" )
{
    registry           reg;
    const registration handle = add_rule( reg, make_rule( "a" ) );

    REQUIRE( reg.disable( handle.id() ).has_value() );
    CHECK_FALSE( status_of( reg, handle.id() ).enabled );
    REQUIRE( reg.enable( handle.id() ).has_value() );
    CHECK( status_of( reg, handle.id() ).enabled );
}

TEST_CASE( "14 aggregates are kept per rule" )
{
    registry           reg;
    const registration a = add_rule( reg, make_rule( "a" ) );
    const registration b = add_rule( reg, make_rule( "b", [] { return false; } ) );

    run( reg, a.id() );
    run( reg, a.id() );
    run( reg, b.id() );

    CHECK( status_of( reg, a.id() ).passes == 2 );
    CHECK( status_of( reg, a.id() ).failures == 0 );
    CHECK( status_of( reg, b.id() ).passes == 0 );
    CHECK( status_of( reg, b.id() ).failures == 1 );
}

TEST_CASE( "14 batch runs record each rule they evaluate" )
{
    registry           reg;
    const registration a = add_rule( reg, make_rule( "a", [] { return true; }, "net" ) );
    const registration b = add_rule( reg, make_rule( "b", [] { return false; }, "net" ) );
    const registration c = add_rule( reg, make_rule( "c", [] { return true; }, "disk" ) );

    static_cast<void>( reg.run_all() );
    static_cast<void>( reg.run_category( "net" ) );

    CHECK( status_of( reg, a.id() ).passes == 2 );
    CHECK( status_of( reg, b.id() ).failures == 2 );
    CHECK( status_of( reg, b.id() ).failure_streak == 2 );
    CHECK( status_of( reg, c.id() ).evaluations == 1 );
}

TEST_CASE( "14 a removed rule leaves the snapshot, and a rule reusing its slot starts fresh" )
{
    registry reg;
    {
        const registration old = add_rule( reg, make_rule( "old", [] { return false; } ) );
        run( reg, old.id() );
        run( reg, old.id() );
    }
    CHECK( reg.snapshot().empty() );

    const registration fresh = add_rule( reg, make_rule( "fresh" ) );
    const rule_status  s     = status_of( reg, fresh.id() );

    CHECK( s.name == "fresh" );
    CHECK( s.evaluations == 0 );
    CHECK( s.failures == 0 );
    CHECK( s.failure_streak == 0 );
    CHECK_FALSE( s.last_outcome.has_value() );
}

TEST_CASE( "14 the snapshot keeps registration order when a slot is reused" )
{
    registry                    reg;
    std::optional<registration> a = add_rule( reg, make_rule( "a" ) );
    const registration          b = add_rule( reg, make_rule( "b" ) );
    a.reset();
    const registration c = add_rule( reg, make_rule( "c" ) );

    CHECK( names_of( reg.snapshot() ) == std::vector<std::string> { "b", "c" } );
}

TEST_CASE( "17.1 a snapshot is a copy that later runs do not change" )
{
    registry           reg;
    const registration handle = add_rule( reg, make_rule( "a" ) );
    run( reg, handle.id() );

    const std::vector<rule_status> taken = reg.snapshot();
    run( reg, handle.id() );
    REQUIRE( reg.disable( handle.id() ).has_value() );

    REQUIRE( taken.size() == 1 );
    CHECK( taken[0].evaluations == 1 );
    CHECK( taken[0].enabled );
}

TEST_CASE( "17.1 a check may take a snapshot, which shows the state before its own evaluation" )
{
    registry                   reg;
    rule_id                    self;
    std::optional<rule_status> seen;
    const registration         handle = add_rule(
        reg,
        make_rule(
            "a",
            [&]
            {
                for( const rule_status& s : reg.snapshot() )
                {
                    if( s.id == self )
                    {
                        seen = s;
                    }
                }
                return true;
            }
        )
    );
    self = handle.id();

    run( reg, self );
    REQUIRE( seen.has_value() );
    CHECK( seen->evaluations == 0 );

    run( reg, self );
    CHECK( seen->evaluations == 1 );
    CHECK( status_of( reg, self ).evaluations == 2 );
}

TEST_CASE( "17.1 a rule disabled during its own evaluation still records it" )
{
    registry           reg;
    rule_id            self;
    const registration handle = add_rule( reg, make_rule( "a", [&] { return reg.disable( self ).has_value(); } ) );
    self                      = handle.id();

    run( reg, self );

    const rule_status s = status_of( reg, self );
    CHECK_FALSE( s.enabled );
    CHECK( s.evaluations == 1 );
    CHECK( s.passes == 1 );
}

TEST_CASE( "17.3 a rule removed during its own evaluation leaves the snapshot" )
{
    registry                    reg;
    std::optional<registration> handle;
    handle.emplace( add_rule(
        reg,
        make_rule(
            "a",
            [&]
            {
                handle.reset();
                return true;
            }
        )
    ) );
    const registration other = add_rule( reg, make_rule( "b" ) );

    run( reg, handle->id() );

    CHECK( names_of( reg.snapshot() ) == std::vector<std::string> { "b" } );
}
