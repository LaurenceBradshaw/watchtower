// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#include <watchtower/scheduler.h>

#include <chrono>
#include <cstdint>
#include <optional>
#include <random>
#include <string_view>
#include <utility>
#include <vector>

namespace watchtower
{

namespace
{

// random_device gives 32 bits per call
std::uint64_t random_seed()
{
    std::random_device  device;
    const std::uint64_t high = device();
    return ( high << 32 ) | device();
}

// section 13: specified rather than a std distribution, whose output differs between standard libraries
bool draw_selects( std::uint64_t u, double probability )
{
    return static_cast<double>( u >> 11 ) * 0x1p-53 < probability;
}

} // namespace

scheduler::scheduler( registry& checks )
    : scheduler( checks, random_seed() )
{
}

scheduler::scheduler( registry& checks, std::uint64_t seed )
    : checks_( &checks ),
      generator_( seed )
{
}

expected<void> scheduler::on_signal( rule_id id, std::string_view signal )
{
    if( auto live = require_live( "on_signal", id ); !live )
    {
        return live;
    }
    records_[id].signals.emplace( signal );
    return {};
}

expected<void> scheduler::every_ticks( rule_id id, std::uint64_t n )
{
    if( n == 0 )
    {
        return error { errc::scheduler_config, "every_ticks: n must be at least 1" };
    }
    if( auto live = require_live( "every_ticks", id ); !live )
    {
        return live;
    }
    records_[id].ticks = tick_schedule { .n = n, .scheduled_at = ticks_ };
    return {};
}

expected<void> scheduler::every( rule_id id, std::chrono::steady_clock::duration period )
{
    if( period <= std::chrono::steady_clock::duration::zero() )
    {
        return error { errc::scheduler_config, "every: period must be positive" };
    }
    if( auto live = require_live( "every", id ); !live )
    {
        return live;
    }
    records_[id].period = period_schedule { .period = period }; // the next poll takes a new baseline
    return {};
}

expected<void> scheduler::sample( rule_id id, double probability )
{
    if( !( probability >= 0.0 && probability <= 1.0 ) ) // NaN fails both comparisons
    {
        return error { errc::scheduler_config, "sample: probability must be in [0, 1]" };
    }
    if( auto live = require_live( "sample", id ); !live )
    {
        return live;
    }
    records_[id].probability = probability;
    return {};
}

void scheduler::unschedule( rule_id id )
{
    records_.erase( id );
}

template <typename Due>
std::vector<result> scheduler::run_due( Due due )
{
    std::vector<rule_id> wanted;
    for( auto& [id, rec] : records_ )
    {
        if( due( rec ) )
        {
            wanted.push_back( id );
        }
    }

    if( wanted.empty() )
    {
        return {};
    }

    const registry::selection chosen = checks_->select_enabled( wanted );
    for( const rule_id id : chosen.gone )
    {
        records_.erase( id );
    }

    // one draw per enabled, sampled rule, in registration order; no check has run yet, so every record is still there
    std::vector<rule_id> to_run;
    to_run.reserve( chosen.enabled.size() );
    for( const rule_id id : chosen.enabled )
    {
        const std::optional<double> probability = records_.at( id ).probability;
        if( !probability || draw_selects( generator_(), *probability ) )
        {
            to_run.push_back( id );
        }
    }

    std::vector<result> results;
    results.reserve( to_run.size() );
    for( const rule_id id : to_run )
    {
        auto r = checks_->run( id );
        if( r.has_value() && r.value().outcome != watchtower::outcome::disabled )
        {
            results.push_back( std::move( r ).value() );
        }
    }

    return results;
}

std::vector<result> scheduler::signal( std::string_view name )
{
    return run_due( [name]( const record& r ) { return r.signals.contains( name ); } );
}

// counted from when the rule was scheduled, so it never fires on that tick
std::vector<result> scheduler::tick()
{
    ++ticks_;
    return run_due( [this]( const record& r ) { return r.ticks && ( ticks_ - r.ticks->scheduled_at ) % r.ticks->n == 0; } );
}

// last_run moves when a rule is due, whether or not it then runs, so missed periods collapse into one
std::vector<result> scheduler::poll( std::chrono::steady_clock::time_point now )
{
    return run_due(
        [now]( record& r )
        {
            if( !r.period )
            {
                return false;
            }
            std::optional<std::chrono::steady_clock::time_point>& last_run = r.period->last_run;
            if( !last_run )
            {
                last_run = now; // the baseline
                return false;
            }
            if( now - *last_run < r.period->period ) // also when time has run backwards
            {
                return false;
            }
            last_run = now;
            return true;
        }
    );
}

expected<void> scheduler::require_live( std::string_view operation, rule_id id ) const
{
    if( !checks_->is_live( id ) )
    {
        return registry::unknown( operation, id );
    }
    return {};
}

} // namespace watchtower
