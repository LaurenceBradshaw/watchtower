// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#include <watchtower/scheduler.h>

#include <doctest/doctest.h>

#include <chrono>
#include <optional>
#include <string>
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
using duration   = std::chrono::steady_clock::duration;
using time_point = std::chrono::steady_clock::time_point;

using names = std::vector<std::string>;

// an arbitrary origin, so no test depends on the clock's epoch
time_point at( duration offset )
{
    return time_point {} + 1000h + offset;
}

struct fixture
{
    registry  reg;
    scheduler s { reg, 7 };
    names     ran;

    registration add( std::string name, bool enabled = true )
    {
        auto added = reg.add(
            { .name = name,
              .check =
                  [this, name]
              {
                  ran.push_back( name );
                  return true;
              },
              .enabled = enabled }
        );
        REQUIRE( added.has_value() );
        return std::move( added ).value();
    }

    registration add_check( std::string name, watchtower::check_function check )
    {
        auto added = reg.add( { .name = std::move( name ), .check = std::move( check ) } );
        REQUIRE( added.has_value() );
        return std::move( added ).value();
    }

    void every( const registration& handle, duration period )
    {
        REQUIRE( s.every( handle.id(), period ).has_value() );
    }

    // names of the rules that ran, joined, for one poll
    std::string poll( duration offset )
    {
        std::string line;
        for( const result& r : s.poll( at( offset ) ) )
        {
            line += line.empty() ? r.name : " " + r.name;
        }
        return line;
    }
};

} // namespace

TEST_CASE( "13 a poll with nothing scheduled returns nothing" )
{
    fixture            f;
    const registration a = f.add( "a" );

    CHECK( f.s.poll( at( 0s ) ).empty() );
    CHECK( f.ran.empty() );
}

TEST_CASE( "13 the first poll after every sets the baseline and does not run the rule" )
{
    fixture            f;
    const registration a = f.add( "a" );
    f.every( a, 10s );

    CHECK( f.poll( 0s ) == "" );
    CHECK( f.ran.empty() );
}

TEST_CASE( "13 a periodic rule runs once the period has passed since its last run, and not before" )
{
    fixture            f;
    const registration a = f.add( "a" );
    f.every( a, 10s );
    static_cast<void>( f.poll( 0s ) );

    CHECK( f.poll( 1s ) == "" );
    CHECK( f.poll( 9s ) == "" );
    CHECK( f.poll( 10s ) == "a" ); // exactly one period is enough
    CHECK( f.poll( 10s ) == "" );
    CHECK( f.poll( 19s ) == "" );
    CHECK( f.poll( 20s ) == "a" );
}

TEST_CASE( "13 the period is measured from the time of the last run, not from the schedule" )
{
    fixture            f;
    const registration a = f.add( "a" );
    f.every( a, 10s );
    static_cast<void>( f.poll( 0s ) );

    CHECK( f.poll( 13s ) == "a" ); // a late poll: the next run is due 10s after 13s
    CHECK( f.poll( 20s ) == "" );
    CHECK( f.poll( 22s ) == "" );
    CHECK( f.poll( 23s ) == "a" );
}

TEST_CASE( "13 missed periods collapse into a single run" )
{
    fixture            f;
    const registration a = f.add( "a" );
    f.every( a, 1s );
    static_cast<void>( f.poll( 0s ) );

    CHECK( f.poll( 1h ) == "a" );
    CHECK( f.poll( 1h ) == "" );
    CHECK( f.poll( 1h + 500ms ) == "" );
    CHECK( f.poll( 1h + 1s ) == "a" );
    CHECK( f.ran == names { "a", "a" } );
}

TEST_CASE( "13 if time runs backwards nothing is due, and the rule is due again once time catches up" )
{
    fixture            f;
    const registration a = f.add( "a" );
    f.every( a, 10s );
    static_cast<void>( f.poll( 100s ) );

    CHECK( f.poll( 50s ) == "" );
    CHECK( f.poll( 0s ) == "" );
    CHECK( f.poll( 105s ) == "" );
    CHECK( f.poll( 110s ) == "a" ); // still measured from the baseline at 100s
}

