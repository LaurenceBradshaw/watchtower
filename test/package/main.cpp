// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

// Uses every public header, so a header missing from the package fails to compile.
#include <watchtower/expected.h>
#include <watchtower/json.h>
#include <watchtower/outcome.h>
#include <watchtower/registry.h>
#include <watchtower/result.h>
#include <watchtower/rule.h>
#include <watchtower/rule_status.h>
#include <watchtower/scheduler.h>
#include <watchtower/text_reporter.h>
#include <watchtower/verdict.h>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

int main()
{
    watchtower::registry checks;
    int                  observed = 0;
    const auto           watching = checks.add_observer( [&observed]( const watchtower::result& ) { ++observed; } );

    auto added = checks.add( {
        .name  = "smoke.counts",
        .check = [] { return watchtower::verdict::fail( "seen", { { "count", 3 }, { "ratio", 0.5 } } ); },
    } );
    if( !added )
    {
        std::puts( "add failed" );
        return EXIT_FAILURE;
    }
    const watchtower::registration rule = std::move( added ).value();

    watchtower::scheduler s( checks, 1 );
    if( !s.on_signal( rule.id(), "go" ) )
    {
        std::puts( "on_signal failed" );
        return EXIT_FAILURE;
    }

    const std::vector<watchtower::result> results = s.signal( "go" );
    const std::string                     text    = watchtower::report( results, checks.snapshot() );
    std::fputs( text.c_str(), stdout );

    const bool ok = results.size() == 1 && results[0].outcome == watchtower::outcome::fail && observed == 1 &&
                    text.find( "count=3" ) != std::string::npos &&
                    watchtower::json::line( results[0] ).find( R"({"key":"count","value":"3"})" ) != std::string::npos;
    return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
