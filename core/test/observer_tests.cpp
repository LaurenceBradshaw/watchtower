// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#include <watchtower/registry.h>

#include <doctest/doctest.h>

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace
{

using watchtower::check_function;
using watchtower::errc;
using watchtower::observer;
using watchtower::observer_registration;
using watchtower::outcome;
using watchtower::registration;
using watchtower::registry;
using watchtower::registry_options;
using watchtower::result;
using watchtower::rule_id;
using watchtower::verdict;

registration add_rule( registry& reg, std::string name, check_function check = [] { return true; }, std::string category = {} )
{
    auto added = reg.add( { .name = std::move( name ), .category = std::move( category ), .check = std::move( check ) } );
    REQUIRE( added.has_value() );
    return std::move( added ).value();
}

result run( registry& reg, rule_id id )
{
    auto ran = reg.run( id );
    REQUIRE( ran.has_value() );
    return std::move( ran ).value();
}

// records what an observer saw, by sequence number
struct seen
{
    std::vector<std::uint64_t> sequences;

    observer callback()
    {
        return [this]( const result& r ) { sequences.push_back( r.sequence ); };
    }
};

} // namespace

TEST_CASE( "16 the observer types have the documented shape" )
{
    static_assert( std::is_same_v<observer, std::function<void( const result& )>> );
    static_assert( std::is_same_v<decltype( std::declval<registry&>().add_observer( observer {} ) ), observer_registration> );
    static_assert( std::is_same_v<decltype( std::declval<const registry&>().observer_error_count() ), std::uint64_t> );
    static_assert( noexcept( std::declval<const registry&>().observer_error_count() ) );

    static_assert( std::is_nothrow_move_constructible_v<observer_registration> );
    static_assert( std::is_nothrow_move_assignable_v<observer_registration> );
    static_assert( !std::is_copy_constructible_v<observer_registration> );
    static_assert( !std::is_copy_assignable_v<observer_registration> );
    static_assert( !std::is_default_constructible_v<observer_registration> );
    static_assert( std::is_same_v<decltype( std::declval<observer_registration&>().release() ), void> );
    static_assert( noexcept( std::declval<observer_registration&>().release() ) );
}

TEST_CASE( "11.2 registry_options has on_observer_error, taking the result and the text, as its last member" )
{
    static_assert( std::is_same_v<
                   decltype( registry_options::on_observer_error ),
                   std::function<void( const result&, std::string_view )>> );

    const registry_options all_members {
        .history_capacity  = 4,
        .history_retention = watchtower::retention::all,
        .steady_now        = [] { return std::chrono::steady_clock::time_point {}; },
        .wall_now          = [] { return std::chrono::system_clock::time_point {}; },
        .on_observer_error = []( const result&, std::string_view ) {},
    };
    CHECK( all_members.on_observer_error );
    CHECK_FALSE( registry_options {}.on_observer_error );
}

TEST_CASE( "16 a new registry has no observer errors" )
{
    const registry reg;
    CHECK( reg.observer_error_count() == 0 );
}

TEST_CASE( "16 an observer receives every recorded result, as it was returned" )
{
    registry                    reg;
    const registration          pass = add_rule( reg, "pass", [] { return true; }, "net" );
    const registration          fail = add_rule( reg, "fail", [] { return verdict::fail( "over", { { "n", "9" } } ); }, "net" );
    std::vector<result>         observed;
    const observer_registration watching = reg.add_observer( [&]( const result& r ) { observed.push_back( r ); } );

    std::vector<result> returned;
    returned.push_back( run( reg, pass.id() ) );
    returned.push_back( run( reg, fail.id() ) );
    for( const result& r : reg.run_all() )
    {
        returned.push_back( r );
    }
    for( const result& r : reg.run_category( "net" ) )
    {
        returned.push_back( r );
    }

    REQUIRE( observed.size() == returned.size() );
    for( std::size_t i = 0; i < observed.size(); ++i )
    {
        CAPTURE( i );
        CHECK( observed[i].id == returned[i].id );
        CHECK( observed[i].name == returned[i].name );
        CHECK( observed[i].category == returned[i].category );
        CHECK( observed[i].outcome == returned[i].outcome );
        CHECK( observed[i].sequence == returned[i].sequence );
        CHECK( observed[i].duration == returned[i].duration );
        CHECK( observed[i].message == returned[i].message );
        CHECK( observed[i].context == returned[i].context );
    }
}

