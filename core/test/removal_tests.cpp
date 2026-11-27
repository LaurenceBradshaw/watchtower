// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#include <watchtower/registry.h>
#include <watchtower/result.h>

#include <doctest/doctest.h>

#include <atomic>
#include <chrono>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace std::chrono_literals;

namespace
{

using watchtower::check_function;
using watchtower::errc;
using watchtower::outcome;
using watchtower::registration;
using watchtower::registry;
using watchtower::result;
using watchtower::rule;
using watchtower::rule_id;

rule make_rule( std::string name, check_function check, std::string category = {} )
{
    return { .name = std::move( name ), .category = std::move( category ), .check = std::move( check ) };
}

registration add_rule( registry& reg, rule definition )
{
    auto added = reg.add( std::move( definition ) );
    REQUIRE( added.has_value() );
    return std::move( added ).value();
}

result run_ok( registry& reg, rule_id id )
{
    auto ran = reg.run( id );
    REQUIRE( ran.has_value() );
    return std::move( ran ).value();
}

std::vector<std::string> names_of( const std::vector<result>& results )
{
    std::vector<std::string> names;
    for( const result& r : results )
    {
        names.push_back( r.name );
    }
    return names;
}

template <typename Predicate>
bool eventually( Predicate done )
{
    const auto deadline = std::chrono::steady_clock::now() + 10s;
    while( !done() )
    {
        if( std::chrono::steady_clock::now() > deadline )
        {
            return false;
        }
        std::this_thread::yield();
    }
    return true;
}

bool wait_for( const std::atomic<bool>& flag )
{
    return eventually( [&flag] { return flag.load(); } );
}

} // namespace

TEST_CASE( "17.3 a check may remove its own rule and its evaluation completes" )
{
    registry           reg;
    rule_id            self;
    bool               removed = false;
    const registration handle  = add_rule(
        reg,
        make_rule(
            "a",
            [&, kept = std::string( 64, 'k' )]
            {
                removed = reg.remove( self ).has_value();
                return kept == std::string( 64, 'k' );
            }
        )
    );
    self = handle.id();

    const result r = run_ok( reg, self );

    CHECK( removed );
    CHECK( r.outcome == outcome::pass );
    CHECK( r.id == self );
    CHECK( r.name == "a" );
    CHECK( r.sequence == 1 );
    CHECK_FALSE( reg.find( "a" ).has_value() );
    CHECK( reg.run( self ).error().code == errc::unknown_rule );
}

TEST_CASE( "17.3 a check may destroy its own registration" )
{
    registry                    reg;
    std::optional<registration> handle;
    handle.emplace( add_rule(
        reg,
        make_rule(
            "a",
            [&, kept = std::string( 64, 'k' )]
            {
                handle.reset();
                return kept.size() == 64;
            }
        )
    ) );
    const rule_id id = handle->id();

    CHECK( run_ok( reg, id ).outcome == outcome::pass );
    CHECK_FALSE( handle.has_value() );
    CHECK_FALSE( reg.find( "a" ).has_value() );
}

TEST_CASE( "17.3 once a check removes its own rule, running it again is unknown_rule, not recursion" )
{
    registry            reg;
    rule_id             self;
    std::optional<errc> inner_error;
    const registration  handle = add_rule(
        reg,
        make_rule(
            "a",
            [&]
            {
                static_cast<void>( reg.remove( self ) );
                const auto inner = reg.run( self );
                if( !inner.has_value() )
                {
                    inner_error = inner.error().code;
                }
                return true;
            }
        )
    );
    self = handle.id();

    static_cast<void>( run_ok( reg, self ) );

    CHECK( inner_error == std::optional<errc>( errc::unknown_rule ) );
}

