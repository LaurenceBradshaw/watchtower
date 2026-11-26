// Copyright 2026 Laurence Bradshaw

#include "report.h"

#include <cstdio>

namespace warehouse
{

const char* outcome_text( watchtower::outcome o )
{
    switch( o )
    {
    case watchtower::outcome::pass:
        return "pass";
    case watchtower::outcome::fail:
        return "FAIL";
    case watchtower::outcome::error:
        return "ERROR";
    case watchtower::outcome::disabled:
        return "disabled";
    default:
        return "unknown"; // the outcome set is open (spec section 10.1)
    }
}

const char* severity_text( watchtower::severity s )
{
    switch( s )
    {
    case watchtower::severity::info:
        return "info";
    case watchtower::severity::warning:
        return "warning";
    case watchtower::severity::error:
        return "error";
    case watchtower::severity::critical:
        return "critical";
    default:
        return "unknown";
    }
}

std::string details( const watchtower::result& r )
{
    std::string text = r.message;
    if( !r.context.empty() )
    {
        text += " {";
        for( std::size_t i = 0; i < r.context.size(); ++i )
        {
            text += ( i ? ", " : "" ) + r.context[i].first + "=" + watchtower::to_string( r.context[i].second );
        }
        text += "}";
    }
    if( r.exception )
    {
        text += " (threw: " + *r.exception + ")";
    }
    return text;
}

void print( const std::vector<watchtower::result>& results )
{
    for( const watchtower::result& r : results )
    {
        std::printf(
            "  %-8s %-8s %-34s %s\n",
            outcome_text( r.outcome ),
            severity_text( r.severity ),
            r.name.c_str(),
            details( r ).c_str()
        );
    }
}

} // namespace warehouse