TEST_CASE( "13 time running backwards after a run leaves its last run where it was" )
{
    fixture            f;
    const registration a = f.add( "a" );
    f.every( a, 10s );
    static_cast<void>( f.poll( 0s ) );
    REQUIRE( f.poll( 10s ) == "a" );

    CHECK( f.poll( 5s ) == "" );
    CHECK( f.poll( 19s ) == "" );
    CHECK( f.poll( 20s ) == "a" );
}

TEST_CASE( "13 each periodic rule keeps its own baseline and period" )
{
    fixture            f;
    const registration a = f.add( "a" );
    const registration b = f.add( "b" );
    const registration c = f.add( "c" );
    f.every( a, 2s );
    f.every( b, 3s );
    static_cast<void>( f.poll( 0s ) );
    f.every( c, 2s ); // scheduled later, so its baseline is the next poll, at 1s

    CHECK( f.poll( 1s ) == "" );
    CHECK( f.poll( 2s ) == "a" );
    CHECK( f.poll( 3s ) == "b c" );
    CHECK( f.poll( 4s ) == "a" );
    CHECK( f.poll( 6s ) == "a b c" );
}

TEST_CASE( "13 poll returns results in rule-registration order, whatever the order of scheduling" )
{
    fixture            f;
    const registration a = f.add( "a" );
    const registration b = f.add( "b" );
    const registration c = f.add( "c" );
    f.every( c, 1s );
    f.every( a, 1s );
    f.every( b, 1s );
    static_cast<void>( f.poll( 0s ) );

    CHECK( f.poll( 1s ) == "a b c" );
}

TEST_CASE( "13 every again replaces the period and takes a new baseline at the next poll" )
{
    fixture            f;
    const registration a = f.add( "a" );
    f.every( a, 10s );
    static_cast<void>( f.poll( 0s ) );

    f.every( a, 4s );
    CHECK( f.poll( 10s ) == "" ); // the new baseline, although the old period had passed
    CHECK( f.poll( 13s ) == "" );
    CHECK( f.poll( 14s ) == "a" );

    f.every( a, 4s ); // the same period again still resets the baseline
    CHECK( f.poll( 18s ) == "" );
    CHECK( f.poll( 22s ) == "a" );
}

TEST_CASE( "13 a period passes while a rule is disabled, so re-enabling it runs no backlog" )
{
    fixture            f;
    const registration a = f.add( "a" );
    f.every( a, 10s );
    static_cast<void>( f.poll( 0s ) );
    REQUIRE( f.reg.disable( a.id() ).has_value() );

    CHECK( f.poll( 10s ) == "" ); // due, but disabled: the period is used up
    CHECK( f.poll( 35s ) == "" );
    REQUIRE( f.reg.enable( a.id() ).has_value() );

    CHECK( f.poll( 36s ) == "" ); // measured from 35s, the last time it was due
    CHECK( f.poll( 45s ) == "a" );
    CHECK( f.reg.snapshot().at( 0 ).evaluations == 1 );
}

TEST_CASE( "13 a rule disabled before its baseline poll still gets its baseline" )
{
    fixture            f;
    const registration a = f.add( "a", false );
    f.every( a, 10s );
    static_cast<void>( f.poll( 0s ) );
    REQUIRE( f.reg.enable( a.id() ).has_value() );

    CHECK( f.poll( 9s ) == "" );
    CHECK( f.poll( 10s ) == "a" );
}

TEST_CASE( "13 poll ignores signals and ticks, and signal and tick ignore periods" )
{
    fixture            f;
    const registration a = f.add( "a" );
    const registration b = f.add( "b" );
    REQUIRE( f.s.on_signal( a.id(), "go" ).has_value() );
    REQUIRE( f.s.every_ticks( a.id(), 2 ).has_value() );
    f.every( b, 1s );
    static_cast<void>( f.poll( 0s ) );

    CHECK( f.poll( 1s ) == "b" );
    CHECK( f.poll( 2s ) == "b" );
    CHECK( f.s.tick().empty() ); // the polls did not advance the tick count
    for( const result& r : f.s.tick() )
    {
        CHECK( r.name == "a" );
    }
    for( const result& r : f.s.signal( "go" ) )
    {
        CHECK( r.name == "a" );
    }
    CHECK( f.ran == names { "b", "b", "a", "a" } );
    CHECK( f.poll( 2s + 999ms ) == "" ); // the signal and ticks did not touch b's last run
    CHECK( f.poll( 3s ) == "b" );
}

