// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

// expect: nodiscard
#include <watchtower/registry.h>

void discard( const watchtower::registry& reg )
{
    reg.find( "a" );
}
