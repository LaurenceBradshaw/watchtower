// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

// Compiled as user code: the scheduler header on its own, and every scheduler function.
#include <watchtower/scheduler.h>

#include <chrono>

namespace
{

[[maybe_unused]] void use_scheduler_api( watchtower::registry& checks, watchtower::rule_id id )
{
    watchtower::scheduler seeded( checks );
    watchtower::scheduler fixed( checks, 42 );

    static_cast<void>( fixed.on_signal( id, "boot" ) );
    static_cast<void>( fixed.every_ticks( id, 3 ) );
    static_cast<void>( fixed.every( id, std::chrono::seconds( 1 ) ) );
    static_cast<void>( fixed.sample( id, 0.5 ) );
    fixed.unschedule( id );

    static_cast<void>( seeded.signal( "boot" ) );
    static_cast<void>( seeded.tick() );
    static_cast<void>( seeded.poll( std::chrono::steady_clock::now() ) );
}

} // namespace
