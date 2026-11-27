// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#include <watchtower/registry.h>
#include <watchtower/result.h>

#include <doctest/doctest.h>

#include <chrono>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace std::chrono_literals;

namespace
{

using std::chrono::steady_clock;
using std::chrono::system_clock;
using watchtower::check_function;
using watchtower::outcome;
using watchtower::registration;
using watchtower::registry;
using watchtower::registry_options;
using watchtower::result;
using watchtower::rule;
using watchtower::rule_id;
using watchtower::severity;
using watchtower::verdict;

rule make_rule( std::string name, std::string category, check_function check )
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

bool is_rejection( const result& r )
{
    return r.outcome == outcome::error && r.message == "recursive evaluation" && r.sequence == 0 && r.duration == 0ns &&
           !r.started_at.has_value() && !r.exception.has_value();
}

} // namespace

TEST_CASE( "12.3 a rule that runs itself gets an unrecorded recursion rejection" )
{
    system_clock::time_point wall = system_clock::time_point {} + 1h;
    steady_clock::time_point now  = steady_clock::time_point {};
    registry                 reg( registry_options {
                        .steady_now = [&now] { return now; },
                        .wall_now   = [&wall] { return wall; },
    } );
    int                      calls = 0;
    rule_id                  self;
    std::optional<result>    inner;
    const registration       handle = add_rule(
        reg,
        { .name     = "a",
                .category = "net",
                .severity = severity::warning,
                .check =
                    [&]
                {
              ++calls;
              now += 1ms;
              inner = run_ok( reg, self );
              now += 1ms;
              return true;
          } }
    );
    self = handle.id();

    const result outer = run_ok( reg, self );

    CHECK( calls == 1 );
    REQUIRE( inner.has_value() );
    CHECK( is_rejection( *inner ) );
    CHECK( inner->id == self );
    CHECK( inner->name == "a" );
    CHECK( inner->category == "net" );
    CHECK( inner->severity == severity::warning );

    CHECK( outer.outcome == outcome::pass );
    CHECK( outer.sequence == 1 );
    CHECK( outer.duration == 2ms );
    CHECK( outer.started_at.has_value() );
}

TEST_CASE( "12.3 a rejection does not consume a sequence number" )
{
    registry           reg;
    rule_id            self;
    const registration handle = add_rule(
        reg,
        make_rule(
            "a",
            {},
            [&]
            {
                static_cast<void>( run_ok( reg, self ) );
                return true;
            }
        )
    );
    self = handle.id();

    CHECK( run_ok( reg, self ).sequence == 1 );
    CHECK( run_ok( reg, self ).sequence == 2 );
}

TEST_CASE( "12.3 a rule may run a different rule from inside its check" )
{
    registry              reg;
    int                   b_calls = 0;
    std::optional<result> inner;
    const registration    b = add_rule(
        reg,
        make_rule(
            "b",
            {},
            [&]
            {
                ++b_calls;
                return false;
            }
        )
    );
    const registration a = add_rule(
        reg,
        make_rule(
            "a",
            {},
            [&]
            {
                inner = run_ok( reg, b.id() );
                return true;
            }
        )
    );

    const result outer = run_ok( reg, a.id() );

    CHECK( b_calls == 1 );
    REQUIRE( inner.has_value() );
    CHECK( inner->outcome == outcome::fail );
    CHECK( inner->sequence == 1 );
    CHECK( outer.outcome == outcome::pass );
    CHECK( outer.sequence == 2 );
}

TEST_CASE( "12.3 an indirect cycle is rejected where it closes" )
{
    registry              reg;
    rule_id               a_id;
    rule_id               b_id;
    int                   a_calls = 0;
    int                   b_calls = 0;
    std::optional<result> a_from_b;
    std::optional<result> b_from_a;
    const registration    a = add_rule(
        reg,
        make_rule(
            "a",
            {},
            [&]
            {
                ++a_calls;
                b_from_a = run_ok( reg, b_id );
                return true;
            }
        )
    );
    const registration b = add_rule(
        reg,
        make_rule(
            "b",
            {},
            [&]
            {
                ++b_calls;
                a_from_b = run_ok( reg, a_id );
                return true;
            }
        )
    );
    a_id = a.id();
    b_id = b.id();

    const result outer = run_ok( reg, a_id );

    CHECK( a_calls == 1 );
    CHECK( b_calls == 1 );
    REQUIRE( a_from_b.has_value() );
    CHECK( is_rejection( *a_from_b ) );
    CHECK( a_from_b->name == "a" );
    REQUIRE( b_from_a.has_value() );
    CHECK( b_from_a->outcome == outcome::pass );
    CHECK( b_from_a->sequence == 1 );
    CHECK( outer.sequence == 2 );
}

