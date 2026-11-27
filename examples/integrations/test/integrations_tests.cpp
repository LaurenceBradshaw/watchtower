// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#include "json_lines.h"
#include "threshold.h"

#include <watchtower/json.h>
#include <watchtower/registry.h>

#include <doctest/doctest.h>
#include <nlohmann/json.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace
{

using watchtower::outcome;
using watchtower::registration;
using watchtower::registry;
using watchtower::result;
using watchtower::verdict;

// each run reports whatever *next holds
watchtower::rule scripted( std::string name, const outcome* next )
{
    return {
        .name  = std::move( name ),
        .check = [next]() -> verdict
        {
            switch( *next )
            {
            case outcome::pass:
                return verdict::pass();
            case outcome::fail:
                return verdict::fail( "scripted fail" );
            default:
                return verdict::error( "scripted error" );
            }
        },
    };
}

registration add( registry& checks, watchtower::rule definition )
{
    auto added = checks.add( std::move( definition ) );
    REQUIRE( added.has_value() );
    return std::move( added ).value();
}

std::vector<std::string> lines_of( const std::string& text )
{
    std::vector<std::string> lines;
    std::size_t              start = 0;
    while( start < text.size() )
    {
        const std::size_t end = text.find( '\n', start );
        REQUIRE( end != std::string::npos ); // every line, the last included, ends in a newline
        lines.push_back( text.substr( start, end - start ) );
        start = end + 1;
    }
    return lines;
}

struct notifications
{
    std::mutex                 mutex;
    std::vector<std::string>   names;     // guarded by mutex
    std::vector<std::uint64_t> sequences; // guarded by mutex

    std::function<void( const result& )> recorder()
    {
        return [this]( const result& r )
        {
            const std::lock_guard lock( mutex );
            names.push_back( r.name );
            sequences.push_back( r.sequence );
        };
    }
};

} // namespace

TEST_CASE( "21 json_lines writes json::line and a newline for each recorded result" )
{
    std::ostringstream out;
    registry           checks;
    const auto         logging = checks.add_observer( integrations::json_lines( out ) );

    outcome    a_next = outcome::pass;
    outcome    b_next = outcome::fail;
    const auto a      = add( checks, scripted( "a", &a_next ) );
    const auto b      = add( checks, scripted( "b", &b_next ) );

    std::string expected;
    for( int round = 0; round < 2; ++round )
    {
        for( const result& r : checks.run_all() )
        {
            expected += watchtower::json::line( r ) + "\n";
        }
    }
    CHECK( out.str() == expected );

    const std::vector<std::string> lines = lines_of( out.str() );
    REQUIRE( lines.size() == 4 );
    for( const std::string& text : lines )
    {
        const nlohmann::json parsed = nlohmann::json::parse( text, nullptr, false );
        REQUIRE_FALSE( parsed.is_discarded() );
        CHECK( parsed["schema_version"] == 1 );
    }
}

TEST_CASE( "21 json_lines writes nothing for unrecorded results" )
{
    std::ostringstream out;
    registry           checks;
    const auto         logging = checks.add_observer( integrations::json_lines( out ) );

    outcome next       = outcome::fail;
    auto    definition = scripted( "off", &next );
    definition.enabled = false;
    const auto off     = add( checks, std::move( definition ) );

    const auto disabled = checks.run( off.id() );
    REQUIRE( disabled.has_value() );
    CHECK( disabled->outcome == outcome::disabled );
    CHECK( out.str().empty() );
}

TEST_CASE( "21 json_lines keeps each line whole when rules run on several threads" )
{
    constexpr std::size_t threads = 4;
    constexpr std::size_t runs    = 200;

    std::ostringstream out;
    registry           checks;
    const auto         logging = checks.add_observer( integrations::json_lines( out ) );

    outcome                   next = outcome::fail;
    std::vector<registration> rules;
    for( std::size_t t = 0; t < threads; ++t )
    {
        rules.push_back( add( checks, scripted( "rule_" + std::to_string( t ), &next ) ) );
    }
    const auto shared = add( checks, scripted( "shared", &next ) );

    {
        std::vector<std::jthread> workers;
        for( std::size_t t = 0; t < threads; ++t )
        {
            workers.emplace_back(
                [&checks, &shared, id = rules[t].id()]
                {
                    for( std::size_t i = 0; i < runs; ++i )
                    {
                        static_cast<void>( checks.run( id ) );
                        static_cast<void>( checks.run( shared.id() ) );
                    }
                }
            );
        }
    }

    const std::vector<std::string> lines = lines_of( out.str() );
    CHECK( lines.size() == threads * runs * 2 );
    for( const std::string& text : lines )
    {
        REQUIRE_FALSE( nlohmann::json::parse( text, nullptr, false ).is_discarded() );
    }
}

TEST_CASE( "21 after_consecutive_failures notifies once, on the result that reaches n" )
{
    registry      checks;
    notifications seen;
    const auto    watching = checks.add_observer( integrations::after_consecutive_failures( 3, seen.recorder() ) );

    outcome    next = outcome::fail;
    const auto r    = add( checks, scripted( "flaky", &next ) );

    std::vector<std::uint64_t> sequences;
    for( int i = 0; i < 6; ++i )
    {
        sequences.push_back( checks.run( r.id() )->sequence );
    }

    REQUIRE( seen.names.size() == 1 );
    CHECK( seen.names[0] == "flaky" );
    CHECK( seen.sequences[0] == sequences[2] );
}

