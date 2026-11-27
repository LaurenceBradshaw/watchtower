// Copyright 2026 Laurence Bradshaw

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
