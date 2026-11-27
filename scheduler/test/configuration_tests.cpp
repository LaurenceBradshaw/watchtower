// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#include <watchtower/scheduler.h>

#include <doctest/doctest.h>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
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
using watchtower::expected;
using watchtower::registration;
using watchtower::registry;
using watchtower::result;
using watchtower::rule_id;
using watchtower::scheduler;

registration add_rule( registry& reg, std::string name, check_function check = [] { return true; }, bool enabled = true )
{
    auto added = reg.add( { .name = std::move( name ), .check = std::move( check ), .enabled = enabled } );
    REQUIRE( added.has_value() );
    return std::move( added ).value();
}

// a removed rule's id, with its slot reused so the index is live again under a new generation
rule_id stale_id( registry& reg )
{
    rule_id stale {};
    {
        const registration doomed = add_rule( reg, "doomed" );
        stale                     = doomed.id();
    }
    static_cast<void>( add_rule( reg, "reuses.slot" ).release() );
    return stale;
}

bool contains( std::string_view text, std::string_view part )
{
    return text.find( part ) != std::string_view::npos;
}

void check_error( const expected<void>& got, errc code, std::string_view operation )
{
    REQUIRE_FALSE( got.has_value() );
    CHECK( got.error().code == code );
    CHECK( contains( got.error().message, operation ) );
}

std::uint64_t evaluations( const registry& reg )
{
    std::uint64_t total = 0;
    for( const auto& status : reg.snapshot() )
    {
        total += status.evaluations;
    }
    return total;
}

} // namespace

TEST_CASE( "13 a scheduler is built from a registry, with or without a seed, and is neither copyable nor movable" )
{
    static_assert( std::is_constructible_v<scheduler, registry&> );
    static_assert( std::is_constructible_v<scheduler, registry&, std::uint64_t> );
    static_assert( !std::is_convertible_v<registry&, scheduler> );
    static_assert( !std::is_constructible_v<scheduler, const registry&> );
    static_assert( !std::is_default_constructible_v<scheduler> );
    static_assert( !std::is_copy_constructible_v<scheduler> && !std::is_copy_assignable_v<scheduler> );
    static_assert( !std::is_move_constructible_v<scheduler> && !std::is_move_assignable_v<scheduler> );

    registry  reg;
    scheduler seeded( reg );
    scheduler fixed( reg, 0 );
    scheduler largest( reg, std::numeric_limits<std::uint64_t>::max() );
}

TEST_CASE( "13 the scheduler functions have the documented signatures" )
{
    using duration   = std::chrono::steady_clock::duration;
    using time_point = std::chrono::steady_clock::time_point;
    using results    = std::vector<result>;
    using s          = scheduler&;

    static_assert( std::is_same_v<decltype( std::declval<s>().on_signal( rule_id {}, std::string_view {} ) ), expected<void>> );
    static_assert( std::is_same_v<decltype( std::declval<s>().every_ticks( rule_id {}, std::uint64_t {} ) ), expected<void>> );
    static_assert( std::is_same_v<decltype( std::declval<s>().every( rule_id {}, duration {} ) ), expected<void>> );
    static_assert( std::is_same_v<decltype( std::declval<s>().sample( rule_id {}, 0.5 ) ), expected<void>> );
    static_assert( std::is_same_v<decltype( std::declval<s>().unschedule( rule_id {} ) ), void> );
    static_assert( std::is_same_v<decltype( std::declval<s>().signal( std::string_view {} ) ), results> );
    static_assert( std::is_same_v<decltype( std::declval<s>().tick() ), results> );
    static_assert( std::is_same_v<decltype( std::declval<s>().poll( time_point {} ) ), results> );
}

TEST_CASE( "13 scheduling a live rule succeeds and evaluates nothing" )
{
    registry           reg;
    int                calls  = 0;
    const registration handle = add_rule(
        reg,
        "a",
        [&calls]
        {
            ++calls;
            return true;
        }
    );
    scheduler s( reg, 1 );

    CHECK( s.on_signal( handle.id(), "boot" ).has_value() );
    CHECK( s.every_ticks( handle.id(), 3 ).has_value() );
    CHECK( s.every( handle.id(), 1s ).has_value() );
    CHECK( s.sample( handle.id(), 0.5 ).has_value() );

    CHECK( calls == 0 );
    CHECK( evaluations( reg ) == 0 );
}

TEST_CASE( "13 a disabled rule can be scheduled" )
{
    registry           reg;
    const registration handle = add_rule( reg, "a", [] { return true; }, false );
    scheduler          s( reg, 1 );

    CHECK( s.on_signal( handle.id(), "boot" ).has_value() );
    CHECK( s.every_ticks( handle.id(), 1 ).has_value() );
    CHECK( s.every( handle.id(), 1ms ).has_value() );
    CHECK( s.sample( handle.id(), 1.0 ).has_value() );
}

