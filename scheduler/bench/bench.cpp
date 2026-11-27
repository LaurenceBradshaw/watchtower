// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

// Scheduler benchmarks (spec section 26.7, D21, D23). Build with the release preset.
// Every rule's history is filled first, as in core's benchmarks.
#include <watchtower/scheduler.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

using namespace std::chrono_literals;

namespace
{

using watchtower::registration;
using watchtower::registry;
using watchtower::scheduler;
using time_point = std::chrono::steady_clock::time_point;

constexpr std::size_t samples = 9; // odd, so the median is a measured time (D23)

template <typename F>
void measure( const std::string& label, std::size_t operations, F body )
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
    std::printf( "%-48s %10.1f ns/op  (min %.1f, max %.1f)\n", label.c_str(), ns[samples / 2], ns.front(), ns.back() );
}

struct setup
{
    registry                  reg;
    scheduler                 s { reg, 1 };
    std::vector<registration> handles;

    // every rule is on signal "go", every tick and every 1s, or on nothing that fires when idle is set
    setup( std::size_t rules, bool idle )
    {
        handles.reserve( rules );
        for( std::size_t i = 0; i < rules; ++i )
        {
            handles.push_back( std::move( reg.add( { .name = "r" + std::to_string( i ), .check = [] { return true; } } )
            ).value() );
            const auto id = handles.back().id();
            static_cast<void>( s.on_signal( id, idle ? "never" : "go" ) );
            static_cast<void>( s.every_ticks( id, idle ? 1'000'000'000 : 1 ) );
            static_cast<void>( s.every( id, idle ? 1'000'000h : 1s ) );
        }
        static_cast<void>( s.poll( time_point {} ) );
        for( int i = 0; i < 32; ++i )
        {
            static_cast<void>( reg.run_all() );
        }
    }
};

void bench( std::size_t rules, std::size_t repeats )
{
    const std::string count = std::to_string( rules );
    {
        setup busy( rules, false );
        measure(
            "signal, " + count + " due (per rule)",
            repeats * rules,
            [&]
            {
                for( std::size_t i = 0; i < repeats; ++i )
                {
                    static_cast<void>( busy.s.signal( "go" ) );
                }
            }
        );
        measure(
            "tick, " + count + " due (per rule)",
            repeats * rules,
            [&]
            {
                for( std::size_t i = 0; i < repeats; ++i )
                {
                    static_cast<void>( busy.s.tick() );
                }
            }
        );
        time_point now {};
        measure(
            "poll, " + count + " due (per rule)",
            repeats * rules,
            [&]
            {
                for( std::size_t i = 0; i < repeats; ++i )
                {
                    static_cast<void>( busy.s.poll( now += 1s ) );
                }
            }
        );
    }
    {
        setup             idle( rules, true );
        const std::size_t idle_repeats = repeats * 10;
        measure(
            "signal, " + count + " scheduled, none due (per schedule)",
            idle_repeats * rules,
            [&]
            {
                for( std::size_t i = 0; i < idle_repeats; ++i )
                {
                    static_cast<void>( idle.s.signal( "go" ) );
                }
            }
        );
        measure(
            "tick, " + count + " scheduled, none due (per schedule)",
            idle_repeats * rules,
            [&]
            {
                for( std::size_t i = 0; i < idle_repeats; ++i )
                {
                    static_cast<void>( idle.s.tick() );
                }
            }
        );
        time_point now {};
        measure(
            "poll, " + count + " scheduled, none due (per schedule)",
            idle_repeats * rules,
            [&]
            {
                for( std::size_t i = 0; i < idle_repeats; ++i )
                {
                    static_cast<void>( idle.s.poll( now += 1s ) );
                }
            }
        );
    }
}

} // namespace

int main()
{
    bench( 10, 100'000 );
    bench( 10'000, 100 );
}
