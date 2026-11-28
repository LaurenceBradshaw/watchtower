// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#include <watchtower/outcome.h>
#include <watchtower/verdict.h>

#include <doctest/doctest.h>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <type_traits>

namespace
{

using watchtower::context;
using watchtower::context_value;
using watchtower::outcome;
using watchtower::severity;
using watchtower::verdict;

std::string text( const context_value& value )
{
    return watchtower::to_string( value );
}

} // namespace

TEST_CASE( "10.1 outcome and severity have distinct enumerators" )
{
    const outcome outcomes[] = { outcome::pass, outcome::fail, outcome::error, outcome::disabled };
    for( std::size_t i = 0; i < std::size( outcomes ); ++i )
    {
        for( std::size_t j = i + 1; j < std::size( outcomes ); ++j )
        {
            CHECK( outcomes[i] != outcomes[j] );
        }
    }

    const severity severities[] = { severity::info, severity::warning, severity::error, severity::critical };
    for( std::size_t i = 0; i < std::size( severities ); ++i )
    {
        for( std::size_t j = i + 1; j < std::size( severities ); ++j )
        {
            CHECK( severities[i] != severities[j] );
        }
    }
}

TEST_CASE( "10.1 severities are ordered info, warning, error, critical" )
{
    static_assert( severity::info < severity::warning );
    static_assert( severity::warning < severity::error );
    static_assert( severity::error < severity::critical );
    CHECK( severity::critical >= severity::error );
}

TEST_CASE( "10.2 a default-constructed verdict is an error, so a forgotten verdict never passes" )
{
    const verdict unset;

    CHECK( unset.outcome == outcome::error );
    CHECK( unset.message == "no verdict set" );
    CHECK( unset.context.empty() );
}

TEST_CASE( "10.2 a bool converts implicitly to pass or fail" )
{
    const verdict passed = true;
    CHECK( passed.outcome == outcome::pass );
    CHECK( passed.message.empty() );
    CHECK( passed.context.empty() );

    const verdict failed = false;
    CHECK( failed.outcome == outcome::fail );
    CHECK( failed.message.empty() );

    const int     active   = 3;
    const int     expected = 3;
    const verdict compared = active == expected;
    CHECK( compared.outcome == outcome::pass );
}

TEST_CASE( "10.2 only exactly bool converts, so a check returning a number or pointer does not compile" )
{
    static_assert( std::is_convertible_v<bool, verdict> );

    static_assert( !std::is_convertible_v<int, verdict> );
    static_assert( !std::is_convertible_v<unsigned, verdict> );
    static_assert( !std::is_convertible_v<std::size_t, verdict> );
    static_assert( !std::is_convertible_v<double, verdict> );
    static_assert( !std::is_convertible_v<int*, verdict> );
    static_assert( !std::is_convertible_v<const char*, verdict> );
    static_assert( !std::is_convertible_v<std::nullptr_t, verdict> );

    static_assert( !std::is_constructible_v<verdict, int> );
    static_assert( !std::is_constructible_v<verdict, std::size_t> );
}

TEST_CASE( "10.2 verdict::pass, fail and error set the outcome, message and context" )
{
    const verdict passed = verdict::pass();
    CHECK( passed.outcome == outcome::pass );
    CHECK( passed.message.empty() );
    CHECK( passed.context.empty() );

    const verdict failed_bare = verdict::fail();
    CHECK( failed_bare.outcome == outcome::fail );
    CHECK( failed_bare.message.empty() );
    CHECK( failed_bare.context.empty() );

    const verdict failed = verdict::fail( "over limit", { { "active", "9" }, { "limit", "8" } } );
    CHECK( failed.outcome == outcome::fail );
    CHECK( failed.message == "over limit" );
    REQUIRE( failed.context.size() == 2 );
    CHECK( failed.context[0].first == "active" );
    CHECK( failed.context[0].second == "9" );
    CHECK( failed.context[1].first == "limit" );
    CHECK( failed.context[1].second == "8" );

    const verdict errored = verdict::error( "state unavailable", { { "subsystem", "cache" } } );
    CHECK( errored.outcome == outcome::error );
    CHECK( errored.message == "state unavailable" );
    REQUIRE( errored.context.size() == 1 );
    CHECK( errored.context[0].first == "subsystem" );

    const verdict errored_bare = verdict::error();
    CHECK( errored_bare.outcome == outcome::error );
    CHECK( errored_bare.message.empty() );
}

TEST_CASE( "10.2 context keeps insertion order and duplicate keys" )
{
    const context pairs = { { "b", "1" }, { "a", "2" }, { "b", "3" } };
    const verdict v     = verdict::fail( "x", pairs );

    REQUIRE( v.context.size() == 3 );
    CHECK( v.context[0].first == "b" );
    CHECK( v.context[0].second == "1" );
    CHECK( v.context[1].first == "a" );
    CHECK( v.context[1].second == "2" );
    CHECK( v.context[2].first == "b" );
    CHECK( v.context[2].second == "3" );
}

TEST_CASE( "10.2 to_string reads a context value" )
{
    const context_value value = "42";
    CHECK( watchtower::to_string( value ) == "42" );

    const verdict v = verdict::fail( "x", { { "count", "7" } } );
    CHECK( watchtower::to_string( v.context[0].second ) == "7" );
}

