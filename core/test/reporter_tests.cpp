// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#include <watchtower/outcome.h>
#include <watchtower/registry.h>
#include <watchtower/text_reporter.h>

#include <doctest/doctest.h>

#include <chrono>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

using namespace std::chrono_literals;

namespace
{

using std::chrono::steady_clock;
using std::chrono::sys_days;
using std::chrono::system_clock;
using watchtower::outcome;
using watchtower::registration;
using watchtower::registry;
using watchtower::registry_options;
using watchtower::report;
using watchtower::result;
using watchtower::rule_id;
using watchtower::rule_status;
using watchtower::severity;
using watchtower::verdict;

// Real ids for hand-built results, which only a registry can mint.
struct ids
{
    registry                  reg;
    std::vector<registration> handles;

    rule_id add( std::string name )
    {
        handles.push_back( reg.add( { .name = std::move( name ), .check = [] { return true; } } ).value() );
        return handles.back().id();
    }
};

system_clock::time_point utc( int y, unsigned m, unsigned d )
{
    return sys_days { std::chrono::year { y } / std::chrono::month { m } / std::chrono::day { d } };
}

const system_clock::time_point at = utc( 2026, 11, 27 ) + 10h + 15min + 30s + 123ms;

// a recorded pass with nothing optional, for checking one field at a time
result plain( rule_id id, std::string name = "a" )
{
    return { .id = id, .name = std::move( name ), .outcome = outcome::pass, .sequence = 1, .duration = 1ms };
}

std::string report_one( const result& r, const std::vector<rule_status>& snapshot = {} )
{
    return report( std::span( &r, 1 ), snapshot );
}

} // namespace

TEST_CASE( "10.1 to_string names every outcome and severity, and unknown for anything else" )
{
    static_assert( std::is_same_v<decltype( watchtower::to_string( outcome::pass ) ), std::string_view> );
    static_assert( std::is_same_v<decltype( watchtower::to_string( severity::info ) ), std::string_view> );
    static_assert( noexcept( watchtower::to_string( outcome::pass ) ) );
    static_assert( noexcept( watchtower::to_string( severity::info ) ) );

    static_assert( watchtower::to_string( outcome::pass ) == "pass" );
    static_assert( watchtower::to_string( outcome::fail ) == "fail" );
    static_assert( watchtower::to_string( outcome::error ) == "error" );
    static_assert( watchtower::to_string( outcome::disabled ) == "disabled" );
    static_assert( watchtower::to_string( static_cast<outcome>( 77 ) ) == "unknown" );

    static_assert( watchtower::to_string( severity::info ) == "info" );
    static_assert( watchtower::to_string( severity::warning ) == "warning" );
    static_assert( watchtower::to_string( severity::error ) == "error" );
    static_assert( watchtower::to_string( severity::critical ) == "critical" );
    static_assert( watchtower::to_string( static_cast<severity>( 9 ) ) == "unknown" );

    CHECK( watchtower::to_string( static_cast<outcome>( 77 ) ) == "unknown" );
    CHECK( watchtower::to_string( static_cast<severity>( -1 ) ) == "unknown" );
}

TEST_CASE( "15 report has the agreed signature" )
{
    static_assert( std::is_same_v<
                   decltype( report( std::declval<std::span<const result>>(), std::declval<std::span<const rule_status>>() ) ),
                   std::string> );
}

TEST_CASE( "15 an empty batch reports nothing" )
{
    ids                            rules;
    const std::vector<rule_status> snapshot = { { .id = rules.add( "a" ), .name = "a" } };

    CHECK( report( std::vector<result> {}, snapshot ).empty() );
    CHECK( report( {}, {} ).empty() );
}

TEST_CASE( "15 FAIL and ERROR are capitalised in the header; pass, disabled and severities are not" )
{
    ids                       rules;
    const std::vector<result> results = {
        { .id = rules.add( "p" ), .name = "p", .outcome = outcome::pass, .sequence = 1, .duration = 1ms },
        { .id = rules.add( "f" ), .name = "f", .outcome = outcome::fail, .sequence = 2, .duration = 1ms },
        { .id = rules.add( "e" ), .name = "e", .outcome = outcome::error, .sequence = 3, .duration = 1ms },
        { .id = rules.add( "d" ), .name = "d", .outcome = outcome::disabled },
    };

    CHECK(
        report( results, {} ) == "pass     error    p 1.000ms\n"
                                 "FAIL     error    f 1.000ms\n"
                                 "ERROR    error    e 1.000ms\n"
                                 "disabled error    d\n"
    );
}

