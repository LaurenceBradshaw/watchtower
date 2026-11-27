// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

// Model-based test (spec section 26.2, D19, D20, D22): seeded random operation sequences are applied
// to the registry and to a plain reference model, and every returned value is compared.
// WATCHTOWER_MODEL_SEQUENCES sets the budget; WATCHTOWER_MODEL_SEED replays one sequence.
#include <watchtower/registry.h>
#include <watchtower/result.h>
#include <watchtower/rule_status.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{

using namespace std::chrono_literals;
using std::chrono::steady_clock;
using std::chrono::system_clock;
using watchtower::errc;
using watchtower::outcome;
using watchtower::registration;
using watchtower::registry;
using watchtower::result;
using watchtower::rule_id;
using watchtower::rule_status;
using watchtower::severity;
using watchtower::verdict;

enum class step_kind
{
    pass,
    fail,
    returns_error,
    returns_false,
    invalid_outcome,
    throws_std,
    throws_other,
};

struct step
{
    step_kind                kind;
    std::chrono::nanoseconds takes;
};

enum class diagnose_kind
{
    text,
    empty,
    throws_std,
    throws_other,
};

struct diagnose_step
{
    diagnose_kind            kind;
    std::chrono::nanoseconds takes; // excluded from the duration (section 12.1 step 7)
};

// Shared by the real check, which consumes it, and the model, which predicts from it.
struct script
{
    std::vector<step>          steps;
    std::size_t                consumed = 0;
    std::vector<diagnose_step> diagnoses; // empty means no diagnose callback
    std::size_t                diagnosed = 0;

    const step& at( std::size_t i ) const
    {
        return steps[i % steps.size()];
    }

    const diagnose_step& diagnose_at( std::size_t i ) const
    {
        return diagnoses[i % diagnoses.size()];
    }
};

// numbered by call, so a stale or repeated value shows
std::string diagnose_text( std::size_t call )
{
    return "diag " + std::to_string( call );
}

struct expected_result
{
    rule_id                                 id {};
    std::string                             name {};
    std::string                             category {};
    severity                                level {};
    outcome                                 result_outcome {};
    std::uint64_t                           sequence {};
    std::chrono::nanoseconds                duration {};
    std::optional<system_clock::time_point> started_at {};
    std::optional<std::string>              message {}; // empty when the library chooses it
    watchtower::context                     context {};
    std::optional<std::string>              exception {};
    std::optional<std::string>              diagnostics {};
    std::optional<std::string>              diagnostics_error {};
};

struct model_stats
{
    std::uint64_t                           evaluations = 0;
    std::uint64_t                           passes      = 0;
    std::uint64_t                           failures    = 0;
    std::uint64_t                           errors      = 0;
    std::uint64_t                           streak      = 0;
    std::optional<outcome>                  last_outcome {};
    std::optional<steady_clock::time_point> last_evaluated {};
    std::optional<steady_clock::time_point> last_passed {};
    std::optional<steady_clock::time_point> last_failed {};
    std::chrono::nanoseconds                max_duration {};
    std::chrono::nanoseconds                total_duration {};

    void record( outcome o, steady_clock::time_point started, std::chrono::nanoseconds took )
    {
        ++evaluations;
        last_outcome   = o;
        last_evaluated = started;
        max_duration   = std::max( max_duration, took );
        total_duration += took;
        if( o == outcome::pass )
        {
            ++passes;
            streak      = 0;
            last_passed = started;
            return;
        }
        ++( o == outcome::fail ? failures : errors );
        ++streak;
        last_failed = started;
    }
};

struct model_rule
{
    rule_id                      id {};
    std::string                  name {};
    std::string                  category {};
    severity                     level {};
    bool                         enabled {};
    std::shared_ptr<script>      plan {};
    std::size_t                  predicted          = 0;
    std::size_t                  diagnose_predicted = 0;
    model_stats                  stats {};
    std::vector<expected_result> history {}; // oldest first
    std::optional<registration>  handle {};  // empty once released
};

const std::vector<std::size_t> capacities = { 0, 1, 2, 5, 32 };

const std::vector<std::string> names      = { "r0", "r1", "r2", "r3", "r4", "r5", "r6", "r7" };
const std::vector<std::string> categories = { "", "a", "b" };

