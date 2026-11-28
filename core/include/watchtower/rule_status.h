// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#pragma once
#include <watchtower/outcome.h>
#include <watchtower/rule.h>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>

namespace watchtower
{
// A rule's definition and aggregates, as returned by registry::snapshot (section 14). Only recorded results count.
// The last_* times are steady-clock readings taken when those evaluations started.
struct rule_status
{
    rule_id              id {};
    std::string          name {};
    std::string          category {};
    std::string          description {};
    watchtower::severity severity = watchtower::severity::error;
    bool                 enabled {};

    std::uint64_t evaluations {}; // recorded results
    std::uint64_t passes {};
    std::uint64_t failures {};       // outcome fail
    std::uint64_t errors {};         // outcome error
    std::uint64_t failure_streak {}; // consecutive non-pass results; reset by pass

    std::optional<watchtower::outcome>                   last_outcome {};
    std::optional<std::chrono::steady_clock::time_point> last_evaluated {};
    std::optional<std::chrono::steady_clock::time_point> last_passed {};
    std::optional<std::chrono::steady_clock::time_point> last_failed {}; // last fail or error

    std::chrono::nanoseconds               max_duration {};
    std::chrono::nanoseconds               total_duration {};
    [[nodiscard]] std::chrono::nanoseconds mean_duration() const noexcept // total_duration / evaluations; zero if none
    {
        if( evaluations == 0 )
        {
            return std::chrono::nanoseconds { 0 };
        }
        return total_duration / static_cast<std::chrono::nanoseconds::rep>( evaluations );
    }
};
} // namespace watchtower