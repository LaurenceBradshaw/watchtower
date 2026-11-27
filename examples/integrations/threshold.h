// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#pragma once
#include <watchtower/registry.h>

#include <cstdint>
#include <functional>

namespace integrations
{

// Calls notify once when a rule's run of consecutive fail and error results reaches n, and again only after a pass.
// Precondition: n > 0.
[[nodiscard]] watchtower::observer
after_consecutive_failures( std::uint64_t n, std::function<void( const watchtower::result& )> notify );

} // namespace integrations