class harness
{
public:
    explicit harness( std::uint64_t seed )
        : random_( seed ),
          capacity_( capacities[pick( capacities.size() )] ),
          retention_( chance( 50 ) ? watchtower::retention::all : watchtower::retention::non_pass ),
          reg_( watchtower::registry_options {
              .history_capacity  = capacity_,
              .history_retention = retention_,
              .steady_now        = [this] { return now_; },
              .wall_now          = [this] { return wall_at( now_ ); },
              .on_observer_error = [this]( const result& r, std::string_view what )
              { hooked_.emplace_back( r.sequence, std::string( what ) ); },
          } )
    {
        add_self_checks();
    }

    harness( const harness& )            = delete;
    harness& operator=( const harness& ) = delete;

    ~harness()
    {
        for( model_rule& r : live_ )
        {
            if( !r.handle )
            {
                static_cast<void>( reg_.remove( r.id ) );
            }
        }
        live_.clear();
    }

    // Returns a description of the first mismatch, or an empty string.
    std::string run( int operations )
    {
        for( int i = 0; i < operations && failure_.empty(); ++i )
        {
            step_once();
            compare_snapshot();
            compare_history();
            run_self_checks();
            compare_observed();
            if( failure_.empty() && now_ != model_now_ )
            {
                failure_ = "the fake clock moved differently from the model";
            }
            if( !failure_.empty() )
            {
                failure_ = "operation " + std::to_string( i ) + " (capacity " + std::to_string( capacity_ ) +
                           ( retention_ == watchtower::retention::all ? ", all" : ", non_pass" ) + "): " + failure_;
            }
        }
        return failure_;
    }

private:
    static system_clock::time_point wall_at( steady_clock::time_point t )
    {
        return system_clock::time_point {} + 1000h + std::chrono::duration_cast<system_clock::duration>( t.time_since_epoch() );
    }

    std::size_t pick( std::size_t n )
    {
        return std::uniform_int_distribution<std::size_t>( 0, n - 1 )( random_ );
    }

    bool chance( int percent )
    {
        return static_cast<int>( pick( 100 ) ) < percent;
    }

    std::shared_ptr<script> make_script()
    {
        std::vector<step_kind> kinds = {
            step_kind::pass,
            step_kind::pass,
            step_kind::fail,
            step_kind::returns_error,
            step_kind::returns_false,
            step_kind::invalid_outcome,
        };
#if defined( __cpp_exceptions )
        kinds.push_back( step_kind::throws_std );
        kinds.push_back( step_kind::throws_other );
#endif
        auto plan = std::make_shared<script>();
        for( std::size_t i = 0, n = 1 + pick( 5 ); i < n; ++i )
        {
            plan->steps.push_back( { kinds[pick( kinds.size() )], std::chrono::nanoseconds( 1 + pick( 1000 ) ) } );
        }

        std::vector<diagnose_kind> diagnose_kinds = { diagnose_kind::text, diagnose_kind::text, diagnose_kind::empty };
#if defined( __cpp_exceptions )
        diagnose_kinds.push_back( diagnose_kind::throws_std );
        diagnose_kinds.push_back( diagnose_kind::throws_other );
#endif
        for( std::size_t i = 0, n = chance( 60 ) ? 1 + pick( 4 ) : 0; i < n; ++i )
        {
            plan->diagnoses.push_back(
                { diagnose_kinds[pick( diagnose_kinds.size() )], std::chrono::nanoseconds( 1 + pick( 1000 ) ) }
            );
        }
        return plan;
    }

    watchtower::check_function make_check( std::shared_ptr<script> plan )
    {
        return [this, plan]() -> verdict
        {
            const step& s = plan->at( plan->consumed++ );
            now_ += s.takes;
            switch( s.kind )
            {
            case step_kind::pass:
                return true;
            case step_kind::fail:
                return verdict::fail( "failed", { { "k", "v" }, { "k", "w" } } );
            case step_kind::returns_error:
                return verdict::error( "broken" );
            case step_kind::returns_false:
                return false;
            case step_kind::invalid_outcome:
            {
                verdict v = verdict::pass();
                v.outcome = static_cast<outcome>( 77 );
                return v;
            }
#if defined( __cpp_exceptions )
            case step_kind::throws_std:
                throw std::runtime_error( "boom" );
            case step_kind::throws_other:
                throw 7;
#else
            default:
                break;
#endif
            }
            return verdict {};
        };
    }

