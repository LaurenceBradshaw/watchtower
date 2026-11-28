# Watchtower user guide

Watchtower is a registry of runtime invariants for C++20: named checks that your application registers, runs when it chooses, and reports on. This guide shows how to use it. The [specification](watchtower.md) is the reference for exact behaviour, and the section numbers below point into it.

## Getting it

Watchtower is three CMake targets. None of them has a dependency beyond the C++ standard library.

| Target | Header | What it gives you |
|---|---|---|
| `watchtower::core` | `<watchtower/registry.h>`, `<watchtower/text_reporter.h>` | The registry, results, history and the text reporter |
| `watchtower::scheduler` | `<watchtower/scheduler.h>` | Signals, ticks, periods and sampling |
| `watchtower::json` | `<watchtower/json.h>` | JSON output, schema version 1 |

Installed:

```cmake
find_package(watchtower 1.0 REQUIRED)
target_link_libraries(app PRIVATE watchtower::scheduler watchtower::json)
```

From source, with `FetchContent`:

```cmake
include(FetchContent)
FetchContent_Declare(watchtower GIT_REPOSITORY <url> GIT_TAG <tag>)
FetchContent_MakeAvailable(watchtower)
```

`find_package(watchtower 1.0)` accepts any 1.x release. Source compatibility holds across 1.x, and ABI compatibility across patch releases. Watchtower's own tests, examples and benchmarks are built only when it is the top-level project.

## Quick start

A rule belongs to the object whose state it checks. Store the `registration` that `add` returns as that object's **last** data member:

```cpp
class connection_pool
{
public:
    explicit connection_pool( watchtower::registry& checks )
        : within_limit_ { checks.add( within_limit_rule() ).value() }
    {
    }

private:
    watchtower::rule within_limit_rule()
    {
        return {
            .name     = "pool.within_limit",
            .category = "pool",
            .severity = watchtower::severity::error,
            .check    = [this] { return open_.size() <= limit_; },
        };
    }

    std::vector<connection>  open_;
    std::size_t              limit_ = 64;
    watchtower::registration within_limit_; // last: the rule is removed before what it reads is destroyed
};
```

- **Why last.** Members are destroyed in reverse order, so the registration goes first. Its destructor removes the rule and waits for any evaluation still running on another thread. After that, nothing can call the check, and the rest of the object can be destroyed safely (§17.3).
- **One function per rule.** Building each `rule` in its own member function keeps the constructor short, and keeps clang-format from wrapping a lambda inside a member initialiser.
- **Designated initialisers.** Always construct `rule` with them (`.name = ...`). Positional initialisation is not supported, so that members can be added later.
- **`value()`.** A rule with a bad name or a duplicate name is a programming error, so calling `value()` straight away is reasonable. If it fails, it throws `watchtower::bad_expected_access`, or calls `std::abort()` in a build without exceptions. If rule names come from configuration or user input, test `has_value()` and handle the `error()` instead.
- **Names** match `[A-Za-z0-9_.-]{1,128}` and are unique in a registry. Use dots to namespace them, e.g. `pool.within_limit`.

The registry must outlive every registration it issued. A common layout is one registry owned near `main`, passed by reference to each component.

## Checks, outcomes and severity

A check returns `bool` or `watchtower::verdict`. Return a `verdict` to explain a failure:

```cpp
.check = [this]() -> watchtower::verdict {
    if( open_.size() > limit_ )
    {
        return watchtower::verdict::fail( "over limit", { { "open", open_.size() }, { "limit", limit_ } } );
    }
    return watchtower::verdict::pass();
},
```

- **Outcomes** (§10.1):
  - `pass`: the invariant holds.
  - `fail`: it does not.
  - `error`: the check could not answer. It threw, returned `verdict::error`, or returned a default `verdict`.
  - `disabled`: the rule was asked to run while disabled.
- **Severity** is fixed when the rule is added, and says how much a failure matters: `info`, `warning`, `error` or `critical`, in that order, so `r.severity >= watchtower::severity::error` works. It is independent of the outcome. To escalate, register two rules, e.g. a `warning` soft limit and a `critical` hard limit.
- **Unknown outcomes.** More outcomes may be added later, so a `switch` on `outcome` needs a `default:` branch.
- **Exceptions.** An exception from a check is caught, the outcome is `error`, and `result::exception` holds its `what()`. Other rules in the same batch still run.
- **Context** is an ordered list of key/value pairs. Values convert from strings, `bool` and numbers, so no `std::to_string` is needed. Code that reads a value uses `watchtower::to_string`.

## Running checks

```cpp
auto one   = checks.run( id );                 // expected<result>; an error only for an unknown id
auto pool  = checks.run_category( "pool" );    // std::vector<result>, enabled rules only
auto every = checks.run_all();
```