TEST_CASE( "15 a result with every field shows all of them in the agreed order" )
{
    ids           rules;
    const rule_id id = rules.add( "inventory.balance" );
    const result  r {
         .id                = id,
         .name              = "inventory.balance",
         .category          = "stock",
         .outcome           = outcome::fail,
         .severity          = severity::critical,
         .sequence          = 7,
         .started_at        = at,
         .duration          = 12'345ns,
         .message           = "over limit",
         .context           = { { "used", "9" }, { "limit", "8" } },
         .exception         = "connection refused",
         .diagnostics       = "bins 4, 7 short",
         .diagnostics_error = "dump failed",
    };
    const std::vector<rule_status> snapshot = {
        { .id = id, .name = "inventory.balance", .failures = 2, .errors = 1, .failure_streak = 2 }
    };

    CHECK(
        report_one( r, snapshot ) == "FAIL     critical inventory.balance [stock] 0.012ms 2026-11-27T10:15:30.123Z\n"
                                     "    over limit {used=9, limit=8}\n"
                                     "    failures 3, streak 2\n"
                                     "    threw: connection refused\n"
                                     "    diagnostics: bins 4, 7 short\n"
                                     "    diagnostics error: dump failed\n"
    );
}

TEST_CASE( "15 a bare recorded pass is a single header line" )
{
    ids rules;

    CHECK( report_one( plain( rules.add( "a" ) ) ) == "pass     error    a 1.000ms\n" );
}

TEST_CASE( "15 names are padded to the longest name in the batch, and no line ends in a space" )
{
    ids                       rules;
    const std::vector<result> results = {
        { .id       = rules.add( "a" ),
          .name     = "a",
          .outcome  = outcome::pass,
          .severity = severity::info,
          .sequence = 1,
          .duration = 3us },
        { .id       = rules.add( "long.name" ),
          .name     = "long.name",
          .category = "net",
          .outcome  = outcome::fail,
          .severity = severity::warning,
          .sequence = 2,
          .duration = 1ms },
        { .id = rules.add( "mid" ), .name = "mid", .outcome = outcome::disabled, .severity = severity::error },
    };

    CHECK(
        report( results, {} ) == "pass     info     a         0.003ms\n"
                                 "FAIL     warning  long.name [net] 1.000ms\n"
                                 "disabled error    mid\n"
    );
}

TEST_CASE( "15 results are reported in the order given" )
{
    ids                       rules;
    const rule_id             a       = rules.add( "a" );
    const rule_id             b       = rules.add( "b" );
    const std::vector<result> results = { plain( b, "b" ), plain( a, "a" ), plain( b, "b" ) };

    CHECK(
        report( results, {} ) == "pass     error    b 1.000ms\n"
                                 "pass     error    a 1.000ms\n"
                                 "pass     error    b 1.000ms\n"
    );
}

TEST_CASE( "15 a disabled result shows no duration, timestamp or aggregates" )
{
    ids           rules;
    const rule_id id = rules.add( "a" );
    const result  r { .id = id, .name = "a", .category = "net", .outcome = outcome::disabled, .severity = severity::warning };
    const std::vector<rule_status> snapshot = { { .id = id, .name = "a", .failures = 4, .failure_streak = 4 } };

    CHECK( report_one( r, snapshot ) == "disabled warning  a [net]\n" );
}

TEST_CASE( "15 a recursion rejection shows its message but no duration, timestamp or aggregates" )
{
    ids                            rules;
    const rule_id                  id = rules.add( "a" );
    const result                   r { .id = id, .name = "a", .outcome = outcome::error, .message = "recursive evaluation" };
    const std::vector<rule_status> snapshot = { { .id = id, .name = "a", .failures = 1, .failure_streak = 1 } };

    CHECK(
        report_one( r, snapshot ) == "ERROR    error    a\n"
                                     "    recursive evaluation\n"
    );
}

TEST_CASE( "15 the message line holds the message, the context, or both" )
{
    ids           rules;
    const rule_id id = rules.add( "a" );

    result message_only  = plain( id );
    message_only.message = "over limit";
    CHECK(
        report_one( message_only ) == "pass     error    a 1.000ms\n"
                                      "    over limit\n"
    );

    result context_only  = plain( id );
    context_only.context = { { "k", "v" }, { "k", "w" } };
    CHECK(
        report_one( context_only ) == "pass     error    a 1.000ms\n"
                                      "    {k=v, k=w}\n"
    );

    result both  = plain( id );
    both.message = "over";
    both.context = { { "z", "" }, { "a", "x=y" } };
    CHECK(
        report_one( both ) == "pass     error    a 1.000ms\n"
                              "    over {z=, a=x=y}\n"
    );
}

