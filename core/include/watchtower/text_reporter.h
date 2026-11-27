// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#pragma once
#include <watchtower/result.h>
#include <watchtower/rule_status.h>
#include <span>
#include <string>

namespace watchtower
{

// Human-readable text for each result; failure counts and streaks come from the snapshot (section 15).
[[nodiscard]] std::string report( std::span<const result> results, std::span<const rule_status> snapshot );

} // namespace watchtower