- Batches evaluate rules in the order they were added, and skip disabled rules.
- `find( "pool.within_limit" )` returns the `rule_id` for a name, or `std::nullopt`.
- `enable( id )` and `disable( id )` change a rule at run time. A disabled rule costs one flag check when a batch reaches it. `run` of a disabled rule returns a `disabled` result, which is not recorded (§10.3).
- Categories are matched exactly. A dotted category such as `net.tcp` is only a naming convention.

## Diagnostics

A rule can have a `diagnose` callback that describes the failure in more detail. It runs only after a `fail` or `error`, so it can be expensive:

```cpp
.diagnose = [this] { return describe_open_connections(); },
```

Its text goes in `result::diagnostics`. If it throws, the outcome is unchanged and the exception text goes in `result::diagnostics_error`.

## History, aggregates and reports

The registry keeps, per rule, the last 32 results and running counts. Change the depth with `registry_options::history_capacity`, and keep only failures with `history_retention = watchtower::retention::non_pass`.

- `snapshot()` returns a `rule_status` for every rule: its name, category, description and severity, evaluations, passes, failures, errors, `failure_streak`, `last_outcome`, the `last_*` times and durations (§14).
- `history( id )` returns that rule's stored results, oldest first.
- `clear( id )` and `clear_all()` reset history and counts, and keep the rule and its enabled state.

**Reports.** Both reporters take the results and a snapshot, because the failure count and streak come from the snapshot:

```cpp
const auto results = checks.run_all();
std::fputs( watchtower::report( results, checks.snapshot() ).c_str(), stdout );   // text
const std::string doc = watchtower::json::report( results, checks.snapshot() );  // JSON
```

The JSON schema is in §15. It carries `"schema_version":1`, and a member is never removed or changed without incrementing it.

**Wall-clock timestamps** appear only when you supply a clock: `registry_options{ .wall_now = [] { return std::chrono::system_clock::now(); } }`. Durations always use the steady clock.

**Staleness.** Watchtower does not decide when a rule has gone unchecked for too long, but a reporter can, from the snapshot. The `last_*` times come from the registry's steady clock, which is `std::chrono::steady_clock` unless you supply `steady_now`:

```cpp
for( const watchtower::rule_status& s : checks.snapshot() )
{
    if( s.enabled && ( !s.last_evaluated || now - *s.last_evaluated > 30s ) )
    {
        flag_stale( s.name );
    }
}
```

## Scheduling

`watchtower::scheduler` decides which rules to run, and when (§13). It never creates threads: your code calls it.

```cpp
watchtower::scheduler schedule( checks );
schedule.on_signal( pool_id, "after_reload" ).value();
schedule.every_ticks( cache_id, 100 ).value();
schedule.every( disk_id, 5s ).value();
schedule.sample( hot_path_id, 0.01 ).value();

schedule.signal( "after_reload" );                       // rules subscribed to the signal
schedule.tick();                                         // every 100th tick runs cache_id
schedule.poll( std::chrono::steady_clock::now() );       // periodic rules that are due
```

- Each call returns the results it produced, and runs each rule at most once.
- `poll` takes the time as an argument, so tests can drive it with a fake clock. A rule's first `poll` after `every` only sets its baseline. Missed periods collapse into one run.
- `sample( id, p )` makes every trigger of the rule run it with probability `p`. Pass a seed to the constructor for repeatable sampling.
- `registry::run` still runs a scheduled rule directly, whatever its schedule.

**A scheduler thread.** A scheduler is not thread-safe, so give it one thread. Set up its schedules first, then start the thread, and declare the thread after the scheduler so that it is stopped and joined first:

```cpp
class monitor
{
public:
    explicit monitor( watchtower::registry& checks ) : schedule_( checks )
    {
        // every(), on_signal() ... here, before the thread starts
        thread_ = std::jthread( [this]( std::stop_token stop ) {
            while( !stop.stop_requested() )
            {
                schedule_.poll( std::chrono::steady_clock::now() );
                std::this_thread::sleep_for( 100ms );
            }
        } );
    }

private:
    watchtower::scheduler schedule_; // used only by thread_ once it starts
    std::jthread          thread_;   // after schedule_, so it is joined before schedule_ is destroyed
};
```

Results from `poll` reach observers, so the thread can discard them. `examples/warehouse/health_monitor.cpp` is a complete version.

## Threads and lifetime

- The registry is thread-safe. Several threads may run rules at once, including the same rule (§17).
- No lock is held while a check, diagnose callback or observer runs, and each of them may call back into the registry.
- Whether a check can safely run on two threads at once is up to you. Watchtower does not make your objects thread-safe.
- A check that runs itself, directly or through other rules, gets an `error` result with the message "recursive evaluation" instead of recursing.
- **Deadlocks to avoid.** Removing a rule waits for its evaluations on other threads to finish:
  - Don't destroy a registration while holding a lock that the rule's check takes.
  - Don't let two checks on different threads each remove the other's rule.
  - The same applies to observers and their `observer_registration`.