TEST_CASE( "16 observers are not notified of disabled results, recursion rejections or unknown rules" )
{
    registry           reg;
    seen               log;
    rule_id            self {};
    const registration disabled =
        std::move( reg.add( { .name = "off", .check = [] { return true; }, .enabled = false } ) ).value();
    const registration recursive = add_rule(
        reg,
        "recursive",
        [&]
        {
            const auto inner = reg.run( self );
            return inner.has_value() && inner.value().sequence == 0; // the rejection, not recorded
        }
    );
    self                                 = recursive.id();
    const observer_registration watching = reg.add_observer( log.callback() );

    CHECK( run( reg, disabled.id() ).outcome == outcome::disabled );
    const result outer = run( reg, self );
    CHECK( outer.outcome == outcome::pass );
    CHECK_FALSE( reg.run( rule_id {} ).has_value() );

    CHECK( log.sequences == std::vector<std::uint64_t> { outer.sequence } );
}

TEST_CASE( "16 observers are called in registration order for each result" )
{
    registry                 reg;
    std::vector<std::string> calls;
    const registration       a     = add_rule( reg, "a" );
    const registration       b     = add_rule( reg, "b" );
    const auto               named = [&calls]( std::string name )
    { return [&calls, name]( const result& r ) { calls.push_back( name + ":" + r.name ); }; };
    const observer_registration first  = reg.add_observer( named( "first" ) );
    const observer_registration second = reg.add_observer( named( "second" ) );
    const observer_registration third  = reg.add_observer( named( "third" ) );

    static_cast<void>( reg.run_all() );

    CHECK( calls == std::vector<std::string> { "first:a", "second:a", "third:a", "first:b", "second:b", "third:b" } );
}

TEST_CASE( "16 observers run synchronously on the evaluating thread, before run returns" )
{
    registry           reg;
    const registration a = add_rule( reg, "a" );
    std::thread::id    called_on;
    bool               called   = false;
    const auto         watching = reg.add_observer(
        [&]( const result& )
        {
            called    = true;
            called_on = std::this_thread::get_id();
        }
    );

    run( reg, a.id() );

    CHECK( called );
    CHECK( called_on == std::this_thread::get_id() );
}

TEST_CASE( "16 an observer sees its result already in the aggregates and history" )
{
    registry           reg;
    const registration a           = add_rule( reg, "a" );
    std::uint64_t      evaluations = 0;
    std::size_t        history     = 0;
    const auto         watching    = reg.add_observer(
        [&]( const result& r )
        {
            evaluations = reg.snapshot().at( 0 ).evaluations;
            history     = reg.history( r.id ).value().size();
        }
    );

    run( reg, a.id() );
    run( reg, a.id() );

    CHECK( evaluations == 2 );
    CHECK( history == 2 );
}

TEST_CASE( "16 observers receive every recorded result whatever the history retention" )
{
    for( const registry_options& options :
         { registry_options { .history_capacity = 0 }, registry_options { .history_retention = watchtower::retention::non_pass }
         } )
    {
        registry           reg( options );
        seen               log;
        const registration a        = add_rule( reg, "a" );
        const auto         watching = reg.add_observer( log.callback() );

        run( reg, a.id() );
        run( reg, a.id() );

        CHECK( log.sequences == std::vector<std::uint64_t> { 1, 2 } );
    }
}

TEST_CASE( "16 destroying an observer_registration stops that observer and no other" )
{
    registry                             reg;
    seen                                 kept;
    seen                                 dropped;
    const registration                   a    = add_rule( reg, "a" );
    const observer_registration          keep = reg.add_observer( kept.callback() );
    std::optional<observer_registration> drop = reg.add_observer( dropped.callback() );

    run( reg, a.id() );
    drop.reset();
    run( reg, a.id() );

    CHECK( kept.sequences == std::vector<std::uint64_t> { 1, 2 } );
    CHECK( dropped.sequences == std::vector<std::uint64_t> { 1 } );
}

TEST_CASE( "16 destroying an observer_registration destroys the observer and what it captured" )
{
    registry                             reg;
    auto                                 token = std::make_shared<int>( 0 );
    const std::weak_ptr<int>             watch = token;
    std::optional<observer_registration> handle =
        reg.add_observer( [token = std::move( token )]( const result& ) { ++*token; } );

    CHECK_FALSE( watch.expired() );
    handle.reset();
    CHECK( watch.expired() );
}

