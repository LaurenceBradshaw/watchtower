// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#pragma once
#include <watchtower/result.h>
#include <watchtower/rule_status.h>
#include <span>
#include <string>

namespace watchtower::json
{

// {"schema_version":1,"results":[...],"rules":[...]}, one object per result and per snapshot entry, in the order
// given (section 15). Always valid compact JSON in UTF-8, with no trailing newline; invalid UTF-8 in any string
// becomes U+FFFD. Thread-safe, as it reads only its arguments. O(size of the output). May throw std::bad_alloc.
[[nodiscard]] std::string report( std::span<const result> results, std::span<const rule_status> snapshot );

// One result as one object with "schema_version":1 first, for JSON Lines logging from an observer. The same
// encoding and guarantees as report; append the newline yourself.
[[nodiscard]] std::string line( const result& r );

} // namespace watchtower::json