TEST_CASE( "15 the failure count adds failures and errors, and the streak comes from the snapshot" )
{
    ids                            rules;
    const rule_id                  id       = rules.add( "a" );
    const std::vector<rule_status> snapshot = {
        { .id = id, .name = "a", .evaluations = 10, .passes = 5, .failures = 2, .errors = 3, .failure_streak = 4 }
    };

    CHECK(
        report_one( plain( id ), snapshot ) == "pass     error    a 1.000ms\n"
                                               "    failures 5, streak 4\n"
    );
}

TEST_CASE( "15 a rule that never failed shows zero failures" )
{
    ids                            rules;
    const rule_id                  id       = rules.add( "a" );
    const std::vector<rule_status> snapshot = { { .id = id, .name = "a", .evaluations = 1, .passes = 1 } };

    CHECK(
        report_one( plain( id ), snapshot ) == "pass     error    a 1.000ms\n"
                                               "    failures 0, streak 0\n"
    );
}

TEST_CASE( "15 aggregates are matched by id, not by name or position" )
{
    ids     rules;
    rule_id removed;
    {
        registration old = rules.reg.add( { .name = "a", .check = [] { return true; } } ).value();
        removed          = old.id();
    }
    const rule_id other = rules.add( "b" );
    const rule_id fresh = rules.add( "a" );
    REQUIRE( fresh != removed );

    const std::vector<rule_status> snapshot = {
        { .id = other, .name = "b", .failures = 9, .failure_streak = 9 },
        { .id = fresh, .name = "a", .failures = 1, .failure_streak = 1 },
    };

    CHECK( report_one( plain( removed ), snapshot ) == "pass     error    a 1.000ms\n" );
    CHECK(
        report_one( plain( fresh ), snapshot ) == "pass     error    a 1.000ms\n"
                                                  "    failures 1, streak 1\n"
    );
}

