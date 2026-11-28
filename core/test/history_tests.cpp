// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#include <watchtower/registry.h>

#include <doctest/doctest.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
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
using std::chrono::system_clock;
using watchtower::check_function;
using watchtower::errc;
using watchtower::outcome;
using watchtower::registration;
using watchtower::registry;
using watchtower::registry_options;
using watchtower::result;
using watchtower::rule;
using watchtower::rule_id;
using watchtower::verdict;

constexpr std::size_t capacity = 32; // the default history_capacity

rule make_rule( std::string name, check_function check = [] { return true; }, std::string category = {} )
{
    return { .name = std::move( name ), .category = std::move( category ), .check = std::move( check ) };
}

registration add_rule( registry& reg, rule definition )
{
    auto added = reg.add( std::move( definition ) );
    REQUIRE( added.has_value() );
    return std::move( added ).value();
}

result run( registry& reg, rule_id id )
{
    auto ran = reg.run( id );
    REQUIRE( ran.has_value() );
    return std::move( ran ).value();
}

std::vector<result> history_of( const registry& reg, rule_id id )
{
    auto got = reg.history( id );
    REQUIRE( got.has_value() );
    return std::move( got ).value();
}

std::vector<std::uint64_t> sequences_of( const std::vector<result>& results )
{
    std::vector<std::uint64_t> sequences;
    for( const result& r : results )
    {
        sequences.push_back( r.sequence );
    }
    return sequences;
}

bool contains( std::string_view text, std::string_view part )
{
    return text.find( part ) != std::string_view::npos;
}

void check_same( const result& got, const result& want )
{
    CHECK( got.id == want.id );
    CHECK( got.name == want.name );
    CHECK( got.category == want.category );
    CHECK( got.outcome == want.outcome );
    CHECK( got.severity == want.severity );
    CHECK( got.sequence == want.sequence );
    CHECK( got.started_at == want.started_at );
    CHECK( got.duration == want.duration );
    CHECK( got.message == want.message );
    CHECK( got.context == want.context );
    CHECK( got.exception == want.exception );
    CHECK( got.diagnostics == want.diagnostics );
    CHECK( got.diagnostics_error == want.diagnostics_error );
}

// A check whose outcome and duration the test sets before each run.
struct scripted
{
    steady_clock::time_point now = steady_clock::time_point {} + 1h;
    verdict                  next;
    std::chrono::nanoseconds takes = 1ms;

    check_function check()
    {
        return [this]
        {
            now += takes;
            return next;
        };
    }

    registry_options clocks()
    {
        return {
            .steady_now = [this] { return now; },
            .wall_now =
                [this] {
                    return system_clock::time_point {} +
                           std::chrono::duration_cast<system_clock::duration>( now.time_since_epoch() );
                }
        };
    }
};

} // namespace

TEST_CASE( "14 history has the documented signature" )
{
    static_assert( std::is_same_v<
                   decltype( std::declval<const registry&>().history( rule_id {} ) ),
                   watchtower::expected<std::vector<result>>> );
}

TEST_CASE( "14 a rule that has never run has an empty history" )
{
    registry           reg;
    const registration handle = add_rule( reg, make_rule( "a" ) );

    CHECK( history_of( reg, handle.id() ).empty() );
}

TEST_CASE( "14 history of an unknown id returns unknown_rule naming history" )
{
    registry reg;
    rule_id  removed;
    {
        const registration old = add_rule( reg, make_rule( "old" ) );
        removed                = old.id();
        run( reg, removed );
    }
    const registration reused = add_rule( reg, make_rule( "new" ) );
    run( reg, reused.id() );

    for( const rule_id id : { rule_id {}, removed } )
    {
        const auto got = reg.history( id );
        REQUIRE_FALSE( got.has_value() );
        CHECK( got.error().code == errc::unknown_rule );
        CHECK( contains( got.error().message, "history" ) );
    }
}

