// Copyright 2026 Laurence Bradshaw

#pragma once

namespace watchtower
{
enum class outcome
{
    pass,
    fail,
    error,
    disabled
};

enum class severity
{
    info,
    warning,
    error,
    critical
};
} // namespace watchtower