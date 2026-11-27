// Copyright 2026 Laurence Bradshaw

#pragma once
#include <watchtower/registry.h>
#include <watchtower/scheduler.h>

#include <chrono>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <thread>

namespace warehouse
{

// Evaluates the rules in the given categories on a fixed interval and logs each change of outcome.
class health_monitor
{
public:
    health_monitor(
        watchtower::registry& checks, std::span<const std::string_view> categories, std::chrono::milliseconds interval
    );

private:
    void watch( const std::stop_token& stop );

    watchtower::registry&                      checks_;
    watchtower::scheduler                      schedule_; // driven only by thread_ once it starts
    std::chrono::milliseconds                  interval_;
    std::chrono::steady_clock::time_point      started_;
    std::map<std::string, watchtower::outcome> last_;
    std::jthread                               thread_; // last: stopped and joined before the rest goes
};

} // namespace warehouse
