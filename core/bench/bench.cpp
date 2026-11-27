// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

// Performance benchmarks (spec section 26.7, D19, D23). Build with the release preset.
// Every recorded run appends to history unless the case says capacity 0; the warm-up fills it first.
#include <watchtower/registry.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace
{

using watchtower::registration;
using watchtower::registry;

constexpr std::size_t history_capacity = 32;

constexpr std::size_t samples = 9; // odd, so the median is a measured time (D23)

// returns the median of the samples
template <typename F>
double measure( const char* label, std::size_t operations, F body )
{
    std::array<double, samples> ns {};
    for( double& sample : ns )
    {
        const auto start = std::chrono::steady_clock::now();
        body();
        const auto elapsed = std::chrono::steady_clock::now() - start;
        sample             = std::chrono::duration<double, std::nano>( elapsed ).count() / static_cast<double>( operations );
    }
    std::ranges::sort( ns );
    const double median = ns[samples / 2];
    std::printf( "%-40s %12.1f ns/op  (min %.1f, max %.1f)\n", label, median, ns.front(), ns.back() );
    return median;
}

std::vector<registration> add_rules( registry& reg, std::size_t count, bool enabled )
{
    std::vector<registration> handles;
    handles.reserve( count );
    for( std::size_t i = 0; i < count; ++i )
    {
        auto added = reg.add( { .name = "r" + std::to_string( i ), .check = [] { return true; }, .enabled = enabled } );
        handles.push_back( std::move( added ).value() );
    }
    return handles;
}

void fill_history( registry& reg )
{
    for( std::size_t i = 0; i < history_capacity; ++i )
    {
        static_cast<void>( reg.run_all() );
    }
}

double
batch( const char* label, std::size_t rules, bool enabled, std::size_t repeats, watchtower::registry_options options = {} )
{
    registry   reg( std::move( options ) );
    const auto handles = add_rules( reg, rules, enabled );
    fill_history( reg );
    return measure(
        label,
        repeats * rules,
        [&]
        {
            for( std::size_t i = 0; i < repeats; ++i )
            {
                static_cast<void>( reg.run_all() );
            }
        }
    );
}

} // namespace

int main()
{
    constexpr std::size_t runs = 1'000'000;

    {
        registry   no_history( { .history_capacity = 0 } );
        const auto handles = add_rules( no_history, 1, true );
        const auto id      = handles.front().id();
        measure(
            "run, trivial check, capacity 0",
            runs,
            [&]
            {
                for( std::size_t i = 0; i < runs; ++i )
                {
                    static_cast<void>( no_history.run( id ) );
                }
            }
        );
    }

    {
        registry   reg;
        const auto handles = add_rules( reg, 1, true );
        const auto id      = handles.front().id();
        measure(
            "run, trivial check",
            runs,
            [&]
            {
                for( std::size_t i = 0; i < runs; ++i )
                {
                    static_cast<void>( reg.run( id ) );
                }
            }
        );

        for( const std::size_t observers : { std::size_t { 1 }, std::size_t { 10 } } )
        {
            std::size_t                                    notified = 0;
            std::vector<watchtower::observer_registration> watching;
            for( std::size_t i = 0; i < observers; ++i )
            {
                watching.push_back( reg.add_observer( [&notified]( const watchtower::result& ) { ++notified; } ) );
            }
            measure(
                observers == 1 ? "run, trivial check, 1 observer" : "run, trivial check, 10 observers",
                runs,
                [&]
                {
                    for( std::size_t i = 0; i < runs; ++i )
                    {
                        static_cast<void>( reg.run( id ) );
                    }
                }
            );
        }

        constexpr std::size_t threads = 4;
        measure(
            "run, 4 threads on one rule",
            runs,
            [&]
            {
                std::vector<std::jthread> workers;
                for( std::size_t t = 0; t < threads; ++t )
                {
                    workers.emplace_back(
                        [&]
                        {
                            for( std::size_t i = 0; i < runs / threads; ++i )
                            {
                                static_cast<void>( reg.run( id ) );
                            }
                        }
                    );
                }
            }
        );
    }

    {
        registry           reg;
        const registration handle = reg.add( {
                                                 .name  = "failing",
                                                 .check = [] { return watchtower::verdict::fail( "over", { { "n", "9" } } ); },
                                                 .diagnose = [] { return std::string( "state" ); },
                                             } )
                                        .value();
        const auto id = handle.id();
        measure(
            "run, failing check with diagnose",
            runs,
            [&]
            {
                for( std::size_t i = 0; i < runs; ++i )
                {
                    static_cast<void>( reg.run( id ) );
                }
            }
        );

        constexpr std::size_t reads = 100'000;
        measure(
            "history, 32 results",
            reads,
            [&]
            {
                for( std::size_t i = 0; i < reads; ++i )
                {
                    static_cast<void>( reg.history( id ) );
                }
            }
        );
    }

    {
        constexpr std::size_t rules   = 10'000;
        constexpr std::size_t repeats = 100;
        registry              reg;
        const auto            handles = add_rules( reg, rules, true );
        fill_history( reg );
        measure(
            "snapshot, 10000 rules (per rule)",
            repeats * rules,
            [&]
            {
                for( std::size_t i = 0; i < repeats; ++i )
                {
                    static_cast<void>( reg.snapshot() );
                }
            }
        );
    }

    batch( "run_all, 10 rules (per rule)", 10, true, 100'000 );
    const double per_rule = batch( "run_all, 10000 rules (per rule)", 10'000, true, 100 );
    batch( "run_all, 10000, capacity 0 (per rule)", 10'000, true, 100, { .history_capacity = 0 } );
    batch( "run_all, 10000 disabled (per rule)", 10'000, false, 1'000 );

    // first section 19 target (D19): within twice the M0 baseline of 90 ns
    constexpr double target = 2 * 90.0;
    const bool       met    = per_rule <= target;
    std::printf( "target: run_all at 10000 rules <= %.0f ns per rule: %s\n", target, met ? "met" : "MISSED" );
    return met ? EXIT_SUCCESS : EXIT_FAILURE;
}