TEST_CASE( "10.2 a context value converts from a string, a string_view or a C string" )
{
    std::string owned = "owned";

    CHECK( text( "literal" ) == "literal" );
    CHECK( text( owned ) == "owned" );
    CHECK( text( std::string( "moved" ) ) == "moved" );
    CHECK( text( std::string_view( "viewed" ) ) == "viewed" );
    CHECK( text( "" ).empty() );
    CHECK( text( context_value {} ).empty() );
}

TEST_CASE( "10.2 an integer context value is its decimal text" )
{
    CHECK( text( 0 ) == "0" );
    CHECK( text( -42 ) == "-42" );
    CHECK( text( 7U ) == "7" );
    CHECK( text( static_cast<short>( -3 ) ) == "-3" );
    CHECK( text( std::numeric_limits<std::size_t>::max() ) == "18446744073709551615" );
    CHECK( text( std::numeric_limits<std::int64_t>::min() ) == "-9223372036854775808" );
    CHECK( text( static_cast<std::int8_t>( -5 ) ) == "-5" ); // signed and unsigned char are numbers, not characters
    CHECK( text( static_cast<std::uint8_t>( 200 ) ) == "200" );
}

TEST_CASE( "10.2 a floating-point context value is the shortest text that reads back as the same value" )
{
    CHECK( text( 0.1 ) == "0.1" );
    CHECK( text( 0.1F ) == "0.1" );
    CHECK( text( 0.1L ) == "0.1" );
    CHECK( text( 1.5 ) == "1.5" );
    CHECK( text( -2.25 ) == "-2.25" );
    CHECK( text( 100.0 ) == "100" );
    CHECK( text( 123456789.0 ) == "123456789" );
    CHECK( text( 1e300 ) == "1e+300" );
    CHECK( text( 0.0 ) == "0" );
    CHECK( text( -0.0 ) == "-0" );
    CHECK( text( std::numeric_limits<double>::infinity() ) == "inf" );
    CHECK( text( -std::numeric_limits<double>::infinity() ) == "-inf" );
    CHECK( text( std::numeric_limits<double>::quiet_NaN() ).find( "nan" ) != std::string::npos );
    CHECK( text( std::numeric_limits<long double>::max() ).size() > 0 );
}

TEST_CASE( "10.2 a bool context value is true or false" )
{
    CHECK( text( true ) == "true" );
    CHECK( text( false ) == "false" );
}

TEST_CASE( "10.2 context pairs take numbers directly, so a check needs no to_string" )
{
    const std::size_t waiting = 12;
    const verdict     v       = verdict::fail(
        "over", { { "waiting", waiting }, { "ratio", 0.5 }, { "ok", false }, { "sku", "A-1" }, { "name", std::string( "n" ) } }
    );

    REQUIRE( v.context.size() == 5 );
    CHECK( text( v.context[0].second ) == "12" );
    CHECK( text( v.context[1].second ) == "0.5" );
    CHECK( text( v.context[2].second ) == "false" );
    CHECK( text( v.context[3].second ) == "A-1" );
    CHECK( text( v.context[4].second ) == "n" );

    context built;
    built.emplace_back( "count", 3 );
    CHECK( text( built[0].second ) == "3" );
}

TEST_CASE( "10.2 characters, pointers and enums do not convert to a context value, so a mistaken value does not compile" )
{
    static_assert( std::is_convertible_v<const char*, context_value> );
    static_assert( std::is_convertible_v<std::string, context_value> );
    static_assert( std::is_convertible_v<std::string_view, context_value> );
    static_assert( std::is_convertible_v<bool, context_value> );
    static_assert( std::is_convertible_v<int, context_value> );
    static_assert( std::is_convertible_v<signed char, context_value> );
    static_assert( std::is_convertible_v<unsigned char, context_value> );
    static_assert( std::is_convertible_v<long double, context_value> );

    static_assert( !std::is_constructible_v<context_value, char> );
    static_assert( !std::is_constructible_v<context_value, wchar_t> );
    static_assert( !std::is_constructible_v<context_value, char8_t> );
    static_assert( !std::is_constructible_v<context_value, char16_t> );
    static_assert( !std::is_constructible_v<context_value, char32_t> );
    static_assert( !std::is_constructible_v<context_value, int*> );
    static_assert( !std::is_constructible_v<context_value, const void*> );
    static_assert( !std::is_constructible_v<context_value, std::nullptr_t> );
    static_assert( !std::is_constructible_v<context_value, outcome> );
    static_assert( !std::is_constructible_v<context_value, severity> );

    // readers go through to_string, which keeps them working if values become typed (section 25)
    static_assert( !std::is_convertible_v<context_value, std::string> );
    static_assert( !std::is_convertible_v<context_value, std::string_view> );
}

TEST_CASE( "10.2 context values compare by their text" )
{
    CHECK( context_value( 7 ) == "7" );
    CHECK( "7" == context_value( 7 ) );
    CHECK( context_value( 1.0 ) == context_value( "1" ) );
    CHECK( context_value( "a" ) != "b" );

    const context a = { { "n", 1 }, { "s", "x" } };
    const context b = { { "n", "1" }, { "s", "x" } };
    CHECK( a == b );
}
