// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#pragma once
#include <cstdlib>
#include <exception>
#include <optional>
#include <string>
#include <utility>
#include <variant>

namespace watchtower
{

// Why a registry or scheduler operation failed. The set is open: code that switches on it must handle unknown values.
enum class errc
{
    unknown_rule,
    duplicate_name,
    invalid_definition,
    scheduler_config,
};

// An API error. The message names the operation, and the rule or the requested ID.
struct error
{
    errc        code {};
    std::string message {};
};

// Thrown by expected::value() on an error. Without exceptions, value() calls std::abort() instead.
class bad_expected_access : public std::exception
{
public:
    const char* what() const noexcept override
    {
        return "bad expected access";
    }
};

namespace detail
{

[[noreturn]] inline void throw_bad_expected_access()
{
#if defined( __cpp_exceptions )
    throw bad_expected_access();
#else
    std::abort();
#endif
}

} // namespace detail

// The subset of std::expected<T, error> that the library needs, with the same member names (section 11.3).
// value() checks and throws bad_expected_access; operator*, operator-> and error() are unchecked, as in std::expected.
// Test has_value() rather than relying on the exception type.
template <typename T>
class [[nodiscard]] expected
{
    std::variant<T, watchtower::error> state;

public:
    expected( const T& v )
        : state( std::in_place_index<0>, v )
    {
    }
    expected( T&& v )
        : state( std::in_place_index<0>, std::move( v ) )
    {
    }
    expected( const watchtower::error& e )
        : state( std::in_place_index<1>, e )
    {
    }
    expected( watchtower::error&& e )
        : state( std::in_place_index<1>, std::move( e ) )
    {
    }

    bool has_value() const noexcept
    {
        return state.index() == 0;
    }

    explicit operator bool() const noexcept
    {
        return has_value();
    }

    const T& value() const &
    {
        if( !has_value() )
        {
            detail::throw_bad_expected_access();
        }
        return *std::get_if<0>( &state );
    }
    T& value() &
    {
        if( !has_value() )
        {
            detail::throw_bad_expected_access();
        }
        return *std::get_if<0>( &state );
    }
    T&& value() &&
    {
        if( !has_value() )
        {
            detail::throw_bad_expected_access();
        }
        return std::move( *std::get_if<0>( &state ) );
    }

    const T& operator*() const & noexcept
    {
        return *std::get_if<0>( &state );
    }
    T& operator*() & noexcept
    {
        return *std::get_if<0>( &state );
    }
    T&& operator*() && noexcept
    {
        return std::move( *std::get_if<0>( &state ) );
    }

    const T* operator->() const noexcept
    {
        return std::get_if<0>( &state );
    }
    T* operator->() noexcept
    {
        return std::get_if<0>( &state );
    }

    const watchtower::error& error() const noexcept
    {
        return *std::get_if<1>( &state );
    }
};

// For operations that return nothing but can fail. value() checks, error() is unchecked.
template <>
class [[nodiscard]] expected<void>
{
    std::optional<watchtower::error> failure;

public:
    expected() = default;
    expected( const watchtower::error& e )
        : failure( e )
    {
    }
    expected( watchtower::error&& e )
        : failure( std::move( e ) )
    {
    }

    bool has_value() const noexcept
    {
        return !failure.has_value();
    }

    explicit operator bool() const noexcept
    {
        return has_value();
    }

    void value() const
    {
        if( !has_value() )
        {
            detail::throw_bad_expected_access();
        }
    }

    const watchtower::error& error() const noexcept
    {
        return *failure; // NOLINT(bugprone-unchecked-optional-access): unchecked, as std::expected::error
    }
};

} // namespace watchtower
