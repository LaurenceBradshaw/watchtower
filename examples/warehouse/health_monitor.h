// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#pragma once
#include <watchtower/registry.h>
#include <watchtower/scheduler.h>

#include <chrono>
#include <map>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <thread>

namespace warehouse
{

// Evaluates the rules in the given categories on a fixed interval, and logs each change of outcome it observes.
class health_monitor
{
public:
    health_monitor(
        watchtower::registry& checks, std::span<const std::string_view> categories, std::chrono::milliseconds interval
    );

private:
    void watch( const std::stop_token& stop );
    void on_result( const watchtower::result& r ); // an observer: called on whichever thread recorded r

    watchtower::registry&                      checks_;
    watchtower::scheduler                      schedule_; // driven only by thread_ once it starts
    std::chrono::milliseconds                  interval_;
    std::chrono::steady_clock::time_point      started_;
    std::mutex                                 last_mutex_;
    std::map<std::string, watchtower::outcome> last_; // guarded by last_mutex_
    std::jthread                               thread_;
    watchtower::observer_registration          watching_; // last: removed before anything on_result uses
};

} // namespace warehouse