TEST_CASE( "12.3 a deep cycle is rejected only at the repeated rule" )
{
    registry                  reg;
    std::vector<rule_id>      ids( 4 );
    std::vector<int>          calls( 4, 0 );
    std::vector<result>       seen;
    std::vector<registration> handles;
    for( std::size_t i = 0; i < 4; ++i )
    {
        handles.push_back( add_rule(
            reg,
            make_rule(
                "r" + std::to_string( i ),
                {},
                [&, i]
                {
                    ++calls[i];
                    seen.push_back( run_ok( reg, ids[( i + 1 ) % 4] ) );
                    return true;
                }
            )
        ) );
        ids[i] = handles.back().id();
    }

    const result outer = run_ok( reg, ids[0] );

    CHECK( calls == std::vector<int> { 1, 1, 1, 1 } );
    REQUIRE( seen.size() == 4 );
    CHECK( is_rejection( seen[0] ) );
    CHECK( seen[0].name == "r0" );
    CHECK( seen[1].name == "r3" );
    CHECK( seen[1].sequence == 1 );
    CHECK( seen[2].name == "r2" );
    CHECK( seen[2].sequence == 2 );
    CHECK( seen[3].name == "r1" );
    CHECK( seen[3].sequence == 3 );
    CHECK( outer.sequence == 4 );
}

TEST_CASE( "12.3 a rule is no longer in flight once its run returns" )
{
    registry           reg;
    int                calls  = 0;
    const registration handle = add_rule(
        reg,
        make_rule(
            "a",
            {},
            [&]
            {
                ++calls;
                return true;
            }
        )
    );

    CHECK( run_ok( reg, handle.id() ).sequence == 1 );
    const result again = run_ok( reg, handle.id() );

    CHECK_FALSE( is_rejection( again ) );
    CHECK( again.sequence == 2 );
    CHECK( calls == 2 );
}

TEST_CASE( "12.3 after a rejection the rule can be run normally" )
{
    registry           reg;
    rule_id            self;
    bool               recurse = true;
    int                calls   = 0;
    const registration handle  = add_rule(
        reg,
        make_rule(
            "a",
            {},
            [&]
            {
                ++calls;
                if( recurse )
                {
                    static_cast<void>( run_ok( reg, self ) );
                }
                return true;
            }
        )
    );
    self = handle.id();

    static_cast<void>( run_ok( reg, self ) );
    recurse            = false;
    const result again = run_ok( reg, self );

    CHECK( again.outcome == outcome::pass );
    CHECK( again.sequence == 2 );
    CHECK( calls == 2 );
}

TEST_CASE( "12.3 an outer rule stays in flight after its inner rule finishes" )
{
    registry              reg;
    rule_id               a_id;
    std::optional<result> a_after_b;
    const registration    b = add_rule( reg, make_rule( "b", {}, [] { return true; } ) );
    const registration    a = add_rule(
        reg,
        make_rule(
            "a",
            {},
            [&]
            {
                static_cast<void>( run_ok( reg, b.id() ) );
                a_after_b = run_ok( reg, a_id );
                return true;
            }
        )
    );
    a_id = a.id();

    static_cast<void>( run_ok( reg, a_id ) );

    REQUIRE( a_after_b.has_value() );
    CHECK( is_rejection( *a_after_b ) );
}

TEST_CASE( "12.1 a rule disabled during its own check is reported as disabled, not recursive" )
{
    registry              reg;
    rule_id               self;
    std::optional<result> inner;
    const registration    handle = add_rule(
        reg,
        make_rule(
            "a",
            {},
            [&]
            {
                REQUIRE( reg.disable( self ).has_value() );
                inner = run_ok( reg, self );
                return true;
            }
        )
    );
    self = handle.id();

    const result outer = run_ok( reg, self );

    REQUIRE( inner.has_value() );
    CHECK( inner->outcome == outcome::disabled );
    CHECK( outer.outcome == outcome::pass );
}

TEST_CASE( "12.3 run_category on the caller's own category rejects only the caller" )
{
    registry                           reg;
    int                                b_calls = 0;
    std::optional<std::vector<result>> inner;
    const registration                 a = add_rule(
        reg,
        make_rule(
            "a",
            "net",
            [&]
            {
                inner = reg.run_category( "net" );
                return true;
            }
        )
    );
    const registration b = add_rule(
        reg,
        make_rule(
            "b",
            "net",
            [&]
            {
                ++b_calls;
                return true;
            }
        )
    );
    const registration c = add_rule( reg, make_rule( "c", "other", [] { return true; } ) );

    const result outer = run_ok( reg, a.id() );

    REQUIRE( inner.has_value() );
    CHECK( names_of( *inner ) == std::vector<std::string> { "a", "b" } );
    REQUIRE( inner->size() == 2 );
    CHECK( is_rejection( ( *inner )[0] ) );
    CHECK( ( *inner )[0].id == a.id() );
    CHECK( ( *inner )[1].outcome == outcome::pass );
    CHECK( ( *inner )[1].sequence == 1 );
    CHECK( b_calls == 1 );
    CHECK( outer.sequence == 2 );
}