TEST_CASE( "16 a moved observer_registration keeps its observer, and the moved-from one removes nothing" )
{
    registry           reg;
    seen               log;
    const registration a = add_rule( reg, "a" );

    std::optional<observer_registration> moved;
    {
        observer_registration original = reg.add_observer( log.callback() );
        moved.emplace( std::move( original ) );
    }
    run( reg, a.id() );
    CHECK( log.sequences == std::vector<std::uint64_t> { 1 } );

    moved.reset();
    run( reg, a.id() );
    CHECK( log.sequences == std::vector<std::uint64_t> { 1 } );
}

TEST_CASE( "16 move-assigning an observer_registration removes the observer it held" )
{
    registry              reg;
    seen                  first;
    seen                  second;
    const registration    a      = add_rule( reg, "a" );
    observer_registration handle = reg.add_observer( first.callback() );

    run( reg, a.id() );
    handle = reg.add_observer( second.callback() );
    run( reg, a.id() );

    CHECK( first.sequences == std::vector<std::uint64_t> { 1 } );
    CHECK( second.sequences == std::vector<std::uint64_t> { 2 } );

    observer_registration& self = handle;
    handle                      = std::move( self ); // self-move keeps it
    run( reg, a.id() );
    CHECK( second.sequences == std::vector<std::uint64_t> { 2, 3 } );
}

TEST_CASE( "16 a released observer stays registered until the registry is destroyed" )
{
    seen                     log;
    auto                     token = std::make_shared<int>( 0 );
    const std::weak_ptr<int> watch = token;
    {
        registry           reg;
        const registration a = add_rule( reg, "a" );
        {
            observer_registration handle = reg.add_observer( [&log, token = std::move( token )]( const result& r )
                                                             { log.sequences.push_back( r.sequence ); } );
            handle.release();
            handle.release(); // a second release does nothing
        }
        run( reg, a.id() );
        run( reg, a.id() );
        CHECK( log.sequences == std::vector<std::uint64_t> { 1, 2 } );
        CHECK_FALSE( watch.expired() );
    }
    CHECK( watch.expired() );
}

TEST_CASE( "16 an observer added by a check is in the pass for that check's result" )
{
    registry                             reg;
    seen                                 log;
    std::optional<observer_registration> late;
    const registration                   a = add_rule(
        reg,
        "a",
        [&]
        {
            if( !late )
            {
                late.emplace( reg.add_observer( log.callback() ) );
            }
            return true;
        }
    );

    run( reg, a.id() );

    CHECK( log.sequences == std::vector<std::uint64_t> { 1 } );
}

TEST_CASE( "16 an observer added by an observer receives results from the next pass on" )
{
    registry                             reg;
    seen                                 log;
    std::optional<observer_registration> late;
    const registration                   a     = add_rule( reg, "a" );
    const observer_registration          adder = reg.add_observer(
        [&]( const result& )
        {
            if( !late )
            {
                late.emplace( reg.add_observer( log.callback() ) );
            }
        }
    );

    run( reg, a.id() );
    CHECK( log.sequences.empty() );
    run( reg, a.id() );
    CHECK( log.sequences == std::vector<std::uint64_t> { 2 } );
}

TEST_CASE( "16 an observer removed by an earlier observer in the same pass still receives that result, and no later one" )
{
    registry                             reg;
    seen                                 log;
    std::optional<observer_registration> victim;
    const registration                   a       = add_rule( reg, "a" );
    const observer_registration          remover = reg.add_observer( [&]( const result& ) { victim.reset(); } );
    victim.emplace( reg.add_observer( log.callback() ) );

    run( reg, a.id() );
    run( reg, a.id() );

    CHECK( log.sequences == std::vector<std::uint64_t> { 1 } );
}

TEST_CASE( "16 an observer may remove itself; its captures are destroyed once the pass ends" )
{
    registry                             reg;
    auto                                 token             = std::make_shared<int>( 0 );
    const std::weak_ptr<int>             watch             = token;
    int                                  calls             = 0;
    bool                                 alive_during_call = false;
    std::optional<observer_registration> self;
    const registration                   a = add_rule( reg, "a" );
    self.emplace( reg.add_observer(
        [&, token = std::move( token )]( const result& )
        {
            ++calls;
            self.reset();
            alive_during_call = !watch.expired() && *token == 0;
        }
    ) );

    run( reg, a.id() );
    CHECK( alive_during_call );
    CHECK( watch.expired() );

    run( reg, a.id() );
    CHECK( calls == 1 );
}

