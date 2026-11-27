// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#pragma once
#include <watchtower/expected.h>
#include <watchtower/registry.h>
#include <watchtower/result.h>
#include <watchtower/rule.h>
#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace watchtower
{

// not thread-safe: drive it from one thread at a time; the registry must outlive it (section 13)
class scheduler
{
public:
    explicit scheduler( registry& checks ); // seeded from std::random_device
    scheduler( registry& checks, std::uint64_t seed );

    scheduler( const scheduler& )            = delete; // checks may refer to it
    scheduler& operator=( const scheduler& ) = delete;

    expected<void> on_signal( rule_id id, std::string_view signal );
    expected<void> every_ticks( rule_id id, std::uint64_t n );
    expected<void> every( rule_id id, std::chrono::steady_clock::duration period );
    expected<void> sample( rule_id id, double probability );
    void           unschedule( rule_id id ); // removes all of the rule's schedules

    std::vector<result> signal( std::string_view name );
    std::vector<result> tick();
    std::vector<result> poll( std::chrono::steady_clock::time_point now );

private:
    struct tick_schedule
    {
        std::uint64_t n            = 0;
        std::uint64_t scheduled_at = 0; // tick count when every_ticks was called
    };

    struct period_schedule
    {
        std::chrono::steady_clock::duration                  period {};
        std::optional<std::chrono::steady_clock::time_point> last_run {}; // empty until the baseline poll
    };

    // a record with no signals, ticks or period is never due
    struct record
    {
        std::set<std::string, std::less<>> signals {};
        std::optional<tick_schedule>       ticks {};
        std::optional<period_schedule>     period {};
        std::optional<double>              probability {};
    };

    expected<void> require_live( std::string_view operation, rule_id id ) const;

    // runs the rules whose record satisfies due (section 13, batch semantics)
    template <typename Due>
    std::vector<result> run_due( Due due );

    registry*                           checks_;
    std::mt19937_64                     generator_;
    std::uint64_t                       ticks_ = 0;
    std::unordered_map<rule_id, record> records_;
};

} // namespace watchtower
