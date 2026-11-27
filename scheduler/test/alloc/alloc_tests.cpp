// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

// Counts heap allocations for the scheduler's allocation measures (D21).
#include <watchtower/scheduler.h>

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <new>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace std::chrono_literals;

namespace
{

std::atomic<std::size_t> allocations { 0 };
std::atomic<std::size_t> live { 0 }; // allocated and not yet freed

} // namespace

void* operator new( std::size_t size )
{
    ++allocations;
    ++live;
    if( void* p = std::malloc( size == 0 ? 1 : size ) )
    {
        return p;
    }
#if defined( __cpp_exceptions )
    throw std::bad_alloc();
#else
    std::abort();
#endif
}

void operator delete( void* p ) noexcept
{
    if( p )
    {
        --live;
    }
    std::free( p );
}

void operator delete( void* p, std::size_t ) noexcept
{
    operator delete( p );
}

namespace
{

using watchtower::registration;
using watchtower::registry;
using watchtower::scheduler;
using time_point = std::chrono::steady_clock::time_point;

template <typename F>
std::size_t allocations_during( F body )
{
    const std::size_t before = allocations.load();
    body();
    return allocations.load() - before;
}

registration add_rule( registry& reg, std::string name )
{
    auto added = reg.add( { .name = std::move( name ), .check = [] { return true; } } );
    REQUIRE( added.has_value() );
    return std::move( added ).value();
}

} // namespace

TEST_CASE( "13 a tick, poll or signal with nothing due allocates nothing" )
{
    registry                  reg;
    scheduler                 s( reg, 1 );
    std::vector<registration> handles;
    for( int i = 0; i < 100; ++i )
    {
        handles.push_back( add_rule( reg, "r" + std::to_string( i ) ) );
        const auto id = handles.back().id();
        REQUIRE( s.on_signal( id, "go" ).has_value() );
        REQUIRE( s.every_ticks( id, 1'000'000 ).has_value() );
        REQUIRE( s.every( id, 1h ).has_value() );
        REQUIRE( s.sample( id, 0.5 ).has_value() );
    }
    const time_point start {};
    static_cast<void>( s.poll( start ) ); // the baselines

    CHECK( allocations_during( [&] { static_cast<void>( s.tick() ); } ) == 0 );
    CHECK( allocations_during( [&] { static_cast<void>( s.poll( start + 1s ) ); } ) == 0 );
    CHECK( allocations_during( [&] { static_cast<void>( s.poll( start - 1s ) ); } ) == 0 );
    CHECK( allocations_during( [&] { static_cast<void>( s.signal( "nobody" ) ); } ) == 0 );

    registry  empty_registry;
    scheduler empty( empty_registry, 1 );
    CHECK( allocations_during( [&] { static_cast<void>( empty.tick() ); } ) == 0 );
    CHECK( allocations_during( [&] { static_cast<void>( empty.poll( start ) ); } ) == 0 );
    CHECK( allocations_during( [&] { static_cast<void>( empty.signal( "go" ) ); } ) == 0 );
}

TEST_CASE(
    "13 live allocations stay flat while rules are added, scheduled, run and removed, so removed rules' records are dropped"
)
{
    registry                  reg;
    scheduler                 s( reg, 1 );
    std::vector<registration> stable;
    for( int i = 0; i < 4; ++i )
    {
        stable.push_back( add_rule( reg, "stable" + std::to_string( i ) ) );
        REQUIRE( s.on_signal( stable.back().id(), "go" ).has_value() );
    }
    time_point                  now {};
    std::optional<registration> newcomer;

    const auto churn = [&]( int round )
    {
        newcomer.reset();
        std::optional<registration> doomed = add_rule( reg, "doomed" + std::to_string( round % 7 ) );
        const auto                  id     = doomed->id();
        REQUIRE( s.on_signal( id, "go" ).has_value() );
        REQUIRE( s.every_ticks( id, 1 ).has_value() );
        REQUIRE( s.every( id, 1s ).has_value() );
        REQUIRE( s.sample( id, 1.0 ).has_value() );
        static_cast<void>( s.poll( now += 1s ) );
        static_cast<void>( s.signal( "go" ) );
        static_cast<void>( s.tick() );
        static_cast<void>( s.poll( now += 1s ) );
        doomed.reset();
        newcomer = add_rule( reg, "newcomer" ); // takes the slot, so the stale id must not resolve to it
        static_cast<void>( s.signal( "go" ) );  // the next time the schedule would fire, it is dropped
    };

    for( int round = 0; round < 64; ++round )
    {
        churn( round );
    }
    const std::size_t settled = live.load();
    for( int round = 64; round < 400; ++round )
    {
        churn( round );
        REQUIRE( live.load() == settled );
    }
}
