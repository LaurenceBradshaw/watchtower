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

// The number types a context_value converts from: floating point, and integers other than bool and the character
// types. signed char and unsigned char count as integers, so int8_t and uint8_t print as numbers.
template <typename T>
concept context_number = std::floating_point<T> ||
                         ( std::integral<T> && !std::same_as<T, bool> && !std::same_as<T, char> && !std::same_as<T, wchar_t> &&
                           !std::same_as<T, char8_t> && !std::same_as<T, char16_t> && !std::same_as<T, char32_t> );

// One context value. Text in this version; converts implicitly from strings, bool ("true" or "false") and numbers
// (decimal integers, and the shortest text that reads back as the same floating-point value). Read it with to_string,
// which keeps working if values become typed (section 25). Pointers other than const char*, nullptr, character types
// and enumerations do not convert.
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

    // precondition: text is not null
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

    template <context_number T>
    context_value( T number )
    {
        std::array<char, 64> buffer {};
        const auto           written = std::to_chars( buffer.data(), buffer.data() + buffer.size(), number );
        text_.assign( buffer.data(), written.ptr );
    }

    friend bool operator==( const context_value&, const context_value& ) = default; // compares the text

    friend std::string to_string( const context_value& value );

private:
    std::string text_;
};

[[nodiscard]] inline std::string to_string( const context_value& value )
{
    return value.text_;
}

// Ordered key/value pairs, in insertion order. Duplicate keys are kept.
using context = std::vector<std::pair<std::string, context_value>>;

// What a check returns (section 10.2). A default verdict is error with the message "no verdict set", so a check that
// forgets to set one never passes. An outcome other than pass, fail or error is recorded as error.
struct verdict
{
    watchtower::outcome outcome = watchtower::outcome::error;
    std::string         message = "no verdict set";
    watchtower::context context {};

    verdict() = default;

    // pass or fail with an empty message; exactly bool, so a check returning an integer or pointer does not compile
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