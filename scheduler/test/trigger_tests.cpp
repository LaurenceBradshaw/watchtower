// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#include <watchtower/scheduler.h>

#include <doctest/doctest.h>

#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace
{

using watchtower::errc;
using watchtower::outcome;
using watchtower::registration;
using watchtower::registry;
using watchtower::result;
using watchtower::rule_id;
using watchtower::scheduler;
using watchtower::verdict;

using names = std::vector<std::string>;

// every check appends its rule's name, so tests can see what ran and in which order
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

    void subscribe( const registration& handle, std::string_view signal )
    {
        REQUIRE( s.on_signal( handle.id(), signal ).has_value() );
    }

    void every_ticks( const registration& handle, std::uint64_t n )
    {
        REQUIRE( s.every_ticks( handle.id(), n ).has_value() );
    }

    // names of the rules that ran on each of the next `count` ticks, joined per tick
    names ticks( int count )
    {
        names per_tick;
        for( int i = 0; i < count; ++i )
        {
            std::string line;
            for( const result& r : s.tick() )
            {
                line += line.empty() ? r.name : " " + r.name;
            }
            per_tick.push_back( line );
        }
        return per_tick;
    }
};

names names_of( const std::vector<result>& results )
{
    names out;
    for( const result& r : results )
    {
        out.push_back( r.name );
    }
    return out;
}

} // namespace

TEST_CASE( "13 a batch with nothing scheduled returns nothing and evaluates nothing" )
{
    fixture            f;
    const registration a = f.add( "a" );

    CHECK( f.s.signal( "boot" ).empty() );
    CHECK( f.s.tick().empty() );
    CHECK( f.ran.empty() );
}

TEST_CASE( "13 signal evaluates the rules subscribed to that signal, and no others" )
{
    fixture            f;
    const registration a = f.add( "a" );
    const registration b = f.add( "b" );
    const registration c = f.add( "c" );
    f.subscribe( a, "boot" );
    f.subscribe( b, "shutdown" );
    f.subscribe( c, "boot" );

    CHECK( names_of( f.s.signal( "boot" ) ) == names { "a", "c" } );
    CHECK( names_of( f.s.signal( "shutdown" ) ) == names { "b" } );
    CHECK( f.s.signal( "nobody" ).empty() );
    CHECK( f.ran == names { "a", "c", "b" } );
}

TEST_CASE( "13 signal names match exactly" )
{
    fixture            f;
    const registration a = f.add( "a" );
    const registration b = f.add( "b" );
    const registration c = f.add( "c" );
    f.subscribe( a, "boot" );
    f.subscribe( b, "" );
    f.subscribe( c, std::string_view( "x\0y", 3 ) );

    CHECK( f.s.signal( "Boot" ).empty() );
    CHECK( f.s.signal( "boo" ).empty() );
    CHECK( f.s.signal( "boot " ).empty() );
    CHECK( f.s.signal( "x" ).empty() );
    CHECK( names_of( f.s.signal( "" ) ) == names { "b" } );
    CHECK( names_of( f.s.signal( std::string_view( "x\0y", 3 ) ) ) == names { "c" } );
}

TEST_CASE( "13 a rule subscribed to several signals runs on each, and a repeated subscription runs it once" )
{
    fixture            f;
    const registration a = f.add( "a" );
    f.subscribe( a, "boot" );
    f.subscribe( a, "boot" );
    f.subscribe( a, "tick" );

    CHECK( names_of( f.s.signal( "boot" ) ) == names { "a" } );
    CHECK( names_of( f.s.signal( "tick" ) ) == names { "a" } );
    CHECK( f.ran == names { "a", "a" } );
}

TEST_CASE( "13 a batch returns results in rule-registration order, whatever the order of scheduling" )
{
    fixture            f;
    const registration a = f.add( "a" );
    const registration b = f.add( "b" );
    const registration c = f.add( "c" );
    f.subscribe( c, "go" );
    f.subscribe( a, "go" );
    f.subscribe( b, "go" );
    f.every_ticks( c, 1 );
    f.every_ticks( b, 1 );
    f.every_ticks( a, 1 );

    CHECK( names_of( f.s.signal( "go" ) ) == names { "a", "b", "c" } );
    CHECK( names_of( f.s.tick() ) == names { "a", "b", "c" } );
}

