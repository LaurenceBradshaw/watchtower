// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#include <watchtower/text_reporter.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace watchtower
{

namespace
{

constexpr std::size_t      outcome_width       = 8; // "disabled"
constexpr std::size_t      severity_width      = 8; // "critical"
constexpr std::string_view detail_indent       = "    ";
constexpr std::string_view continuation_indent = "        ";

using status_index = std::unordered_map<rule_id, const rule_status*>;

// disabled results and recursion rejections are returned but not recorded (section 10.3)
bool is_recorded( const result& r )
{
    return r.sequence != 0;
}

// capitals so that problems stand out; to_string stays lowercase for logs and labels
std::string_view outcome_label( outcome o )
{
    switch( o )
    {
    case outcome::fail:
        return "FAIL";
    case outcome::error:
        return "ERROR";
    default:
        return to_string( o );
    }
}

std::string padded( std::string_view text, std::size_t width )
{
    std::string out( text );
    if( out.size() < width )
    {
        out.append( width - out.size(), ' ' );
    }
    return out;
}

std::string zero_padded( long long value, std::size_t digits )
{
    std::string out = std::to_string( value );
    if( out.size() < digits )
    {
        out.insert( 0, digits - out.size(), '0' );
    }
    return out;
}

// milliseconds to three decimals, truncated: 0.012ms
std::string format_duration( std::chrono::nanoseconds duration )
{
    const long long micros = std::chrono::duration_cast<std::chrono::microseconds>( duration ).count();
    return std::to_string( micros / 1000 ) + "." + zero_padded( micros % 1000, 3 ) + "ms";
}

// UTC to the millisecond, truncated: 2026-11-27T10:15:30.123Z
std::string format_timestamp( std::chrono::system_clock::time_point when )
{
    using namespace std::chrono;
    const sys_days       day = floor<days>( when ); // floor, not a cast, so times before 1970 land on the right day
    const year_month_day date { day };
    const hh_mm_ss       time { floor<milliseconds>( when - day ) };

    return zero_padded( static_cast<int>( date.year() ), 4 ) + "-" + zero_padded( static_cast<unsigned>( date.month() ), 2 ) +
           "-" + zero_padded( static_cast<unsigned>( date.day() ), 2 ) + "T" + zero_padded( time.hours().count(), 2 ) + ":" +
           zero_padded( time.minutes().count(), 2 ) + ":" + zero_padded( time.seconds().count(), 2 ) + "." +
           zero_padded( time.subseconds().count(), 3 ) + "Z";
}

// {k=v, k=v}
std::string format_context( const context& pairs )
{
    std::string out = "{";
    for( std::size_t i = 0; i < pairs.size(); ++i )
    {
        if( i > 0 )
        {
            out += ", ";
        }
        out += pairs[i].first;
        out += '=';
        out += to_string( pairs[i].second );
    }
    out += '}';
    return out;
}

// padding can leave trailing spaces, and no line may end in one
void add_line( std::string& out, std::string line )
{
    while( !line.empty() && line.back() == ' ' )
    {
        line.pop_back();
    }
    out += line;
    out += '\n';
}

void add_detail( std::string& out, std::string_view text )
{
    add_line( out, std::string( detail_indent ) + std::string( text ) );
}

std::string header_line( const result& r, std::size_t name_width )
{
    std::string line = padded( outcome_label( r.outcome ), outcome_width ) + " " +
                       padded( to_string( r.severity ), severity_width ) + " " + padded( r.name, name_width );
    if( !r.category.empty() )
    {
        line += " [" + r.category + "]";
    }
    if( is_recorded( r ) )
    {
        line += " " + format_duration( r.duration );
        if( r.started_at )
        {
            line += " " + format_timestamp( *r.started_at );
        }
    }
    return line;
}

std::string message_line( const result& r )
{
    std::string line = r.message;
    if( !r.context.empty() )
    {
        if( !line.empty() )
        {
            line += ' ';
        }
        line += format_context( r.context );
    }
    return line;
}

// later lines of the text are indented further; a trailing newline adds no empty line
void add_diagnostics( std::string& out, std::string_view text )
{
    if( text.ends_with( '\n' ) )
    {
        text.remove_suffix( 1 );
    }

    std::string prefix = std::string( detail_indent ) + "diagnostics: ";
    while( true )
    {
        const std::size_t end = text.find( '\n' );
        add_line( out, prefix + std::string( text.substr( 0, end ) ) );
        if( end == std::string_view::npos )
        {
            return;
        }
        text.remove_prefix( end + 1 );
        prefix = continuation_indent;
    }
}

void add_result( std::string& out, const result& r, std::size_t name_width, const status_index& statuses )
{
    add_line( out, header_line( r, name_width ) );

    if( !r.message.empty() || !r.context.empty() )
    {
        add_detail( out, message_line( r ) );
    }

    if( const auto found = statuses.find( r.id ); is_recorded( r ) && found != statuses.end() )
    {
        const rule_status& status = *found->second;
        add_detail(
            out,
            "failures " + std::to_string( status.failures + status.errors ) + ", streak " +
                std::to_string( status.failure_streak )
        );
    }

    if( r.exception )
    {
        add_detail( out, "threw: " + *r.exception );
    }
    if( r.diagnostics )
    {
        add_diagnostics( out, *r.diagnostics );
    }
    if( r.diagnostics_error )
    {
        add_detail( out, "diagnostics error: " + *r.diagnostics_error );
    }
}

} // namespace

std::string report( std::span<const result> results, std::span<const rule_status> snapshot )
{
    status_index statuses;
    statuses.reserve( snapshot.size() );
    for( const rule_status& status : snapshot )
    {
        statuses.emplace( status.id, &status );
    }

    std::size_t name_width = 0;
    for( const result& r : results )
    {
        name_width = std::max( name_width, r.name.size() );
    }

    std::string out;
    for( const result& r : results )
    {
        add_result( out, r, name_width, statuses );
    }
    return out;
}

} // namespace watchtower
