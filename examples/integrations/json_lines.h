// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#pragma once
#include <watchtower/registry.h>

#include <ostream>

namespace integrations
{

// Writes json::line and a newline for each result. out must outlive the observer's registration.
[[nodiscard]] watchtower::observer json_lines( std::ostream& out );

} // namespace integrations