    watchtower::diagnose_function make_diagnose( std::shared_ptr<script> plan )
    {
        if( plan->diagnoses.empty() )
        {
            return {};
        }
        return [this, plan]() -> std::string
        {
            const std::size_t    call = plan->diagnosed++;
            const diagnose_step& d    = plan->diagnose_at( call );
            now_ += d.takes;
            switch( d.kind )
            {
            case diagnose_kind::text:
                return diagnose_text( call );
            case diagnose_kind::empty:
                return std::string();
#if defined( __cpp_exceptions )
            case diagnose_kind::throws_std:
                throw std::runtime_error( diagnose_text( call ) );
            case diagnose_kind::throws_other:
                throw 7;
#else
            default:
                break;
#endif
            }
            return std::string();
        };
    }

    void predict_diagnose( model_rule& r, expected_result& e )
    {
        if( e.result_outcome == outcome::pass || r.plan->diagnoses.empty() )
        {
            return;
        }
        const std::size_t    call = r.diagnose_predicted++;
        const diagnose_step& d    = r.plan->diagnose_at( call );
        model_now_ += d.takes;
        switch( d.kind )
        {
        case diagnose_kind::text:
            e.diagnostics = diagnose_text( call );
            break;
        case diagnose_kind::empty:
            e.diagnostics = std::string();
            break;
        case diagnose_kind::throws_std:
            e.diagnostics_error = diagnose_text( call );
            break;
        case diagnose_kind::throws_other:
            e.diagnostics_error = "unknown exception";
            break;
        }
    }

    expected_result predict( model_rule& r )
    {
        expected_result e { .id = r.id, .name = r.name, .category = r.category, .level = r.level };
        if( !r.enabled )
        {
            e.result_outcome = outcome::disabled;
            e.sequence       = 0;
            e.duration       = 0ns;
            e.message        = std::string();
            return e;
        }

        const step&                    s       = r.plan->at( r.predicted++ );
        const steady_clock::time_point started = model_now_;
        e.started_at                           = wall_at( model_now_ );
        e.duration                             = s.takes;
        model_now_ += s.takes;
        e.sequence = ++model_sequence_;
        for( const model_observer& o : observers_ )
        {
            expected_observed_.emplace_back( o.key, e.sequence ); // the pass is the observers live now, in order
            if( o.throws )
            {
                expected_hooked_.emplace_back( e.sequence, "observer " + std::to_string( o.key ) );
                ++expected_observer_errors_;
            }
        }
        switch( s.kind )
        {
        case step_kind::pass:
            e.result_outcome = outcome::pass;
            e.message        = std::string();
            break;
        case step_kind::fail:
            e.result_outcome = outcome::fail;
            e.message        = "failed";
            e.context        = { { "k", "v" }, { "k", "w" } };
            break;
        case step_kind::returns_error:
            e.result_outcome = outcome::error;
            e.message        = "broken";
            break;
        case step_kind::returns_false:
            e.result_outcome = outcome::fail;
            e.message        = std::string();
            break;
        case step_kind::invalid_outcome:
            e.result_outcome = outcome::error;
            e.message        = "invalid outcome from check";
            break;
        case step_kind::throws_std:
            e.result_outcome = outcome::error;
            e.exception      = "boom";
            break;
        case step_kind::throws_other:
            e.result_outcome = outcome::error;
            e.exception      = "unknown exception";
            break;
        }
        predict_diagnose( r, e );
        r.stats.record( e.result_outcome, started, s.takes );
        if( capacity_ > 0 && ( retention_ == watchtower::retention::all || e.result_outcome != outcome::pass ) )
        {
            r.history.push_back( e );
        }
        if( r.history.size() > capacity_ )
        {
            r.history.erase( r.history.begin() );
        }
        return e;
    }

