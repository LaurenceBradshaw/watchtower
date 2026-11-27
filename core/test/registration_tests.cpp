// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#include <watchtower/registry.h>

#include <doctest/doctest.h>

#include <optional>
#include <string>
#include <type_traits>
#include <utility>

namespace
{

using watchtower::registration;
using watchtower::registry;
using watchtower::rule_id;

registration add_rule( registry& reg, std::string name )
{
    auto added = reg.add( { .name = std::move( name ), .check = [] { return true; } } );
    REQUIRE( added.has_value() );
    return std::move( added ).value();
}

bool registered( const registry& reg, std::string_view name, rule_id id )
{
    return reg.find( name ) == std::optional<rule_id>( id );
}

} // namespace

TEST_CASE( "11.2 a registry cannot be copied or moved" )
{
    static_assert( !std::is_copy_constructible_v<registry> );
    static_assert( !std::is_copy_assignable_v<registry> );
    static_assert( !std::is_move_constructible_v<registry> );
    static_assert( !std::is_move_assignable_v<registry> );
}

TEST_CASE( "17.3 a registration is move-only and moves without throwing" )
{
    static_assert( !std::is_copy_constructible_v<registration> );
    static_assert( !std::is_copy_assignable_v<registration> );
    static_assert( std::is_nothrow_move_constructible_v<registration> );
    static_assert( std::is_nothrow_move_assignable_v<registration> );
    static_assert( !std::is_default_constructible_v<registration> );
}

TEST_CASE( "17.3 id returns the id that find reports" )
{
    registry           reg;
    const registration handle = add_rule( reg, "a" );

    CHECK( handle.id() != rule_id {} );
    CHECK( registered( reg, "a", handle.id() ) );
}

TEST_CASE( "17.3 destroying a registration removes its rule" )
{
    registry reg;
    rule_id  id;
    {
        const registration handle = add_rule( reg, "a" );
        id                        = handle.id();
        REQUIRE( registered( reg, "a", id ) );
    }

    CHECK_FALSE( reg.find( "a" ).has_value() );
    CHECK( reg.remove( id ).error().code == watchtower::errc::unknown_rule );
}

TEST_CASE( "17.3 release detaches the handle and the rule stays registered" )
{
    registry reg;
    rule_id  id;
    rule_id  released;
    {
        registration handle = add_rule( reg, "a" );
        id                  = handle.id();
        released            = handle.release();
    }

    CHECK( released == id );
    CHECK( registered( reg, "a", id ) );
    CHECK( reg.remove( id ).has_value() );
}

TEST_CASE( "17.3 move construction transfers ownership" )
{
    registry reg;
    rule_id  id;
    {
        registration source = add_rule( reg, "a" );
        id                  = source.id();
        {
            const registration target = std::move( source );
            CHECK( target.id() == id );
        }
        CHECK_FALSE( reg.find( "a" ).has_value() );
    }

    CHECK_FALSE( reg.find( "a" ).has_value() );
}

TEST_CASE( "17.3 destroying a moved-from registration leaves the rule registered" )
{
    registry reg;
    {
        registration  source = add_rule( reg, "a" );
        const rule_id id     = source.id();
        {
            const registration target = std::move( source );
            {
                const registration discarded = std::move( source );
            }
            CHECK( registered( reg, "a", id ) );
        }
    }

    CHECK_FALSE( reg.find( "a" ).has_value() );
}

TEST_CASE( "17.3 move assignment removes the rule held before" )
{
    registry      reg;
    registration  target = add_rule( reg, "a" );
    registration  source = add_rule( reg, "b" );
    const rule_id b      = source.id();

    target = std::move( source );

    CHECK_FALSE( reg.find( "a" ).has_value() );
    CHECK( registered( reg, "b", b ) );
    CHECK( target.id() == b );
}

TEST_CASE( "17.3 the assigned rule is removed when the target is destroyed" )
{
    registry reg;
    {
        registration target = add_rule( reg, "a" );
        registration source = add_rule( reg, "b" );
        target              = std::move( source );
    }

    CHECK_FALSE( reg.find( "a" ).has_value() );
    CHECK_FALSE( reg.find( "b" ).has_value() );
}

TEST_CASE( "17.3 move assignment into a released handle keeps the released rule" )
{
    registry      reg;
    registration  target   = add_rule( reg, "a" );
    const rule_id released = target.release();
    registration  source   = add_rule( reg, "b" );

    target = std::move( source );

    CHECK( registered( reg, "a", released ) );
    CHECK( reg.find( "b" ).has_value() );
    CHECK( reg.remove( released ).has_value() );
}

TEST_CASE( "17.3 move assignment into a moved-from handle removes nothing" )
{
    registry      reg;
    registration  first = add_rule( reg, "a" );
    const rule_id a     = first.id();
    registration  kept  = std::move( first );
    registration  other = add_rule( reg, "b" );

    first = std::move( other );

    CHECK( registered( reg, "a", a ) );
    CHECK( reg.find( "b" ).has_value() );
}

TEST_CASE( "17.3 self move assignment keeps the rule and the handle" )
{
    registry      reg;
    registration  handle = add_rule( reg, "a" );
    const rule_id id     = handle.id();
    registration& alias  = handle;

    handle = std::move( alias );

    CHECK( handle.id() == id );
    CHECK( registered( reg, "a", id ) );
}

TEST_CASE( "17.3 self move assignment still removes the rule on destruction" )
{
    registry reg;
    {
        registration  handle = add_rule( reg, "a" );
        registration& alias  = handle;
        handle               = std::move( alias );
    }

    CHECK_FALSE( reg.find( "a" ).has_value() );
}

TEST_CASE( "17.3 a handle whose rule was removed directly is destroyed quietly" )
{
    registry reg;
    {
        const registration handle = add_rule( reg, "a" );
        REQUIRE( reg.remove( handle.id() ).has_value() );
    }

    CHECK_FALSE( reg.find( "a" ).has_value() );
}

TEST_CASE( "17.3 a stale handle does not remove the rule that reused its index" )
{
    registry                    reg;
    rule_id                     replacement_id;
    std::optional<registration> replacement;
    {
        const registration stale = add_rule( reg, "old" );
        REQUIRE( reg.remove( stale.id() ).has_value() );
        replacement.emplace( add_rule( reg, "new" ) );
        replacement_id = replacement->id();
    }

    CHECK( registered( reg, "new", replacement_id ) );
}

TEST_CASE( "17.3 handles for many rules each remove only their own" )
{
    registry reg;
    {
        const registration a = add_rule( reg, "a" );
        {
            const registration b = add_rule( reg, "b" );
            const registration c = add_rule( reg, "c" );
        }
        CHECK( registered( reg, "a", a.id() ) );
        CHECK_FALSE( reg.find( "b" ).has_value() );
        CHECK_FALSE( reg.find( "c" ).has_value() );
    }

    CHECK_FALSE( reg.find( "a" ).has_value() );
}
