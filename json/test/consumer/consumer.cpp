// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

// Compiled as user code: the json header on its own, and every json function.
#include <watchtower/json.h>

#include <string>
#include <vector>

namespace
{

[[maybe_unused]] std::string
use_json_api( const std::vector<watchtower::result>& results, const std::vector<watchtower::rule_status>& snapshot )
{
    return watchtower::json::report( results, snapshot ) + watchtower::json::line( results.front() );
}

} // namespace
