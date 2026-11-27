// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

// Counts heap allocations to check the allocation-related MUSTs of spec section 19.
#include <watchtower/registry.h>

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include <atomic>
#include <cstdlib>
#include <new>
#include <string>
#include <utility>
#include <vector>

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

std::vector<registration> add_disabled( registry& reg, std::size_t count )
{
    std::vector<registration> handles;
    for( std::size_t i = 0; i < count; ++i )
    {
        auto added =
            reg.add( { .name = "r" + std::to_string( i ), .category = "net", .check = [] { return true; }, .enabled = false } );
        REQUIRE( added.has_value() );
        handles.push_back( std::move( added ).value() );
    }
    return handles;
}

// heap-allocated message, context and exception text, so each stored copy owns allocations
watchtower::verdict heavy_failure()
{
    return watchtower::verdict::fail(
        "a message long enough to need its own heap allocation",
        { { "a key long enough to need the heap too", "and a value long enough to need the heap too" } }
    );
}

template <typename F>
std::size_t allocations_during( F body )
{
    const std::size_t before = allocations.load();
    body();
    return allocations.load() - before;
}

} // namespace

TEST_CASE( "19 a batch makes the same allocations whether it reaches 10 or 10000 disabled rules" )
{
    registry   few;
    registry   many;
    const auto few_handles  = add_disabled( few, 10 );
    const auto many_handles = add_disabled( many, 10'000 );

    const std::size_t few_all  = allocations_during( [&] { static_cast<void>( few.run_all() ); } );
    const std::size_t many_all = allocations_during( [&] { static_cast<void>( many.run_all() ); } );
    CHECK( few_all == many_all );

    const std::size_t few_category  = allocations_during( [&] { static_cast<void>( few.run_category( "net" ) ); } );
    const std::size_t many_category = allocations_during( [&] { static_cast<void>( many.run_category( "net" ) ); } );
    CHECK( few_category == many_category );
}

TEST_CASE( "19 live allocations stay flat once every rule's history is full" )
{
    registry                  reg;
    std::vector<registration> handles;
    for( int i = 0; i < 4; ++i )
    {
        auto added = reg.add( { .name = "r" + std::to_string( i ), .check = heavy_failure } );
        REQUIRE( added.has_value() );
        handles.push_back( std::move( added ).value() );
    }

    const auto run_everything = [&]
    {
        static_cast<void>( reg.run_all() );
        static_cast<void>( reg.run( handles[0].id() ) );
    };
    for( int i = 0; i < 64; ++i )
    {
        run_everything();
    }

    const std::size_t full = live.load();
    for( int i = 0; i < 200; ++i )
    {
        run_everything();
        REQUIRE( live.load() == full );
    }
}

TEST_CASE( "14 clear keeps history storage, so refilling allocates no more than overwriting a full ring" )
{
    registry           reg;
    const registration handle = std::move( reg.add( { .name = "r", .check = [] { return true; } } ) ).value();
    const auto         id     = handle.id();

    const auto allocations_for_32_runs = [&]
    {
        const std::size_t before = allocations.load();
        for( int i = 0; i < 32; ++i )
        {
            static_cast<void>( reg.run( id ) );
        }
        return allocations.load() - before;
    };
    static_cast<void>( allocations_for_32_runs() );
    const std::size_t overwriting = allocations_for_32_runs();

    REQUIRE( reg.clear( id ).has_value() );
    CHECK( allocations_for_32_runs() == overwriting );

    reg.clear_all();
    CHECK( allocations_for_32_runs() == overwriting );
}

namespace
{

// run allocations beyond what the check itself allocates; any history copy shows up here
// observers are registered first, and the first `removed` of them removed again, so the list has been replaced
std::size_t allocations_beyond_the_check(
    watchtower::registry_options options, watchtower::verdict ( *make )(), std::size_t observers = 0, std::size_t removed = 0
)
{
    registry                                       reg( std::move( options ) );
    std::size_t                                    notified = 0;
    std::vector<watchtower::observer_registration> watching;
    for( std::size_t i = 0; i < observers; ++i )
    {
        watching.push_back( reg.add_observer( [&notified]( const watchtower::result& ) { ++notified; } ) );
    }
    watching.erase( watching.begin(), watching.begin() + static_cast<std::ptrdiff_t>( removed ) );
    std::size_t in_check = 0;
    auto        added    = reg.add(
        { .name = "r",
                    .check =
                        [&in_check, make]
                    {
              const std::size_t   before = allocations.load();
              watchtower::verdict v      = make();
              in_check += allocations.load() - before;
              return v;
          } }
    );
    REQUIRE( added.has_value() );
    const registration handle = std::move( added ).value();

    static_cast<void>( reg.run( handle.id() ) ); // warm up per-thread state
    in_check                = 0;
    notified                = 0;
    const std::size_t total = allocations_during( [&] { static_cast<void>( reg.run( handle.id() ) ); } );
    REQUIRE( notified == observers - removed );
    return total - in_check;
}

watchtower::verdict heavy_pass()
{
    watchtower::verdict v = heavy_failure();
    v.outcome             = watchtower::outcome::pass;
    return v;
}

} // namespace

TEST_CASE( "14 with capacity 0 a run allocates only what its check allocates, so no history copy is made" )
{
    using watchtower::retention;

    CHECK( allocations_beyond_the_check( { .history_capacity = 0 }, heavy_failure ) == 0 );
    CHECK( allocations_beyond_the_check( { .history_capacity = 0 }, heavy_pass ) == 0 );
    CHECK(
        allocations_beyond_the_check( { .history_capacity = 0, .history_retention = retention::non_pass }, heavy_failure ) == 0
    );
    CHECK(
        allocations_beyond_the_check( { .history_capacity = 32, .history_retention = retention::non_pass }, heavy_pass ) == 0
    );

    // the same run with history on pays for the copy, so the measurement can see one
    CHECK( allocations_beyond_the_check( { .history_capacity = 32 }, heavy_failure ) > 0 );
}

TEST_CASE( "16 notifying observers allocates nothing" )
{
    for( const std::size_t observers : { std::size_t { 1 }, std::size_t { 10 } } )
    {
        CAPTURE( observers );
        CHECK( allocations_beyond_the_check( { .history_capacity = 0 }, heavy_failure, observers ) == 0 );
        CHECK( allocations_beyond_the_check( { .history_capacity = 0 }, heavy_pass, observers ) == 0 );
    }
    // after removals, the pass is a replaced list
    CHECK( allocations_beyond_the_check( { .history_capacity = 0 }, heavy_failure, 3, 1 ) == 0 );
    CHECK( allocations_beyond_the_check( { .history_capacity = 0 }, heavy_failure, 3, 3 ) == 0 );
}

TEST_CASE( "16 live allocations stay flat with observers once every rule's history is full" )
{
    registry                                       reg;
    std::vector<registration>                      handles;
    std::size_t                                    notified = 0;
    std::vector<watchtower::observer_registration> watching;
    for( int i = 0; i < 4; ++i )
    {
        auto added = reg.add( { .name = "r" + std::to_string( i ), .check = heavy_failure } );
        REQUIRE( added.has_value() );
        handles.push_back( std::move( added ).value() );
        watching.push_back( reg.add_observer( [&notified]( const watchtower::result& ) { ++notified; } ) );
    }

    for( int i = 0; i < 64; ++i )
    {
        static_cast<void>( reg.run_all() );
    }
    const std::size_t full = live.load();
    for( int i = 0; i < 200; ++i )
    {
        static_cast<void>( reg.run_all() );
        REQUIRE( live.load() == full );
    }
    CHECK( notified == 4 * 4 * 264 );
}