    void compare( const result& got, const expected_result& want, const std::string& where )
    {
        const std::pair<bool, const char*> fields[] = {
            { got.id == want.id, "id" },
            { got.name == want.name, "name" },
            { got.category == want.category, "category" },
            { got.severity == want.level, "severity" },
            { got.outcome == want.result_outcome, "outcome" },
            { got.sequence == want.sequence, "sequence" },
            { got.duration == want.duration, "duration" },
            { got.started_at == want.started_at, "started_at" },
            { !want.message || got.message == *want.message, "message" },
            { got.context == want.context, "context" },
            { got.exception == want.exception, "exception" },
            { got.diagnostics == want.diagnostics, "diagnostics" },
            { got.diagnostics_error == want.diagnostics_error, "diagnostics_error" },
        };
        for( const auto& [same, field] : fields )
        {
            if( !same && failure_.empty() )
            {
                failure_ = where + " " + want.name + ": " + field + " differs";
            }
        }
    }

    void compare_snapshot()
    {
        if( !failure_.empty() )
        {
            return;
        }
        latest_ = reg_.snapshot();
        if( latest_.size() != live_.size() )
        {
            failure_ =
                "snapshot has " + std::to_string( latest_.size() ) + " rules, expected " + std::to_string( live_.size() );
            return;
        }
        for( std::size_t i = 0; i < live_.size() && failure_.empty(); ++i )
        {
            const rule_status&                 got      = latest_[i];
            const model_rule&                  want     = live_[i];
            const model_stats&                 m        = want.stats;
            const std::pair<bool, const char*> fields[] = {
                { got.id == want.id, "id" },
                { got.name == want.name, "name" },
                { got.category == want.category, "category" },
                { got.severity == want.level, "severity" },
                { got.enabled == want.enabled, "enabled" },
                { got.evaluations == m.evaluations, "evaluations" },
                { got.passes == m.passes, "passes" },
                { got.failures == m.failures, "failures" },
                { got.errors == m.errors, "errors" },
                { got.failure_streak == m.streak, "failure_streak" },
                { got.last_outcome == m.last_outcome, "last_outcome" },
                { got.last_evaluated == m.last_evaluated, "last_evaluated" },
                { got.last_passed == m.last_passed, "last_passed" },
                { got.last_failed == m.last_failed, "last_failed" },
                { got.max_duration == m.max_duration, "max_duration" },
                { got.total_duration == m.total_duration, "total_duration" },
            };
            for( const auto& [same, field] : fields )
            {
                if( !same && failure_.empty() )
                {
                    failure_ = "snapshot of " + want.name + ": " + field + " differs";
                }
            }
        }
    }

    void compare_history()
    {
        if( !failure_.empty() )
        {
            return;
        }
        latest_histories_.clear();
        for( const model_rule& r : live_ )
        {
            const auto got = reg_.history( r.id );
            if( !got.has_value() )
            {
                failure_ = "history of " + r.name + " failed";
                return;
            }
            if( got.value().size() != r.history.size() )
            {
                failure_ = "history of " + r.name + " has " + std::to_string( got.value().size() ) + " results, expected " +
                           std::to_string( r.history.size() );
                return;
            }
            for( std::size_t i = 0; i < r.history.size(); ++i )
            {
                compare( got.value()[i], r.history[i], "history[" + std::to_string( i ) + "]" );
            }
            latest_histories_.push_back( got.value() );
        }
        for( const rule_id id : retired_ )
        {
            const auto got = reg_.history( id );
            if( got.has_value() || got.error().code != errc::unknown_rule )
            {
                failure_ = "history of a removed id returned the wrong result";
                return;
            }
        }
    }

