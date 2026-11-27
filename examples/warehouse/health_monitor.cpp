// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#include "health_monitor.h"

#include <watchtower/text_reporter.h>

#include <algorithm>
#include <cstdio>
#include <span>

namespace warehouse
{

health_monitor::health_monitor(
    watchtower::registry& checks, std::span<const std::string_view> categories, std::chrono::milliseconds interval
)
    : checks_( checks ),
      schedule_( checks ),
      interval_( interval ),
      started_( std::chrono::steady_clock::now() ),
      watching_( checks.add_observer( [this]( const watchtower::result& r ) { on_result( r ); } ) )
{
    for( const watchtower::rule_status& status : checks_.snapshot() )
    {
        if( std::ranges::find( categories, status.category ) != categories.end() )
        {
            static_cast<void>( schedule_.every( status.id, interval_ ) );
        }
    }
    thread_ = std::jthread( [this]( std::stop_token stop ) { watch( stop ); } );
}

void health_monitor::watch( const std::stop_token& stop )
{
    while( !stop.stop_requested() )
    {
        static_cast<void>( schedule_.poll( std::chrono::steady_clock::now() ) ); // on_result sees every result
        std::this_thread::sleep_for( interval_ );
    }
}

void health_monitor::on_result( const watchtower::result& r )
{
    const std::lock_guard lock( last_mutex_ );
    const auto            previous = last_.find( r.name );
    if( previous != last_.end() && previous->second != r.outcome )
    {
        const auto             elapsed = std::chrono::steady_clock::now() - started_;
        const auto             ms      = std::chrono::duration_cast<std::chrono::milliseconds>( elapsed ).count();
        const std::string_view was     = watchtower::to_string( previous->second );
        const std::string_view now     = watchtower::to_string( r.outcome );
        std::printf(
            "t+%lldms, %.*s -> %.*s:\n",
            static_cast<long long>( ms ),
            static_cast<int>( was.size() ),
            was.data(),
            static_cast<int>( now.size() ),
            now.data()
        );
        std::fputs( watchtower::report( std::span( &r, 1 ), checks_.snapshot() ).c_str(), stdout );
    }
    last_[r.name] = r.outcome;
}

} // namespace warehouse
