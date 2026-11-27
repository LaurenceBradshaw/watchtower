// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#include <watchtower/registry.h>

#include <doctest/doctest.h>

#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace
{

using watchtower::check_function;
using watchtower::observer_registration;
using watchtower::outcome;
using watchtower::registration;
using watchtower::registry;
using watchtower::registry_options;
using watchtower::result;
using watchtower::verdict;

registration add_rule( registry& reg, std::string name, check_function check = [] { return true; } )
{
    auto added = reg.add( { .name = std::move( name ), .check = std::move( check ) } );
    REQUIRE( added.has_value() );
    return std::move( added ).value();
}

result run( registry& reg, const registration& handle )
{
    auto ran = reg.run( handle.id() );
    REQUIRE( ran.has_value() );
    return std::move( ran ).value();
}

struct hook_call
{
    std::uint64_t sequence;
    std::string   name;
    std::string   what;
};

// a registry whose on_observer_error hook records every call
struct fixture
{
    std::vector<hook_call> hooked;
    registry               reg { registry_options {
                      .on_observer_error = [this]( const result& r, std::string_view what )
        { hooked.push_back( { r.sequence, r.name, std::string( what ) } ); },
    } };
};

} // namespace

TEST_CASE( "16 observers that do not throw leave the error count at 0" )
{
    fixture            f;
    int                calls    = 0;
    const registration a        = add_rule( f.reg, "a" );
    const auto         watching = f.reg.add_observer( [&calls]( const result& ) { ++calls; } );

    run( f.reg, a );
    run( f.reg, a );

    CHECK( calls == 2 );
    CHECK( f.reg.observer_error_count() == 0 );
    CHECK( f.hooked.empty() );
}

#if defined( __cpp_exceptions )

TEST_CASE( "16 an observer that throws is counted and reported with the result and what(), and later observers still run" )
{
    fixture                  f;
    std::vector<std::string> calls;
    const registration       a       = add_rule( f.reg, "a" );
    const auto               before  = f.reg.add_observer( [&calls]( const result& ) { calls.push_back( "before" ); } );
    const auto               thrower = f.reg.add_observer(
        [&calls]( const result& )
        {
            calls.push_back( "thrower" );
            throw std::runtime_error( "observer broke" );
        }
    );
    const auto after = f.reg.add_observer( [&calls]( const result& ) { calls.push_back( "after" ); } );

    const result r = run( f.reg, a );

    CHECK( calls == std::vector<std::string> { "before", "thrower", "after" } );
    CHECK( f.reg.observer_error_count() == 1 );
    REQUIRE( f.hooked.size() == 1 );
    CHECK( f.hooked[0].sequence == r.sequence );
    CHECK( f.hooked[0].name == "a" );
    CHECK( f.hooked[0].what == "observer broke" );
}

TEST_CASE( "16 an observer that throws something not derived from std::exception is reported as unknown exception" )
{
    fixture            f;
    const registration a        = add_rule( f.reg, "a" );
    const auto         thrower  = f.reg.add_observer( []( const result& ) { throw 42; } );
    const auto         thrower2 = f.reg.add_observer( []( const result& ) { throw std::string( "text" ); } );

    run( f.reg, a );

    CHECK( f.reg.observer_error_count() == 2 );
    REQUIRE( f.hooked.size() == 2 );
    CHECK( f.hooked[0].what == "unknown exception" );
    CHECK( f.hooked[1].what == "unknown exception" );
}

TEST_CASE( "16 an observer exception leaves the result, the aggregates and the history untouched" )
{
    fixture            f;
    const registration a       = add_rule( f.reg, "a", [] { return verdict::fail( "over", { { "n", "9" } } ); } );
    const auto         thrower = f.reg.add_observer( []( const result& ) { throw std::runtime_error( "x" ); } );

    const result r = run( f.reg, a );

    CHECK( r.outcome == outcome::fail );
    CHECK( r.message == "over" );
    CHECK( r.sequence == 1 );
    CHECK_FALSE( r.exception.has_value() );
    const auto status = f.reg.snapshot().at( 0 );
    CHECK( status.evaluations == 1 );
    CHECK( status.failures == 1 );
    CHECK( status.errors == 0 );
    const auto history = f.reg.history( a.id() ).value();
    REQUIRE( history.size() == 1 );
    CHECK( history[0].outcome == outcome::fail );
    CHECK_FALSE( history[0].exception.has_value() );
}

TEST_CASE( "16 each throwing observer in a pass is counted and reported, in order" )
{
    fixture            f;
    const registration a     = add_rule( f.reg, "a" );
    const auto         first = f.reg.add_observer( []( const result& ) { throw std::runtime_error( "first" ); } );
    const auto         fine  = f.reg.add_observer( []( const result& ) {} );
    const auto         third = f.reg.add_observer( []( const result& ) { throw std::runtime_error( "third" ); } );

    run( f.reg, a );
    run( f.reg, a );

    CHECK( f.reg.observer_error_count() == 4 );
    REQUIRE( f.hooked.size() == 4 );
    CHECK( f.hooked[0].what == "first" );
    CHECK( f.hooked[1].what == "third" );
    CHECK( f.hooked[2].what == "first" );
    CHECK( f.hooked[2].sequence == 2 );
}

TEST_CASE( "16 an observer exception in a batch does not stop the batch" )
{
    fixture                   f;
    std::vector<registration> rules;
    for( int i = 0; i < 5; ++i )
    {
        rules.push_back( add_rule( f.reg, "r" + std::to_string( i ) ) );
    }
    const auto thrower = f.reg.add_observer( []( const result& ) { throw std::runtime_error( "x" ); } );

    const std::vector<result> results = f.reg.run_all();

    CHECK( results.size() == 5 );
    CHECK( f.reg.observer_error_count() == 5 );
    for( const auto& status : f.reg.snapshot() )
    {
        CHECK( status.evaluations == 1 );
    }
}