TEST_CASE( "15 durations are milliseconds to three decimals, truncated" )
{
    ids           rules;
    const rule_id id = rules.add( "a" );

    const std::pair<std::chrono::nanoseconds, std::string_view> cases[] = {
        { 0ns, "0.000ms" },
        { 999ns, "0.000ms" },
        { 1us, "0.001ms" },
        { 12'345ns, "0.012ms" },
        { 999'999ns, "0.999ms" },
        { 1ms, "1.000ms" },
        { 1'999'999ns, "1.999ms" },
        { 1'204ms, "1204.000ms" },
        { 90s + 5us, "90000.005ms" },
    };
    for( const auto& [duration, text] : cases )
    {
        CAPTURE( duration.count() );
        result r   = plain( id );
        r.duration = duration;
        CHECK( report_one( r ) == "pass     error    a " + std::string( text ) + "\n" );
    }
}

TEST_CASE( "15 timestamps are UTC to the millisecond, truncated" )
{
    ids           rules;
    const rule_id id = rules.add( "a" );

    const std::pair<system_clock::time_point, std::string_view> cases[] = {
        { utc( 1970, 1, 1 ), "1970-01-01T00:00:00.000Z" },
        { utc( 2000, 1, 1 ) + 1ms, "2000-01-01T00:00:00.001Z" },
        { utc( 2024, 2, 29 ) + 23h + 59min + 59s + 999'999us, "2024-02-29T23:59:59.999Z" },
        { at, "2026-11-27T10:15:30.123Z" },
        { utc( 1970, 1, 1 ) - 500ms, "1969-12-31T23:59:59.500Z" },
    };
    for( const auto& [when, text] : cases )
    {
        CAPTURE( text );
        result r     = plain( id );
        r.started_at = when;
        CHECK( report_one( r ) == "pass     error    a 1.000ms " + std::string( text ) + "\n" );
    }
}

TEST_CASE( "15 multi-line diagnostics are indented line by line" )
{
    ids           rules;
    const rule_id id = rules.add( "a" );

    const std::pair<std::string_view, std::string_view> cases[] = {
        { "one", "    diagnostics: one\n" },
        { "one\ntwo", "    diagnostics: one\n        two\n" },
        { "one\ntwo\n", "    diagnostics: one\n        two\n" },
        { "one\n\ntwo", "    diagnostics: one\n\n        two\n" },
        { "", "    diagnostics:\n" },
        { "\n", "    diagnostics:\n" },
    };
    for( const auto& [text, lines] : cases )
    {
        CAPTURE( text );
        result r      = plain( id );
        r.diagnostics = std::string( text );
        CHECK( report_one( r ) == "pass     error    a 1.000ms\n" + std::string( lines ) );
    }
}

TEST_CASE( "15 the exception and diagnostics lines appear independently" )
{
    ids           rules;
    const rule_id id = rules.add( "a" );

    result thrown    = plain( id );
    thrown.exception = "unknown exception";
    CHECK(
        report_one( thrown ) == "pass     error    a 1.000ms\n"
                                "    threw: unknown exception\n"
    );

    result broken            = plain( id );
    broken.diagnostics_error = "dump failed";
    CHECK(
        report_one( broken ) == "pass     error    a 1.000ms\n"
                                "    diagnostics error: dump failed\n"
    );
}

TEST_CASE( "15 an unknown outcome or severity is reported as unknown, padded like the rest" )
{
    ids    rules;
    result r   = plain( rules.add( "a" ) );
    r.outcome  = static_cast<outcome>( 77 );
    r.severity = static_cast<severity>( 9 );

    CHECK( report_one( r ) == "unknown  unknown  a 1.000ms\n" );
}

TEST_CASE( "15 a report of a real run_all, with clocks injected" )
{
    steady_clock::time_point       now    = steady_clock::time_point {} + 1h;
    const steady_clock::time_point origin = now;
    const system_clock::time_point base   = utc( 2026, 11, 27 ) + 10h + 15min + 30s;
    registry                       reg( registry_options {
                              .steady_now = [&now] { return now; },
                              .wall_now = [&] { return base + std::chrono::duration_cast<system_clock::duration>( now - origin ); },
    } );

    const registration disk = reg.add( {
                                           .name     = "disk.free",
                                           .category = "disk",
                                           .check =
                                               [&now]
                                           {
                                               now += 2ms;
                                               return true;
                                           },
                                       } )
                                  .value();
    const registration net = reg.add( {
                                          .name     = "net.latency",
                                          .category = "net",
                                          .severity = severity::warning,
                                          .check =
                                              [&now]
                                          {
                                              now += 1500us;
                                              return verdict::fail( "too slow", { { "p99_ms", "250" } } );
                                          },
                                          .diagnose =
                                              [&now]
                                          {
                                              now += 10ms;
                                              return std::string( "hop 1: 3ms\nhop 2: 240ms\n" );
                                          },
                                      } )
                                 .value();
    const registration off = reg.add( { .name = "off", .check = [] { return false; }, .enabled = false } ).value();

    const std::vector<result> results = reg.run_all();

    CHECK(
        report( results, reg.snapshot() ) == "pass     error    disk.free   [disk] 2.000ms 2026-11-27T10:15:30.000Z\n"
                                             "    failures 0, streak 0\n"
                                             "FAIL     warning  net.latency [net] 1.500ms 2026-11-27T10:15:30.002Z\n"
                                             "    too slow {p99_ms=250}\n"
                                             "    failures 1, streak 1\n"
                                             "    diagnostics: hop 1: 3ms\n"
                                             "        hop 2: 240ms\n"
    );
    CHECK( report_one( reg.run( off.id() ).value(), reg.snapshot() ) == "disabled error    off\n" );
}

#if defined( __cpp_exceptions )
TEST_CASE( "15 a check that threw shows the library message and the exception text" )
{
    steady_clock::time_point now = steady_clock::time_point {} + 1h;
    registry                 reg( registry_options { .steady_now = [&now] { return now; } } );
    const registration       handle = reg.add( {
                                                   .name     = "cache.ready",
                                                   .category = "cache",
                                                   .severity = severity::critical,
                                                   .check    = [&now]() -> verdict
                                             {
                                                 now += 250us;
                                                 throw std::runtime_error( "not warmed" );
                                             },
                                         } )
                                    .value();

    const result r = reg.run( handle.id() ).value();

    CHECK(
        report_one( r, reg.snapshot() ) == "ERROR    critical cache.ready [cache] 0.250ms\n"
                                           "    check threw an exception\n"
                                           "    failures 1, streak 1\n"
                                           "    threw: not warmed\n"
    );
}
#endif
