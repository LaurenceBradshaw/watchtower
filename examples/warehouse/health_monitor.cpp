// Copyright 2026 Laurence Bradshaw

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
      started_( std::chrono::steady_clock::now() )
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
        for( const watchtower::result& r : schedule_.poll( std::chrono::steady_clock::now() ) )
        {
            const auto previous = last_.find( r.name );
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
        std::this_thread::sleep_for( interval_ );
    }
}

} // namespace warehouse
