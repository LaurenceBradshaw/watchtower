// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#pragma once
#include <watchtower/result.h>
#include <watchtower/rule_status.h>
#include <span>
#include <string>

namespace watchtower::json
{

// {"schema_version":1,"results":[...],"rules":[...]} (section 15)
[[nodiscard]] std::string report( std::span<const result> results, std::span<const rule_status> snapshot );

// one result as one object, for line-per-record logs (section 15)
[[nodiscard]] std::string line( const result& r );

} // namespace watchtower::json