TEST_CASE( "13 a rule that reuses a removed rule's slot comes after the rules registered before it" )
{
    fixture                     f;
    std::optional<registration> first = f.add( "first" );
    const registration          b     = f.add( "b" );
    first.reset();
    const registration reused = f.add( "reused" ); // takes first's slot, so its index is the lowest
    f.subscribe( reused, "go" );
    f.subscribe( b, "go" );

    CHECK( names_of( f.s.signal( "go" ) ) == names { "b", "reused" } );
}

TEST_CASE( "13 results from a batch are recorded like any other evaluation" )
{
    fixture            f;
    const registration pass = f.add( "pass" );
    const registration fail = f.add_check( "fail", [] { return verdict::fail( "over" ); } );
    const registration err  = f.add_check( "err", [] { return verdict::error( "broken" ); } );
    for( const registration* handle : { &pass, &fail, &err } )
    {
        f.subscribe( *handle, "go" );
    }

    const std::vector<result> results = f.s.signal( "go" );

    REQUIRE( results.size() == 3 );
    CHECK( results[0].outcome == outcome::pass );
    CHECK( results[1].outcome == outcome::fail );
    CHECK( results[1].message == "over" );
    CHECK( results[2].outcome == outcome::error );
    CHECK( results[0].sequence == 1 );
    CHECK( results[1].sequence == 2 );
    CHECK( results[2].sequence == 3 );
    for( const result& r : results )
    {
        CHECK( f.reg.history( r.id ).value().size() == 1 );
    }
    CHECK( f.reg.snapshot().at( 1 ).failures == 1 );
}

TEST_CASE( "13 a disabled rule is omitted from a batch and evaluates nothing, and runs again once enabled" )
{
    fixture            f;
    const registration a = f.add( "a" );
    const registration b = f.add( "b", false );
    f.subscribe( a, "go" );
    f.subscribe( b, "go" );
    f.every_ticks( b, 1 );

    CHECK( names_of( f.s.signal( "go" ) ) == names { "a" } );
    CHECK( f.s.tick().empty() );
    CHECK( f.reg.snapshot().at( 1 ).evaluations == 0 );

    REQUIRE( f.reg.enable( b.id() ).has_value() );
    CHECK( names_of( f.s.signal( "go" ) ) == names { "a", "b" } );
    CHECK( names_of( f.s.tick() ) == names { "b" } );
    CHECK( f.ran == names { "a", "a", "b", "b" } );
}

TEST_CASE( "13 a removed rule's schedule is dropped, and does not run a rule that reuses its slot" )
{
    fixture                     f;
    std::optional<registration> gone = f.add( "gone" );
    f.subscribe( *gone, "go" );
    f.every_ticks( *gone, 1 );
    gone.reset();

    const registration reused = f.add( "reused" );

    CHECK( f.s.signal( "go" ).empty() );
    CHECK( f.s.tick().empty() );
    CHECK( f.s.signal( "go" ).empty() );
    CHECK( f.ran.empty() );

    f.subscribe( reused, "go" );
    CHECK( names_of( f.s.signal( "go" ) ) == names { "reused" } );
}

TEST_CASE( "13 unschedule stops every trigger of a rule, and it can be scheduled again" )
{
    fixture            f;
    const registration a = f.add( "a" );
    f.subscribe( a, "go" );
    f.every_ticks( a, 1 );

    f.s.unschedule( a.id() );
    CHECK( f.s.signal( "go" ).empty() );
    CHECK( f.s.tick().empty() );

    f.subscribe( a, "go" );
    CHECK( names_of( f.s.signal( "go" ) ) == names { "a" } );
    CHECK( f.s.tick().empty() );
}

TEST_CASE( "13 every_ticks runs a rule on every n-th tick, counted from when it was scheduled" )
{
    fixture            f;
    const registration a = f.add( "a" );
    const registration b = f.add( "b" );
    const registration c = f.add( "c" );
    f.every_ticks( a, 1 );
    f.every_ticks( b, 3 );
    static_cast<void>( f.ticks( 2 ) );
    f.every_ticks( c, 3 ); // scheduled after tick 2, so it is due on ticks 5 and 8, not 3 and 6

    CHECK( f.ticks( 6 ) == names { "a b", "a", "a c", "a b", "a", "a c" } );
}