TEST_CASE( "16 an observer may run another rule, whose result goes to the observers too" )
{
    registry                    reg;
    std::vector<std::string>    calls;
    const registration          other = add_rule( reg, "other" );
    const registration          first = add_rule( reg, "first" );
    std::optional<result>       nested;
    const observer_registration watching = reg.add_observer(
        [&]( const result& r )
        {
            calls.push_back( r.name );
            if( r.name == "first" )
            {
                nested = reg.run( other.id() ).value();
            }
        }
    );

    const result outer = run( reg, first.id() );

    REQUIRE( nested.has_value() );
    CHECK( nested->outcome == outcome::pass );
    CHECK( nested->sequence == outer.sequence + 1 );
    CHECK( calls == std::vector<std::string> { "first", "other" } );
}

TEST_CASE( "16 an observer that re-runs its triggering rule gets a recursion error" )
{
    registry              reg;
    std::optional<result> rerun;
    int                   checks = 0;
    const registration    a      = add_rule(
        reg,
        "a",
        [&checks]
        {
            ++checks;
            return true;
        }
    );
    const observer_registration watching = reg.add_observer(
        [&]( const result& r )
        {
            if( !rerun )
            {
                rerun = reg.run( r.id ).value();
            }
        }
    );

    run( reg, a.id() );

    REQUIRE( rerun.has_value() );
    CHECK( rerun->outcome == outcome::error );
    CHECK( rerun->sequence == 0 );
    CHECK( checks == 1 );
    CHECK( reg.snapshot().at( 0 ).evaluations == 1 );
}

TEST_CASE( "16 an observer may remove the rule it is observing; the removal is deferred until the pass ends" )
{
    registry                    reg;
    std::optional<registration> doomed              = add_rule( reg, "doomed" );
    bool                        removed_during_pass = false;
    bool                        unlinked            = false;
    const observer_registration watching            = reg.add_observer(
        [&]( const result& r )
        {
            removed_during_pass = reg.remove( r.id ).has_value();
            unlinked            = !reg.find( "doomed" ).has_value();
        }
    );
    const rule_id id = doomed->id();
    static_cast<void>( doomed->release() );

    const result r = run( reg, id );

    CHECK( r.outcome == outcome::pass );
    CHECK( removed_during_pass );
    CHECK( unlinked );
    CHECK_FALSE( reg.run( id ).has_value() );
}

TEST_CASE( "16 observers are not affected by clear and clear_all" )
{
    registry           reg;
    seen               log;
    const registration a        = add_rule( reg, "a" );
    const auto         watching = reg.add_observer( log.callback() );

    run( reg, a.id() );
    REQUIRE( reg.clear( a.id() ).has_value() );
    reg.clear_all();
    run( reg, a.id() );

    CHECK( log.sequences == std::vector<std::uint64_t> { 1, 2 } );
}

TEST_CASE( "16 an observer receives each result once, however many rules a batch runs" )
{
    registry                  reg;
    seen                      log;
    std::vector<registration> rules;
    for( int i = 0; i < 20; ++i )
    {
        rules.push_back( add_rule( reg, "r" + std::to_string( i ) ) );
    }
    const auto watching = reg.add_observer( log.callback() );

    const std::vector<result> results = reg.run_all();

    REQUIRE( log.sequences.size() == results.size() );
    for( std::size_t i = 0; i < results.size(); ++i )
    {
        CHECK( log.sequences[i] == results[i].sequence );
    }
}

TEST_CASE( "16 an observer removing an observer added after its pass began is not deferred, since its pass does not hold it" )
{
    registry                             reg;
    auto                                 token = std::make_shared<int>( 0 );
    const std::weak_ptr<int>             watch = token;
    std::optional<observer_registration> late;
    bool                                 gone_at_once = false;
    const registration                   a            = add_rule( reg, "a" );
    const observer_registration          remover      = reg.add_observer(
        [&]( const result& )
        {
            late.emplace( reg.add_observer( [token]( const result& ) {} ) );
            token.reset();
            late.reset();
            gone_at_once = watch.expired();
        }
    );

    run( reg, a.id() );

    CHECK( gone_at_once );
}

TEST_CASE( "16 an observer removing an observer of another registry is not deferred by its own pass" )
{
    registry                             first;
    registry                             second;
    auto                                 token        = std::make_shared<int>( 0 );
    const std::weak_ptr<int>             watch        = token;
    std::optional<observer_registration> other        = second.add_observer( [token = std::move( token )]( const result& ) {} );
    bool                                 gone_at_once = false;
    const registration                   a            = add_rule( first, "a" );
    const observer_registration          remover      = first.add_observer(
        [&]( const result& )
        {
            other.reset();
            gone_at_once = watch.expired();
        }
    );

    run( first, a.id() );

    CHECK( gone_at_once );
}
