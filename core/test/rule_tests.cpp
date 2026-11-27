// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#include <watchtower/registry.h>
#include <watchtower/result.h>
#include <watchtower/rule.h>

#include <doctest/doctest.h>

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <vector>

namespace
{

using watchtower::errc;
using watchtower::registration;
using watchtower::registry;
using watchtower::rule;
using watchtower::rule_id;

rule make_rule( std::string name, std::string category = {} )
{
    return { .name = std::move( name ), .category = std::move( category ), .check = [] { return true; } };
}

registration add_rule( registry& reg, std::string name )
{
    auto added = reg.add( make_rule( std::move( name ) ) );
    REQUIRE( added.has_value() );
    return std::move( added ).value();
}

errc add_error( registry& reg, rule definition )
{
    auto added = reg.add( std::move( definition ) );
    REQUIRE_FALSE( added.has_value() );
    return added.error().code;
}

bool contains( std::string_view text, std::string_view part )
{
    return text.find( part ) != std::string_view::npos;
}

} // namespace

TEST_CASE( "9 a rule built from only a name and check takes the documented defaults" )
{
    const rule definition = { .name = "a", .check = [] { return true; } };

    CHECK( definition.category.empty() );
    CHECK( definition.severity == watchtower::severity::error );
    CHECK( definition.description.empty() );
    CHECK( static_cast<bool>( definition.check ) );
    CHECK_FALSE( static_cast<bool>( definition.diagnose ) );
    CHECK( definition.enabled );

    const rule empty;
    CHECK( empty.name.empty() );
    CHECK_FALSE( static_cast<bool>( empty.check ) );
}

TEST_CASE( "9 check_function accepts bool and verdict callables but not other return types" )
{
    auto returns_bool    = [] { return true; };
    auto returns_verdict = [] { return watchtower::verdict::pass(); };
    auto returns_int     = [] { return 1; };
    auto returns_pointer = []() -> const char* { return "x"; };

    static_assert( std::is_constructible_v<watchtower::check_function, decltype( returns_bool )> );
    static_assert( std::is_constructible_v<watchtower::check_function, decltype( returns_verdict )> );
    static_assert( !std::is_constructible_v<watchtower::check_function, decltype( returns_int )> );
    static_assert( !std::is_constructible_v<watchtower::check_function, decltype( returns_pointer )> );

    const watchtower::check_function check = returns_bool;
    CHECK( check().outcome == watchtower::outcome::pass );
}

TEST_CASE( "9 rule_id is cheap to copy, equality comparable and hashable" )
{
    static_assert( std::is_trivially_copyable_v<rule_id> );
    static_assert( std::is_nothrow_default_constructible_v<rule_id> );

    const rule_id first;
    const rule_id second;
    CHECK( first == second );
    CHECK_FALSE( first != second );
    CHECK( std::hash<rule_id> {}( first ) == std::hash<rule_id> {}( second ) );

    registry     reg;
    registration a = add_rule( reg, "a" );
    registration b = add_rule( reg, "b" );
    CHECK( a.id() != b.id() );
    CHECK( a.id() != rule_id {} );

    const std::unordered_set<rule_id> ids = { a.id(), b.id(), rule_id {} };
    CHECK( ids.size() == 3 );
}

TEST_CASE( "11.2 find returns the id of an added rule" )
{
    registry           reg;
    const registration added = add_rule( reg, "net.connections_within_limit" );

    const std::optional<rule_id> found = reg.find( "net.connections_within_limit" );
    REQUIRE( found.has_value() );
    CHECK( *found == added.id() );
}

TEST_CASE( "11.2 find returns nullopt for a name that is not registered" )
{
    registry           reg;
    const registration added = add_rule( reg, "alpha" );

    CHECK_FALSE( reg.find( "beta" ).has_value() );
    CHECK_FALSE( reg.find( "" ).has_value() );
    CHECK_FALSE( reg.find( "alph" ).has_value() );
    CHECK_FALSE( reg.find( "alphab" ).has_value() );
    CHECK_FALSE( reg.find( "ALPHA" ).has_value() );
}

TEST_CASE( "11.2 find uses only the characters inside the string_view" )
{
    registry           reg;
    const registration added = add_rule( reg, "alpha" );

    const std::string_view prefix = std::string_view( "alphabet" ).substr( 0, 5 );
    const auto             found  = reg.find( prefix );
    REQUIRE( found.has_value() );
    CHECK( *found == added.id() );
}

TEST_CASE( "11.2 rules with different names get different ids" )
{
    registry                  reg;
    std::vector<registration> handles;
    for( int i = 0; i < 50; ++i )
    {
        handles.push_back( add_rule( reg, "rule." + std::to_string( i ) ) );
    }

    std::unordered_set<rule_id> ids;
    for( std::size_t i = 0; i < handles.size(); ++i )
    {
        ids.insert( handles[i].id() );
        const auto found = reg.find( "rule." + std::to_string( i ) );
        REQUIRE( found.has_value() );
        CHECK( *found == handles[i].id() );
    }
    CHECK( ids.size() == handles.size() );
}