TEST_CASE( "13 every_ticks never runs a rule on the tick it was scheduled from" )
{
    fixture            f;
    const registration a = f.add( "a" );
    f.every_ticks( a, 1 );

    CHECK( f.ran.empty() );
    CHECK( f.ticks( 1 ) == names { "a" } );
}

TEST_CASE( "13 every_ticks again replaces the count and restarts it" )
{
    fixture            f;
    const registration a = f.add( "a" );
    f.every_ticks( a, 2 );
    CHECK( f.ticks( 3 ) == names { "", "a", "" } );

    f.every_ticks( a, 2 ); // from tick 3: due on 5 and 7, not 4 and 6
    CHECK( f.ticks( 5 ) == names { "", "a", "", "a", "" } );

    f.every_ticks( a, 2 ); // from tick 8: due on 10, not 9
    CHECK( f.ticks( 2 ) == names { "", "a" } );

    f.every_ticks( a, 3 ); // from tick 10: due on 13
    CHECK( f.ticks( 3 ) == names { "", "", "a" } );
}

TEST_CASE( "13 ticks still count while a rule is disabled, so re-enabling it runs no backlog" )
{
    fixture            f;
    const registration a = f.add( "a" );
    f.every_ticks( a, 2 );
    REQUIRE( f.reg.disable( a.id() ).has_value() );
    CHECK( f.ticks( 5 ) == names { "", "", "", "", "" } );

    REQUIRE( f.reg.enable( a.id() ).has_value() );
    CHECK( f.ticks( 3 ) == names { "a", "", "a" } );
}

TEST_CASE( "13 a huge tick count is accepted and does not fire early" )
{
    fixture            f;
    const registration a = f.add( "a" );
    f.every_ticks( a, std::numeric_limits<std::uint64_t>::max() );

    CHECK( f.ticks( 1000 ) == names( 1000, "" ) );
}

TEST_CASE( "13 signal does not advance ticks, and tick does not fire signals" )
{
    fixture            f;
    const registration a = f.add( "a" );
    f.subscribe( a, "go" );
    f.every_ticks( a, 2 );

    for( int i = 0; i < 5; ++i )
    {
        CHECK( names_of( f.s.signal( "go" ) ) == names { "a" } );
    }
    CHECK( f.ticks( 2 ) == names { "", "a" } );
}

TEST_CASE( "13 each scheduler keeps its own tick count and schedules" )
{
    fixture            f;
    scheduler          other( f.reg, 8 );
    const registration a = f.add( "a" );
    f.every_ticks( a, 2 );
    REQUIRE( other.every_ticks( a.id(), 1 ).has_value() );
    REQUIRE( other.on_signal( a.id(), "go" ).has_value() );

    CHECK( names_of( other.tick() ) == names { "a" } );
    CHECK( f.ticks( 1 ) == names { "" } );
    CHECK( f.s.signal( "go" ).empty() );
    CHECK( f.ticks( 1 ) == names { "a" } );
}