TEST_CASE( "16 without a hook, observer exceptions are still counted" )
{
    registry           reg;
    const registration a        = add_rule( reg, "a" );
    int                after    = 0;
    const auto         thrower  = reg.add_observer( []( const result& ) { throw std::runtime_error( "x" ); } );
    const auto         watching = reg.add_observer( [&after]( const result& ) { ++after; } );

    run( reg, a );

    CHECK( reg.observer_error_count() == 1 );
    CHECK( after == 1 );
}

TEST_CASE( "16 the hook runs after the count is incremented" )
{
    std::uint64_t seen_by_hook = 99;
    registry*     self         = nullptr;
    registry      reg( registry_options {
             .on_observer_error = [&]( const result&, std::string_view ) { seen_by_hook = self->observer_error_count(); },
    } );
    self                       = &reg;
    const registration a       = add_rule( reg, "a" );
    const auto         thrower = reg.add_observer( []( const result& ) { throw std::runtime_error( "x" ); } );

    run( reg, a );

    CHECK( seen_by_hook == 1 );
}

TEST_CASE( "16 an exception thrown by the hook is dropped; the count stands and later observers still run" )
{
    for( const bool standard : { true, false } )
    {
        CAPTURE( standard );
        int                hook_calls = 0;
        registry           reg( registry_options {
                      .on_observer_error =
                [&]( const result&, std::string_view )
            {
                ++hook_calls;
                if( standard )
                {
                    throw std::logic_error( "hook broke" );
                }
                throw 7;
            },
        } );
        int                after   = 0;
        const registration a       = add_rule( reg, "a" );
        const auto         thrower = reg.add_observer( []( const result& ) { throw std::runtime_error( "x" ); } );
        const auto         later   = reg.add_observer( [&after]( const result& ) { ++after; } );

        const result r = run( reg, a );

        CHECK( r.outcome == outcome::pass );
        CHECK( hook_calls == 1 );
        CHECK( reg.observer_error_count() == 1 );
        CHECK( after == 1 );
    }
}

TEST_CASE( "16 the hook may call registry operations, since no lock is held" )
{
    std::uint64_t evaluations = 0;
    registry*     self        = nullptr;
    registry      reg( registry_options {
             .on_observer_error = [&]( const result&, std::string_view ) { evaluations = self->snapshot().at( 0 ).evaluations; },
    } );
    self                       = &reg;
    const registration a       = add_rule( reg, "a" );
    const auto         thrower = reg.add_observer( []( const result& ) { throw std::runtime_error( "x" ); } );

    run( reg, a );

    CHECK( evaluations == 1 );
}

TEST_CASE( "16 the error count lasts for the registry's lifetime: clear and clear_all leave it alone" )
{
    fixture            f;
    const registration a       = add_rule( f.reg, "a" );
    const auto         thrower = f.reg.add_observer( []( const result& ) { throw std::runtime_error( "x" ); } );

    run( f.reg, a );
    REQUIRE( f.reg.clear( a.id() ).has_value() );
    f.reg.clear_all();
    CHECK( f.reg.observer_error_count() == 1 );
    run( f.reg, a );
    CHECK( f.reg.observer_error_count() == 2 );
}

TEST_CASE( "16 after an observer throws, the rule can be run and removed as usual" )
{
    fixture                     f;
    std::optional<registration> a       = add_rule( f.reg, "a" );
    const auto                  thrower = f.reg.add_observer( []( const result& ) { throw std::runtime_error( "x" ); } );

    run( f.reg, *a );
    CHECK( run( f.reg, *a ).sequence == 2 );
    const auto id = a->id();
    a.reset(); // would hang if the throw had left the evaluation in flight
    CHECK_FALSE( f.reg.run( id ).has_value() );
}

TEST_CASE( "16 an observer that removes itself and then throws is reported, and not called again" )
{
    fixture                              f;
    int                                  calls = 0;
    std::optional<observer_registration> self;
    const registration                   a = add_rule( f.reg, "a" );
    self.emplace( f.reg.add_observer(
        [&]( const result& )
        {
            ++calls;
            self.reset();
            throw std::runtime_error( "gone" );
        }
    ) );

    run( f.reg, a );
    run( f.reg, a );

    CHECK( calls == 1 );
    CHECK( f.reg.observer_error_count() == 1 );
    REQUIRE( f.hooked.size() == 1 );
    CHECK( f.hooked[0].what == "gone" );
}

TEST_CASE( "17.2 observer errors on several threads are all counted" )
{
    constexpr int threads = 4;
    constexpr int runs    = 250;

    registry                  reg;
    std::vector<registration> rules;
    for( int t = 0; t < threads; ++t )
    {
        rules.push_back( add_rule( reg, "r" + std::to_string( t ) ) );
    }
    const auto thrower = reg.add_observer( []( const result& ) { throw std::runtime_error( "x" ); } );

    {
        std::vector<std::jthread> workers;
        for( int t = 0; t < threads; ++t )
        {
            workers.emplace_back(
                [&reg, &rules, t]
                {
                    for( int i = 0; i < runs; ++i )
                    {
                        static_cast<void>( reg.run( rules[static_cast<std::size_t>( t )].id() ) );
                    }
                }
            );
        }
    }

    CHECK( reg.observer_error_count() == threads * runs );
}

#endif