TEST_CASE( "14 history holds each recorded result, oldest first, equal to what run returned" )
{
    scripted           script;
    registry           reg( script.clocks() );
    const registration handle = add_rule( reg, make_rule( "a", script.check(), "net" ) );

    std::vector<result> returned;
    script.next = verdict::pass();
    returned.push_back( run( reg, handle.id() ) );
    script.next  = verdict::fail( "over limit", { { "used", "9" }, { "limit", "8" } } );
    script.takes = 3ms;
    returned.push_back( run( reg, handle.id() ) );
    script.next = verdict::error( "state unavailable" );
    returned.push_back( run( reg, handle.id() ) );

    const std::vector<result> got = history_of( reg, handle.id() );
    REQUIRE( got.size() == returned.size() );
    for( std::size_t i = 0; i < got.size(); ++i )
    {
        CAPTURE( i );
        check_same( got[i], returned[i] );
    }
    CHECK( got[1].started_at.has_value() );
    CHECK( got[1].duration == 3ms );
}

TEST_CASE( "14 history never holds more than 32 results" )
{
    registry           reg;
    const registration handle = add_rule( reg, make_rule( "a" ) );

    for( std::size_t n = 1; n <= 3 * capacity; ++n )
    {
        run( reg, handle.id() );
        CAPTURE( n );
        REQUIRE( history_of( reg, handle.id() ).size() == std::min( n, capacity ) );
    }
}

TEST_CASE( "14 a full history keeps the newest 32 results, oldest first" )
{
    // exactly full, just wrapped, part way round, two turns, and three turns plus a partial one
    for( const std::size_t runs : { capacity, capacity + 1, capacity + 7, 2 * capacity, 3 * capacity + 5 } )
    {
        CAPTURE( runs );
        registry                   fresh;
        const registration         r = add_rule( fresh, make_rule( "a" ) );
        std::vector<std::uint64_t> returned;
        for( std::size_t i = 0; i < runs; ++i )
        {
            returned.push_back( run( fresh, r.id() ).sequence );
        }
        const std::vector<std::uint64_t> want( returned.end() - static_cast<std::ptrdiff_t>( capacity ), returned.end() );
        CHECK( sequences_of( history_of( fresh, r.id() ) ) == want );
    }
}

TEST_CASE( "14 history keeps the full content of results that were overwritten in the ring" )
{
    scripted           script;
    registry           reg( script.clocks() );
    const registration handle = add_rule( reg, make_rule( "a", script.check() ) );

    std::vector<result> returned;
    for( std::size_t i = 0; i < capacity + 5; ++i )
    {
        script.next =
            i % 2 == 0 ? verdict::fail( "fail " + std::to_string( i ), { { "i", std::to_string( i ) } } ) : verdict::pass();
        script.takes = std::chrono::milliseconds( i + 1 );
        returned.push_back( run( reg, handle.id() ) );
    }

    const std::vector<result> got = history_of( reg, handle.id() );
    REQUIRE( got.size() == capacity );
    for( std::size_t i = 0; i < capacity; ++i )
    {
        CAPTURE( i );
        check_same( got[i], returned[i + 5] );
    }
}

TEST_CASE( "14 history stores invalid outcomes as the error results run returned" )
{
    registry           reg;
    const registration handle = add_rule(
        reg,
        make_rule(
            "a",
            []
            {
                verdict v = verdict::pass();
                v.outcome = static_cast<outcome>( 77 );
                return v;
            }
        )
    );

    const result returned = run( reg, handle.id() );
    const auto   got      = history_of( reg, handle.id() );

    REQUIRE( got.size() == 1 );
    CHECK( got[0].outcome == outcome::error );
    check_same( got[0], returned );
}

#if defined( __cpp_exceptions )
TEST_CASE( "14 history stores the exception text of a check that threw" )
{
    registry           reg;
    bool               standard = true;
    const registration handle   = add_rule(
        reg,
        make_rule(
            "a",
            [&]() -> verdict
            {
                if( standard )
                {
                    throw std::runtime_error( "connection refused" );
                }
                throw 7;
            }
        )
    );

    const result first  = run( reg, handle.id() );
    standard            = false;
    const result second = run( reg, handle.id() );

    const auto got = history_of( reg, handle.id() );
    REQUIRE( got.size() == 2 );
    CHECK( got[0].exception == "connection refused" );
    CHECK( got[1].exception == "unknown exception" );
    check_same( got[0], first );
    check_same( got[1], second );
}
#endif

