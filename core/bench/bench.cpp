// Copyright 2026 Laurence Bradshaw

// M0 performance baseline (spec section 26.7). Build with the release preset.
#include <watchtower/registry.h>

#include <chrono>
#include <cstdio>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace
{

using watchtower::registration;
using watchtower::registry;

template <typename F>
void measure( const char* label, std::size_t operations, F body )
{
    const auto start = std::chrono::steady_clock::now();
    body();
    const auto   elapsed = std::chrono::steady_clock::now() - start;
    const double ns      = std::chrono::duration<double, std::nano>( elapsed ).count();
    std::printf( "%-36s %12.1f ns/op\n", label, ns / static_cast<double>( operations ) );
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

void batch( const char* label, std::size_t rules, bool enabled, std::size_t repeats )
{
    registry   reg;
    const auto handles = add_rules( reg, rules, enabled );
    measure(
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

    batch( "run_all, 10 rules (per rule)", 10, true, 100'000 );
    batch( "run_all, 10000 rules (per rule)", 10'000, true, 100 );
    batch( "run_all, 10000 disabled (per rule)", 10'000, false, 1'000 );
}
