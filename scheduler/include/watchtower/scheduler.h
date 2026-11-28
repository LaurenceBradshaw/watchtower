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

// Decides which rules to run, and when (section 13). It never creates threads.
// Thread-safety: not thread-safe; drive it from one thread at a time. The rules it runs follow the registry's rules.
// Precondition: the registry outlives the scheduler. Neither copyable nor movable, since checks may refer to it.
// Exceptions: API errors are returned; running out of memory throws std::bad_alloc.
// Complexity: s is the number of scheduled rules, d the number due in a batch.
class scheduler
{
public:
    explicit scheduler( registry& checks );            // sampling seeded from std::random_device
    scheduler( registry& checks, std::uint64_t seed ); // the same seed makes the same sampling choices everywhere

    scheduler( const scheduler& )            = delete;
    scheduler& operator=( const scheduler& ) = delete;

    // Subscribes the rule to a signal; subscribing again changes nothing. Errors: unknown_rule. O(log signals).
    expected<void> on_signal( rule_id id, std::string_view signal );

    // Runs the rule on every n-th tick counted from this call, replacing any earlier every_ticks.
    // Errors: scheduler_config for n == 0; unknown_rule. O(1).
    expected<void> every_ticks( rule_id id, std::uint64_t n );

    // Runs the rule when poll finds period elapsed since its last run, replacing any earlier every. The next poll
    // takes the baseline without running it. Errors: scheduler_config for period <= 0; unknown_rule. O(1).
    expected<void> every( rule_id id, std::chrono::steady_clock::duration period );

    // Each time one of the rule's triggers fires, it runs with this probability. Kept until a trigger exists.
    // Errors: scheduler_config unless 0 <= probability <= 1; unknown_rule. O(1).
    expected<void> sample( rule_id id, double probability );

    // Removes everything held for the rule, sampling included. Does nothing for an unknown ID. O(1).
    void unschedule( rule_id id );

    // Each runs every due, enabled, sampled-in rule once, in registration order, and returns their results.
    // Schedules of removed rules are dropped. Changes made by the checks apply from the next call.
    // O(s + d log d) plus the evaluations.
    std::vector<result> signal( std::string_view name ); // rules subscribed to the signal
    std::vector<result> tick();                          // advances the tick count first
    // periodic rules due at now; missed periods collapse into one run, and a now earlier than the last run is not due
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
