// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

// Compiled as user code: every public header, aggregates built with designated initialisers.
#include <watchtower/expected.h>
#include <watchtower/outcome.h>
#include <watchtower/registry.h>
#include <watchtower/result.h>
#include <watchtower/rule.h>
#include <watchtower/rule_status.h>
#include <watchtower/text_reporter.h>
#include <watchtower/verdict.h>

#include <chrono>
#include <functional>
#include <string_view>
#include <utility>

namespace
{

[[maybe_unused]] void use_public_api()
{
    watchtower::registry reg( watchtower::registry_options { .steady_now = [] { return std::chrono::steady_clock::now(); } } );
    watchtower::registry plain;
    watchtower::registry configured( {
        .history_capacity  = 8,
        .history_retention = watchtower::retention::non_pass,
        .steady_now        = [] { return std::chrono::steady_clock::now(); },
        .wall_now          = [] { return std::chrono::system_clock::now(); },
        .on_observer_error = []( const watchtower::result&, std::string_view ) {},
    } );
    configured.clear_all();

    watchtower::observer_registration watching = configured.add_observer( []( const watchtower::result& ) {} );
    watchtower::observer_registration moved    = std::move( watching );
    moved.release();
    static_cast<void>( configured.observer_error_count() );

    auto added = reg.add( { .name = "net.limit", .check = [] { return true; } } );
    if( !added )
    {
        return;
    }
    watchtower::registration handle = std::move( added ).value();

    auto full = plain.add( {
        .name        = "net.full",
        .category    = "net",
        .severity    = watchtower::severity::warning,
        .description = "every member",
        .check = [] { return watchtower::verdict::fail( "bad", { { "k", "v" }, { "n", 1 }, { "x", 0.5 }, { "b", true } } ); },
        .diagnose = [] { return std::string( "state" ); },
        .enabled  = false,
    } );
    if( full )
    {
        static_cast<void>( std::move( full ).value().release() );
    }

    const watchtower::result r { .name = "x", .outcome = watchtower::outcome::pass };
    static_cast<void>( r );

    const watchtower::rule_status status { .name = "x", .evaluations = 2, .total_duration = std::chrono::nanoseconds( 4 ) };
    static_cast<void>( status.mean_duration() );

    if( const auto ran = reg.run( handle.id() ); ran.has_value() && ran->outcome == watchtower::outcome::fail )
    {
        static_cast<void>( watchtower::to_string( ran->message ) );
    }
    static_cast<void>( reg.run_category( "net" ) );
    static_cast<void>( watchtower::report( reg.run_all(), reg.snapshot() ) );
    static_cast<void>( watchtower::to_string( watchtower::outcome::pass ) );
    static_cast<void>( watchtower::to_string( watchtower::severity::info ) );
    static_cast<void>( reg.find( "net.limit" ) );
    static_cast<void>( reg.disable( handle.id() ) );
    static_cast<void>( reg.enable( handle.id() ) );
    static_cast<void>( reg.clear( handle.id() ) );
    reg.clear_all();
    static_cast<void>( std::hash<watchtower::rule_id> {}( handle.id() ) );
}

} // namespace
