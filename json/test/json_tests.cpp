// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#include <watchtower/json.h>
#include <watchtower/registry.h>

#include <doctest/doctest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

using namespace std::chrono_literals;

namespace
{

using std::chrono::sys_days;
using std::chrono::system_clock;
using watchtower::outcome;
using watchtower::result;
using watchtower::rule_status;
using watchtower::severity;

system_clock::time_point utc( int y, unsigned m, unsigned d )
{
    return sys_days { std::chrono::year { y } / std::chrono::month { m } / std::chrono::day { d } };
}

result full()
{
    return {
        .name              = "orders.backlog",
        .category          = "orders",
        .outcome           = outcome::fail,
        .severity          = severity::warning,
        .sequence          = 7,
        .started_at        = utc( 2026, 11, 27 ) + 20h + 6min + 46s + 854ms,
        .duration          = 1200ns,
        .message           = "backlog over limit",
        .context           = { { "waiting", 9 }, { "limit", 6 } },
        .exception         = "boom",
        .diagnostics       = "queue: 9",
        .diagnostics_error = "diag threw",
    };
}

// a recorded pass with nothing optional
result plain( std::string message = "" )
{
    return { .name = "a", .outcome = outcome::pass, .sequence = 1, .duration = 5ns, .message = std::move( message ) };
}

std::string plain_line( std::string_view fields_after_duration )
{
    return R"({"schema_version":1,"name":"a","category":"","severity":"error","outcome":"pass","sequence":1,"duration_ns":5,)" +
           std::string( fields_after_duration ) + "}";
}

std::string message_json( std::string message )
{
    const std::string line = watchtower::json::line( plain( std::move( message ) ) );
    const std::string head = R"("message":)";
    const std::size_t from = line.find( head ) + head.size();
    const std::size_t to   = line.rfind( R"(,"context":)" );
    return line.substr( from, to - from );
}

// RFC 3629: shortest form only; picks out the random inputs that must come back unchanged, no surrogates, nothing above
// U+10FFFF
bool valid_utf8( std::string_view s )
{
    for( std::size_t i = 0; i < s.size(); )
    {
        const auto    b = static_cast<unsigned char>( s[i] );
        std::size_t   n = 0;
        std::uint32_t cp {};
        std::uint32_t min {};
        if( b < 0x80 )
        {
            ++i;
            continue;
        }
        if( b >= 0xC2 && b <= 0xDF )
        {
            n = 1, cp = b & 0x1FU, min = 0x80;
        }
        else if( b >= 0xE0 && b <= 0xEF )
        {
            n = 2, cp = b & 0x0FU, min = 0x800;
        }
        else if( b >= 0xF0 && b <= 0xF4 )
        {
            n = 3, cp = b & 0x07U, min = 0x10000;
        }
        else
        {
            return false;
        }
        if( i + n >= s.size() )
        {
            return false;
        }
        for( std::size_t k = 1; k <= n; ++k )
        {
            const auto c = static_cast<unsigned char>( s[i + k] );
            if( ( c & 0xC0U ) != 0x80U )
            {
                return false;
            }
            cp = ( cp << 6U ) | ( c & 0x3FU );
        }
        if( cp < min || cp > 0x10FFFF || ( cp >= 0xD800 && cp <= 0xDFFF ) )
        {
            return false;
        }
        i += n + 1;
    }
    return true;
}

// every key and string value, decoded; parsing rejects invalid JSON and invalid UTF-8
std::optional<std::vector<std::string>> parsed_strings( const std::string& text )
{
    const nlohmann::json parsed = nlohmann::json::parse( text, nullptr, false );
    if( parsed.is_discarded() )
    {
        return std::nullopt;
    }
    std::vector<std::string> out;
    const auto               collect = [&out]( const auto& self, const nlohmann::json& node ) -> void
    {
        if( node.is_string() )
        {
            out.push_back( node.get<std::string>() );
        }
        for( auto it = node.begin(); node.is_structured() && it != node.end(); ++it )
        {
            if( node.is_object() )
            {
                out.push_back( it.key() );
            }
            self( self, *it );
        }
    };
    collect( collect, parsed );
    return out;
}

} // namespace