TEST_CASE( "13 a rule with a period and a signal runs on both, once per call" )
{
    fixture            f;
    const registration a = f.add( "a" );
    REQUIRE( f.s.on_signal( a.id(), "go" ).has_value() );
    f.every( a, 1s );
    static_cast<void>( f.poll( 0s ) );

    CHECK( f.s.signal( "go" ).size() == 1 );
    CHECK( f.poll( 1s ) == "a" );
    CHECK( f.ran == names { "a", "a" } );
}

TEST_CASE( "13 unschedule removes the period, and every afterwards starts with a new baseline" )
{
    fixture            f;
    const registration a = f.add( "a" );
    f.every( a, 1s );
    static_cast<void>( f.poll( 0s ) );
    f.s.unschedule( a.id() );

    CHECK( f.poll( 5s ) == "" );
    f.every( a, 1s );
    CHECK( f.poll( 6s ) == "" );
    CHECK( f.poll( 7s ) == "a" );
}

TEST_CASE( "13 a removed rule's period is dropped, and does not run a rule that reuses its slot" )
{
    fixture                     f;
    std::optional<registration> gone = f.add( "gone" );
    f.every( *gone, 1s );
    static_cast<void>( f.poll( 0s ) );
    gone.reset();
    const registration reused = f.add( "reused" );

    CHECK( f.poll( 1s ) == "" );
    CHECK( f.poll( 2s ) == "" );
    CHECK( f.ran.empty() );
    static_cast<void>( reused );
}

TEST_CASE( "13 a very long period never comes due" )
{
    fixture            f;
    const registration a = f.add( "a" );
    f.every( a, duration::max() );
    static_cast<void>( f.poll( 0s ) );

    CHECK( f.poll( 24h * 365 * 100 ) == "" );
}

TEST_CASE( "13 a period of one tick of the clock runs on every poll that moves time forwards" )
{
    fixture            f;
    const registration a = f.add( "a" );
    f.every( a, duration( 1 ) );
    static_cast<void>( f.poll( 0s ) );

    CHECK( f.poll( duration( 1 ) ) == "a" );
    CHECK( f.poll( duration( 1 ) ) == "" );
    CHECK( f.poll( duration( 2 ) ) == "a" );
}

TEST_CASE( "13 a check that polls again in the same batch finds its own rule not due, since its last run is already updated" )
{
    fixture             f;
    std::vector<result> nested;
    bool                polled = false;
    const auto          a      = f.add_check(
        "a",
        [&]
        {
            if( !polled )
            {
                polled = true;
                nested = f.s.poll( at( 10s ) );
            }
            return true;
        }
    );
    const registration b = f.add( "b" );
    f.every( a, 10s );
    f.every( b, 10s );
    static_cast<void>( f.poll( 0s ) );

    CHECK( f.poll( 10s ) == "a b" );
    CHECK( nested.empty() );
    CHECK( f.ran == names { "b" } );
}

TEST_CASE( "13 a check that reschedules its own rule during a poll gives it a new baseline" )
{
    fixture    f;
    rule_id    self {};
    int        calls = 0;
    const auto a     = f.add_check(
        "a",
        [&]
        {
            if( calls++ == 0 )
            {
                static_cast<void>( f.s.every( self, 3s ) );
            }
            return true;
        }
    );
    self = a.id();
    f.every( a, 10s );
    static_cast<void>( f.poll( 0s ) );

    CHECK( f.poll( 10s ) == "a" );
    CHECK( f.poll( 13s ) == "" ); // the baseline, at the first poll after the reschedule
    CHECK( f.poll( 16s ) == "a" );
}

TEST_CASE( "13 results from a poll are recorded like any other evaluation" )
{
    fixture            f;
    const registration a = f.add_check( "a", [] { return watchtower::verdict::fail( "late" ); } );
    f.every( a, 1s );
    static_cast<void>( f.poll( 0s ) );

    const std::vector<result> results = f.s.poll( at( 1s ) );

    REQUIRE( results.size() == 1 );
    CHECK( results[0].outcome == outcome::fail );
    CHECK( results[0].sequence == 1 );
    CHECK( f.reg.snapshot().at( 0 ).failures == 1 );
    CHECK( f.reg.history( a.id() ).value().size() == 1 );
}