TEST_CASE( "13 an explicit run still evaluates a rule whatever its schedule" )
{
    fixture            f;
    const registration a = f.add( "a" );
    f.every_ticks( a, 1'000 );

    CHECK( f.reg.run( a.id() ).value().outcome == outcome::pass );
    CHECK( f.ran == names { "a" } );
}

TEST_CASE( "13 changes a check makes to the scheduler apply from the next call" )
{
    fixture    f;
    rule_id    b_id {};
    rule_id    c_id {};
    const auto first = f.add_check(
        "first",
        [&]
        {
            f.ran.push_back( "first" );
            static_cast<void>( f.s.on_signal( b_id, "go" ) ); // not part of this batch
            f.s.unschedule( c_id );                           // still part of this batch
            return true;
        }
    );
    const registration b = f.add( "b" );
    const registration c = f.add( "c" );
    b_id                 = b.id();
    c_id                 = c.id();
    f.subscribe( first, "go" );
    f.subscribe( c, "go" );

    CHECK( names_of( f.s.signal( "go" ) ) == names { "first", "c" } );
    CHECK( names_of( f.s.signal( "go" ) ) == names { "first", "b" } );
}

TEST_CASE( "13 a check may start another batch, which gets a recursion error for the rule already running" )
{
    fixture             f;
    std::vector<result> nested;
    int                 depth = 0;
    const auto          outer = f.add_check(
        "outer",
        [&]
        {
            if( depth++ == 0 )
            {
                nested = f.s.signal( "go" );
            }
            return true;
        }
    );
    const registration later = f.add( "later" );
    f.subscribe( outer, "go" );
    f.subscribe( later, "go" );

    const std::vector<result> results = f.s.signal( "go" );

    CHECK( names_of( results ) == names { "outer", "later" } );
    CHECK( results[0].outcome == outcome::pass );
    REQUIRE( nested.size() == 2 );
    CHECK( nested[0].name == "outer" );
    CHECK( nested[0].outcome == outcome::error );
    CHECK( nested[0].sequence == 0 );
    CHECK( nested[1].name == "later" );
    CHECK( nested[1].outcome == outcome::pass );
    CHECK( f.ran == names { "later", "later" } );
}

TEST_CASE( "13 a nested tick advances the count, and the outer tick still runs what it chose" )
{
    fixture             f;
    int                 calls = 0;
    std::vector<result> nested;
    const auto          a = f.add_check(
        "a",
        [&]
        {
            if( calls++ == 0 )
            {
                nested = f.s.tick();
            }
            return true;
        }
    );
    const registration b = f.add( "b" );
    f.every_ticks( a, 1 );
    f.every_ticks( b, 2 );

    // tick 1 chooses a; a's nested tick 2 chooses a (already running) and b
    CHECK( names_of( f.s.tick() ) == names { "a" } );
    CHECK( names_of( nested ) == names { "a", "b" } );
    CHECK( nested[0].outcome == outcome::error );
    // tick 3 runs a only, tick 4 both
    CHECK( f.ticks( 2 ) == names { "a", "a b" } );
}

TEST_CASE( "13 a rule that a check removes later in the same batch is skipped, and its schedule is dropped" )
{
    fixture                     f;
    std::optional<registration> victim;
    const auto                  remover = f.add_check(
        "remover",
        [&]
        {
            victim.reset();
            return true;
        }
    );
    victim = f.add( "victim" );
    f.subscribe( remover, "go" );
    f.subscribe( *victim, "go" );

    CHECK( names_of( f.s.signal( "go" ) ) == names { "remover" } );
    CHECK( f.ran.empty() );

    const registration reused = f.add( "reused" ); // the victim's slot
    CHECK( names_of( f.s.signal( "go" ) ) == names { "remover" } );
    CHECK( f.ran.empty() );
    static_cast<void>( reused );
}

TEST_CASE( "13 a rule that a check disables later in the same batch is omitted" )
{
    fixture    f;
    rule_id    b_id {};
    const auto disabler = f.add_check(
        "disabler",
        [&]
        {
            static_cast<void>( f.reg.disable( b_id ) );
            return true;
        }
    );
    const registration b = f.add( "b" );
    b_id                 = b.id();
    f.subscribe( disabler, "go" );
    f.subscribe( b, "go" );

    CHECK( names_of( f.s.signal( "go" ) ) == names { "disabler" } );
    CHECK( f.ran.empty() );
    CHECK( f.reg.snapshot().at( 1 ).evaluations == 0 );
}

TEST_CASE( "13 a rule that a check enables later in the same batch is omitted until the next call" )
{
    fixture    f;
    rule_id    b_id {};
    const auto enabler = f.add_check(
        "enabler",
        [&]
        {
            static_cast<void>( f.reg.enable( b_id ) );
            return true;
        }
    );
    const registration b = f.add( "b", false );
    b_id                 = b.id();
    f.subscribe( enabler, "go" );
    f.subscribe( b, "go" );

    CHECK( names_of( f.s.signal( "go" ) ) == names { "enabler" } );
    CHECK( names_of( f.s.signal( "go" ) ) == names { "enabler", "b" } );
}

TEST_CASE( "13 a failed scheduling call leaves existing schedules as they were" )
{
    fixture            f;
    const registration a = f.add( "a" );
    f.every_ticks( a, 2 );
    f.subscribe( a, "go" );

    CHECK( f.s.every_ticks( a.id(), 0 ).error().code == errc::scheduler_config );
    CHECK( f.ticks( 2 ) == names { "", "a" } );
    CHECK( names_of( f.s.signal( "go" ) ) == names { "a" } );
}