TEST_CASE( "17.3 removing a rule in flight further up this thread's stack returns at once" )
{
    registry           reg;
    rule_id            outer_id;
    bool               removed = false;
    const registration inner   = add_rule(
        reg,
        make_rule(
            "inner",
            [&]
            {
                removed = reg.remove( outer_id ).has_value();
                return true;
            }
        )
    );
    const registration outer = add_rule(
        reg,
        make_rule(
            "outer",
            [&, kept = std::string( 64, 'k' )]
            {
                static_cast<void>( run_ok( reg, inner.id() ) );
                return kept.size() == 64;
            }
        )
    );
    outer_id = outer.id();

    const result r = run_ok( reg, outer_id );

    CHECK( removed );
    CHECK( r.outcome == outcome::pass );
    CHECK( r.name == "outer" );
    CHECK_FALSE( reg.find( "outer" ).has_value() );
    CHECK( reg.find( "inner" ).has_value() );
}

TEST_CASE( "17.3 a rule that reuses the slot of a rule removed mid-check is not treated as recursion" )
{
    registry                    reg;
    rule_id                     self;
    std::optional<registration> replacement;
    std::optional<result>       replacement_result;
    const registration          handle = add_rule(
        reg,
        make_rule(
            "a",
            [&]
            {
                static_cast<void>( reg.remove( self ) );
                replacement.emplace( add_rule( reg, make_rule( "b", [] { return true; } ) ) );
                replacement_result = run_ok( reg, replacement->id() );
                return true;
            }
        )
    );
    self = handle.id();

    CHECK( run_ok( reg, self ).outcome == outcome::pass );

    REQUIRE( replacement_result.has_value() );
    CHECK( replacement_result->outcome == outcome::pass );
    CHECK( replacement_result->message.empty() );
    CHECK( replacement_result->sequence == 1 );
}

TEST_CASE( "17.3 a check may remove a different rule that is not running" )
{
    registry           reg;
    int                b_calls = 0;
    const registration b       = add_rule(
        reg,
        make_rule(
            "b",
            [&]
            {
                ++b_calls;
                return true;
            }
        )
    );
    const registration a = add_rule( reg, make_rule( "a", [&] { return reg.remove( b.id() ).has_value(); } ) );

    CHECK( run_ok( reg, a.id() ).outcome == outcome::pass );
    CHECK_FALSE( reg.find( "b" ).has_value() );
    CHECK( b_calls == 0 );
}

TEST_CASE( "17.1 a rule removed by an earlier check in the same batch does not run" )
{
    registry                    reg;
    int                         c_calls = 0;
    std::optional<registration> c;
    const registration          a = add_rule(
        reg,
        make_rule(
            "a",
            [&]
            {
                c.reset();
                return true;
            },
            "net"
        )
    );
    const registration b = add_rule( reg, make_rule( "b", [] { return true; }, "net" ) );
    c.emplace( add_rule(
        reg,
        make_rule(
            "c",
            [&]
            {
                ++c_calls;
                return true;
            },
            "net"
        )
    ) );

    SUBCASE( "run_all" )
    {
        CHECK( names_of( reg.run_all() ) == std::vector<std::string> { "a", "b" } );
    }
    SUBCASE( "run_category" )
    {
        CHECK( names_of( reg.run_category( "net" ) ) == std::vector<std::string> { "a", "b" } );
    }
    CHECK( c_calls == 0 );
}

TEST_CASE( "17.1 a rule disabled by an earlier check in the same batch leaves no entry" )
{
    registry           reg;
    int                c_calls = 0;
    rule_id            c_id;
    const registration a = add_rule( reg, make_rule( "a", [&] { return reg.disable( c_id ).has_value(); } ) );
    const registration b = add_rule( reg, make_rule( "b", [] { return true; } ) );
    const registration c = add_rule(
        reg,
        make_rule(
            "c",
            [&]
            {
                ++c_calls;
                return true;
            }
        )
    );
    c_id = c.id();

    const std::vector<result> results = reg.run_all();

    CHECK( names_of( results ) == std::vector<std::string> { "a", "b" } );
    CHECK( c_calls == 0 );
}