TEST_CASE( "15 json::line and json::report return std::string" )
{
    static_assert( std::is_same_v<decltype( watchtower::json::line( std::declval<const result&>() ) ), std::string> );
    static_assert( std::is_same_v<
                   decltype( watchtower::json::report(
                       std::declval<std::span<const result>>(), std::declval<std::span<const rule_status>>()
                   ) ),
                   std::string> );
}

TEST_CASE( "15 json::line writes every field of a result, in schema order, on one line" )
{
    CHECK(
        watchtower::json::line( full() ) ==
        R"({"schema_version":1,"name":"orders.backlog","category":"orders","severity":"warning","outcome":"fail","sequence":7,)"
        R"("started_at":"2026-11-27T20:06:46.854Z","duration_ns":1200,"message":"backlog over limit",)"
        R"("context":[{"key":"waiting","value":"9"},{"key":"limit","value":"6"}],)"
        R"("exception":"boom","diagnostics":"queue: 9","diagnostics_error":"diag threw"})"
    );
}

TEST_CASE( "15 absent optional fields are left out; category, message and context are always present" )
{
    CHECK( watchtower::json::line( plain() ) == plain_line( R"("message":"","context":[])" ) );

    result only_diagnostics      = plain();
    only_diagnostics.diagnostics = "d";
    CHECK( watchtower::json::line( only_diagnostics ) == plain_line( R"("message":"","context":[],"diagnostics":"d")" ) );
}

TEST_CASE( "15 a result that was not recorded has sequence 0 and its own outcome" )
{
    const result disabled { .name = "a", .outcome = outcome::disabled };
    CHECK(
        watchtower::json::line( disabled ) ==
        R"({"schema_version":1,"name":"a","category":"","severity":"error","outcome":"disabled","sequence":0,"duration_ns":0,"message":"","context":[]})"
    );
}

TEST_CASE( "15 enumerators outside the known set are written as unknown" )
{
    result odd             = plain();
    odd.outcome            = static_cast<outcome>( 99 );
    odd.severity           = static_cast<severity>( 99 );
    const std::string line = watchtower::json::line( odd );
    CHECK( line.find( R"("severity":"unknown","outcome":"unknown")" ) != std::string::npos );
}

TEST_CASE( "15 durations are signed nanoseconds, since an injected clock may go backwards" )
{
    result backwards   = plain();
    backwards.duration = -3ns;
    CHECK( watchtower::json::line( backwards ).find( R"("duration_ns":-3,)" ) != std::string::npos );
}

TEST_CASE( "15 timestamps are UTC to the millisecond, truncated, and floored before 1970" )
{
    const auto started = []( system_clock::time_point when )
    {
        result r               = plain();
        r.started_at           = when;
        const std::string line = watchtower::json::line( r );
        const std::string head = R"("started_at":")";
        const std::size_t from = line.find( head ) + head.size();
        return line.substr( from, line.find( '"', from ) - from );
    };

    CHECK( started( system_clock::time_point {} ) == "1970-01-01T00:00:00.000Z" );
    CHECK( started( utc( 2026, 2, 3 ) + 4h + 5min + 6s + 7ms + 999us ) == "2026-02-03T04:05:06.007Z" );
    CHECK( started( system_clock::time_point {} - 1ms ) == "1969-12-31T23:59:59.999Z" );
    CHECK( started( utc( 2024, 2, 29 ) + 23h + 59min + 59s + 999ms ) == "2024-02-29T23:59:59.999Z" );
}

TEST_CASE( "15 strings escape quotes, backslashes and control characters, and nothing else" )
{
    CHECK( message_json( R"(say "hi" \ bye)" ) == R"("say \"hi\" \\ bye")" );
    CHECK( message_json( "a\nb\tc\rd\be\ff" ) == R"("a\nb\tc\rd\be\ff")" );
    CHECK( message_json( std::string( "\x01\x1f", 2 ) ) == R"("\u0001\u001f")" );
    CHECK( message_json( std::string( "nul\0end", 7 ) ) == R"("nul\u0000end")" );
    CHECK( message_json( "/ \x7f" ) == "\"/ \x7f\"" );
    CHECK( message_json( "caf\xC3\xA9 \xE2\x82\xAC \xF0\x9F\x98\x80" ) == "\"caf\xC3\xA9 \xE2\x82\xAC \xF0\x9F\x98\x80\"" );
}

