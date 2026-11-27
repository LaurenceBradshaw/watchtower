// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#pragma once
#include <watchtower/outcome.h>
#include <array>
#include <charconv>
#include <concepts>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace watchtower
{

// character types are rejected rather than printed as numbers; signed and unsigned char are int8_t and uint8_t
template <typename T>
concept context_number = std::floating_point<T> ||
                         ( std::integral<T> && !std::same_as<T, bool> && !std::same_as<T, char> && !std::same_as<T, wchar_t> &&
                           !std::same_as<T, char8_t> && !std::same_as<T, char16_t> && !std::same_as<T, char32_t> );

// implicit from strings, bool and numbers, so checks build context without to_string (section 10.2)
class context_value
{
public:
    context_value() = default;

    context_value( std::string text )
        : text_( std::move( text ) )
    {
    }

    context_value( std::string_view text )
        : text_( text )
    {
    }

    context_value( const char* text )
        : text_( text )
    {
    }

    context_value( std::nullptr_t ) = delete;

    template <std::same_as<bool> B>
    context_value( B value )
        : text_( value ? "true" : "false" )
    {
    }

    // shortest text that reads back as the same value
    template <context_number T>
    context_value( T number )
    {
        std::array<char, 64> buffer {};
        const auto           written = std::to_chars( buffer.data(), buffer.data() + buffer.size(), number );
        text_.assign( buffer.data(), written.ptr );
    }

    friend bool operator==( const context_value&, const context_value& ) = default;

    friend std::string to_string( const context_value& value );

private:
    std::string text_;
};

[[nodiscard]] inline std::string to_string( const context_value& value )
{
    return value.text_;
}

using context = std::vector<std::pair<std::string, context_value>>;

struct verdict
{
    watchtower::outcome outcome = watchtower::outcome::error;
    std::string         message = "no verdict set";
    watchtower::context context {};

    verdict() = default;

    template <std::same_as<bool> B>
    verdict( B passed )
        : outcome( passed ? watchtower::outcome::pass : watchtower::outcome::fail ),
          message( "" )
    {
    }

    [[nodiscard]] static verdict pass()
    {
        verdict v( true );
        return v;
    }

    [[nodiscard]] static verdict fail( std::string message = "", watchtower::context ctx = {} )
    {
        verdict v( false );
        v.message = std::move( message );
        v.context = std::move( ctx );
        return v;
    }

    [[nodiscard]] static verdict error( std::string message = "", watchtower::context ctx = {} )
    {
        verdict v;
        v.message = std::move( message );
        v.context = std::move( ctx );
        return v;
    }
};

} // namespace watchtower