TEST_CASE( "17.1 a check that adds many rules during a batch does not disturb it" )
{
    registry                  reg;
    std::vector<registration> added;
    int                       b_calls = 0;
    const registration        a       = add_rule(
        reg,
        make_rule(
            "a",
            [&]
            {
                for( int i = 0; i < 100; ++i )
                {
                    added.push_back( add_rule( reg, make_rule( "x" + std::to_string( i ), [] { return true; } ) ) );
                }
                return true;
            }
        )
    );
    const registration b = add_rule(
        reg,
        make_rule(
            "b",
            [&]
            {
                ++b_calls;
                return true;
            }
        )
    );

    const std::vector<result> results = reg.run_all();

    REQUIRE( results.size() >= 2 );
    CHECK( results[0].name == "a" );
    CHECK( results[1].name == "b" );
    CHECK( b_calls == 1 );
    CHECK( added.size() == 100 );
}

TEST_CASE( "17.1 a check that removes itself during a batch lets the rest run" )
{
    registry                    reg;
    std::optional<registration> a;
    a.emplace( add_rule(
        reg,
        make_rule(
            "a",
            [&]
            {
                a.reset();
                return true;
            }
        )
    ) );
    const registration b = add_rule( reg, make_rule( "b", [] { return true; } ) );
    const registration c = add_rule( reg, make_rule( "c", [] { return true; } ) );

    CHECK( names_of( reg.run_all() ) == std::vector<std::string> { "a", "b", "c" } );
    CHECK( names_of( reg.run_all() ) == std::vector<std::string> { "b", "c" } );
}

TEST_CASE( "17.1 a check that disables its own rule still completes its evaluation" )
{
    registry           reg;
    rule_id            self;
    const registration handle = add_rule( reg, make_rule( "a", [&] { return reg.disable( self ).has_value(); } ) );
    self                      = handle.id();

    const result first = run_ok( reg, self );
    CHECK( first.outcome == outcome::pass );
    CHECK( first.sequence == 1 );
    CHECK( run_ok( reg, self ).outcome == outcome::disabled );
}

TEST_CASE( "17.3 remove from another thread waits for a running evaluation to finish" )
{
    registry          reg;
    std::atomic<bool> entered { false };
    std::atomic<bool> release { false };
    std::atomic<bool> check_done { false };
    std::atomic<bool> remove_returned { false };
    bool              removed            = false;
    bool              check_done_by_then = false;

    const registration handle = add_rule(
        reg,
        make_rule(
            "a",
            [&, kept = std::string( 64, 'k' )]
            {
                entered = true;
                static_cast<void>( wait_for( release ) );
                const bool intact = kept == std::string( 64, 'k' );
                check_done        = true;
                return intact;
            }
        )
    );
    const rule_id id = handle.id();

    std::optional<result> ran;
    std::thread           runner( [&] { ran = reg.run( id ).value(); } );
    const bool            started = wait_for( entered );

    std::thread remover(
        [&]
        {
            removed            = reg.remove( id ).has_value();
            check_done_by_then = check_done.load();
            remove_returned    = true;
        }
    );
    const bool unlinked          = eventually( [&] { return !reg.find( "a" ).has_value(); } );
    const auto run_while_pending = reg.run( id );
    std::this_thread::sleep_for( 20ms );
    const bool returned_early = remove_returned.load();

    release = true;
    runner.join();
    remover.join();

    CHECK( started );
    CHECK( unlinked );
    REQUIRE_FALSE( run_while_pending.has_value() );
    CHECK( run_while_pending.error().code == errc::unknown_rule );
    CHECK_FALSE( returned_early );
    CHECK( removed );
    CHECK( check_done_by_then );
    REQUIRE( ran.has_value() );
    CHECK( ran->outcome == outcome::pass );
    CHECK( ran->name == "a" );
    CHECK( ran->sequence == 1 );
}