TEST_CASE( "21 after_consecutive_failures is re-armed by a pass" )
{
    registry      checks;
    notifications seen;
    const auto    watching = checks.add_observer( integrations::after_consecutive_failures( 3, seen.recorder() ) );

    outcome    next = outcome::fail;
    const auto r    = add( checks, scripted( "flaky", &next ) );

    const auto run_as = [&]( outcome o )
    {
        next = o;
        return checks.run( r.id() )->sequence;
    };

    run_as( outcome::fail );
    run_as( outcome::fail );
    run_as( outcome::fail ); // first notification
    run_as( outcome::pass );
    run_as( outcome::fail );
    run_as( outcome::fail );
    CHECK( seen.names.size() == 1 ); // a streak of two after the pass
    const std::uint64_t third = run_as( outcome::fail );

    REQUIRE( seen.sequences.size() == 2 );
    CHECK( seen.sequences[1] == third );
}

TEST_CASE( "21 after_consecutive_failures counts errors as failures" )
{
    registry      checks;
    notifications seen;
    const auto    watching = checks.add_observer( integrations::after_consecutive_failures( 3, seen.recorder() ) );

    outcome    next = outcome::fail;
    const auto r    = add( checks, scripted( "flaky", &next ) );

    for( const outcome o : { outcome::fail, outcome::error, outcome::fail } )
    {
        next = o;
        static_cast<void>( checks.run( r.id() ) );
    }
    CHECK( seen.names.size() == 1 );
}

TEST_CASE( "21 after_consecutive_failures keeps a streak per rule" )
{
    registry      checks;
    notifications seen;
    const auto    watching = checks.add_observer( integrations::after_consecutive_failures( 2, seen.recorder() ) );

    outcome    a_next = outcome::fail;
    outcome    b_next = outcome::fail;
    const auto a      = add( checks, scripted( "a", &a_next ) );
    const auto b      = add( checks, scripted( "b", &b_next ) );

    static_cast<void>( checks.run( a.id() ) );
    static_cast<void>( checks.run( b.id() ) );
    CHECK( seen.names.empty() ); // one failure each, not two in a row of one rule

    b_next = outcome::pass;
    static_cast<void>( checks.run( b.id() ) ); // does not reset a
    static_cast<void>( checks.run( a.id() ) );
    REQUIRE( seen.names.size() == 1 );
    CHECK( seen.names[0] == "a" );

    b_next = outcome::fail;
    static_cast<void>( checks.run( b.id() ) );
    static_cast<void>( checks.run( b.id() ) );
    REQUIRE( seen.names.size() == 2 );
    CHECK( seen.names[1] == "b" );
}

TEST_CASE( "21 after_consecutive_failures with n of 1 notifies on the first failure after each pass" )
{
    registry      checks;
    notifications seen;
    const auto    watching = checks.add_observer( integrations::after_consecutive_failures( 1, seen.recorder() ) );

    outcome    next = outcome::fail;
    const auto r    = add( checks, scripted( "flaky", &next ) );

    for( const outcome o : { outcome::fail, outcome::fail, outcome::pass, outcome::pass, outcome::error, outcome::fail } )
    {
        next = o;
        static_cast<void>( checks.run( r.id() ) );
    }
    CHECK( seen.names.size() == 2 );
}

TEST_CASE( "21 after_consecutive_failures holds no lock while notify runs" )
{
    registry      checks;
    notifications seen;

    outcome    next  = outcome::fail;
    const auto other = add( checks, scripted( "other", &next ) );
    const auto first = add( checks, scripted( "first", &next ) );

    // notify runs another failing rule, so the same observer is called again on this thread before notify returns
    const auto record   = seen.recorder();
    const auto watching = checks.add_observer( integrations::after_consecutive_failures(
        1,
        [&]( const result& r )
        {
            record( r );
            if( r.name == "first" )
            {
                static_cast<void>( checks.run( other.id() ) );
            }
        }
    ) );

    static_cast<void>( checks.run( first.id() ) );
    REQUIRE( seen.names.size() == 2 );
    CHECK( seen.names[0] == "first" );
    CHECK( seen.names[1] == "other" );
}

TEST_CASE( "21 after_consecutive_failures counts each rule exactly when rules run on several threads" )
{
    constexpr std::size_t threads = 4;
    constexpr std::size_t blocks  = 20; // per thread: 9 failures, then a pass

    registry      checks;
    notifications seen;
    const auto    watching = checks.add_observer( integrations::after_consecutive_failures( 5, seen.recorder() ) );

    std::vector<int>          counters( threads, 0 );
    std::vector<registration> rules;
    for( std::size_t t = 0; t < threads; ++t )
    {
        rules.push_back(
            add( checks,
                 {
                     .name  = "rule_" + std::to_string( t ),
                     .check = [count = &counters[t]] { return ++*count % 10 == 0; },
                 } )
        );
    }

    {
        std::vector<std::jthread> workers;
        for( std::size_t t = 0; t < threads; ++t )
        {
            workers.emplace_back(
                [&checks, id = rules[t].id()]
                {
                    for( std::size_t i = 0; i < blocks * 10; ++i )
                    {
                        static_cast<void>( checks.run( id ) );
                    }
                }
            );
        }
    }

    CHECK( seen.names.size() == threads * blocks );
}
