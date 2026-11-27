// Copyright 2026 Laurence Bradshaw

#include <watchtower/registry.h>

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <exception>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace watchtower
{

namespace
{

constexpr std::size_t max_name_length = 128;

// keyed by entry address, not slot index, since a slot can be reused mid-check
struct in_flight_mark
{
    const registry* owner;
    const void*     entry;

    bool operator==( const in_flight_mark& ) const = default;
};

// rules being evaluated on this thread, innermost last
thread_local std::vector<in_flight_mark> in_flight;

bool is_in_flight( const in_flight_mark& mark )
{
    return std::ranges::find( in_flight, mark ) != in_flight.end();
}

class in_flight_guard
{
public:
    explicit in_flight_guard( in_flight_mark mark )
    {
        in_flight.push_back( mark );
    }

    in_flight_guard( const in_flight_guard& )            = delete;
    in_flight_guard& operator=( const in_flight_guard& ) = delete;

    ~in_flight_guard()
    {
        in_flight.pop_back();
    }
};

template <typename F>
class scope_exit
{
public:
    explicit scope_exit( F f )
        : f_( std::move( f ) )
    {
    }

    scope_exit( const scope_exit& )            = delete;
    scope_exit& operator=( const scope_exit& ) = delete;

    ~scope_exit()
    {
        f_();
    }

private:
    F f_;
};

// grows geometrically, so later push_backs within capacity cannot throw
template <typename T>
void make_room( std::vector<T>& v )
{
    if( v.size() == v.capacity() )
    {
        v.reserve( std::max<std::size_t>( 8, v.capacity() * 2 ) );
    }
}

bool is_name_char( char c )
{
    return ( c >= 'A' && c <= 'Z' ) || ( c >= 'a' && c <= 'z' ) || ( c >= '0' && c <= '9' ) || c == '_' || c == '.' || c == '-';
}

bool is_valid_name( std::string_view name )
{
    return !name.empty() && name.size() <= max_name_length && std::ranges::all_of( name, is_name_char );
}

bool is_valid_category( std::string_view category )
{
    return category.empty() || is_valid_name( category );
}

// aggregates count every recorded result; history keeps only what the options ask for (section 14)
bool is_kept_in_history( const registry_options& options, outcome o )
{
    return options.history_capacity > 0 && ( options.history_retention == retention::all || o != outcome::pass );
}

} // namespace

registry::~registry()
{
    assert( live_handles_ == 0 );
}

expected<registration> registry::add( rule definition )
{
    if( !is_valid_name( definition.name ) )
    {
        return error { errc::invalid_definition, "add: invalid name '" + definition.name + "'" };
    }

    if( !is_valid_category( definition.category ) )
    {
        return error {
            errc::invalid_definition,
            "add: rule '" + definition.name + "' has an invalid category '" + definition.category + "'"
        };
    }

    if( !definition.check )
    {
        return error { errc::invalid_definition, "add: rule '" + definition.name + "' has no check" };
    }

    // allocated before locking and before any container changes, so a failure leaves the registry untouched
    auto        added = std::make_shared<entry>( entry { std::move( definition ) } );
    const rule& d     = added->definition_;

    const std::lock_guard lock( mutex_ );
    if( names_.contains( d.name ) )
    {
        return error { errc::duplicate_name, "add: a rule named '" + d.name + "' already exists" };
    }
    added->registered_ = ++registrations_;

    // reserve first, so nothing after names_.emplace can throw
    make_room( order_ );
    const bool reuse = !free_slots_.empty();
    if( !reuse )
    {
        make_room( slots_ );
        free_slots_.reserve( slots_.capacity() ); // remove then pushes without allocating
    }
    const std::uint32_t index = reuse ? free_slots_.back() : static_cast<std::uint32_t>( slots_.size() );

    names_.emplace( d.name, index );
    if( reuse )
    {
        free_slots_.pop_back();
    }
    else
    {
        slots_.emplace_back();
    }
    slots_[index].entry_ = std::move( added );
    order_.push_back( index );
    live_handles_ += 1;
    return registration( *this, rule_id( index, slots_[index].generation_ ) );
}

std::optional<rule_id> registry::find( std::string_view name ) const
{
    const std::lock_guard lock( mutex_ );
    if( auto it = names_.find( name ); it != names_.end() )
    {
        const std::uint32_t index = it->second;
        return rule_id( index, slots_[index].generation_ );
    }

    return std::nullopt;
}

expected<void> registry::enable( rule_id id )
{
    const std::lock_guard lock( mutex_ );
    entry*                e = resolve( id );
    if( !e )
    {
        return unknown( "enable", id );
    }

    e->definition_.enabled = true;
    return {};
}

expected<void> registry::disable( rule_id id )
{
    const std::lock_guard lock( mutex_ );
    entry*                e = resolve( id );
    if( !e )
    {
        return unknown( "disable", id );
    }

    e->definition_.enabled = false;
    return {};
}

expected<void> registry::remove( rule_id id )
{
    if( !unlink_and_wait( id ) )
    {
        return unknown( "remove", id );
    }
    return {};
}

expected<std::vector<result>> registry::history( rule_id id ) const
{
    const std::lock_guard lock( mutex_ );
    const entry*          e = resolve( id );
    if( !e )
    {
        return unknown( "history", id );
    }

    // history_next_ is the oldest result once the ring is full, and 0 before
    const std::vector<result>& ring = e->history_;
    std::vector<result>        oldest_first;
    oldest_first.reserve( ring.size() );
    oldest_first.insert( oldest_first.end(), ring.begin() + static_cast<std::ptrdiff_t>( e->history_next_ ), ring.end() );
    oldest_first.insert( oldest_first.end(), ring.begin(), ring.begin() + static_cast<std::ptrdiff_t>( e->history_next_ ) );
    return oldest_first;
}

// an evaluation in flight is not waited for; it is recorded when it finishes (D20)
expected<void> registry::clear( rule_id id )
{
    const std::lock_guard lock( mutex_ );
    entry*                e = resolve( id );
    if( !e )
    {
        return unknown( "clear", id );
    }

    e->forget_results();
    return {};
}

void registry::clear_all()
{
    const std::lock_guard lock( mutex_ );
    for( const std::uint32_t index : order_ )
    {
        slots_[index].entry_->forget_results();
    }
}

std::vector<rule_status> registry::snapshot() const
{
    std::vector<rule_status> snapshot;
    {
        const std::lock_guard lock( mutex_ );
        snapshot.reserve( order_.size() );

        for( const std::uint32_t index : order_ )
        {
            const slot&       s = slots_[index];
            const entry&      e = *s.entry_;
            const aggregates& a = e.aggregates_;
            snapshot.push_back( rule_status {
                .id             = rule_id( index, s.generation_ ),
                .name           = e.definition_.name,
                .category       = e.definition_.category,
                .severity       = e.definition_.severity,
                .enabled        = e.definition_.enabled,
                .evaluations    = a.evaluations,
                .passes         = a.passes,
                .failures       = a.failures,
                .errors         = a.errors,
                .failure_streak = a.failure_streak,
                .last_outcome   = a.last_outcome,
                .last_evaluated = a.last_evaluated,
                .last_passed    = a.last_passed,
                .last_failed    = a.last_failed,
                .max_duration   = a.max_duration,
                .total_duration = a.total_duration
            } );
        }
    }

    return snapshot;
}

// Blocks until evaluations on other threads finish; deadlocks if the caller holds a lock a running check needs,
// or if two checks on different threads each remove the other's rule.
bool registry::unlink_and_wait( rule_id id ) noexcept
{
    std::shared_ptr<entry> removed; // released after unlocking, as freeing it runs user destructors
    {
        std::unique_lock lock( mutex_ );
        if( !resolve( id ) )
        {
            return false;
        }

        removed = std::move( slots_[id.index_].entry_ );
        names_.erase( removed->definition_.name );
        std::erase( order_, id.index_ );

        // 0 is reserved for the default rule_id
        if( ++slots_[id.index_].generation_ == 0 )
        {
            slots_[id.index_].generation_ = 1;
        }
        free_slots_.push_back( id.index_ ); // within the capacity add reserved

        // removing a rule this thread is evaluating returns at once; its evaluation finishes the removal
        if( !is_in_flight( { this, removed.get() } ) )
        {
            idle_.wait( lock, [&removed] { return removed->in_flight_ == 0; } );
        }
    }
    return true;
}

expected<result> registry::run( rule_id id )
{
    std::shared_ptr<entry> evaluating;
    result                 r;
    {
        const std::lock_guard lock( mutex_ );
        entry*                e = resolve( id );
        if( !e )
        {
            return unknown( "run", id );
        }

        r.id       = id;
        r.name     = e->definition_.name;
        r.category = e->definition_.category;
        r.severity = e->definition_.severity;

        if( !e->definition_.enabled )
        {
            r.outcome = watchtower::outcome::disabled;
            return r;
        }

        if( is_in_flight( { this, e } ) )
        {
            r.outcome = watchtower::outcome::error;
            r.message = "recursive evaluation";
            return r;
        }

        evaluating = slots_[id.index_].entry_;
        ++evaluating->in_flight_;
    }
    // ends the evaluation on every path, so a waiting remove is never stranded
    const scope_exit finish_evaluation(
        [this, &evaluating]
        {
            const std::lock_guard lock( mutex_ );
            --evaluating->in_flight_;
            // a waiting remover then holds the last reference, so the definition is freed before remove returns
            if( evaluating.use_count() > 1 )
            {
                evaluating.reset();
            }
            idle_.notify_all();
        }
    );
    const in_flight_guard guard( { this, evaluating.get() } );

    std::optional<std::chrono::system_clock::time_point> wall_start   = wall_now();
    std::chrono::steady_clock::time_point                steady_start = steady_now();

    verdict                    v;
    std::optional<std::string> exception;
#if defined( __cpp_exceptions )
    try
    {
#endif
        v = evaluating->definition_.check();
#if defined( __cpp_exceptions )
    }
    catch( const std::exception& thrown )
    {
        v         = verdict::error( "check threw an exception" );
        exception = thrown.what();
    }
    catch( ... )
    {
        v         = verdict::error( "check threw an exception" );
        exception = "unknown exception";
    }
#endif

    std::chrono::steady_clock::time_point steady_end = steady_now();
    std::chrono::nanoseconds duration = std::chrono::duration_cast<std::chrono::nanoseconds>( steady_end - steady_start );

    if( v.outcome != watchtower::outcome::pass && v.outcome != watchtower::outcome::fail &&
        v.outcome != watchtower::outcome::error )
    {
        v = verdict::error( "invalid outcome from check" );
    }

    r.outcome    = v.outcome;
    r.started_at = wall_start;
    r.duration   = duration;
    r.message    = std::move( v.message );
    r.context    = std::move( v.context );
    r.exception  = std::move( exception );

    // after the duration is taken, so diagnose time is excluded
    if( r.outcome != watchtower::outcome::pass && evaluating->definition_.diagnose )
    {
#if defined( __cpp_exceptions )
        try
        {
#endif
            r.diagnostics = evaluating->definition_.diagnose();
#if defined( __cpp_exceptions )
        }
        catch( const std::exception& thrown )
        {
            r.diagnostics_error = thrown.what();
        }
        catch( ... )
        {
            r.diagnostics_error = "unknown exception";
        }
#endif
    }

    {
        const std::lock_guard lock( mutex_ );
        r.sequence = ++sequence_counter_;

        aggregates& a = evaluating->aggregates_;
        ++a.evaluations;
        if( r.outcome == watchtower::outcome::pass )
        {
            ++a.passes;
            a.failure_streak = 0;
            a.last_passed    = steady_start;
        }
        else
        {
            ++( r.outcome == watchtower::outcome::fail ? a.failures : a.errors );
            ++a.failure_streak;
            a.last_failed = steady_start;
        }
        a.last_outcome   = r.outcome;
        a.last_evaluated = steady_start;
        a.max_duration   = std::max( a.max_duration, duration );
        a.total_duration += duration;

        if( is_kept_in_history( options_, r.outcome ) )
        {
            std::vector<result>& h = evaluating->history_;
            if( h.size() < options_.history_capacity )
            {
                h.push_back( r );
            }
            else
            {
                h[evaluating->history_next_] = r;
                evaluating->history_next_    = ( evaluating->history_next_ + 1 ) % options_.history_capacity;
            }
        }
    }
    return r;
}

// checks may add or remove rules, so run from a snapshot rather than walking order_
template <typename Predicate>
std::vector<result> registry::run_matching( Predicate matches )
{
    std::vector<rule_id> ids;
    {
        const std::lock_guard lock( mutex_ );
        ids.reserve( order_.size() );
        for( const std::uint32_t index : order_ )
        {
            const entry& e = *slots_[index].entry_;
            if( e.definition_.enabled && matches( e.definition_ ) )
            {
                ids.push_back( rule_id( index, slots_[index].generation_ ) );
            }
        }
    }

    std::vector<result> results;
    results.reserve( ids.size() );
    for( const rule_id id : ids )
    {
        auto r = run( id );
        if( r.has_value() && r.value().outcome != watchtower::outcome::disabled )
        {
            results.push_back( std::move( r ).value() );
        }
    }
    return results;
}

std::vector<result> registry::run_category( std::string_view category )
{
    if( category.empty() )
    {
        return {};
    }
    return run_matching( [category]( const rule& definition ) { return definition.category == category; } );
}

std::vector<result> registry::run_all()
{
    return run_matching( []( const rule& ) { return true; } );
}

std::chrono::steady_clock::time_point registry::steady_now() const
{
    return options_.steady_now ? options_.steady_now() : std::chrono::steady_clock::now();
}

std::optional<std::chrono::system_clock::time_point> registry::wall_now() const
{
    if( !options_.wall_now )
    {
        return std::nullopt;
    }
    return options_.wall_now();
}

bool registry::is_live( rule_id id ) const noexcept
{
    const std::lock_guard lock( mutex_ );
    return resolve( id ) != nullptr;
}

// one lock for the whole batch; a disabled rule costs one flag check (section 19)
registry::selection registry::select_enabled( std::span<const rule_id> wanted ) const
{
    selection                                      chosen;
    std::vector<std::pair<std::uint64_t, rule_id>> by_registration;
    by_registration.reserve( wanted.size() );
    {
        const std::lock_guard lock( mutex_ );
        for( const rule_id id : wanted )
        {
            if( const entry* e = resolve( id ); !e )
            {
                chosen.gone.push_back( id );
            }
            else if( e->definition_.enabled )
            {
                by_registration.emplace_back( e->registered_, id );
            }
        }
    }

    std::ranges::sort( by_registration, {}, &std::pair<std::uint64_t, rule_id>::first );
    chosen.enabled.reserve( by_registration.size() );
    for( const auto& keyed : by_registration )
    {
        chosen.enabled.push_back( keyed.second );
    }
    return chosen;
}

registry::entry* registry::resolve( rule_id id ) const
{
    if( id.index_ >= slots_.size() )
    {
        return nullptr;
    }

    const slot& s = slots_[id.index_];
    if( !s.entry_ || s.generation_ != id.generation_ )
    {
        return nullptr;
    }

    return s.entry_.get();
}

error registry::unknown( std::string_view operation, rule_id id )
{
    return error {
        errc::unknown_rule,
        std::string( operation ) + ": unknown rule " + std::to_string( id.index_ ) + "." + std::to_string( id.generation_ )
    };
}

rule_id registration::release() noexcept
{
    registry* owner = std::exchange( owner_, nullptr );
    if( owner )
    {
        owner->live_handles_ -= 1;
    }
    return id_;
}

void registration::drop() noexcept
{
    if( owner_ )
    {
        owner_->live_handles_ -= 1;
        static_cast<void>( owner_->unlink_and_wait( id_ ) ); // an already-removed rule is fine
        owner_ = nullptr;
    }
}

} // namespace watchtower