TEST_CASE( "15 each byte that is not part of valid UTF-8 becomes U+FFFD, so the output is always valid" )
{
    const std::string fffd = "\xEF\xBF\xBD";

    CHECK( message_json( "\x80" ) == "\"" + fffd + "\"" );                                  // lone continuation byte
    CHECK( message_json( "\xFF" ) == "\"" + fffd + "\"" );                                  // never valid
    CHECK( message_json( "\xC0\xAF" ) == "\"" + fffd + fffd + "\"" );                       // overlong '/'
    CHECK( message_json( "\xE0\x80\xAF" ) == "\"" + fffd + fffd + fffd + "\"" );            // overlong, three bytes
    CHECK( message_json( "\xED\xA0\x80" ) == "\"" + fffd + fffd + fffd + "\"" );            // a surrogate
    CHECK( message_json( "\xF4\x90\x80\x80" ) == "\"" + fffd + fffd + fffd + fffd + "\"" ); // above U+10FFFF
    CHECK( message_json( "ok\xE2\x82" ) == "\"ok" + fffd + fffd + "\"" );                   // truncated at the end
    CHECK( message_json( "\xE2\x82x" ) == "\"" + fffd + fffd + "x\"" );                     // truncated by ASCII
    CHECK( message_json( "\xC3\xA9\x80\xC3\xA9" ) == "\"\xC3\xA9" + fffd + "\xC3\xA9\"" );  // valid either side
}

TEST_CASE( "15 every string field is escaped, including names, keys and diagnostics" )
{
    result r            = plain();
    r.name              = "n\"";
    r.category          = "c\\";
    r.context           = { { "k\n", "v\t" } };
    r.exception         = "e\x01";
    r.diagnostics       = "d\r";
    r.diagnostics_error = "x\x80";

    const auto strings = parsed_strings( watchtower::json::line( r ) );
    REQUIRE( strings.has_value() );
    const std::vector<std::string>& s = *strings;
    CHECK( std::ranges::find( s, "n\"" ) != s.end() );
    CHECK( std::ranges::find( s, "c\\" ) != s.end() );
    CHECK( std::ranges::find( s, "k\n" ) != s.end() );
    CHECK( std::ranges::find( s, "v\t" ) != s.end() );
    CHECK( std::ranges::find( s, "e\x01" ) != s.end() );
    CHECK( std::ranges::find( s, "d\r" ) != s.end() );
    CHECK( std::ranges::find( s, "x\xEF\xBF\xBD" ) != s.end() );
}

TEST_CASE( "15 context keeps its order and duplicate keys" )
{
    result r  = plain();
    r.context = { { "b", 1 }, { "a", 2.5 }, { "b", true } };
    CHECK(
        watchtower::json::line( r ) ==
        plain_line( R"("message":"","context":[{"key":"b","value":"1"},{"key":"a","value":"2.5"},{"key":"b","value":"true"}])" )
    );
}

TEST_CASE( "15 json::report writes the schema version, the results and the rules, in the order given" )
{
    const result      results[] = { full(), plain() };
    const rule_status rules[]   = {
        {
              .name           = "orders.backlog",
              .category       = "orders",
              .description    = "Waiting orders \"stay\" under the limit.",
              .severity       = severity::warning,
              .enabled        = true,
              .evaluations    = 7,
              .passes         = 6,
              .failures       = 1,
              .errors         = 0,
              .failure_streak = 1,
              .last_outcome   = outcome::fail,
              .max_duration   = 3100ns,
              .total_duration = 9000ns,
        },
        { .name = "never.ran", .enabled = false },
    };

    const std::string line_full    = watchtower::json::line( full() );
    const std::string line_plain   = watchtower::json::line( plain() );
    const std::string version      = R"({"schema_version":1,)";
    const std::string object_full  = "{" + line_full.substr( version.size() );
    const std::string object_plain = "{" + line_plain.substr( version.size() );

    CHECK(
        watchtower::json::report( results, rules ) ==
        R"({"schema_version":1,"results":[)" + object_full + "," + object_plain + "]," +
            R"("rules":[{"name":"orders.backlog","category":"orders","description":"Waiting orders \"stay\" under the limit.",)"
            R"("severity":"warning","enabled":true,)"
            R"("evaluations":7,"passes":6,"failures":1,"errors":0,"failure_streak":1,"last_outcome":"fail",)"
            R"("max_duration_ns":3100,"total_duration_ns":9000},)"
            R"({"name":"never.ran","category":"","description":"","severity":"error","enabled":false,)"
            R"("evaluations":0,"passes":0,"failures":0,"errors":0,"failure_streak":0,)"
            R"("max_duration_ns":0,"total_duration_ns":0}]})"
    );
}