## Observers and integrations

An observer is called with every recorded result, on the thread that recorded it, in the order observers were added (§16). Results that were not recorded, `disabled` results and recursion rejections, are not passed to observers.

```cpp
const watchtower::observer_registration logging = checks.add_observer( []( const watchtower::result& r ) {
    if( r.outcome != watchtower::outcome::pass )
    {
        log_failure( r );
    }
} );
```

- Destroying the `observer_registration` removes the observer, so keep it as the last member of whatever the observer uses.
- Observers can run on several threads at once, so guard any state they share.
- An exception from an observer is caught, counted in `observer_error_count()`, and passed to `registry_options::on_observer_error` if you set it. The result and the other observers are unaffected.

`examples/integrations` has two observers, compiled and tested in Watchtower's own build:

- **`json_lines( std::ostream& )`** writes `json::line` and a newline for each result. It formats outside its lock, then writes under a mutex so that lines from different threads never interleave.
- **`after_consecutive_failures( n, notify )`** calls `notify` once when a rule's run of consecutive `fail` and `error` results reaches `n`, and again only after a pass. It keeps its own count per rule rather than reading `snapshot()`, which would copy every rule's status on every result. It calls `notify` with no lock held, so `notify` may run rules itself.

**On change.** To report only when a rule's outcome changes, remember each rule's last outcome in the observer. The warehouse's `health_monitor` does this.

**Metrics.** With [prometheus-cpp](https://github.com/jupp0r/prometheus-cpp), count results by rule and outcome. A family's `Add` is thread-safe:

```cpp
auto& results = prometheus::BuildCounter()
                    .Name( "watchtower_results_total" )
                    .Help( "Recorded Watchtower results" )
                    .Register( *metrics ); // std::shared_ptr<prometheus::Registry>

const auto counting = checks.add_observer( [&results]( const watchtower::result& r ) {
    results.Add( { { "rule", r.name }, { "outcome", std::string( watchtower::to_string( r.outcome ) ) } } ).Increment();
} );
```

With OpenTelemetry, the same observer calls `Add( 1, { { "rule", r.name }, { "outcome", ... } } )` on a counter from `meter->CreateUInt64Counter( "watchtower.results" )`. Rule names are restricted to `[A-Za-z0-9_.-]`, so they are safe as label values.

**gRPC health.** Report the server as not serving while any critical rule is failing. The status is set under the observer's lock, so concurrent results are applied in order:

```cpp
class serving_status
{
public:
    serving_status( watchtower::registry& checks, grpc::HealthCheckServiceInterface& health )
        : health_( health ), watching_( checks.add_observer( [this]( const watchtower::result& r ) { on_result( r ); } ) )
    {
    }

private:
    void on_result( const watchtower::result& r )
    {
        if( r.severity != watchtower::severity::critical )
        {
            return;
        }
        const std::lock_guard lock( mutex_ );
        if( r.outcome == watchtower::outcome::pass )
        {
            failing_.erase( r.id );
        }
        else
        {
            failing_.insert( r.id );
        }
        health_.SetServingStatus( failing_.empty() );
    }

    grpc::HealthCheckServiceInterface&      health_;
    std::mutex                              mutex_;
    std::unordered_set<watchtower::rule_id> failing_; // guarded by mutex_
    watchtower::observer_registration       watching_; // last
};
```

Call `grpc::EnableDefaultHealthCheckService( true )` before building the server, and pass `*server->GetHealthCheckService()`. A failing critical rule that is then removed stays in `failing_`; drop its ID when you remove it.

## Writing good checks

- **Observe, don't change.** A check should read state and nothing else. Watchtower can't enforce that, and a check with side effects changes the system it is checking.
- **Be cheap.** Checks run on your threads, often on hot paths. Keep expensive explanation in `diagnose`, which runs only on failure. Use `sample` for checks too costly to run every time.
- **Don't block.** A check that waits on a lock held by the code calling `run` deadlocks. Take only the locks the checked state needs, briefly.
- **Return `error` when you can't tell.** If the state a check needs is unavailable, `verdict::error( "why" )` is more honest than `fail` or `pass`.
- **Put the numbers in context.** `{ "open", open_.size() }, { "limit", limit_ }` turns "over limit" into something you can act on.

## Leaving rules out of a build

Watchtower has no macros and no build switch for this. A disabled rule already costs only one flag check when it is reached. To remove rules from a build entirely, wrap your own registration code:

```cpp
#if MYAPP_INVARIANTS
    watchtower::registration within_limit_;
#endif
```

and the matching member initialiser and rule function. The registry and the rest of your code are unchanged.