TEST_CASE( "14 disabled runs are not stored in history" )
{
    registry           reg;
    const registration handle = add_rule( reg, make_rule( "a" ) );
    const result       first  = run( reg, handle.id() );

    REQUIRE( reg.disable( handle.id() ).has_value() );
    CHECK( run( reg, handle.id() ).outcome == outcome::disabled );
    static_cast<void>( reg.run_all() );
    static_cast<void>( reg.run_category( "" ) );

    const auto got = history_of( reg, handle.id() );
    REQUIRE( got.size() == 1 );
    CHECK( got[0].sequence == first.sequence );
}

TEST_CASE( "14 recursion rejections are not stored in history" )
{
    registry           reg;
    rule_id            self;
    std::uint64_t      rejected_sequence = 99;
    const registration handle            = add_rule(
        reg,
        make_rule(
            "a",
            [&]
            {
                rejected_sequence = reg.run( self ).value().sequence;
                return true;
            }
        )
    );
    self = handle.id();

    run( reg, self );
    run( reg, self );

    const auto got = history_of( reg, self );
    CHECK( rejected_sequence == 0 );
    REQUIRE( got.size() == 2 );
    CHECK( got[0].outcome == outcome::pass );
    CHECK( got[1].outcome == outcome::pass );
}

TEST_CASE( "14 enable and disable keep history" )
{
    registry           reg;
    const registration handle = add_rule( reg, make_rule( "a" ) );
    run( reg, handle.id() );
    run( reg, handle.id() );

    REQUIRE( reg.disable( handle.id() ).has_value() );
    CHECK( history_of( reg, handle.id() ).size() == 2 );
    REQUIRE( reg.enable( handle.id() ).has_value() );
    run( reg, handle.id() );
    CHECK( history_of( reg, handle.id() ).size() == 3 );
}

TEST_CASE( "14 history is kept per rule, and sequence numbers interleave across rules" )
{
    registry           reg;
    const registration a = add_rule( reg, make_rule( "a" ) );
    const registration b = add_rule( reg, make_rule( "b", [] { return false; } ) );

    std::vector<std::uint64_t> want_a;
    std::vector<std::uint64_t> want_b;
    for( int i = 0; i < 5; ++i )
    {
        want_a.push_back( run( reg, a.id() ).sequence );
        want_b.push_back( run( reg, b.id() ).sequence );
        want_b.push_back( run( reg, b.id() ).sequence );
    }

    const auto got_a = history_of( reg, a.id() );
    const auto got_b = history_of( reg, b.id() );
    CHECK( sequences_of( got_a ) == want_a );
    CHECK( sequences_of( got_b ) == want_b );
    for( const result& r : got_a )
    {
        CHECK( r.name == "a" );
    }
    for( const result& r : got_b )
    {
        CHECK( r.name == "b" );
    }
}

TEST_CASE( "14 a busy rule does not evict another rule's history" )
{
    registry           reg;
    const registration quiet = add_rule( reg, make_rule( "quiet" ) );
    const registration busy  = add_rule( reg, make_rule( "busy" ) );
    const result       once  = run( reg, quiet.id() );

    for( std::size_t i = 0; i < 3 * capacity; ++i )
    {
        run( reg, busy.id() );
    }

    const auto got = history_of( reg, quiet.id() );
    REQUIRE( got.size() == 1 );
    CHECK( got[0].sequence == once.sequence );
}

