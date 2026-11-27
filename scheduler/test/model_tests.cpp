// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

// Model-based test (spec section 26.2, D21): seeded random operation sequences are applied to a
// scheduler over a real registry and to a plain reference model, and every returned value is compared.
// WATCHTOWER_MODEL_SEQUENCES sets the budget; WATCHTOWER_MODEL_SEED replays one sequence.
#include <watchtower/scheduler.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace
{

using watchtower::errc;
using watchtower::expected;
using watchtower::outcome;
using watchtower::registration;
using watchtower::registry;
using watchtower::result;
using watchtower::rule_id;
using watchtower::scheduler;
using duration   = std::chrono::steady_clock::duration;
using time_point = std::chrono::steady_clock::time_point;

constexpr std::array<const char*, 3> signals = { "a", "b", "" };

struct model_rule
{
    rule_id                        id;
    std::string                    name;
    bool                           enabled;
    std::shared_ptr<std::uint64_t> calls; // incremented by the real check
    std::uint64_t                  model_calls = 0;
    registration                   handle;
};

struct model_record
{
    std::set<std::string>                                  signals;
    std::optional<std::pair<std::uint64_t, std::uint64_t>> ticks; // n, tick count when scheduled
    std::optional<duration>                                period;
    std::optional<time_point>                              last_run; // empty until the baseline poll
    std::optional<double>                                  probability;
};

// every third call fails, so outcomes depend on how often each rule really ran
outcome nth_call( std::uint64_t call )
{
    return call % 3 == 2 ? outcome::fail : outcome::pass;
}

class harness
{
public:
    explicit harness( std::uint64_t seed )
        : random_( seed ),
          draws_( seed ),
          s_( reg_, seed )
    {
    }

    std::string run( int operations )
    {
        for( int i = 0; i < operations && failure_.empty(); ++i )
        {
            step_once();
            if( !failure_.empty() )
            {
                failure_ = "operation " + std::to_string( i ) + ": " + failure_;
            }
        }
        return failure_;
    }

private:
    std::size_t pick( std::size_t n )
    {
        return std::uniform_int_distribution<std::size_t>( 0, n - 1 )( random_ );
    }

    void fail( const std::string& what )
    {
        if( failure_.empty() )
        {
            failure_ = what;
        }
    }

    // a live rule, a removed one, or one the registry never issued
    rule_id any_id()
    {
        const std::size_t choice = pick( 10 );
        if( choice < 7 && !live_.empty() )
        {
            return live_[pick( live_.size() )].id;
        }
        if( choice < 9 && !retired_.empty() )
        {
            return retired_[pick( retired_.size() )];
        }
        return rule_id {};
    }

    model_rule* find_live( rule_id id )
    {
        const auto found = std::ranges::find( live_, id, &model_rule::id );
        return found == live_.end() ? nullptr : &*found;
    }

    void step_once()
    {
        switch( pick( 14 ) )
        {
        case 0:
        case 1:
            return add_rule();
        case 2:
            return remove_rule();
        case 3:
            return toggle_rule();
        case 4:
            return subscribe();
        case 5:
            return every_ticks();
        case 6:
            return unschedule();
        case 7:
            return run_directly();
        case 8:
            return send_signal();
        case 9:
            return every();
        case 10:
            return poll();
        case 11:
            return sample();
        default:
            return tick();
        }
    }

    void add_rule()
    {
        if( live_.size() >= 8 )
        {
            return;
        }
        auto        calls   = std::make_shared<std::uint64_t>( 0 );
        const bool  enabled = pick( 4 ) != 0;
        std::string name    = "r" + std::to_string( next_name_++ );
        auto        added   = reg_.add(
            { .name = name, .check = [calls] { return nth_call( ( *calls )++ ) == outcome::pass; }, .enabled = enabled }
        );
        if( !added.has_value() )
        {
            return fail( "add failed: " + added.error().message );
        }
        registration  handle = std::move( added ).value();
        const rule_id id     = handle.id();
        live_.push_back(
            { .id = id, .name = std::move( name ), .enabled = enabled, .calls = calls, .handle = std::move( handle ) }
        );
    }

    void remove_rule()
    {
        if( live_.empty() )
        {
            return;
        }
        const std::size_t i = pick( live_.size() );
        retired_.push_back( live_[i].id );
        live_.erase( live_.begin() + static_cast<std::ptrdiff_t>( i ) ); // the handle removes the rule
    }

    void toggle_rule()
    {
        if( live_.empty() )
        {
            return;
        }
        model_rule& r = live_[pick( live_.size() )];
        r.enabled     = !r.enabled;
        if( !( r.enabled ? reg_.enable( r.id ) : reg_.disable( r.id ) ).has_value() )
        {
            fail( "enable or disable failed for " + r.name );
        }
    }

    // the model's answer to a scheduling call, before any state changes
    std::optional<errc> expected_error( rule_id id, bool bad_parameter )
    {
        if( bad_parameter )
        {
            return errc::scheduler_config;
        }
        if( !find_live( id ) )
        {
            return errc::unknown_rule;
        }
        return std::nullopt;
    }

    void compare( const char* operation, const expected<void>& got, std::optional<errc> want )
    {
        if( got.has_value() != !want.has_value() || ( want && got.error().code != *want ) )
        {
            fail( std::string( operation ) + " returned the wrong answer" );
        }
    }

    void subscribe()
    {
        const rule_id     id     = any_id();
        const std::string signal = signals[pick( signals.size() )];
        const auto        want   = expected_error( id, false );
        compare( "on_signal", s_.on_signal( id, signal ), want );
        if( !want )
        {
            records_[id].signals.insert( signal );
        }
    }

    void every_ticks()
    {
        const rule_id       id   = any_id();
        const std::uint64_t n    = pick( 5 );
        const auto          want = expected_error( id, n == 0 );
        compare( "every_ticks", s_.every_ticks( id, n ), want );
        if( !want )
        {
            records_[id].ticks = { n, ticks_ };
        }
    }

    void every()
    {
        using namespace std::chrono_literals;
        constexpr std::array<duration, 6> periods = { 0s, -1s, 1s, 2s, 3s, 5s };
        const rule_id                     id      = any_id();
        const duration                    period  = periods[pick( periods.size() )];
        const auto                        want    = expected_error( id, period <= duration::zero() );
        compare( "every", s_.every( id, period ), want );
        if( !want )
        {
            records_[id].period   = period;
            records_[id].last_run = std::nullopt;
        }
    }

    // time mostly moves forwards in whole seconds, sometimes stands still, and now and then goes back
    void poll()
    {
        using namespace std::chrono_literals;
        const std::size_t step = pick( 10 );
        now_ += step == 0 ? -2s : std::chrono::seconds( step / 2 );
        const auto got = s_.poll( now_ );
        compare_batch(
            "poll at " + std::to_string( std::chrono::duration_cast<std::chrono::seconds>( now_.time_since_epoch() ).count() ) +
                "s",
            got,
            [this]( model_record& r )
            {
                if( !r.period )
                {
                    return false;
                }
                if( !r.last_run )
                {
                    r.last_run = now_;
                    return false;
                }
                if( now_ - *r.last_run < *r.period )
                {
                    return false;
                }
                r.last_run = now_;
                return true;
            }
        );
    }

    void sample()
    {
        constexpr std::array<double, 6> probabilities = { 0.0, 0.3, 0.5, 1.0, -0.1, 1.5 };
        const rule_id                   id            = any_id();
        const double                    p             = probabilities[pick( probabilities.size() )];
        const auto                      want          = expected_error( id, p < 0.0 || p > 1.0 );
        compare( "sample", s_.sample( id, p ), want );
        if( !want )
        {
            records_[id].probability = p;
        }
    }

    void unschedule()
    {
        const rule_id id = any_id();
        s_.unschedule( id );
        records_.erase( id );
    }

    void run_directly()
    {
        if( live_.empty() )
        {
            return;
        }
        model_rule& r   = live_[pick( live_.size() )];
        const auto  got = reg_.run( r.id );
        if( !got.has_value() )
        {
            return fail( "run failed for " + r.name );
        }
        if( r.enabled )
        {
            check_result( got.value(), r );
        }
        else if( got.value().outcome != outcome::disabled )
        {
            fail( "a disabled rule ran: " + r.name );
        }
    }

    void send_signal()
    {
        const std::string signal = signals[pick( signals.size() )];
        const auto        got    = s_.signal( signal );
        compare_batch( "signal '" + signal + "'", got, [&signal]( model_record& r ) { return r.signals.contains( signal ); } );
    }

    void tick()
    {
        const auto got = s_.tick();
        ++ticks_;
        compare_batch(
            "tick " + std::to_string( ticks_ ),
            got,
            [this]( model_record& r ) { return r.ticks && ( ticks_ - r.ticks->second ) % r.ticks->first == 0; }
        );
    }

    template <typename Due>
    void compare_batch( const std::string& operation, const std::vector<result>& got, Due due )
    {
        std::vector<model_rule*> want;
        for( auto it = records_.begin(); it != records_.end(); )
        {
            model_rule* r = find_live( it->first );
            if( !r )
            {
                it = records_.erase( it ); // a removed rule's schedule is dropped
                continue;
            }
            if( due( it->second ) && r->enabled )
            {
                want.push_back( r );
            }
            ++it;
        }
        // live_ is in registration order
        std::ranges::sort( want, {}, [this]( const model_rule* r ) { return r - live_.data(); } );

        // section 13: one draw per triggered, enabled, sampled rule, in registration order
        std::vector<model_rule*> selected;
        for( model_rule* r : want )
        {
            const std::optional<double> p = records_.at( r->id ).probability;
            if( !p || static_cast<double>( draws_() >> 11 ) * 0x1p-53 < *p )
            {
                selected.push_back( r );
            }
        }
        want = std::move( selected );

        if( got.size() != want.size() )
        {
            return fail(
                operation + ": " + std::to_string( got.size() ) + " results, model expects " + std::to_string( want.size() )
            );
        }
        for( std::size_t i = 0; i < got.size() && failure_.empty(); ++i )
        {
            if( got[i].id != want[i]->id )
            {
                return fail(
                    operation + ": result " + std::to_string( i ) + " is " + got[i].name + ", model expects " + want[i]->name
                );
            }
            check_result( got[i], *want[i] );
        }
    }

    void check_result( const result& got, model_rule& r )
    {
        const outcome want = nth_call( r.model_calls++ );
        ++sequence_;
        if( got.outcome != want || got.sequence != sequence_ || *r.calls != r.model_calls )
        {
            fail( r.name + ": outcome, sequence or call count differs from the model" );
        }
    }

    std::mt19937_64                           random_;
    std::mt19937_64                           draws_; // mirrors the scheduler's generator
    registry                                  reg_;
    scheduler                                 s_;
    std::vector<model_rule>                   live_; // registration order; after reg_, so handles go first
    std::vector<rule_id>                      retired_;
    std::unordered_map<rule_id, model_record> records_;
    std::uint64_t                             ticks_     = 0;
    time_point                                now_       = time_point {} + std::chrono::hours( 1000 );
    std::uint64_t                             sequence_  = 0;
    std::uint64_t                             next_name_ = 0;
    std::string                               failure_;
};

std::uint64_t environment_number( const char* name, std::uint64_t fallback )
{
    const char* text = std::getenv( name );
    return text ? std::strtoull( text, nullptr, 10 ) : fallback;
}

} // namespace

TEST_CASE( "26.2 the scheduler matches the reference model over random operation sequences" )
{
    const std::uint64_t replay    = environment_number( "WATCHTOWER_MODEL_SEED", 0 );
    const std::uint64_t sequences = replay ? 1 : environment_number( "WATCHTOWER_MODEL_SEQUENCES", 50 );

    for( std::uint64_t i = 0; i < sequences; ++i )
    {
        const std::uint64_t seed = replay ? replay : 0x5c4ed000 + i;
        harness             h( seed );
        const std::string   failure = h.run( 200 );
        if( !failure.empty() )
        {
            FAIL( "seed " << seed << " (replay with WATCHTOWER_MODEL_SEED=" << seed << "): " << failure );
        }
    }
}
