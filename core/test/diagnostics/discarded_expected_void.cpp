// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

// expect: nodiscard
#include <watchtower/expected.h>

watchtower::expected<void> make();

void discard()
{
    make();
}