TEST_CASE( "14 batch runs append to the history of each rule they evaluate" )
{
    registry           reg;
    const registration a = add_rule( reg, make_rule( "a", [] { return true; }, "net" ) );
    const registration b = add_rule( reg, make_rule( "b", [] { return false; }, "disk" ) );

    const std::vector<result> all = reg.run_all();
    const std::vector<result> net = reg.run_category( "net" );

    REQUIRE( all.size() == 2 );
    REQUIRE( net.size() == 1 );
    const auto got_a = history_of( reg, a.id() );
    const auto got_b = history_of( reg, b.id() );
    REQUIRE( got_a.size() == 2 );
    REQUIRE( got_b.size() == 1 );
    check_same( got_a[0], all[0] );
    check_same( got_a[1], net[0] );
    check_same( got_b[0], all[1] );
}

TEST_CASE( "14 a rule reusing a removed rule's slot starts with an empty history" )
{
    registry reg;
    rule_id  old_id;
    {
        const registration old = add_rule( reg, make_rule( "old" ) );
        old_id                 = old.id();
        run( reg, old_id );
        run( reg, old_id );
    }

    const registration fresh = add_rule( reg, make_rule( "fresh" ) );

    REQUIRE( fresh.id() != old_id );
    CHECK( history_of( reg, fresh.id() ).empty() );
    run( reg, fresh.id() );
    const auto got = history_of( reg, fresh.id() );
    REQUIRE( got.size() == 1 );
    CHECK( got[0].name == "fresh" );
}

TEST_CASE( "14 history and aggregates agree" )
{
    registry           reg;
    int                calls  = 0;
    const registration handle = add_rule( reg, make_rule( "a", [&] { return ++calls % 3 != 0; } ) );

    for( std::size_t i = 0; i < capacity + 10; ++i )
    {
        run( reg, handle.id() );
    }

    const auto got    = history_of( reg, handle.id() );
    const auto status = reg.snapshot().at( 0 );
    REQUIRE( got.size() == std::min<std::size_t>( status.evaluations, capacity ) );
    CHECK( got.back().outcome == status.last_outcome );
}

TEST_CASE( "17.1 history is a copy that later runs do not change" )
{
    registry           reg;
    const registration handle = add_rule( reg, make_rule( "a" ) );
    const result       first  = run( reg, handle.id() );

    const std::vector<result> taken = history_of( reg, handle.id() );
    for( std::size_t i = 0; i < capacity + 1; ++i )
    {
        run( reg, handle.id() );
    }

    REQUIRE( taken.size() == 1 );
    check_same( taken[0], first );
}

TEST_CASE( "17.1 a check may read its own history, which does not yet include the current evaluation" )
{
    registry                   reg;
    rule_id                    self;
    std::vector<std::uint64_t> seen;
    const registration         handle = add_rule(
        reg,
        make_rule(
            "a",
            [&]
            {
                seen = sequences_of( reg.history( self ).value() );
                return true;
            }
        )
    );
    self = handle.id();

    const result first = run( reg, self );
    CHECK( seen.empty() );

    const result second = run( reg, self );
    CHECK( seen == std::vector<std::uint64_t> { first.sequence } );
    CHECK( sequences_of( history_of( reg, self ) ) == std::vector<std::uint64_t> { first.sequence, second.sequence } );
}

TEST_CASE( "17.1 a rule disabled during its own evaluation still stores it in history" )
{
    registry           reg;
    rule_id            self;
    const registration handle = add_rule( reg, make_rule( "a", [&] { return reg.disable( self ).has_value(); } ) );
    self                      = handle.id();

    const result returned = run( reg, self );

    const auto got = history_of( reg, self );
    REQUIRE( got.size() == 1 );
    check_same( got[0], returned );
}

TEST_CASE( "17.3 history of a rule removed during its own evaluation is unknown afterwards" )
{
    registry                    reg;
    std::optional<registration> handle;
    handle.emplace( add_rule(
        reg,
        make_rule(
            "a",
            [&]
            {
                handle.reset();
                return true;
            }
        )
    ) );
    const rule_id id = handle->id();

    run( reg, id );

    const auto got = reg.history( id );
    REQUIRE_FALSE( got.has_value() );
    CHECK( got.error().code == errc::unknown_rule );
}