TEST_CASE( "12.3 a batch run from inside a check rejects every rule in flight" )
{
    registry                           reg;
    std::optional<std::vector<result>> inner;
    rule_id                            a_id;
    const registration                 b = add_rule(
        reg,
        make_rule(
            "b",
            {},
            [&]
            {
                inner = reg.run_all();
                return true;
            }
        )
    );
    const registration a = add_rule(
        reg,
        make_rule(
            "a",
            {},
            [&]
            {
                static_cast<void>( run_ok( reg, b.id() ) );
                return true;
            }
        )
    );
    const registration c = add_rule( reg, make_rule( "c", {}, [] { return true; } ) );
    a_id                 = a.id();

    static_cast<void>( run_ok( reg, a_id ) );

    REQUIRE( inner.has_value() );
    CHECK( names_of( *inner ) == std::vector<std::string> { "b", "a", "c" } );
    REQUIRE( inner->size() == 3 );
    CHECK( is_rejection( ( *inner )[0] ) );
    CHECK( is_rejection( ( *inner )[1] ) );
    CHECK( ( *inner )[2].outcome == outcome::pass );
    CHECK( ( *inner )[2].sequence == 1 );
}

TEST_CASE( "12.3 rules in different registries are tracked separately" )
{
    registry              first_reg;
    registry              second_reg;
    std::optional<result> other;
    rule_id               second_id;
    const registration    second = add_rule( second_reg, make_rule( "a", {}, [] { return true; } ) );
    const registration    first  = add_rule(
        first_reg,
        make_rule(
            "a",
            {},
            [&]
            {
                other = run_ok( second_reg, second_id );
                return true;
            }
        )
    );
    second_id = second.id();
    REQUIRE( first.id() == second.id() );

    static_cast<void>( run_ok( first_reg, first.id() ) );

    REQUIRE( other.has_value() );
    CHECK( other->outcome == outcome::pass );
    CHECK( other->sequence == 1 );
}

TEST_CASE( "17.2 the same rule run on another thread is not recursion" )
{
    registry              reg;
    rule_id               self;
    int                   calls = 0;
    std::optional<result> from_thread;
    const registration    handle = add_rule(
        reg,
        make_rule(
            "a",
            {},
            [&]
            {
                ++calls;
                if( calls == 1 )
                {
                    std::thread worker( [&] { from_thread = reg.run( self ).value(); } );
                    worker.join();
                }
                return true;
            }
        )
    );
    self = handle.id();

    const result outer = run_ok( reg, self );

    CHECK( calls == 2 );
    REQUIRE( from_thread.has_value() );
    CHECK( from_thread->outcome == outcome::pass );
    CHECK( from_thread->sequence == 1 );
    CHECK( outer.sequence == 2 );
}

#if defined( __cpp_exceptions )

TEST_CASE( "12.3 a check that throws is no longer in flight afterwards" )
{
    registry           reg;
    rule_id            self;
    bool               should_throw = true;
    const registration handle       = add_rule(
        reg,
        make_rule(
            "a",
            {},
            [&]() -> verdict
            {
                if( should_throw )
                {
                    throw std::runtime_error( "boom" );
                }
                return true;
            }
        )
    );
    self = handle.id();

    CHECK( run_ok( reg, self ).outcome == outcome::error );
    should_throw       = false;
    const result again = run_ok( reg, self );

    CHECK_FALSE( is_rejection( again ) );
    CHECK( again.outcome == outcome::pass );
}

TEST_CASE( "12.3 a check that throws after a nested run leaves nothing in flight" )
{
    registry           reg;
    rule_id            a_id;
    bool               should_throw = true;
    const registration b            = add_rule( reg, make_rule( "b", {}, [] { return true; } ) );
    const registration a            = add_rule(
        reg,
        make_rule(
            "a",
            {},
            [&]() -> verdict
            {
                static_cast<void>( run_ok( reg, b.id() ) );
                if( should_throw )
                {
                    throw std::runtime_error( "after nested" );
                }
                return true;
            }
        )
    );
    a_id = a.id();

    CHECK( run_ok( reg, a_id ).exception == std::optional<std::string>( "after nested" ) );
    should_throw = false;

    CHECK( run_ok( reg, a_id ).outcome == outcome::pass );
    CHECK( run_ok( reg, b.id() ).outcome == outcome::pass );
}

#endif