    // Dogfooding (D19): Watchtower rules over the registry's own snapshot.
    void add_self_checks()
    {
        const auto every = [this]( auto holds )
        {
            return [this, holds]() -> verdict
            {
                for( const rule_status& st : latest_ )
                {
                    if( !holds( st ) )
                    {
                        return verdict::fail( "violated", { { "rule", st.name } } );
                    }
                }
                return true;
            };
        };
        const auto every_history = [this]( auto holds )
        {
            return [this, holds]() -> verdict
            {
                for( std::size_t i = 0; i < latest_histories_.size(); ++i )
                {
                    if( !holds( latest_[i], latest_histories_[i] ) )
                    {
                        return verdict::fail( "violated", { { "rule", latest_[i].name } } );
                    }
                }
                return true;
            };
        };
        const auto add_check = [this]( std::string name, watchtower::check_function check )
        { self_checks_.push_back( checker_.add( { .name = std::move( name ), .check = std::move( check ) } ).value() ); };

        add_check(
            "self.counts_add_up",
            every( []( const rule_status& st ) { return st.evaluations == st.passes + st.failures + st.errors; } )
        );
        add_check(
            "self.streak_resets_on_pass",
            every(
                []( const rule_status& st ) {
                    return st.failure_streak <= st.evaluations &&
                           ( st.last_outcome != outcome::pass || st.failure_streak == 0 );
                }
            )
        );
        add_check(
            "self.last_times_match_counts",
            every(
                []( const rule_status& st )
                {
                    return st.last_outcome.has_value() == ( st.evaluations > 0 ) &&
                           st.last_evaluated.has_value() == ( st.evaluations > 0 ) &&
                           st.last_passed.has_value() == ( st.passes > 0 ) &&
                           st.last_failed.has_value() == ( st.failures + st.errors > 0 );
                }
            )
        );
        add_check(
            "self.last_evaluated_is_latest",
            every(
                []( const rule_status& st )
                {
                    return st.evaluations == 0 ||
                           st.last_evaluated == std::max(
                                                    st.last_passed.value_or( steady_clock::time_point::min() ),
                                                    st.last_failed.value_or( steady_clock::time_point::min() )
                                                );
                }
            )
        );
        add_check(
            "self.durations_consistent",
            every(
                []( const rule_status& st )
                {
                    return st.max_duration <= st.total_duration && ( st.evaluations > 0 || st.total_duration == 0ns ) &&
                           ( st.evaluations == 0 ||
                             st.mean_duration().count() ==
                                 st.total_duration.count() / static_cast<std::chrono::nanoseconds::rep>( st.evaluations ) );
                }
            )
        );
        add_check(
            "self.history_bounded",
            every_history(
                [this]( const rule_status& st, const std::vector<result>& h )
                {
                    const std::uint64_t storable =
                        retention_ == watchtower::retention::all ? st.evaluations : st.failures + st.errors;
                    return h.size() == std::min<std::uint64_t>( storable, capacity_ );
                }
            )
        );
        add_check(
            "self.history_sequences_increase",
            every_history(
                []( const rule_status&, const std::vector<result>& h )
                {
                    return std::ranges::all_of( h, []( const result& r ) { return r.sequence != 0; } ) &&
                           std::ranges::adjacent_find(
                               h, []( const result& a, const result& b ) { return a.sequence >= b.sequence; }
                           ) == h.end();
                }
            )
        );
        add_check(
            "self.history_belongs_to_rule",
            every_history(
                [this]( const rule_status& st, const std::vector<result>& h )
                {
                    return std::ranges::all_of(
                               h,
                               [&st]( const result& r )
                               {
                                   return r.id == st.id && r.name == st.name &&
                                          ( r.outcome == outcome::pass || r.outcome == outcome::fail ||
                                            r.outcome == outcome::error );
                               }
                           ) &&
                           ( retention_ == watchtower::retention::non_pass || h.empty() || h.back().outcome == st.last_outcome
                           );
                }
            )
        );
        add_check(
            "self.non_pass_stores_no_pass",
            every_history(
                [this]( const rule_status&, const std::vector<result>& h )
                {
                    return retention_ == watchtower::retention::all ||
                           std::ranges::none_of( h, []( const result& r ) { return r.outcome == outcome::pass; } );
                }
            )
        );
        add_check(
            "self.diagnostics_only_on_failures",
            every_history(
                []( const rule_status&, const std::vector<result>& h )
                {
                    return std::ranges::all_of(
                        h,
                        []( const result& r )
                        {
                            const bool any  = r.diagnostics.has_value() || r.diagnostics_error.has_value();
                            const bool both = r.diagnostics.has_value() && r.diagnostics_error.has_value();
                            return !both && ( r.outcome != outcome::pass || !any );
                        }
                    );
                }
            )
        );
    }

    void run_self_checks()
    {
        if( !failure_.empty() )
        {
            return;
        }
        for( const result& r : checker_.run_all() )
        {
            if( r.outcome != outcome::pass && failure_.empty() )
            {
                failure_ = "self-check " + r.name + " failed for " +
                           ( r.context.empty() ? "" : watchtower::to_string( r.context[0].second ) );
            }
        }
    }

