// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#pragma once
#include <string_view>

namespace watchtower
{
enum class outcome
{
    pass,
    fail,
    error,
    disabled
};

enum class severity
{
    info,
    warning,
    error,
    critical
};

// "unknown" for values outside the enumerators, since the set is open (section 10.1)
[[nodiscard]] constexpr std::string_view to_string( outcome o ) noexcept
{
    switch( o )
    {
    case outcome::pass:
        return "pass";
    case outcome::fail:
        return "fail";
    case outcome::error:
        return "error";
    case outcome::disabled:
        return "disabled";
    default:
        return "unknown";
    }
}

[[nodiscard]] constexpr std::string_view to_string( severity s ) noexcept
{
    switch( s )
    {
    case severity::info:
        return "info";
    case severity::warning:
        return "warning";
    case severity::error:
        return "error";
    case severity::critical:
        return "critical";
    default:
        return "unknown";
    }
}
} // namespace watchtower