TEST_CASE( "9 a duplicate name is rejected and the existing rule is untouched" )
{
    registry           reg;
    const registration original = add_rule( reg, "net.limit" );

    auto duplicate = reg.add( make_rule( "net.limit", "other" ) );
    REQUIRE_FALSE( duplicate.has_value() );
    CHECK( duplicate.error().code == errc::duplicate_name );
    CHECK( contains( duplicate.error().message, "add" ) );
    CHECK( contains( duplicate.error().message, "net.limit" ) );

    const auto found = reg.find( "net.limit" );
    REQUIRE( found.has_value() );
    CHECK( *found == original.id() );
}

TEST_CASE( "9 names of 1 to 128 allowed characters are accepted" )
{
    const std::vector<std::string> names = {
        "A", "Z", "a", "z", "0", "9", "_", ".", "-", "AZaz09_.-", std::string( 128, 'x' )
    };

    registry                  reg;
    std::vector<registration> handles;
    for( const std::string& name : names )
    {
        CAPTURE( name );
        auto added = reg.add( make_rule( name ) );
        REQUIRE( added.has_value() );
        handles.push_back( std::move( added ).value() );
        CHECK( reg.find( name ).has_value() );
    }
}

TEST_CASE( "9 invalid names are rejected" )
{
    const std::vector<std::string> names = {
        "",
        std::string( 129, 'x' ),
        "a b",
        "a/b",
        "a@b",
        "a[b",
        "a`b",
        "a{b",
        "a:b",
        "a,b",
        "a\tb",
        std::string( "a\0b", 3 ),
        "caf\xc3\xa9",
        "a\x80",
        "a\xff",
    };

    registry reg;
    for( const std::string& name : names )
    {
        CAPTURE( name.size() );
        auto added = reg.add( make_rule( name ) );
        REQUIRE_FALSE( added.has_value() );
        CHECK( added.error().code == errc::invalid_definition );
        CHECK( contains( added.error().message, "add" ) );
        CHECK_FALSE( reg.find( name ).has_value() );
    }
}

TEST_CASE( "9 a category is empty or follows the name rules" )
{
    registry                  reg;
    std::vector<registration> handles;
    int                       next = 0;

    for( const std::string& category :
         { std::string(), std::string( "net" ), std::string( "net.tcp" ), std::string( 128, 'c' ) } )
    {
        CAPTURE( category );
        auto added = reg.add( make_rule( "ok." + std::to_string( next++ ), category ) );
        REQUIRE( added.has_value() );
        handles.push_back( std::move( added ).value() );
    }

    for( const std::string& category :
         { std::string( "net tcp" ), std::string( "net/tcp" ), std::string( 129, 'c' ), std::string( "caf\xc3\xa9" ) } )
    {
        CAPTURE( category );
        const std::string name = "bad." + std::to_string( next++ );
        CHECK( add_error( reg, make_rule( name, category ) ) == errc::invalid_definition );
        CHECK_FALSE( reg.find( name ).has_value() );
    }
}

TEST_CASE( "18.1 an invalid category error names the operation, the rule and the category" )
{
    registry   reg;
    const auto added = reg.add( make_rule( "net.limit", "net tcp" ) );

    REQUIRE_FALSE( added.has_value() );
    CHECK( added.error().code == errc::invalid_definition );
    CHECK( contains( added.error().message, "add" ) );
    CHECK( contains( added.error().message, "net.limit" ) );
    CHECK( contains( added.error().message, "net tcp" ) );
}

TEST_CASE( "9 a rule without a check is rejected" )
{
    registry reg;

    CHECK( add_error( reg, { .name = "no.check" } ) == errc::invalid_definition );
    CHECK_FALSE( reg.find( "no.check" ).has_value() );
}

TEST_CASE( "9 a rejected definition leaves the name free" )
{
    registry reg;

    CHECK( add_error( reg, { .name = "later" } ) == errc::invalid_definition );

    const registration added = add_rule( reg, "later" );
    const auto         found = reg.find( "later" );
    REQUIRE( found.has_value() );
    CHECK( *found == added.id() );
}

TEST_CASE( "11.2 enable and disable succeed on a live rule, repeatedly" )
{
    registry           reg;
    const registration added = add_rule( reg, "a" );

    CHECK( reg.disable( added.id() ).has_value() );
    CHECK( reg.disable( added.id() ).has_value() );
    CHECK( reg.enable( added.id() ).has_value() );
    CHECK( reg.enable( added.id() ).has_value() );

    auto initially_disabled = reg.add( { .name = "b", .check = [] { return true; }, .enabled = false } );
    REQUIRE( initially_disabled.has_value() );
    CHECK( reg.enable( initially_disabled->id() ).has_value() );
}

