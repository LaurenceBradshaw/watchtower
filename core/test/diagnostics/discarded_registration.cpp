// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

// expect: nodiscard
#include <watchtower/registry.h>

watchtower::registration make();

void discard()
{
    make();
}
