// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#include <watchtower/expected.h>

#include <doctest/doctest.h>

#include <exception>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>

namespace
{

using watchtower::errc;
using watchtower::error;
using watchtower::expected;

expected<int> make_value( int value )
{
    return value;
}

expected<int> make_error( errc code, std::string message )
{
    return error { code, std::move( message ) };
}

} // namespace

TEST_CASE( "11.3 an expected holding a value reports it through every accessor" )
{
    const expected<int> value = make_value( 42 );

    CHECK( value.has_value() );
    CHECK( static_cast<bool>( value ) );
    CHECK( value.value() == 42 );
    CHECK( *value == 42 );
}

TEST_CASE( "11.3 an expected holding an error reports its code and message" )
{
    const expected<int> failed = make_error( errc::duplicate_name, "add: a rule named 'net.limit' already exists" );

    CHECK_FALSE( failed.has_value() );
    CHECK_FALSE( static_cast<bool>( failed ) );
    CHECK( failed.error().code == errc::duplicate_name );
    CHECK( failed.error().message == "add: a rule named 'net.limit' already exists" );
}

TEST_CASE( "11.3 operator-> reaches the held value" )
{
    const expected<std::string> text = std::string( "abc" );

    CHECK( text->size() == 3 );
}

TEST_CASE( "11.3 operator bool is explicit" )
{
    static_assert( !std::is_convertible_v<expected<int>, bool> );
    static_assert( std::is_constructible_v<bool, expected<int>> );
}

TEST_CASE( "11.3 an expected can hold a move-only value" )
{
    static_assert( !std::is_copy_constructible_v<expected<std::unique_ptr<int>>> );
    static_assert( std::is_move_constructible_v<expected<std::unique_ptr<int>>> );

    expected<std::unique_ptr<int>> first = std::make_unique<int>( 7 );
    REQUIRE( first.has_value() );
    const std::unique_ptr<int> taken = std::move( first ).value();
    CHECK( *taken == 7 );

    expected<std::unique_ptr<int>> second = std::make_unique<int>( 8 );
    REQUIRE( second.has_value() );
    const std::unique_ptr<int> dereferenced = std::move( *second );
    CHECK( *dereferenced == 8 );
}

TEST_CASE( "11.3 copying an expected copies its value" )
{
    const expected<std::string> original = std::string( "x" );
    const expected<std::string> copy     = original;

    CHECK( *copy == "x" );
    CHECK( *original == "x" );
}

TEST_CASE( "11.3 expected<void> holds either success or an error" )
{
    const expected<void> succeeded;
    CHECK( succeeded.has_value() );
    CHECK( static_cast<bool>( succeeded ) );

    const expected<void> failed = error { errc::unknown_rule, "remove: unknown rule" };
    CHECK_FALSE( failed.has_value() );
    CHECK( failed.error().code == errc::unknown_rule );
    CHECK( failed.error().message == "remove: unknown rule" );
}

TEST_CASE( "11.3 errc names every API error" )
{
    const errc codes[] = { errc::unknown_rule, errc::duplicate_name, errc::invalid_definition, errc::scheduler_config };

    for( std::size_t i = 0; i < std::size( codes ); ++i )
    {
        for( std::size_t j = i + 1; j < std::size( codes ); ++j )
        {
            CHECK( codes[i] != codes[j] );
        }
    }
}

TEST_CASE( "11.3 bad_expected_access is a std::exception" )
{
    static_assert( std::is_base_of_v<std::exception, watchtower::bad_expected_access> );
}

#if defined( __cpp_exceptions )
TEST_CASE( "11.3 value() on an error throws bad_expected_access" )
{
    const expected<int> failed = make_error( errc::unknown_rule, "run: unknown rule" );
    CHECK_THROWS_AS( static_cast<void>( failed.value() ), watchtower::bad_expected_access );

    const expected<void> failed_void = error { errc::unknown_rule, "remove: unknown rule" };
    CHECK_THROWS_AS( failed_void.value(), watchtower::bad_expected_access );
}
#endif