TEST_CASE( "13 several schedulers can schedule the same rule" )
{
    registry           reg;
    const registration handle = add_rule( reg, "a" );
    scheduler          first( reg, 1 );
    scheduler          second( reg, 2 );

    CHECK( first.every_ticks( handle.id(), 2 ).has_value() );
    CHECK( second.every_ticks( handle.id(), 5 ).has_value() );
}

TEST_CASE( "13 on_signal accepts any signal name" )
{
    registry           reg;
    const registration handle = add_rule( reg, "a" );
    scheduler          s( reg, 1 );

    for( const std::string& name :
         { std::string( "boot" ),
           std::string(),
           std::string( "with spaces and / symbols" ),
           std::string( 500, 'x' ),
           std::string( "nul\0inside", 10 ) } )
    {
        CAPTURE( name );
        CHECK( s.on_signal( handle.id(), name ).has_value() );
    }
}

TEST_CASE( "13 every_ticks rejects 0 with scheduler_config naming every_ticks, and accepts any other count" )
{
    registry           reg;
    const registration handle = add_rule( reg, "a" );
    scheduler          s( reg, 1 );

    check_error( s.every_ticks( handle.id(), 0 ), errc::scheduler_config, "every_ticks" );

    CHECK( s.every_ticks( handle.id(), 1 ).has_value() );
    CHECK( s.every_ticks( handle.id(), 1'000'000 ).has_value() );
    CHECK( s.every_ticks( handle.id(), std::numeric_limits<std::uint64_t>::max() ).has_value() );
}

TEST_CASE( "13 every rejects a zero or negative period with scheduler_config naming every" )
{
    using duration = std::chrono::steady_clock::duration;
    registry           reg;
    const registration handle = add_rule( reg, "a" );
    scheduler          s( reg, 1 );

    for( const duration bad : { duration::zero(), duration( -1 ), duration( -1s ), duration::min() } )
    {
        CAPTURE( bad.count() );
        check_error( s.every( handle.id(), bad ), errc::scheduler_config, "every" );
    }

    for( const duration good : { duration( 1 ), duration( 1ms ), duration( 24h ), duration::max() } )
    {
        CAPTURE( good.count() );
        CHECK( s.every( handle.id(), good ).has_value() );
    }
}

TEST_CASE( "13 sample accepts probabilities from 0 to 1 inclusive" )
{
    registry           reg;
    const registration handle = add_rule( reg, "a" );
    scheduler          s( reg, 1 );

    for( const double p : { 0.0, -0.0, std::numeric_limits<double>::denorm_min(), 0.5, std::nextafter( 1.0, 0.0 ), 1.0 } )
    {
        CAPTURE( p );
        CHECK( s.sample( handle.id(), p ).has_value() );
    }
}

TEST_CASE( "13 sample rejects probabilities outside [0, 1], and NaN, with scheduler_config naming sample" )
{
    constexpr double   infinity = std::numeric_limits<double>::infinity();
    registry           reg;
    const registration handle = add_rule( reg, "a" );
    scheduler          s( reg, 1 );

    for( const double p :
         { -std::numeric_limits<double>::denorm_min(),
           -0.5,
           -1.0,
           std::nextafter( 1.0, 2.0 ),
           2.0,
           infinity,
           -infinity,
           std::numeric_limits<double>::quiet_NaN() } )
    {
        CAPTURE( p );
        check_error( s.sample( handle.id(), p ), errc::scheduler_config, "sample" );
    }
}

TEST_CASE( "13 each scheduling call returns unknown_rule naming itself for a removed rule" )
{
    registry      reg;
    const rule_id stale = stale_id( reg );
    scheduler     s( reg, 1 );

    check_error( s.on_signal( stale, "boot" ), errc::unknown_rule, "on_signal" );
    check_error( s.every_ticks( stale, 1 ), errc::unknown_rule, "every_ticks" );
    check_error( s.every( stale, 1s ), errc::unknown_rule, "every" );
    check_error( s.sample( stale, 0.5 ), errc::unknown_rule, "sample" );
}