    void compare_batch( const std::vector<result>& got, std::vector<expected_result> want, const std::string& where )
    {
        if( got.size() != want.size() )
        {
            failure_ = where + ": " + std::to_string( got.size() ) + " results, expected " + std::to_string( want.size() );
            return;
        }
        for( std::size_t i = 0; i < got.size(); ++i )
        {
            compare( got[i], want[i], where );
        }
    }

    std::vector<expected_result> predict_batch( std::optional<std::string> category )
    {
        std::vector<expected_result> want;
        if( category && category->empty() )
        {
            return want;
        }
        for( model_rule& r : live_ )
        {
            if( r.enabled && ( !category || r.category == *category ) )
            {
                want.push_back( predict( r ) );
            }
        }
        return want;
    }

    model_rule* live_by_id( rule_id id )
    {
        const auto found = std::ranges::find_if( live_, [id]( const model_rule& r ) { return r.id == id; } );
        return found == live_.end() ? nullptr : &*found;
    }

    rule_id any_id()
    {
        const std::size_t choice = pick( 10 );
        if( choice < 6 && !live_.empty() )
        {
            return live_[pick( live_.size() )].id;
        }
        if( choice < 9 && !retired_.empty() )
        {
            return retired_[pick( retired_.size() )];
        }
        return rule_id {};
    }

    void retire( rule_id id )
    {
        const auto found = std::ranges::find_if( live_, [id]( const model_rule& r ) { return r.id == id; } );
        retired_.push_back( id );
        std::optional<registration> handle = std::move( found->handle );
        live_.erase( found );
        handle.reset(); // its rule is already gone; destroying it must be harmless
    }

    void expect_error( const watchtower::expected<void>& got, std::optional<errc> want, const char* operation )
    {
        if( want ? got.has_value() || got.error().code != *want : !got.has_value() )
        {
            failure_ = std::string( operation ) + " returned the wrong result";
        }
    }

    void step_once()
    {
        switch( pick( 16 ) )
        {
        case 0:
        case 1:
            return add();
        case 2:
            return remove();
        case 3:
            return drop_handle();
        case 4:
            return release_handle();
        case 5:
            return toggle( true );
        case 6:
            return toggle( false );
        case 7:
            return find();
        case 8:
            return run_one();
        case 9:
            return run_category();
        case 10:
            return run_burst();
        case 11:
            return clear_one();
        case 12:
            return clear_everything();
        case 13:
            return add_observer();
        case 14:
            return drop_or_release_observer();
        default:
            return run_all();
        }
    }

    void add_observer()
    {
        if( observers_.size() >= 4 )
        {
            return;
        }
        const std::uint64_t key = next_observer_key_++;
#if defined( __cpp_exceptions )
        const bool throws = chance( 30 );
#else
        bool throws = false; // not const, so the lambda still captures it
#endif
        observers_.push_back(
            { .key    = key,
              .throws = throws,
              .handle = reg_.add_observer(
                  [this, key, throws]( const result& r )
                  {
                      observed_.emplace_back( key, r.sequence );
                      if( throws )
                      {
                          throw_from_observer( key );
                      }
                  }
              ) }
        );
    }

    // a released observer stays in the pass until the registry goes
    void drop_or_release_observer()
    {
        std::vector<std::size_t> held;
        for( std::size_t i = 0; i < observers_.size(); ++i )
        {
            if( observers_[i].handle )
            {
                held.push_back( i );
            }
        }
        if( held.empty() )
        {
            return;
        }
        const std::size_t i = held[pick( held.size() )];
        if( chance( 25 ) )
        {
            observers_[i].handle->release();
            observers_[i].handle.reset();
        }
        else
        {
            observers_.erase( observers_.begin() + static_cast<std::ptrdiff_t>( i ) );
        }
    }

    static void throw_from_observer( [[maybe_unused]] std::uint64_t key )
    {
#if defined( __cpp_exceptions )
        throw std::runtime_error( "observer " + std::to_string( key ) );
#endif
    }

