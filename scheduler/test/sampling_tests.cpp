// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#include <watchtower/scheduler.h>

#include <doctest/doctest.h>

#include <chrono>
#include <cstdint>
#include <optional>
#include <random>
#include <string>
#include <utility>
#include <vector>

using namespace std::chrono_literals;

namespace
{

using watchtower::registration;
using watchtower::registry;
using watchtower::result;
using watchtower::scheduler;
using time_point = std::chrono::steady_clock::time_point;

using names = std::vector<std::string>;

constexpr std::uint64_t seed = 12345;

// section 13: a draw selects the rule when (u >> 11) * 2^-53 < p
bool selects( std::uint64_t u, double p )
{
    return static_cast<double>( u >> 11 ) * 0x1p-53 < p;
}

struct fixture
{
    registry        reg;
    scheduler       s { reg, seed };
    std::mt19937_64 mirror { seed }; // the scheduler's generator, replayed by the test
    names           ran;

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

    void subscribe( const registration& handle, std::string_view signal = "go" )
    {
        REQUIRE( s.on_signal( handle.id(), signal ).has_value() );
    }

    void sample( const registration& handle, double p )
    {
        REQUIRE( s.sample( handle.id(), p ).has_value() );
    }

    // the names a batch should return, drawing for each (name, p) in order; nullopt means unsampled
    names predict( const std::vector<std::pair<std::string, std::optional<double>>>& triggered )
    {
        names want;
        for( const auto& [name, p] : triggered )
        {
            if( !p || selects( mirror(), *p ) )
            {
                want.push_back( name );
            }
        }
        return want;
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

TEST_CASE( "13 a sampled rule is selected by the specified draw, one per rule per call, in registration order" )
{
    fixture            f;
    const registration a = f.add( "a" );
    const registration b = f.add( "b" );
    const registration c = f.add( "c" );
    const registration d = f.add( "d" );
    for( const registration* handle : { &d, &c, &b, &a } ) // scheduled in reverse, so map order cannot pass
    {
        f.subscribe( *handle );
    }
    f.sample( c, 0.3 );
    f.sample( a, 0.5 );
    f.sample( d, 0.9 );

    for( int i = 0; i < 300; ++i )
    {
        CAPTURE( i );
        const names want = f.predict( { { "a", 0.5 }, { "b", std::nullopt }, { "c", 0.3 }, { "d", 0.9 } } );
        REQUIRE( names_of( f.s.signal( "go" ) ) == want );
    }
}

TEST_CASE( "13 the draw truncates to the top 53 bits, so it does not depend on how a library rounds" )
{
    fixture            f;
    const registration a = f.add( "a" );
    f.subscribe( a );

    // p is set to u / 2^64 rounded to double: the specified draw selects exactly when rounding went up,
    // where a distribution built on u / 2^64 would not
    int rounded_up = 0;
    for( int i = 0; i < 200; ++i )
    {
        CAPTURE( i );
        std::mt19937_64     peek = f.mirror;
        const std::uint64_t u    = peek();
        const double        p    = static_cast<double>( u ) * 0x1p-64;
        const bool          want = selects( u, p );
        rounded_up += want ? 1 : 0;
        f.sample( a, p );
        REQUIRE( names_of( f.s.signal( "go" ) ) == f.predict( { { "a", p } } ) );
    }
    CHECK( rounded_up > 20 );
}

TEST_CASE( "13 sampling selects roughly the given fraction of runs" )
{
    fixture            f;
    const registration a = f.add( "a" );
    f.subscribe( a );
    f.sample( a, 0.25 );

    int selected = 0;
    for( int i = 0; i < 4000; ++i )
    {
        selected += f.s.signal( "go" ).empty() ? 0 : 1;
    }

    CHECK( selected > 850 );
    CHECK( selected < 1150 );
}

TEST_CASE( "13 a probability of 1 always selects and 0 never does, and both still make a draw" )
{
    fixture            f;
    const registration always = f.add( "always" );
    const registration never  = f.add( "never" );
    const registration half   = f.add( "half" );
    for( const registration* handle : { &always, &never, &half } )
    {
        f.subscribe( *handle );
    }
    f.sample( always, 1.0 );
    f.sample( never, 0.0 );
    f.sample( half, 0.5 );

    for( int i = 0; i < 200; ++i )
    {
        CAPTURE( i );
        const names want = f.predict( { { "always", 1.0 }, { "never", 0.0 }, { "half", 0.5 } } );
        REQUIRE( want.front() == "always" );
        REQUIRE( names_of( f.s.signal( "go" ) ) == want );
    }
    CHECK( f.reg.snapshot().at( 1 ).evaluations == 0 );
}

TEST_CASE( "13 a rule that is not triggered makes no draw" )
{
    fixture            f;
    const registration a = f.add( "a" );
    const registration b = f.add( "b" );
    f.subscribe( a, "other" );
    f.subscribe( b );
    f.sample( a, 0.5 );
    f.sample( b, 0.5 );

    for( int i = 0; i < 200; ++i )
    {
        CAPTURE( i );
        REQUIRE( names_of( f.s.signal( "go" ) ) == f.predict( { { "b", 0.5 } } ) );
    }
}

TEST_CASE( "13 a disabled rule makes no draw" )
{
    fixture            f;
    const registration a = f.add( "a", false );
    const registration b = f.add( "b" );
    f.subscribe( a );
    f.subscribe( b );
    f.sample( a, 0.5 );
    f.sample( b, 0.5 );

    for( int i = 0; i < 200; ++i )
    {
        CAPTURE( i );
        REQUIRE( names_of( f.s.signal( "go" ) ) == f.predict( { { "b", 0.5 } } ) );
    }

    REQUIRE( f.reg.enable( a.id() ).has_value() );
    for( int i = 0; i < 200; ++i )
    {
        CAPTURE( i );
        REQUIRE( names_of( f.s.signal( "go" ) ) == f.predict( { { "a", 0.5 }, { "b", 0.5 } } ) );
    }
}

TEST_CASE( "13 a rule without sampling makes no draw" )
{
    fixture            f;
    const registration a = f.add( "a" );
    const registration b = f.add( "b" );
    f.subscribe( a );
    f.subscribe( b );
    f.sample( b, 0.5 );

    for( int i = 0; i < 200; ++i )
    {
        CAPTURE( i );
        REQUIRE( names_of( f.s.signal( "go" ) ) == f.predict( { { "a", std::nullopt }, { "b", 0.5 } } ) );
    }
}

TEST_CASE( "13 a removed rule makes no draw" )
{
    fixture                     f;
    std::optional<registration> gone = f.add( "gone" );
    const registration          b    = f.add( "b" );
    f.subscribe( *gone );
    f.subscribe( b );
    f.sample( *gone, 0.5 );
    f.sample( b, 0.5 );
    gone.reset();

    for( int i = 0; i < 200; ++i )
    {
        CAPTURE( i );
        REQUIRE( names_of( f.s.signal( "go" ) ) == f.predict( { { "b", 0.5 } } ) );
    }
}

TEST_CASE( "13 a rule that is not selected is not evaluated and is omitted" )
{
    fixture            f;
    const registration a = f.add( "a" );
    f.subscribe( a );
    f.sample( a, 0.0 );

    for( int i = 0; i < 50; ++i )
    {
        CHECK( f.s.signal( "go" ).empty() );
    }
    CHECK( f.ran.empty() );
    CHECK( f.reg.snapshot().at( 0 ).evaluations == 0 );
}

TEST_CASE( "13 the same seed selects the same runs" )
{
    registry           reg;
    const registration a = std::move( reg.add( { .name = "a", .check = [] { return true; } } ) ).value();
    scheduler          first( reg, seed );
    scheduler          second( reg, seed );
    scheduler          other( reg, seed + 1 );
    for( scheduler* s : { &first, &second, &other } )
    {
        REQUIRE( s->on_signal( a.id(), "go" ).has_value() );
        REQUIRE( s->sample( a.id(), 0.5 ).has_value() );
    }

    std::vector<bool> from_first;
    std::vector<bool> from_second;
    std::vector<bool> from_other;
    for( int i = 0; i < 128; ++i )
    {
        from_first.push_back( !first.signal( "go" ).empty() );
        from_second.push_back( !second.signal( "go" ).empty() );
        from_other.push_back( !other.signal( "go" ).empty() );
    }

    CHECK( from_first == from_second );
    CHECK( from_first != from_other );
}

TEST_CASE( "13 schedulers seeded from random_device select differently" )
{
    registry           reg;
    const registration a = std::move( reg.add( { .name = "a", .check = [] { return true; } } ) ).value();
    scheduler          first( reg );
    scheduler          second( reg );
    for( scheduler* s : { &first, &second } )
    {
        REQUIRE( s->on_signal( a.id(), "go" ).has_value() );
        REQUIRE( s->sample( a.id(), 0.5 ).has_value() );
    }

    std::vector<bool> from_first;
    std::vector<bool> from_second;
    for( int i = 0; i < 128; ++i ) // equal by chance once in 2^128
    {
        from_first.push_back( !first.signal( "go" ).empty() );
        from_second.push_back( !second.signal( "go" ).empty() );
    }

    CHECK( from_first != from_second );
}

TEST_CASE( "13 sampling applies to every trigger of a rule" )
{
    fixture            f;
    const registration a = f.add( "a" );
    f.subscribe( a );
    REQUIRE( f.s.every_ticks( a.id(), 1 ).has_value() );
    REQUIRE( f.s.every( a.id(), 1s ).has_value() );
    f.sample( a, 0.5 );
    const time_point start {};
    static_cast<void>( f.s.poll( start ) ); // the baseline makes no draw, because nothing is triggered

    for( int i = 1; i <= 100; ++i )
    {
        CAPTURE( i );
        REQUIRE( names_of( f.s.signal( "go" ) ) == f.predict( { { "a", 0.5 } } ) );
        REQUIRE( names_of( f.s.tick() ) == f.predict( { { "a", 0.5 } } ) );
        REQUIRE( names_of( f.s.poll( start + 1s * i ) ) == f.predict( { { "a", 0.5 } } ) );
    }
}

TEST_CASE( "13 a rule triggered once per call makes one draw even with several triggers" )
{
    fixture            f;
    const registration a = f.add( "a" );
    const registration b = f.add( "b" );
    f.subscribe( a, "go" );
    f.subscribe( a, "also" );
    f.subscribe( b );
    f.sample( a, 0.5 );
    f.sample( b, 0.5 );

    for( int i = 0; i < 200; ++i )
    {
        CAPTURE( i );
        REQUIRE( names_of( f.s.signal( "go" ) ) == f.predict( { { "a", 0.5 }, { "b", 0.5 } } ) );
    }
}

TEST_CASE( "13 sample on a rule with no trigger is kept, and applies once a trigger is added" )
{
    fixture            f;
    const registration a = f.add( "a" );
    f.sample( a, 0.0 );
    CHECK( f.s.signal( "go" ).empty() );

    f.subscribe( a );
    for( int i = 0; i < 50; ++i )
    {
        CHECK( f.s.signal( "go" ).empty() );
    }
    CHECK( f.ran.empty() );
}

TEST_CASE( "13 sample again replaces the probability" )
{
    fixture            f;
    const registration a = f.add( "a" );
    f.subscribe( a );
    f.sample( a, 0.0 );
    CHECK( f.s.signal( "go" ).empty() );

    f.sample( a, 1.0 );
    CHECK( names_of( f.s.signal( "go" ) ) == names { "a" } );
}

TEST_CASE( "13 a failed sample call leaves the previous probability in place" )
{
    fixture            f;
    const registration a = f.add( "a" );
    f.subscribe( a );
    f.sample( a, 0.0 );

    CHECK_FALSE( f.s.sample( a.id(), 2.0 ).has_value() );
    CHECK( f.s.signal( "go" ).empty() );
}

TEST_CASE( "13 unschedule removes sampling too" )
{
    fixture            f;
    const registration a = f.add( "a" );
    f.subscribe( a );
    f.sample( a, 0.0 );
    f.s.unschedule( a.id() );

    f.subscribe( a );
    for( int i = 0; i < 20; ++i )
    {
        CHECK( names_of( f.s.signal( "go" ) ) == names { "a" } );
    }
}

TEST_CASE( "13 a sampled-out period still counts as fired, so it runs no backlog" )
{
    fixture            f;
    const registration a = f.add( "a" );
    REQUIRE( f.s.every( a.id(), 10s ).has_value() );
    f.sample( a, 0.0 );
    const time_point start {};
    static_cast<void>( f.s.poll( start ) );

    CHECK( f.s.poll( start + 10s ).empty() ); // due, but not selected: the period is used up
    f.sample( a, 1.0 );
    CHECK( f.s.poll( start + 15s ).empty() );
    CHECK( names_of( f.s.poll( start + 20s ) ) == names { "a" } );
}
