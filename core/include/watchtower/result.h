// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#pragma once
#include <watchtower/outcome.h>
#include <watchtower/rule.h>
#include <watchtower/verdict.h>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>

namespace watchtower
{

// One evaluation (section 10.3). Disabled results and recursion rejections are returned but not recorded: their
// sequence is 0, their duration zero, and they reach neither history, the aggregates nor observers.
struct result
{
    rule_id                                              id {};
    std::string                                          name {};
    std::string                                          category {};
    watchtower::outcome                                  outcome  = watchtower::outcome::error;
    watchtower::severity                                 severity = watchtower::severity::error;
    std::uint64_t                                        sequence {}; // registry-global, strictly increasing; 0 if not recorded
    std::optional<std::chrono::system_clock::time_point> started_at {}; // only if a wall clock is configured
    std::chrono::nanoseconds                             duration {};   // the check callback only (section 12.1 step 7)
    std::string                                          message {};
    watchtower::context                                  context {};
    std::optional<std::string>                           exception {};   // what() of a caught exception, or "unknown exception"
    std::optional<std::string>                           diagnostics {}; // output of the diagnose callback
    std::optional<std::string>                           diagnostics_error {}; // set if the diagnose callback threw
};

} // namespace watchtower