TEST_CASE( "13 each scheduling call returns unknown_rule for an id the registry never issued" )
{
    registry                  reg;
    const registration        handle = add_rule( reg, "a" );
    registry                  bigger;
    std::vector<registration> many;
    for( int i = 0; i < 4; ++i )
    {
        many.push_back( add_rule( bigger, "r" + std::to_string( i ) ) );
    }
    const rule_id past_the_end = many.back().id(); // an index the smaller registry has never used
    scheduler     s( reg, 1 );

    for( const rule_id id : { rule_id {}, past_the_end } )
    {
        check_error( s.on_signal( id, "boot" ), errc::unknown_rule, "on_signal" );
        check_error( s.every_ticks( id, 1 ), errc::unknown_rule, "every_ticks" );
        check_error( s.every( id, 1s ), errc::unknown_rule, "every" );
        check_error( s.sample( id, 0.5 ), errc::unknown_rule, "sample" );
    }
}

TEST_CASE( "13 a bad parameter is reported before an unknown id" )
{
    registry      reg;
    const rule_id stale = stale_id( reg );
    scheduler     s( reg, 1 );

    check_error( s.every_ticks( stale, 0 ), errc::scheduler_config, "every_ticks" );
    check_error( s.every( stale, 0s ), errc::scheduler_config, "every" );
    check_error( s.sample( stale, 2.0 ), errc::scheduler_config, "sample" );
}

TEST_CASE( "13 scheduling a rule again succeeds" )
{
    registry           reg;
    const registration handle = add_rule( reg, "a" );
    scheduler          s( reg, 1 );

    for( int i = 0; i < 2; ++i )
    {
        CHECK( s.on_signal( handle.id(), "boot" ).has_value() );
        CHECK( s.on_signal( handle.id(), "shutdown" ).has_value() );
        CHECK( s.every_ticks( handle.id(), 2 + static_cast<std::uint64_t>( i ) ).has_value() );
        CHECK( s.every( handle.id(), 1s * ( i + 1 ) ).has_value() );
        CHECK( s.sample( handle.id(), 0.25 * ( i + 1 ) ).has_value() );
    }
}

TEST_CASE( "13 unschedule accepts unknown ids and rules that were never scheduled, and a rule can be scheduled again after it" )
{
    registry           reg;
    const rule_id      stale  = stale_id( reg );
    const registration handle = add_rule( reg, "a" );
    scheduler          s( reg, 1 );

    s.unschedule( stale );
    s.unschedule( rule_id {} );
    s.unschedule( handle.id() );

    REQUIRE( s.every_ticks( handle.id(), 2 ).has_value() );
    REQUIRE( s.sample( handle.id(), 0.5 ).has_value() );
    s.unschedule( handle.id() );
    s.unschedule( handle.id() );

    CHECK( s.on_signal( handle.id(), "boot" ).has_value() );
    CHECK( s.every_ticks( handle.id(), 2 ).has_value() );
}

TEST_CASE( "13 a rule removed after it was scheduled can no longer be scheduled, and unschedule still accepts it" )
{
    registry  reg;
    scheduler s( reg, 1 );
    rule_id   id {};
    {
        const registration handle = add_rule( reg, "a" );
        id                        = handle.id();
        REQUIRE( s.every_ticks( id, 2 ).has_value() );
    }

    check_error( s.every_ticks( id, 2 ), errc::unknown_rule, "every_ticks" );
    s.unschedule( id );
}

TEST_CASE( "13 a check may call the scheduling functions, since no registry lock is held while it runs" )
{
    registry  reg;
    scheduler s( reg, 1 );
    rule_id   self {};
    bool      scheduled   = false;
    bool      rejected    = false;
    bool      unscheduled = false;

    const registration handle = add_rule(
        reg,
        "a",
        [&]
        {
            scheduled      = s.every( self, 1s ).has_value() && s.on_signal( self, "boot" ).has_value();
            const auto bad = s.every_ticks( self, 0 );
            rejected       = !bad.has_value() && bad.error().code == errc::scheduler_config;
            s.unschedule( self );
            unscheduled = s.sample( self, 0.5 ).has_value();
            return true;
        }
    );
    self = handle.id();

    const auto ran = reg.run( self );
    REQUIRE( ran.has_value() );
    CHECK( ran.value().outcome == watchtower::outcome::pass );
    CHECK( scheduled );
    CHECK( rejected );
    CHECK( unscheduled );
}

TEST_CASE( "13 a failed scheduling call does not touch the registry" )
{
    registry           reg;
    const registration handle = add_rule( reg, "a" );
    const rule_id      stale  = stale_id( reg );
    scheduler          s( reg, 1 );

    static_cast<void>( s.every_ticks( handle.id(), 0 ) );
    static_cast<void>( s.every( stale, 1s ) );

    const auto statuses = reg.snapshot();
    REQUIRE( statuses.size() == 2 );
    CHECK( statuses[0].enabled );
    CHECK( evaluations( reg ) == 0 );
}