TEST_CASE( "15 an empty report still names its schema" )
{
    CHECK( watchtower::json::report( {}, {} ) == R"({"schema_version":1,"results":[],"rules":[]})" );
}

TEST_CASE( "15 counters are written exactly, up to the largest uint64" )
{
    constexpr std::uint64_t most = std::numeric_limits<std::uint64_t>::max();
    const rule_status       busy { .name = "a", .evaluations = most, .passes = most, .failure_streak = most };
    const std::string       out = watchtower::json::report( {}, std::span( &busy, 1 ) );

    CHECK( out.find( R"("evaluations":18446744073709551615,"passes":18446744073709551615,)" ) != std::string::npos );
    CHECK( out.find( R"("failure_streak":18446744073709551615,)" ) != std::string::npos );

    result late   = plain();
    late.sequence = most;
    CHECK( watchtower::json::line( late ).find( R"("sequence":18446744073709551615,)" ) != std::string::npos );
}

TEST_CASE( "15 a report of real registry output is valid JSON with one rule entry per snapshot entry" )
{
    watchtower::registry checks( { .wall_now = [] { return system_clock::time_point {} + 1500ms; } } );
    auto a = checks.add( { .name = "a", .category = "c", .description = "always", .check = [] { return true; } } ).value();
    auto b = checks
                 .add(
                     { .name     = "b",
                       .check    = [] { return watchtower::verdict::fail( "over", { { "n", 3 } } ); },
                       .diagnose = [] { return std::string( "line one\nline two" ); } }
                 )
                 .value();

    const std::vector<result> results = checks.run_all();
    const std::string         out     = watchtower::json::report( results, checks.snapshot() );

    REQUIRE( parsed_strings( out ).has_value() );
    const nlohmann::json doc = nlohmann::json::parse( out, nullptr, false );
    CHECK( doc["rules"].size() == 2 );
    CHECK( doc["results"].size() == 2 );
    CHECK( out.find( R"("started_at":"1970-01-01T00:00:01.500Z")" ) != std::string::npos );
    CHECK( out.find( R"("diagnostics":"line one\nline two")" ) != std::string::npos );
    CHECK(
        out.find(
            R"({"name":"a","category":"c","description":"always","severity":"error","enabled":true,"evaluations":1,"passes":1,)"
        ) != std::string::npos
    );
    CHECK( out.find( R"("failures":1,"errors":0,"failure_streak":1,"last_outcome":"fail",)" ) != std::string::npos );
}

TEST_CASE( "15 random bytes in any string field always give valid JSON that decodes back to valid UTF-8 input" )
{
    std::mt19937 random( 20261127 );
    const auto   bytes = [&random]
    {
        std::string out( std::uniform_int_distribution<std::size_t>( 0, 12 )( random ), '\0' );
        for( char& c : out )
        {
            c = static_cast<char>( std::uniform_int_distribution<int>( 0, 255 )( random ) );
        }
        return out;
    };

    for( int i = 0; i < 2000; ++i )
    {
        result r      = plain( bytes() );
        r.name        = bytes();
        r.context     = { { bytes(), bytes() } };
        r.diagnostics = bytes();

        INFO( "case " << i );
        const auto strings = parsed_strings( watchtower::json::line( r ) );
        REQUIRE( strings.has_value() );

        // valid input comes back unchanged
        for( const std::string* field : std::vector<const std::string*> { &r.name, &r.message, &*r.diagnostics } )
        {
            if( valid_utf8( *field ) )
            {
                CHECK( std::ranges::find( *strings, *field ) != strings->end() );
            }
        }
    }
}
