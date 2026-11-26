// Copyright 2026 Laurence Bradshaw

#include "health_monitor.h"

#include "report.h"

#include <cstdio>

namespace warehouse
{

health_monitor::health_monitor( watchtower::registry& checks, std::chrono::milliseconds interval )
    : checks_( checks ),
      interval_( interval ),
      started_( std::chrono::steady_clock::now() ),
      thread_( [this]( std::stop_token stop ) { watch( stop ); } )
{
}

void health_monitor::watch( const std::stop_token& stop )
{
    while( !stop.stop_requested() )
    {
        for( const watchtower::result& r : checks_.run_all() )
        {
            const auto previous = last_.find( r.name );
            if( previous != last_.end() && previous->second != r.outcome )
            {
                const auto elapsed = std::chrono::steady_clock::now() - started_;
                const auto ms      = std::chrono::duration_cast<std::chrono::milliseconds>( elapsed ).count();
                std::printf(
                    "  t+%4lldms  %-34s %s -> %s  %s\n",
                    static_cast<long long>( ms ),
                    r.name.c_str(),
                    outcome_text( previous->second ),
                    outcome_text( r.outcome ),
                    details( r ).c_str()
                );
            }
            last_[r.name] = r.outcome;
        }
        std::this_thread::sleep_for( interval_ );
    }
}

} // namespace warehouse