    void compare_observed()
    {
        if( failure_.empty() && observed_ != expected_observed_ )
        {
            failure_ = "observers received " + std::to_string( observed_.size() ) + " results, model expects " +
                       std::to_string( expected_observed_.size() );
        }
        if( failure_.empty() && hooked_ != expected_hooked_ )
        {
            failure_ = "on_observer_error was called " + std::to_string( hooked_.size() ) + " times, model expects " +
                       std::to_string( expected_hooked_.size() );
        }
        if( failure_.empty() && reg_.observer_error_count() != expected_observer_errors_ )
        {
            failure_ = "observer_error_count is " + std::to_string( reg_.observer_error_count() ) + ", model expects " +
                       std::to_string( expected_observer_errors_ );
        }
        observed_.clear();
        expected_observed_.clear();
        hooked_.clear();
        expected_hooked_.clear();
    }

    void add()
    {
        const bool  bad_name     = chance( 5 );
        const bool  bad_category = chance( 5 );
        const bool  no_check     = chance( 5 );
        std::string name         = bad_name ? "bad name" : names[pick( names.size() )];
        std::string category     = bad_category ? "a b" : categories[pick( categories.size() )];
        const auto  level        = static_cast<severity>( pick( 4 ) );
        const bool  enabled      = !chance( 20 );
        auto        plan         = make_script();

        auto added = reg_.add(
            { .name     = name,
              .category = category,
              .severity = level,
              .check    = no_check ? watchtower::check_function {} : make_check( plan ),
              .diagnose = make_diagnose( plan ),
              .enabled  = enabled }
        );

        const bool duplicate = std::ranges::any_of( live_, [&]( const model_rule& r ) { return r.name == name; } );
        if( bad_name || bad_category || no_check || duplicate )
        {
            const errc want = bad_name || bad_category || no_check ? errc::invalid_definition : errc::duplicate_name;
            if( added.has_value() || added.error().code != want )
            {
                failure_ = "add " + name + " returned the wrong result";
            }
            return;
        }
        if( !added.has_value() )
        {
            failure_ = "add " + name + " failed";
            return;
        }

        const rule_id id = added.value().id();
        const bool    reused =
            std::ranges::find( retired_, id ) != retired_.end() || live_by_id( id ) != nullptr || id == rule_id {};
        if( reused )
        {
            failure_ = "add " + name + " reused an id";
            return;
        }
        live_.push_back(
            { .id       = id,
              .name     = name,
              .category = category,
              .level    = level,
              .enabled  = enabled,
              .plan     = plan,
              .handle   = std::move( added ).value() }
        );
    }

    void remove()
    {
        const rule_id id   = any_id();
        const bool    live = live_by_id( id ) != nullptr;
        expect_error( reg_.remove( id ), live ? std::nullopt : std::optional( errc::unknown_rule ), "remove" );
        if( live )
        {
            retire( id );
        }
    }

    void drop_handle()
    {
        if( live_.empty() )
        {
            return;
        }
        model_rule& r = live_[pick( live_.size() )];
        if( r.handle )
        {
            const rule_id id = r.id;
            r.handle.reset();
            retire( id );
        }
    }

    void release_handle()
    {
        if( live_.empty() )
        {
            return;
        }
        model_rule& r = live_[pick( live_.size() )];
        if( r.handle && r.handle->release() != r.id )
        {
            failure_ = "release returned the wrong id";
        }
        r.handle.reset();
    }

    void toggle( bool on )
    {
        const rule_id id = any_id();
        model_rule*   r  = live_by_id( id );
        expect_error(
            on ? reg_.enable( id ) : reg_.disable( id ),
            r ? std::nullopt : std::optional( errc::unknown_rule ),
            on ? "enable" : "disable"
        );
        if( r )
        {
            r->enabled = on;
        }
    }

    void find()
    {
        const std::string& name  = names[pick( names.size() )];
        const auto         found = std::ranges::find_if( live_, [&]( const model_rule& r ) { return r.name == name; } );
        const std::optional<rule_id> want = found == live_.end() ? std::nullopt : std::optional<rule_id>( found->id );
        if( reg_.find( name ) != want )
        {
            failure_ = "find " + name + " returned the wrong id";
        }
    }

    void run_one()
    {
        const rule_id id  = any_id();
        model_rule*   r   = live_by_id( id );
        const auto    got = reg_.run( id );
        if( !r )
        {
            if( got.has_value() || got.error().code != errc::unknown_rule )
            {
                failure_ = "run of an unknown id returned the wrong result";
            }
            return;
        }
        if( !got.has_value() )
        {
            failure_ = "run " + r->name + " failed";
            return;
        }
        compare( got.value(), predict( *r ), "run" );
    }

