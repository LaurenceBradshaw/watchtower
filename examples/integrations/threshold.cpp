// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#include "threshold.h"

#include <cassert>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <utility>

namespace integrations
{

namespace
{

// counted here rather than read from snapshot(), which would copy every rule's status per result
struct streaks
{
    std::mutex                                             mutex;
    std::unordered_map<watchtower::rule_id, std::uint64_t> by_rule; // guarded by mutex
};

} // namespace

watchtower::observer after_consecutive_failures( std::uint64_t n, std::function<void( const watchtower::result& )> notify )
{
    assert( n > 0 );
    return [n, notify = std::move( notify ), state = std::make_shared<streaks>()]( const watchtower::result& r )
    {
        bool reached = false;
        {
            const std::lock_guard lock( state->mutex );
            std::uint64_t&        streak = state->by_rule[r.id];
            streak                       = r.outcome == watchtower::outcome::pass ? 0 : streak + 1;
            reached                      = streak == n;
        }
        // unlocked, since notify may run rules and so reach this observer again
        if( reached )
        {
            notify( r );
        }
    };
}

} // namespace integrations
