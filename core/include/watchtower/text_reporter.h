// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#pragma once
#include <watchtower/result.h>
#include <watchtower/rule_status.h>
#include <span>
#include <string>

namespace watchtower
{

// Human-readable text for each result, in the order given. Failure counts and streaks come from the snapshot entry
// with the same rule ID; results with no entry get no counts line (section 15).
// The exact format is not stable across versions; use watchtower::json for machine-readable output.
// Thread-safe, as it reads only its arguments. O(results + snapshot) plus the text. May throw std::bad_alloc.
[[nodiscard]] std::string report( std::span<const result> results, std::span<const rule_status> snapshot );

} // namespace watchtower