    // long enough to wrap the history ring, which random runs alone rarely do
    void run_burst()
    {
        if( !live_.empty() )
        {
            run_burst( live_[pick( live_.size() )] );
        }
    }

    void run_burst( model_rule& r )
    {
        const std::size_t n = 1 + pick( capacity_ + 8 );
        for( std::size_t i = 0; i < n && failure_.empty(); ++i )
        {
            const auto got = reg_.run( r.id );
            if( !got.has_value() )
            {
                failure_ = "run " + r.name + " failed";
                return;
            }
            compare( got.value(), predict( r ), "burst" );
        }
    }

    static void forget( model_rule& r )
    {
        r.stats   = {};
        r.history = {};
    }

    // half the time wraps the ring, clears it, and wraps it again, which random runs alone rarely do
    void clear_one()
    {
        const rule_id id     = any_id();
        model_rule*   r      = live_by_id( id );
        const bool    around = r && chance( 50 );
        if( around )
        {
            run_burst( *r );
        }
        if( !failure_.empty() )
        {
            return;
        }
        expect_error( reg_.clear( id ), r ? std::nullopt : std::optional( errc::unknown_rule ), "clear" );
        if( r )
        {
            forget( *r );
        }
        if( around )
        {
            run_burst( *r );
        }
    }

    void clear_everything()
    {
        reg_.clear_all();
        for( model_rule& r : live_ )
        {
            forget( r );
        }
    }

    void run_category()
    {
        std::vector<std::string> choices = categories;
        choices.emplace_back( "missing" );
        const std::string& category = choices[pick( choices.size() )];
        const auto         got      = reg_.run_category( category );
        compare_batch( got, predict_batch( category ), "run_category " + category );
    }

    void run_all()
    {
        const auto got = reg_.run_all();
        compare_batch( got, predict_batch( {} ), "run_all" );
    }

    std::mt19937_64          random_;
    std::size_t              capacity_;
    watchtower::retention    retention_;
    steady_clock::time_point now_ {};
    steady_clock::time_point model_now_ {};
    std::uint64_t            model_sequence_ = 0;
    std::string              failure_;
    std::vector<rule_id>     retired_;
    registry                 reg_;
    std::vector<model_rule>  live_; // after reg_: handles are destroyed before the registry

    struct model_observer
    {
        std::uint64_t                                    key;
        bool                                             throws = false;
        std::optional<watchtower::observer_registration> handle; // empty once released
    };
    std::vector<model_observer>                          observers_; // after reg_, like live_
    std::uint64_t                                        next_observer_key_ = 0;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> observed_;          // observer key, sequence
    std::vector<std::pair<std::uint64_t, std::uint64_t>> expected_observed_; // as the model predicts
    std::vector<std::pair<std::uint64_t, std::string>>   hooked_;            // sequence, what
    std::vector<std::pair<std::uint64_t, std::string>>   expected_hooked_;
    std::uint64_t                                        expected_observer_errors_ = 0;
    std::vector<rule_status>                             latest_;
    std::vector<std::vector<result>>                     latest_histories_; // parallel to latest_
    registry                                             checker_;
    std::vector<registration>                            self_checks_;
};

std::uint64_t environment_number( const char* name, std::uint64_t fallback )
{
    const char* text = std::getenv( name );
    return text ? std::strtoull( text, nullptr, 10 ) : fallback;
}

} // namespace

TEST_CASE( "26.2 the registry matches the reference model over random operation sequences" )
{
    const std::uint64_t replay    = environment_number( "WATCHTOWER_MODEL_SEED", 0 );
    const std::uint64_t sequences = replay ? 1 : environment_number( "WATCHTOWER_MODEL_SEQUENCES", 50 );

    for( std::uint64_t i = 0; i < sequences; ++i )
    {
        const std::uint64_t seed = replay ? replay : 0x5eed0000 + i;
        harness             h( seed );
        const std::string   failure = h.run( 200 );
        if( !failure.empty() )
        {
            FAIL( "seed " << seed << " (replay with WATCHTOWER_MODEL_SEED=" << seed << "): " << failure );
        }
    }
}
