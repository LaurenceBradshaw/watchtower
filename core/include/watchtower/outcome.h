// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#pragma once
#include <string_view>

namespace watchtower
{
// What an evaluation found (section 10.1). The set is open: code that switches on it must handle unknown values.
// fail: the invariant is false. error: no valid answer, e.g. the check threw. disabled: requested while disabled.
enum class outcome
{
    pass,
    fail,
    error,
    disabled
};

// How much a rule's failure matters, fixed when the rule is added. Ordered info < warning < error < critical,
// so comparisons are meaningful. The set is open, and the underlying values are unspecified.
enum class severity
{
    info,
    warning,
    error,
    critical
};

// The lowercase name, or "unknown" for a value outside the enumerators. The view refers to static storage.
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

// The lowercase name, or "unknown" for a value outside the enumerators. The view refers to static storage.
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
