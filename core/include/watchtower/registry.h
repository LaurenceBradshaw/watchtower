// Copyright 2026 Laurence Bradshaw
// SPDX-License-Identifier: BSL-1.0

#pragma once
#include <watchtower/expected.h>
#include <watchtower/result.h>
#include <watchtower/rule.h>
#include <watchtower/rule_status.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace watchtower
{

class registry;

// Owns a rule: destroying it removes the rule, with the same waiting as registry::remove (section 17.3).
// Store it as the last data member of the object the rule's callbacks use, so the rule goes first.
// Move-only. Moving from it leaves it empty. Destruction never throws and allocates nothing.
class [[nodiscard]] registration
{
public:
    registration( registration&& other ) noexcept
        : owner_( std::exchange( other.owner_, nullptr ) ),
          id_( other.id_ )
    {
    }

    // removes the rule held before, as destruction does
    registration& operator=( registration&& other ) noexcept
    {
        if( this != &other )
        {
            drop();
            owner_ = std::exchange( other.owner_, nullptr );
            id_    = other.id_;
        }
        return *this;
    }

    registration( const registration& )            = delete;
    registration& operator=( const registration& ) = delete;

    ~registration()
    {
        drop();
    }

    [[nodiscard]] rule_id id() const noexcept
    {
        return id_;
    }

    // detaches: the rule stays registered until registry::remove or the registry's destruction
    rule_id release() noexcept;

private:
    registration( registry& owner, rule_id id )
        : owner_( &owner ),
          id_( id )
    {
    }

    void drop() noexcept;

    friend class registry;

    registry* owner_ = nullptr;
    rule_id   id_ {};
};

// Which recorded results history keeps: every one, or only fail and error. Aggregates count every result either way.
enum class retention
{
    all,
    non_pass
};

// Called with each recorded result, on the evaluating thread, with no registry lock held (section 16).
// Observers can be called concurrently, so code inside one must be safe for that.
using observer = std::function<void( const result& )>;

// Owns an observer: destroying it removes the observer. It waits for passes that include the observer on other
// threads, and defers if this thread is in one (section 16). Move-only. Destruction allocates the new observer list,
// so running out of memory there terminates.
class [[nodiscard]] observer_registration
{
public:
    observer_registration( observer_registration&& other ) noexcept
        : owner_( std::exchange( other.owner_, nullptr ) ),
          key_( other.key_ )
    {
    }

    // removes the observer held before, as destruction does
    observer_registration& operator=( observer_registration&& other ) noexcept
    {
        if( this != &other )
        {
            drop();
            owner_ = std::exchange( other.owner_, nullptr );
            key_   = other.key_;
        }
        return *this;
    }

    observer_registration( const observer_registration& )            = delete;
    observer_registration& operator=( const observer_registration& ) = delete;

    ~observer_registration()
    {
        drop();
    }

    void release() noexcept; // detach: the observer stays until the registry is destroyed

private:
    observer_registration( registry& owner, std::uint64_t key )
        : owner_( &owner ),
          key_( key )
    {
    }

    void drop() noexcept;

    friend class registry;

    registry*     owner_ = nullptr;
    std::uint64_t key_   = 0;
};

// Fixed when the registry is constructed. Construct with designated initialisers. The clocks and the hook are called
// from whichever threads evaluate rules, possibly concurrently.
struct registry_options
{
    std::size_t                                                   history_capacity  = 32; // per rule; 0 disables history
    retention                                                     history_retention = retention::all;
    std::function<std::chrono::steady_clock::time_point()>        steady_now {};        // empty: steady_clock::now
    std::function<std::chrono::system_clock::time_point()>        wall_now {};          // empty: no started_at
    std::function<void( const result& r, std::string_view what )> on_observer_error {}; // its exceptions are dropped
};

class scheduler;

// Owns rules, their state and history, and evaluates them (section 11.2).
// Thread-safety: every member function may be called concurrently from any thread, including from inside checks,
// diagnose callbacks and observers. No lock is held while a callback runs, and changes apply to evaluations that
// start afterwards (section 17.1).
// Exceptions: API errors are returned, never thrown. Exceptions from callbacks are caught (section 12.2). Running out
// of memory throws std::bad_alloc, and a failed add leaves the registry unchanged.
// Complexity: n is the number of rules.
class registry
{
public:
    explicit registry( registry_options options = {} )
        : options_( std::move( options ) )
    {
    }

    registry( const registry& )            = delete;
    registry& operator=( const registry& ) = delete;
    registry( registry&& )                 = delete;
    registry& operator=( registry&& )      = delete;

    // precondition: no registration or observer_registration it issued is alive (debug builds assert), and no
    // other call on it is in progress
    ~registry();

    // Errors: invalid_definition for an invalid name or category or an empty check; duplicate_name. O(log n).
    expected<registration> add( rule definition );

    // nullopt for an unknown name. O(log n).
    [[nodiscard]] std::optional<rule_id> find( std::string_view name ) const;

    // Errors: unknown_rule. O(1). A disabled rule costs one flag check when a batch reaches it.
    expected<void> enable( rule_id id );
    expected<void> disable( rule_id id );

    // Waits for the rule's evaluations on other threads, including their observers, then destroys its definition.
    // If this thread is evaluating the rule, removal is deferred to the end of that evaluation and it returns at once.
    // Deadlocks if this thread holds a lock that a running evaluation of the rule needs (section 17.3).
    // Errors: unknown_rule. O(n), plus the wait.
    expected<void> remove( rule_id id );

    // A copy of every rule's status, in registration order. O(n).
    [[nodiscard]] std::vector<rule_status> snapshot() const;

    // A copy of the rule's stored results, oldest first. Errors: unknown_rule. O(history capacity).
    expected<std::vector<result>> history( rule_id id ) const;

    // Resets history and every aggregate, and keeps the definition, the enabled flag and sequence numbering.
    // An evaluation in flight is still recorded when it finishes. Errors: unknown_rule. O(history capacity).
    expected<void> clear( rule_id id );
    void           clear_all(); // O(n * history capacity)

    // precondition: callback is not empty (debug builds assert)
    // The observer receives every result recorded after this returns. O(number of observers).
    [[nodiscard]] observer_registration add_observer( observer callback );

    // Exceptions thrown by observers over the registry's lifetime; clear does not reset it. O(1).
    [[nodiscard]] std::uint64_t observer_error_count() const noexcept;

    // Evaluates the rule on this thread: the check, then diagnose on fail or error, then the observers (section 12.1).
    // A disabled rule gives a disabled result, and a rule already running on this thread an error result with the
    // message "recursive evaluation"; neither is recorded. Errors: unknown_rule. O(1) plus the callbacks.
    // If memory runs out while the result is recorded, std::bad_alloc propagates and that rule's history can be
    // inconsistent (section 12.2).
    expected<result> run( rule_id id );

    // Run every enabled rule in the category, or every enabled rule, in registration order. Disabled rules are
    // skipped and produce no entry; an empty or unknown category gives an empty vector. O(n) plus the evaluations.
    std::vector<result> run_category( std::string_view category );
    std::vector<result> run_all();

private:
    struct aggregates
    {
        std::uint64_t evaluations    = 0;
        std::uint64_t passes         = 0;
        std::uint64_t failures       = 0;
        std::uint64_t errors         = 0;
        std::uint64_t failure_streak = 0;

        std::optional<outcome>                               last_outcome {};
        std::optional<std::chrono::steady_clock::time_point> last_evaluated {};
        std::optional<std::chrono::steady_clock::time_point> last_passed {};
        std::optional<std::chrono::steady_clock::time_point> last_failed {};

        std::chrono::nanoseconds max_duration { 0 };
        std::chrono::nanoseconds total_duration { 0 };
    };

    struct entry
    {
        rule          definition_;
        std::uint64_t registered_ = 0; // registration order, which slot indexes lose once reused
        std::size_t   in_flight_  = 0; // guarded by mutex_
        aggregates    aggregates_ {};  // guarded by mutex_

        std::vector<result> history_ {};       // ring of recorded results, guarded by mutex_
        std::size_t         history_next_ = 0; // where the next result goes once the ring is full

        // as if it never ran; history storage is kept for reuse (section 14)
        void forget_results() noexcept
        {
            aggregates_ = {};
            history_.clear();
            history_next_ = 0;
        }
    };

    struct slot
    {
        std::uint32_t          generation_ = 1;
        std::shared_ptr<entry> entry_;
    };

    entry*                                               resolve( rule_id id ) const;
    bool                                                 unlink_and_wait( rule_id id ) noexcept;
    static error                                         unknown( std::string_view operation, rule_id id );
    std::chrono::steady_clock::time_point                steady_now() const;
    std::optional<std::chrono::system_clock::time_point> wall_now() const;

    template <typename Predicate>
    std::vector<result> run_matching( Predicate matches );

    bool is_live( rule_id id ) const noexcept;

    struct selection
    {
        std::vector<rule_id> enabled; // in registration order
        std::vector<rule_id> gone;
    };
    selection select_enabled( std::span<const rule_id> wanted ) const;

    struct observer_entry
    {
        observer      callback;
        std::uint64_t key = 0;
    };
    // replaced, never changed in place, so a pass can hold its copy without the lock (section 16)
    using observer_list = std::vector<std::shared_ptr<observer_entry>>;

    void        remove_observer( std::uint64_t key ) noexcept;
    static bool in_pass_on_this_thread( const std::shared_ptr<observer_entry>& observed );
    void        notify( const observer& callback, const result& r );

    friend class registration;
    friend class observer_registration;
    friend class scheduler;

    mutable std::mutex      mutex_;
    std::condition_variable idle_; // notified when an evaluation ends

    std::vector<slot>                                 slots_;
    std::vector<std::uint32_t>                        free_slots_;
    std::map<std::string, std::uint32_t, std::less<>> names_;
    std::vector<std::uint32_t>                        order_;
    std::atomic<std::size_t>                          live_handles_ { 0 };
    registry_options                                  options_;

    std::uint64_t sequence_counter_ = 0;
    std::uint64_t registrations_    = 0;

    std::shared_ptr<const observer_list> observers_; // empty when there are none
    std::uint64_t                        observer_keys_ = 0;
    std::atomic<std::uint64_t>           observer_errors_ { 0 };
};

} // namespace watchtower
