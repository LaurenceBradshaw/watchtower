// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#include <watchtower/json.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace watchtower::json
{

namespace
{

constexpr std::string_view schema_version_member = R"("schema_version":1)";
constexpr std::string_view replacement_character = "\xEF\xBF\xBD"; // U+FFFD

struct sequence_rule
{
    std::size_t   continuation_bytes;
    std::uint32_t lead_bits;
    std::uint32_t smallest; // anything below is an overlong encoding
};

std::optional<sequence_rule> rule_for_lead( unsigned char lead )
{
    if( lead >= 0xC2 && lead <= 0xDF )
    {
        return sequence_rule { 1, lead & 0x1Fu, 0x80 };
    }
    if( lead >= 0xE0 && lead <= 0xEF )
    {
        return sequence_rule { 2, lead & 0x0Fu, 0x800 };
    }
    if( lead >= 0xF0 && lead <= 0xF4 )
    {
        return sequence_rule { 3, lead & 0x07u, 0x10000 };
    }
    return std::nullopt;
}

bool is_surrogate( std::uint32_t code_point )
{
    return code_point >= 0xD800 && code_point <= 0xDFFF;
}

// length of the valid multi-byte sequence at text[at], or 0 if there is none
std::size_t valid_sequence_length( std::string_view text, std::size_t at )
{
    const std::optional<sequence_rule> rule = rule_for_lead( static_cast<unsigned char>( text[at] ) );
    if( !rule || at + rule->continuation_bytes >= text.size() )
    {
        return 0;
    }

    std::uint32_t code_point = rule->lead_bits;
    for( std::size_t k = 1; k <= rule->continuation_bytes; ++k )
    {
        const auto byte = static_cast<unsigned char>( text[at + k] );
        if( ( byte & 0xC0u ) != 0x80u )
        {
            return 0;
        }
        code_point = ( code_point << 6u ) | ( byte & 0x3Fu );
    }

    if( code_point < rule->smallest || code_point > 0x10FFFF || is_surrogate( code_point ) )
    {
        return 0;
    }
    return rule->continuation_bytes + 1;
}

void add_escaped_ascii( std::string& out, char c )
{
    switch( c )
    {
    case '"':
        out += R"(\")";
        return;
    case '\\':
        out += R"(\\)";
        return;
    case '\b':
        out += R"(\b)";
        return;
    case '\f':
        out += R"(\f)";
        return;
    case '\n':
        out += R"(\n)";
        return;
    case '\r':
        out += R"(\r)";
        return;
    case '\t':
        out += R"(\t)";
        return;
    default:
        break;
    }

    const auto byte = static_cast<unsigned char>( c );
    if( byte < 0x20 )
    {
        constexpr std::string_view hex = "0123456789abcdef";
        out += R"(\u00)";
        out += hex[byte >> 4u];
        out += hex[byte & 0xFu];
        return;
    }
    out += c;
}

// one replacement per invalid byte, so resynchronising starts at the next byte
void add_string( std::string& out, std::string_view text )
{
    out += '"';
    std::size_t at = 0;
    while( at < text.size() )
    {
        if( static_cast<unsigned char>( text[at] ) < 0x80 )
        {
            add_escaped_ascii( out, text[at] );
            ++at;
            continue;
        }

        const std::size_t length = valid_sequence_length( text, at );
        if( length == 0 )
        {
            out += replacement_character;
            ++at;
        }
        else
        {
            out += text.substr( at, length );
            at += length;
        }
    }
    out += '"';
}

// writes the separating comma unless this is the first member of its object
void add_key( std::string& out, std::string_view name )
{
    if( out.back() != '{' )
    {
        out += ',';
    }
    add_string( out, name );
    out += ':';
}

void add_string_member( std::string& out, std::string_view name, std::string_view value )
{
    add_key( out, name );
    add_string( out, value );
}

template <typename Integer>
void add_number_member( std::string& out, std::string_view name, Integer value )
{
    add_key( out, name );
    out += std::to_string( value );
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

// RFC 3339 UTC to the millisecond, floored: 2026-11-27T10:15:30.123Z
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

template <typename Element, typename AddElement>
void add_array( std::string& out, std::string_view name, std::span<const Element> elements, AddElement add_element )
{
    add_key( out, name );
    out += '[';
    for( std::size_t i = 0; i < elements.size(); ++i )
    {
        if( i > 0 )
        {
            out += ',';
        }
        add_element( out, elements[i] );
    }
    out += ']';
}

void add_context_pair( std::string& out, const context::value_type& pair )
{
    out += '{';
    add_string_member( out, "key", pair.first );
    add_string_member( out, "value", to_string( pair.second ) );
    out += '}';
}

void add_optional_string_member( std::string& out, std::string_view name, const std::optional<std::string>& value )
{
    if( value )
    {
        add_string_member( out, name, *value );
    }
}

void add_result_members( std::string& out, const result& r )
{
    add_string_member( out, "name", r.name );
    add_string_member( out, "category", r.category );
    add_string_member( out, "severity", to_string( r.severity ) );
    add_string_member( out, "outcome", to_string( r.outcome ) );
    add_number_member( out, "sequence", r.sequence );
    if( r.started_at )
    {
        add_string_member( out, "started_at", format_timestamp( *r.started_at ) );
    }
    add_number_member( out, "duration_ns", r.duration.count() );
    add_string_member( out, "message", r.message );
    add_array( out, "context", std::span<const context::value_type>( r.context ), add_context_pair );
    add_optional_string_member( out, "exception", r.exception );
    add_optional_string_member( out, "diagnostics", r.diagnostics );
    add_optional_string_member( out, "diagnostics_error", r.diagnostics_error );
}

void add_rule( std::string& out, const rule_status& s )
{
    out += '{';
    add_string_member( out, "name", s.name );
    add_string_member( out, "category", s.category );
    add_string_member( out, "description", s.description );
    add_string_member( out, "severity", to_string( s.severity ) );
    add_key( out, "enabled" );
    out += s.enabled ? "true" : "false";
    add_number_member( out, "evaluations", s.evaluations );
    add_number_member( out, "passes", s.passes );
    add_number_member( out, "failures", s.failures );
    add_number_member( out, "errors", s.errors );
    add_number_member( out, "failure_streak", s.failure_streak );
    if( s.last_outcome )
    {
        add_string_member( out, "last_outcome", to_string( *s.last_outcome ) );
    }
    add_number_member( out, "max_duration_ns", s.max_duration.count() );
    add_number_member( out, "total_duration_ns", s.total_duration.count() );
    out += '}';
}

} // namespace

std::string line( const result& r )
{
    std::string out = "{";
    out += schema_version_member;
    add_result_members( out, r );
    out += '}';
    return out;
}

std::string report( std::span<const result> results, std::span<const rule_status> snapshot )
{
    std::string out = "{";
    out += schema_version_member;
    add_array(
        out,
        "results",
        results,
        []( std::string& o, const result& r )
        {
            o += '{';
            add_result_members( o, r );
            o += '}';
        }
    );
    add_array( out, "rules", snapshot, add_rule );
    out += '}';
    return out;
}

} // namespace watchtower::json
