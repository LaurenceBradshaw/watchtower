// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

// Logs every result as a JSON line on stdout, and alerts on stderr after three failures in a row.
#include "json_lines.h"
#include "threshold.h"

#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <utility>

int main()
{
    watchtower::registry checks;
    int                  runs = 0;

    auto added = checks.add( {
        .name  = "demo.every_fourth_passes",
        .check = [&runs] { return ++runs % 4 == 0; },
    } );
    if( !added )
    {
        std::fputs( "add failed\n", stderr );
        return EXIT_FAILURE;
    }
    const watchtower::registration rule = std::move( added ).value();

    const auto logging  = checks.add_observer( integrations::json_lines( std::cout ) );
    const auto alerting = checks.add_observer( integrations::after_consecutive_failures(
        3, []( const watchtower::result& r ) { std::fprintf( stderr, "alert: %s failed 3 times in a row\n", r.name.c_str() ); }
    ) );

    for( int i = 0; i < 8; ++i )
    {
        static_cast<void>( checks.run( rule.id() ) );
    }
    return EXIT_SUCCESS;
}