TEST_CASE( "18.1 a default-constructed rule_id is unknown to every operation" )
{
    registry           reg;
    const registration added = add_rule( reg, "a" );
    const rule_id      unknown;

    const auto enabled = reg.enable( unknown );
    REQUIRE_FALSE( enabled.has_value() );
    CHECK( enabled.error().code == errc::unknown_rule );
    CHECK( contains( enabled.error().message, "enable" ) );

    const auto disabled = reg.disable( unknown );
    REQUIRE_FALSE( disabled.has_value() );
    CHECK( disabled.error().code == errc::unknown_rule );
    CHECK( contains( disabled.error().message, "disable" ) );

    const auto removed = reg.remove( unknown );
    REQUIRE_FALSE( removed.has_value() );
    CHECK( removed.error().code == errc::unknown_rule );
    CHECK( contains( removed.error().message, "remove" ) );

    CHECK( reg.find( "a" ).has_value() );
}

TEST_CASE( "18.1 an id whose index is past the end of the registry is unknown to every operation" )
{
    registry           larger;
    const registration first  = add_rule( larger, "a" );
    const registration second = add_rule( larger, "b" );
    const registration third  = add_rule( larger, "c" );

    registry           smaller;
    const registration only = add_rule( smaller, "a" );
    const rule_id      past = third.id();

    CHECK( smaller.enable( past ).error().code == errc::unknown_rule );
    CHECK( smaller.disable( past ).error().code == errc::unknown_rule );
    CHECK( smaller.run( past ).error().code == errc::unknown_rule );
    CHECK( smaller.remove( past ).error().code == errc::unknown_rule );
    CHECK( smaller.find( "a" ) == std::optional<rule_id>( only.id() ) );
}

TEST_CASE( "17.3 removing a rule frees its name and makes its id unknown" )
{
    registry      reg;
    const rule_id id = add_rule( reg, "a" ).release();

    REQUIRE( reg.remove( id ).has_value() );
    CHECK_FALSE( reg.find( "a" ).has_value() );

    const auto removed_again = reg.remove( id );
    REQUIRE_FALSE( removed_again.has_value() );
    CHECK( removed_again.error().code == errc::unknown_rule );
    CHECK( reg.enable( id ).error().code == errc::unknown_rule );
    CHECK( reg.disable( id ).error().code == errc::unknown_rule );

    const registration readded = add_rule( reg, "a" );
    CHECK( readded.id() != id );
}

TEST_CASE( "9 a stale id stays unknown after a new rule reuses its index" )
{
    registry      reg;
    const rule_id stale = add_rule( reg, "old" ).release();
    REQUIRE( reg.remove( stale ).has_value() );

    const registration replacement = add_rule( reg, "new" );
    CHECK( replacement.id() != stale );

    CHECK( reg.enable( stale ).error().code == errc::unknown_rule );
    CHECK( reg.disable( stale ).error().code == errc::unknown_rule );
    CHECK( reg.remove( stale ).error().code == errc::unknown_rule );

    const auto found = reg.find( "new" );
    REQUIRE( found.has_value() );
    CHECK( *found == replacement.id() );
    CHECK( reg.enable( replacement.id() ).has_value() );
}

TEST_CASE( "9 ids stay unique and stale across many add and remove cycles" )
{
    registry                    reg;
    std::vector<rule_id>        removed;
    std::unordered_set<rule_id> seen;

    for( int i = 0; i < 100; ++i )
    {
        const rule_id id = add_rule( reg, "cycle" ).release();
        CHECK( seen.insert( id ).second );
        REQUIRE( reg.remove( id ).has_value() );
        removed.push_back( id );
    }

    const registration live = add_rule( reg, "cycle" );
    CHECK( seen.count( live.id() ) == 0 );
    for( const rule_id id : removed )
    {
        CHECK( reg.remove( id ).error().code == errc::unknown_rule );
    }
    CHECK( reg.find( "cycle" ).has_value() );
}

TEST_CASE( "17.3 removing one rule leaves the others in place" )
{
    registry           reg;
    const registration a = add_rule( reg, "a" );
    const rule_id      b = add_rule( reg, "b" ).release();
    const registration c = add_rule( reg, "c" );

    REQUIRE( reg.remove( b ).has_value() );

    CHECK( reg.find( "a" ) == std::optional<rule_id>( a.id() ) );
    CHECK_FALSE( reg.find( "b" ).has_value() );
    CHECK( reg.find( "c" ) == std::optional<rule_id>( c.id() ) );
    CHECK( reg.disable( a.id() ).has_value() );
    CHECK( reg.disable( c.id() ).has_value() );
}