TEST_CASE( "17.3 a waiting remove does not hold the registry lock" )
{
    registry          reg;
    std::atomic<bool> entered { false };
    std::atomic<bool> release { false };
    std::atomic<bool> others_done { false };

    const registration busy = add_rule(
        reg,
        make_rule(
            "busy",
            [&]
            {
                entered = true;
                static_cast<void>( wait_for( release ) );
                return true;
            }
        )
    );
    const registration other = add_rule( reg, make_rule( "other", [] { return true; } ) );
    const rule_id      id    = busy.id();

    std::thread runner( [&] { static_cast<void>( reg.run( id ) ); } );
    const bool  started = wait_for( entered );
    std::thread remover( [&] { static_cast<void>( reg.remove( id ) ); } );
    const bool  unlinked = eventually( [&] { return !reg.find( "busy" ).has_value(); } );

    bool        other_passed = false;
    bool        added        = false;
    std::thread worker(
        [&]
        {
            other_passed = reg.run( other.id() ).value().outcome == outcome::pass;
            auto extra   = reg.add( make_rule( "extra", [] { return true; } ) );
            added        = extra.has_value();
            others_done  = true;
        }
    );
    const bool proceeded = wait_for( others_done );

    release = true;
    runner.join();
    remover.join();
    worker.join();

    CHECK( started );
    CHECK( unlinked );
    CHECK( proceeded );
    CHECK( other_passed );
    CHECK( added );
}

TEST_CASE( "17.3 destroying a registration on another thread waits like remove" )
{
    registry          reg;
    std::atomic<bool> entered { false };
    std::atomic<bool> release { false };
    std::atomic<bool> check_done { false };
    bool              check_done_by_then = false;

    std::optional<registration> handle;
    handle.emplace( add_rule(
        reg,
        make_rule(
            "a",
            [&]
            {
                entered = true;
                static_cast<void>( wait_for( release ) );
                check_done = true;
                return true;
            }
        )
    ) );
    const rule_id id = handle->id();

    std::thread runner( [&] { static_cast<void>( reg.run( id ) ); } );
    const bool  started = wait_for( entered );
    std::thread destroyer(
        [&]
        {
            handle.reset();
            check_done_by_then = check_done.load();
        }
    );
    std::this_thread::sleep_for( 20ms );

    release = true;
    runner.join();
    destroyer.join();

    CHECK( started );
    CHECK( check_done_by_then );
    CHECK_FALSE( reg.find( "a" ).has_value() );
}

TEST_CASE( "17.3 a rule's captures are destroyed before remove returns on another thread" )
{
    struct tracked
    {
        std::atomic<bool>* destroyed;

        explicit tracked( std::atomic<bool>& flag )
            : destroyed( &flag )
        {
        }
        tracked( const tracked& )            = delete;
        tracked& operator=( const tracked& ) = delete;
        ~tracked()
        {
            *destroyed = true;
        }
    };

    for( int attempt = 0; attempt < 50; ++attempt )
    {
        registry          reg;
        std::atomic<bool> entered { false };
        std::atomic<bool> release { false };
        std::atomic<bool> destroyed { false };
        bool              destroyed_by_then = false;

        auto capture = std::make_shared<tracked>( destroyed );
        auto added   = reg.add( make_rule(
            "a",
            [&, capture]
            {
                entered = true;
                static_cast<void>( wait_for( release ) );
                return true;
            }
        ) );
        capture.reset();
        REQUIRE( added.has_value() );
        const rule_id id = std::move( added ).value().release();

        std::thread runner( [&] { static_cast<void>( reg.run( id ) ); } );
        const bool  started = wait_for( entered );
        std::thread remover(
            [&]
            {
                static_cast<void>( reg.remove( id ) );
                destroyed_by_then = destroyed.load();
            }
        );
        std::this_thread::sleep_for( 1ms );
        release = true;
        runner.join();
        remover.join();

        CHECK( started );
        CHECK( destroyed_by_then );
    }
}
