# Watchtower — Runtime Invariant Registry and Diagnostics Specification

**Document status:** M0 to M5 implemented; M6 (MSVC and Windows) next  
**Version:** 0.12  
**Intended audience:** Library maintainers, implementers, reviewers, and prospective contributors  
**Language baseline:** C++20  
**Namespace:** `watchtower`  
**Working repository name:** `watchtower`  
**Decision record:** [Appendix A](#appendix-a--decision-record) (D1–D16 and the naming decision, made 2026-11-25; D17–D19 made 2026-11-26; D20–D23 made 2026-11-27)  
**Prior-art audit:** [watchtower-prior-art.md](watchtower-prior-art.md)

Conventions: when capitalised, MUST, MUST NOT, SHOULD, SHOULD NOT and MAY are used as defined in RFC 2119. Code blocks show the shape of the API and its semantics. Exact headers, `noexcept` specifiers and overload sets are implementation details unless the text says otherwise.

---

## 1. Summary

Watchtower is a C++ library for registering, executing, scheduling, and reporting application-level runtime invariants and consistency checks.

It is not primarily an assertion macro library. Its central abstraction is a registry of named rules. The execution of those rules is controlled separately from the code that defines them. Rules can be checked manually, at named application phases, on events, periodically, or under sampling policies. Results include status, timing, failure context, and history.

Watchtower stores enough state to answer *what is failing now, since when, and how often*. Long-term storage, cross-process aggregation and alerting belong to the application's telemetry stack, which Watchtower feeds through observers (§16).

## 2. Problem statement

Applications often have important correctness conditions that span multiple components and cannot be expressed conveniently as a single precondition or postcondition.

Examples:

- Resource count matches resource table size.
- Active connections do not exceed a configured limit.
- Job accounting reconciles submitted, running, completed, and cancelled work.
- Cache entries have valid ownership/reference relationships.
- Memory use remains within a budget.
- A graph has no invalid references.
- A subsystem's state remains internally consistent after an update.

Several of these checks cost O(n) or more. A full traversal of a large graph or cache is too expensive to run after every update, but worth running at a phase boundary or on a sampled subset of updates. Cost-aware scheduling is therefore a core concern, not an optimisation.

These checks are often scattered among assertions, logs, test code, and debugging routines. They are difficult to discover, selectively enable, schedule, aggregate, and inspect during a running application.

Watchtower provides a central registry and a consistent model for evaluating and reporting these checks at runtime.

## 3. Goals

1. Register named consistency rules.
2. Execute rules individually, by category, or all together.
3. Support explicit execution and scheduling policies.
4. Record evaluation outcomes (§10.1) and evaluation timing.
5. Provide failure context and optional diagnostic descriptions.
6. Track counts, last result, failure streaks, and history.
7. Allow runtime enable/disable through a local API.
8. Allow applications to integrate lifecycle phases and event triggers.
9. Keep the core independent of telemetry, logging, UI, and network dependencies.
10. Make rule execution predictable. By default, rules run serially on the calling thread, and no registry lock is held while a user callback (check, diagnostic, or observer) runs.

## 4. Non-goals

- Replacing `assert`, preconditions, postconditions, or contract libraries.
- Automatically discovering all invariants in a program.
- Being a telemetry backend or metrics server.
- Remotely controlling production applications by itself.
- Automatically repairing invalid state.
- Guaranteeing that a rule is pure or side-effect-free. Purity is strongly recommended and documented, but not enforced.
- Providing a distributed rule engine.

The following are not part of v1 (D13). Each one can be added later without breaking the v1 API (§25):

- Rules that depend on other rules' results, or any implicit ordering between rules.
- Asynchronous or coroutine evaluation.
- Library-driven parallel evaluation, and executor hooks.
- Compile-time stripping of rules. Runtime disable costs one branch (§19). §21 documents a recipe for applications that want to strip rules from a build.
- Retrying a callback (LOCKED-9).

## 5. Terminology

| Term | Definition |
|---|---|
| Rule | A named callable that evaluates a condition, plus its metadata (§9) |
| Rule ID | An opaque handle that identifies one rule within one registry; never valid again once the rule is removed |
| Registration | A move-only handle returned when a rule is added; removes the rule when destroyed (§17.3) |
| Registry | Owns rule definitions and runtime state |
| Evaluation | One execution of a rule |
| Verdict | What a check callback returns: an outcome, message and context (§10.2) |
| Result | The recorded outcome and diagnostics of an evaluation (§10.3) |
| Outcome | The verdict of an evaluation: `pass`, `fail`, `error`, or `disabled` |
| Severity | Importance of a rule, fixed at registration, independent of outcome |
| Category | One user-defined grouping string per rule |
| Context | Ordered key/value pairs attached to a verdict and result |
| History | Bounded per-rule sequence of past results |
| Observer | A callback notified of each recorded result |
| Action | What an observer does in response to a result. This is documentation vocabulary, not a separate API type. |
| Scheduler | The optional component (separate target) that decides when to request evaluations |
| Signal | A named point at which the application asks the scheduler to run subscribed rules. "Phase" (e.g. `after_update`) and "event" are both signals. |
| Tick | One application-defined advance of the scheduler (e.g. a frame or loop iteration). It carries no time meaning. |

## 6. Locked decisions

| ID | Decision |
|---|---|
| LOCKED-1 | Watchtower targets C++20. |
| LOCKED-2 | The namespace is `watchtower`. |
| LOCKED-3 | Core depends only on the C++ standard library. In particular, it has no dependency on a logging, telemetry, GUI, networking or formatting library. |
| LOCKED-4 | Rules are explicitly registered; the library does not attempt automatic discovery. |
| LOCKED-5 | Rule evaluation and rule response/action are separate concerns. |
| LOCKED-6 | Rules must be named and discoverable through the registry. |
| LOCKED-7 | Runtime enable/disable is a supported capability. |
| LOCKED-8 | Rule results are structured data and are not tied to one output format. |
| LOCKED-9 | Watchtower never retries a callback. Callers may re-run a rule explicitly. |
| LOCKED-10 | Core must not execute arbitrary registered rules on an implicit background thread. Scheduling is driven by an explicit scheduler or caller. |
| LOCKED-11 | Public names follow standard-library style (§11.1), so Watchtower code reads like standard-library code. |

## 7. Resolved decisions

The 0.2 OPEN items, and how they were resolved:

| ID | Topic | Resolution | Decision |
|---|---|---|---|
| OPEN-1 | Check callback signature | A check returns `bool` or `verdict` (§10.2) | D1 |
| OPEN-2 | Exceptions from callbacks | Always caught and converted to `error`; no propagate option (§12.2) | D3 |
| OPEN-3 | Severity | `info`, `warning`, `error`, `critical`; fixed per rule (§9) | D5 |
| OPEN-4 | History storage | Per-rule ring buffer plus aggregates (§14) | D11 |
| OPEN-5 | Thread-safety model | Internally synchronised; no lock held during callbacks (§17) | D7 |
| OPEN-6 | Scheduling API | Separate target; `signal` / `tick` / `poll` (§13) | D10 |
| OPEN-7 | Category hierarchy | One category string, exact match; `.` hierarchy by convention only (§9) | D6 |
| OPEN-8 | Dependency rules | Not in v1 (§4) | D13 |
| OPEN-9 | Actions | A single observer concept (§16) | D9 |
| OPEN-10 | Context representation | Ordered string key/value pairs (§10.2) | D1 |
| OPEN-11 | Result retention | 32 per rule by default; `all` or `non_pass` (§14) | D11 |
| OPEN-12 | Async evaluation | Not in v1 (§4) | D13 |
| OPEN-13 | Rule removal semantics | Wait for other threads; defer on own thread (§17.3) | D8 |
| OPEN-14 | Sampling strategy | Random probability per trigger firing, seeded (§13) | D10 |
| OPEN-15 | Export formats | Optional separate integrations; core provides text only (§8) | D12 |

## 8. Architecture

Logical components:

1. **Rule definition** — name, category, severity, description, check callback, optional diagnostic callback, initial enabled state.
2. **Registry** — owns rule identities, enablement, state and history, and evaluates rules. The evaluator is internal to the registry and is not a public type.
3. **History** — bounded per-rule result retention and aggregates.
4. **Observers** — callbacks invoked after each recorded result, outside rule execution.
5. **Text reporter** — converts results and status snapshots to human-readable text.
6. **Scheduler** — optional. It decides which rules to request, and when.

Targets (§22):

| Target | Contains |
|---|---|
| `watchtower::core` | Components 1–5 |
| `watchtower::scheduler` | Component 6. Depends on core. |
| `watchtower::json` | JSON output (§15). Depends on core, and on nothing else. |
| Integration examples (M5) | Observers in `examples/integrations/`, and snippets in the user guide (D23). They are not packaged targets. |

The registry MUST NOT require a scheduler. Applications can call `run` directly.

## 9. Rule model

```cpp
namespace watchtower {

using check_function    = std::function<verdict()>;      // a bool-returning callable converts (§10.2)
using diagnose_function = std::function<std::string()>;

struct rule {
    std::string          name{};                                 // required, unique in the registry
    std::string          category{};                             // may be empty
    watchtower::severity severity = watchtower::severity::error;
    std::string          description{};
    check_function       check{};                                // required
    diagnose_function    diagnose{};                             // optional; called on fail/error only
    bool                 enabled = true;
};

}
```

- **Name.** It MUST match `[A-Za-z0-9_.-]{1,128}` and MUST be unique within a registry. Applications that need namespacing encode it in the name with `.`, e.g. `net.connections_within_limit`.
- **Category.** One string per rule. It may be empty; if not, it uses the same character set as names. `run_category` matches the category exactly. A dotted hierarchy (`net.tcp`) is a naming convention only, and v1 does no prefix matching.
- **Severity.** Fixed at registration and copied into every result. Escalation is expressed as separate rules (e.g. `connections.soft_limit` as a warning, `connections.hard_limit` as critical).
- **Enabled.** The initial state. After registration it is changed with `enable`/`disable`. It is configuration, not history, so clearing history or counters never changes it.
- **Invalid definitions.** An invalid name, an invalid category, or an empty `check` is rejected with `errc::invalid_definition`. A duplicate name is rejected with `errc::duplicate_name`.
- **Construction.** `rule` is an aggregate. Documentation and examples MUST construct it with designated initialisers. Positional aggregate initialisation is not supported, so that members can be added later (§25).
- **Default member initialisers.** Every member of a public aggregate (`rule`, `registry_options`) MUST have one, even if it is just `{}`. Otherwise GCC's `-Wmissing-field-initializers` (enabled by `-Wextra`) warns whenever a designated initialiser omits that member, which breaks user builds that use `-Werror`. This was verified with GCC 12.2.

`rule_id` is an opaque value made of an index and a generation counter. It is cheap to copy, equality-comparable and hashable. After a rule is removed, every operation on its ID returns `errc::unknown_rule`, even if a new rule later reuses the same index. An ID is meaningful only to the registry that issued it. Passing it to another registry is a caller error that is not detected: it returns `unknown_rule` or names an unrelated rule.

## 10. Results

### 10.1 Outcome and severity

```cpp
enum class outcome  { pass, fail, error, disabled };
enum class severity { info, warning, error, critical };
```

- `fail` means the invariant evaluated to false.
- `error` means the evaluation could not produce a valid answer. Causes include an exception, application state that the check needs being unavailable, a check that returned no verdict, and recursion (§12.3).
- `disabled` means the rule was requested while disabled and was not evaluated.

Severity is independent from outcome. A warning rule can fail; a critical rule can pass.

The set of `outcome` enumerators is not guaranteed to be closed. Code that switches on `outcome` MUST handle unknown values, for example with a `default:` branch. The underlying values are unspecified. This keeps `degraded` addable later (§25).

### 10.2 Verdict and context

```cpp
template <class T>
concept context_number = /* floating point, or integral other than bool and the character types */;

class context_value {                                               // text in v1; see §25
public:
    context_value() = default;                                      // empty text
    context_value(std::string text);                                // implicit, as are all below
    context_value(std::string_view text);
    context_value(const char* text);                                // precondition: not null
    template <std::same_as<bool> B> context_value(B value);         // "true" or "false"
    template <context_number T> context_value(T number);
    friend bool operator==(const context_value&, const context_value&);   // compares the text
};
using context = std::vector<std::pair<std::string, context_value>>;

std::string to_string(const context_value&);                        // the text

struct verdict {
    watchtower::outcome outcome = watchtower::outcome::error;
    std::string         message = "no verdict set";
    watchtower::context context;

    verdict() = default;
    template <std::same_as<bool> B> verdict(B passed);              // implicit, from exactly bool

    static verdict pass();
    static verdict fail (std::string message = {}, watchtower::context ctx = {});
    static verdict error(std::string message = {}, watchtower::context ctx = {});
};
```

- A check callable may return either `bool` or `verdict`. A `bool` return converts implicitly to `pass`/`fail`, so `check_function` accepts both kinds of callable. The constructor is constrained to *exactly* `bool`, so a check that accidentally returns an integer or a pointer does not compile.
- A default-constructed `verdict` is `error` with the message "no verdict set". A check that forgets to set its verdict never reports `pass`.
- If a verdict carries any outcome other than `pass`, `fail` or `error`, it is recorded as `error` with the message "invalid outcome from check".
- A context value converts implicitly from a string, a `bool` or a number, so a check writes `{"waiting", queue.size()}` with no `std::to_string`.
  - Integers become their decimal text. `signed char` and `unsigned char` count as integers, so `std::int8_t` and `std::uint8_t` print as numbers.
  - Floating-point values become the shortest text that reads back as the same value (`std::to_chars` with no format), e.g. `0.1`, `100`, `1e+300`, `inf`.
  - `char`, `wchar_t`, `char8_t`, `char16_t` and `char32_t`, pointers other than `const char*`, `nullptr` and enumerations do not convert, so a mistaken value does not compile.
  - A context value does not convert back to a string. Readers use `to_string`.
- Context is an ordered list of key/value pairs, kept in insertion order. Duplicate keys are permitted and preserved. Code that *reads* context values (reporters, observers) SHOULD convert them with `watchtower::to_string`, so that it keeps working if values become typed (§25).

### 10.3 Result

```cpp
struct result {
    rule_id                    id;
    std::string                name;
    std::string                category;
    watchtower::outcome        outcome;
    watchtower::severity       severity;
    std::uint64_t              sequence;      // registry-global, strictly increasing; 0 if not recorded
    std::optional<std::chrono::system_clock::time_point> started_at;   // only if a wall clock is configured
    std::chrono::nanoseconds   duration;      // the check callback only (§12.1 step 7)
    std::string                message;
    watchtower::context        context;
    std::optional<std::string> exception;     // what() of a caught exception, or "unknown exception"
    std::optional<std::string> diagnostics;   // output of the diagnose callback
    std::optional<std::string> diagnostics_error;   // set if the diagnose callback threw
};
```

- Duration is always measured with the registry's steady clock (§11.2). It is injectable for tests.
- `started_at` is present only if a wall clock is configured.
- A failure in the diagnose callback MUST NOT change the outcome. It is reported in `diagnostics_error` instead.
- **Results that are returned but not recorded** have `sequence == 0` and zero duration. These are `disabled` results (D4) and recursion rejections (§12.3). They are returned to the caller only: they are not counted, not stored in history, and not passed to observers.

## 11. API

### 11.1 Naming and style conventions

Watchtower follows standard-library naming (LOCKED-11):

- Every identifier in namespace `watchtower` is lower-case `snake_case`. This covers types, class templates, functions, variables, data members, enumerators, concepts, type aliases and nested namespaces. Examples: `watchtower::registry`, `watchtower::rule_id`, `outcome::pass`, `registry::run_category`.
- Template parameters follow standard-library practice (`T`, `F`, `Rep`).
- Macros, if any are ever needed, are upper-case with a `WATCHTOWER_` prefix. Macros are the only upper-case identifiers.
- Because types and members share a naming style, a data member may share its type's name (`watchtower::outcome outcome;`). Inside the class, the type MUST then be named with qualification (`watchtower::outcome`, `watchtower::outcome::error`), so that the name does not change meaning within class scope.
- Examples SHOULD avoid giving a variable the same name as its type (`watchtower::registry registry;`). It is legal, but it hides the type for the rest of that scope.
- Source formatting uses the project owner's `.clang-format`, kept at the repository root.
- Headers use the `.h` extension. Public headers are included as `<watchtower/name.h>` everywhere, including inside the library, so library code sees exactly what users see.

### 11.2 Registry

```cpp
namespace watchtower {

enum class retention { all, non_pass };

struct registry_options {
    std::size_t history_capacity = 32;                 // per rule; 0 disables history
    retention   history_retention = retention::all;
    std::function<std::chrono::steady_clock::time_point()> steady_now{};   // empty: steady_clock::now
    std::function<std::chrono::system_clock::time_point()> wall_now{};     // empty: no timestamps
    std::function<void(const result& r, std::string_view what)> on_observer_error{};   // optional
};

using observer = std::function<void(const result&)>;

class registry {
public:
    explicit registry(registry_options options = {});
    registry(const registry&) = delete;
    registry& operator=(const registry&) = delete;
    registry(registry&&) = delete;                     // callbacks and handles refer to it
    registry& operator=(registry&&) = delete;
    ~registry();                                       // precondition: no live handles (§17.3)

    expected<registration>          add(rule definition);
    std::optional<rule_id>          find(std::string_view name) const;
    expected<void>                  enable(rule_id id);
    expected<void>                  disable(rule_id id);
    expected<void>                  remove(rule_id id);

    expected<result>                run(rule_id id);
    std::vector<result>             run_category(std::string_view category);
    std::vector<result>             run_all();

    std::vector<rule_status>        snapshot() const;
    expected<std::vector<result>>   history(rule_id id) const;   // oldest first
    expected<void>                  clear(rule_id id);
    void                            clear_all();

    observer_registration           add_observer(observer callback);
    std::uint64_t                   observer_error_count() const;
};

}
```

- `find` returns `std::nullopt` for an unknown name. Absence is a normal answer, not an error.
- `run_category` and `run_all` evaluate matching *enabled* rules in rule-registration order, and return their results in that order. Disabled rules are skipped and produce no entry. An unknown or empty category yields an empty vector.
- `snapshot` and `history` return copies (§17.1).
- `rule_status` is specified in §14.

### 11.3 Error reporting

API errors (§18.1) are returned, never thrown:

```cpp
enum class errc { unknown_rule, duplicate_name, invalid_definition, scheduler_config };

struct error {
    errc        code;
    std::string message;       // identifies the operation, and the rule or requested ID/name
};

template <class T> class [[nodiscard]] expected;   // also expected<void>
```

- `watchtower::expected<T>` implements the subset of `std::expected<T, watchtower::error>` that the library needs, with identical member names: `has_value()`, `explicit operator bool()`, `value()`, `error()`, `operator*` and `operator->`.
- When `__cpp_lib_expected` is available, it MAY become an alias for `std::expected<T, watchtower::error>`, with no source change for code that uses only that subset.
- Calling `value()` on an error is a caller bug. With exceptions enabled it throws `watchtower::bad_expected_access`, which derives from `std::exception`. Without exceptions it calls `std::abort()`. Code SHOULD test `has_value()` rather than depend on the exception type, because the type changes if `expected` becomes an alias for `std::expected`.
- The library MUST build and pass its tests under `-fno-exceptions` (§20).

### 11.4 Quick start

```cpp
class resource_manager {
public:
    explicit resource_manager(watchtower::registry& checks)
        : count_check_{checks.add({
              .name     = "resources.count_matches_table",
              .category = "resources",
              .severity = watchtower::severity::error,
              .check    = [this] { return active_count() == resources_.size(); },
          }).value()}
    {}

    std::size_t active_count() const;

private:
    std::vector<resource>    resources_;
    std::size_t              limit_ = 1024;
    watchtower::registration count_check_;   // declared last, so destroyed first (§17.3)
};

// A check that reports context on failure:
.check = [this]() -> watchtower::verdict {
    const auto active = active_count();
    if (active > limit_) {
        return watchtower::verdict::fail("over limit", {{"active", active}, {"limit", limit_}});
    }
    return watchtower::verdict::pass();
},

// Running checks:
auto one = checks.run(id);                  // expected<result>
auto set = checks.run_category("resources"); // std::vector<result>
```

## 12. Evaluation behaviour

### 12.1 Basic evaluation

`run(id)` performs these steps. "[locked]" marks steps performed while holding the registry mutex (§17.1). All other steps run without it.

1. **[locked]** Resolve the rule. An unknown or removed ID returns `errc::unknown_rule`.
2. **[locked]** If the rule is disabled, return a `disabled` result (§10.3) and stop. Otherwise, register this evaluation as in flight for the rule (§17.3) and keep a reference to its definition.
3. If the rule is already in flight on the calling thread, return an `error` result with the message "recursive evaluation" (§12.3) and stop. This result is not recorded.
4. Mark the rule in flight on the calling thread. Record the start time: steady clock, plus wall clock if configured.
5. Invoke the check callback. If it throws, the outcome is `error` (§12.2).
6. Convert the verdict to an outcome (§10.2).
7. Record the duration. It covers step 5 only, and excludes diagnostics and observers.
8. If the outcome is `fail` or `error` and the rule has a diagnose callback, invoke it and store its output in `diagnostics`. If it throws, keep the outcome and store the exception text in `diagnostics_error`.
9. **[locked]** Assign the next sequence number, update aggregates (§14), and append to history.
10. Notify observers (§16).
11. Clear the in-flight marks from steps 2 and 4. If a removal of this rule was deferred or is waiting (§17.3), let it proceed.
12. Return the result.

Because step 11 follows step 10, the rule is still in flight while its observers run. An observer that re-runs the same rule therefore gets a recursion error instead of recursing without bound.

### 12.2 Exceptions

An exception thrown by a check callback MUST be caught and converted to `error`, and evaluation of the other requested rules continues. The catch is `catch (...)`. For an exception derived from `std::exception`, `result::exception` holds `what()`. For any other exception it holds `"unknown exception"`. Propagating exceptions is not supported.

Exceptions from diagnose callbacks (§12.1 step 8) and observers (§16) are also caught, and never change a result.

When the library is built without exceptions (`__cpp_exceptions` undefined), the `try`/`catch` blocks are compiled out. Callbacks cannot throw in that configuration.

**Memory exhaustion.** Watchtower catches only exceptions thrown by user callbacks. An allocation failure in the library itself, such as copying the result into history in step 9, propagates `std::bad_alloc` out of `run`, `run_category` or `run_all`. The registry stays usable: the lock is released and the in-flight marks are cleared, so no removal is left waiting (§17.3). A batch run that throws loses the results it had already gathered. If the exception comes from step 9, three things can be left inconsistent:

- the evaluation can be counted in the aggregates but missing from history
- its sequence number is used up, but no returned or stored result carries it
- when history is full, the slot being overwritten can be left holding a mix of the old and new results

Making step 9 non-throwing would mean copying the result outside the lock and moving it in, which gives up reusing the old slot's storage. Applications that must survive memory exhaustion should not rely on history after a `std::bad_alloc`. Without exceptions, allocation failure terminates the program as usual.

### 12.3 Re-entrancy

Rules MUST NOT implicitly trigger the entire registry.

Recursive evaluation is detected using a thread-local set of rules that are in flight on the current thread. A request to evaluate a rule already in that set does not invoke the callback. It returns an unrecorded `error` result with the message "recursive evaluation". Detection covers direct self-recursion, indirect cycles (A → B → A), and observers that re-run their triggering rule (§12.1).

Evaluating a *different* rule from inside a callback is permitted. If a rule calls `run_category` on its own category, the other rules run and the calling rule is rejected as recursive.

Evaluations of the same rule on different threads are not recursion (§17.2).

### 12.4 Side effects

Rules should be observational and avoid mutating application state. Watchtower cannot enforce purity. Documentation must warn that a check can perturb the system if it performs side effects or blocks.

## 13. Scheduling

Scheduling lives in the optional `watchtower::scheduler` target. It is separate from evaluation, and `rule` carries no scheduling fields. Explicit `registry::run` calls always execute an enabled rule, whatever its schedule.

```cpp
class scheduler {
public:
    explicit scheduler(registry& checks);                       // seeded from std::random_device
    scheduler(registry& checks, std::uint64_t seed);            // deterministic sampling
    scheduler(const scheduler&) = delete;                       // checks may refer to it
    scheduler& operator=(const scheduler&) = delete;

    expected<void> on_signal  (rule_id id, std::string_view signal);
    expected<void> every_ticks(rule_id id, std::uint64_t n);
    expected<void> every      (rule_id id, std::chrono::steady_clock::duration period);
    expected<void> sample     (rule_id id, double probability);
    void           unschedule (rule_id id);                     // removes all of the rule's schedules

    std::vector<result> signal(std::string_view name);
    std::vector<result> tick();
    std::vector<result> poll(std::chrono::steady_clock::time_point now);
};
```

**Triggers:**

- `signal(name)` evaluates rules subscribed to that signal. Phases and events are both signals.
- `tick()` advances the tick counter. A rule scheduled with `every_ticks(id, n)` runs on every n-th tick counted from when it was scheduled.
- `poll(now)` evaluates periodic rules that are due. The application passes the time in, so tests stay deterministic.
  - A rule's first `poll` after `every` sets its baseline and does not run it.
  - After that, the rule runs when `now - last_run >= period`, and then `last_run = now`.
  - Missed periods collapse into a single run.
  - If `now` is earlier than `last_run`, the rule is not due.

**Scheduling a rule again:**

- A rule has at most one `every_ticks`, one `every` and one `sample`. Calling one again replaces it. `every_ticks` then counts from the new call, and `every` takes a new baseline at its next `poll`.
- `on_signal` adds the signal to the rule's set. Subscribing to the same signal again changes nothing.
- `sample` on a rule with no trigger is kept, and applies once a trigger is added.
- `unschedule` removes everything the scheduler holds for the rule, sampling included. For an unknown ID it does nothing.
- A trigger that fires for a disabled rule, or for one that sampling does not select, still counts as fired. A periodic rule's `last_run` becomes `now`, so re-enabling the rule does not run a backlog.

**Sampling:**

- `sample(id, p)` applies to every trigger of that rule. Each time a trigger fires, the rule is evaluated with probability `p`.
- The generator is a `std::mt19937_64` seeded from the constructor.
- There is one draw per rule per batch call, made only when the rule is triggered, enabled and sampled. Draws are made in rule-registration order.
- A draw takes one output `u` of the generator and selects the rule when `(u >> 11) * 2^-53 < p`. This is specified, rather than left to `std::bernoulli_distribution`, because the distributions differ between standard libraries, and a seed must give the same selections everywhere. With `p == 1` the rule is always selected, and with `p == 0` never.
- Without sampling, the rule always runs when triggered.

**Batch semantics:**

- One `signal`, `tick` or `poll` call evaluates each rule at most once, even if several of its schedules match.
- Rules are evaluated in rule-registration order.
- The returned vector contains results for rules that were evaluated. Disabled rules and rules not selected by sampling are omitted.
- A schedule whose rule has been removed is dropped the next time it would fire.
- A check run by the scheduler may call the scheduler, including the scheduling functions and another batch. A batch chooses its rules and updates its trigger state before it evaluates any of them, so changes made by its checks apply from the next call. A nested batch that reaches a rule already running on this thread gets a recursion error for it (§12.3).

**Errors:**

- `errc::unknown_rule` for an unknown ID.
- `errc::scheduler_config` for `n == 0`, `period <= 0`, or `p` outside `[0, 1]`.

**Threading and lifetime:**

- A `scheduler` is not thread-safe. The application drives it from one thread at a time.
- The rules it evaluates follow the registry's threading rules (§17).
- The registry MUST outlive the scheduler.

There is no executor in v1: the scheduler never creates threads. Schedule evaluation MAY scan all scheduled rules linearly. An indexed design is introduced only if benchmarks (§19) show the scan matters.

## 14. State and history

Only recorded results (`pass`, `fail` and `error` evaluations) update state and history. Unrecorded results never do (§10.3).

```cpp
struct rule_status {
    rule_id              id;
    std::string          name;
    std::string          category;
    watchtower::severity severity;
    bool                 enabled;

    std::uint64_t evaluations;       // recorded results
    std::uint64_t passes;
    std::uint64_t failures;          // outcome fail
    std::uint64_t errors;            // outcome error
    std::uint64_t failure_streak;    // consecutive non-pass results; reset by pass

    std::optional<watchtower::outcome>                    last_outcome;
    std::optional<std::chrono::steady_clock::time_point>  last_evaluated;
    std::optional<std::chrono::steady_clock::time_point>  last_passed;
    std::optional<std::chrono::steady_clock::time_point>  last_failed;   // last fail or error

    std::chrono::nanoseconds max_duration;
    std::chrono::nanoseconds total_duration;
    std::chrono::nanoseconds mean_duration() const;   // total_duration / evaluations; zero if none
};
```

- **History.** A per-rule ring buffer of `result` copies, holding `registry_options::history_capacity` entries (default 32). A capacity of 0 disables history. With `retention::non_pass`, only `fail` and `error` results are stored. Aggregates count every recorded result regardless of retention.
- **Sequence numbers.** Registry-global and strictly increasing. They are never reset.
- **`clear(id)` / `clear_all()`.** These reset history and every aggregate: the counters, the streak, `last_outcome`, the `last_*` times, and the max and total duration. A cleared rule looks like one that has never run. They keep the definition and the enabled flag, and history storage is kept for reuse. Sequence numbering continues. An evaluation in flight when `clear` is called is recorded as usual when it finishes, including one whose check cleared its own rule. `clear` of an unknown ID returns `errc::unknown_rule`.
- **Clocks.** The `last_*` times use the steady clock, so a reporter can compute "how long ago" (and so detect staleness, §15) without a wall clock. Each is the steady-clock reading taken when that evaluation started (§12.1 step 4).
- **Snapshot order.** `snapshot()` lists rules in registration order, as `run_all` evaluates them.

## 15. Diagnostics and reporting

Reporter output must include, where available:

- Rule name.
- Category.
- Severity.
- Outcome.
- Timestamp.
- Duration.
- Message.
- Context.
- Diagnostic text.
- Failure count and streak.

Failure count and streak are aggregate state (§14). A reporter therefore takes results together with a `snapshot()`.

The core text reporter SHOULD be human-readable. Machine-readable output is a later separate target (§8), and it MUST use a stable, versioned schema.

**Text reporter (M1).** `watchtower/text_reporter.h` declares `std::string report(std::span<const result> results, std::span<const rule_status> snapshot)`. Each result gets a header line with the outcome, severity, name, category, duration and wall-clock timestamp. Indented lines below it hold the message and context, the failure count and streak, the exception, and the diagnostics. Absent fields are omitted. `to_string(outcome)` and `to_string(severity)` in `watchtower/outcome.h` return lowercase names, and "unknown" for values outside the enumerators. The reporter's header line writes `fail` and `error` in capitals (`FAIL`, `ERROR`) so that problems stand out; `pass`, `disabled` and the severities stay lowercase. The exact format is fixed by the reporter's exact-output tests.

**JSON output (M5, D23).** The `watchtower::json` target declares, in `watchtower/json.h`:
- `std::string json::report(std::span<const result> results, std::span<const rule_status> snapshot)`, a document of the form `{"schema_version":1,"results":[...],"rules":[...]}`. It holds one object per result and one per snapshot entry, in the order given.
- `std::string json::line(const result&)`, one result object with `"schema_version":1` as its first member, for JSON Lines logging from an observer.

Schema version 1:
- **Result object**, members in this order:
  - `name`, `category`, `severity` and `outcome` are strings. The enumerators use `to_string`, so a value outside the known set is `"unknown"`.
  - `sequence` is an integer, and 0 for a result that was not recorded.
  - `started_at` is present only when a wall clock is configured. It is RFC 3339 UTC to the millisecond, truncated, e.g. `"2026-11-27T20:06:46.854Z"`.
  - `duration_ns` is a signed integer.
  - `message` is a string.
  - `context` is an array of `{"key":...,"value":...}` objects, in order, with duplicates kept.
  - `exception`, `diagnostics` and `diagnostics_error` are strings, present only when set.
- **Rule object**, from a `rule_status`:
  - `name`, `category` and `severity`
  - `enabled` (boolean)
  - integers `evaluations`, `passes`, `failures`, `errors` and `failure_streak`
  - `last_outcome`, present only when set
  - `max_duration_ns` and `total_duration_ns`
- **Left out:** the `rule_id` is opaque, so names identify rules, and steady-clock times mean nothing outside the process.
- **Encoding:** output is compact, with no whitespace and no trailing newline, and it is always valid JSON in UTF-8.
  - Strings escape `"`, `\` and control characters: `\b \f \n \r \t`, otherwise `\u00XX` in lowercase hex. Nothing else is escaped.
  - Each byte that is not part of a valid UTF-8 sequence becomes U+FFFD. Valid means shortest form, no surrogates, at most U+10FFFF.
- **Schema versioning:** adding a member keeps the version. Removing, renaming or retyping a member, or changing its meaning, increments it.

Diagnose callbacks are separate from the check so that expensive descriptions are generated only when the outcome is `fail` or `error` (§12.1 step 8).

**Staleness (D16).** Watchtower does not define staleness in v1. Reporters and observers MAY flag a rule as stale when `now - last_evaluated` exceeds a threshold the application chooses.

## 16. Observers

```cpp
observer_registration add_observer(observer callback);   // observer = std::function<void(const result&)>

class [[nodiscard]] observer_registration {               // move-only
public:
    observer_registration(observer_registration&&) noexcept;
    observer_registration& operator=(observer_registration&&) noexcept;   // removes the currently held observer first
    ~observer_registration();                             // removes the observer unless released or moved-from
    void release() noexcept;                              // detach: the observer stays until the registry is destroyed
};
```

- Observers are registered on the registry and receive every *recorded* result. They are not notified of unrecorded results: `disabled` results and recursion rejections.
- They run synchronously on the evaluating thread, in registration order, with no registry lock held (§12.1 step 10).
- When rules run concurrently on different threads (§17.2), observers may be called concurrently. Observer code MUST be safe for that.
- An observer receives `const result&`. It cannot alter the result.
- An exception thrown by an observer is caught. It increments `observer_error_count()` and is passed to `registry_options::on_observer_error`, if set, together with the result the observer was handling. The text is `what()` for an exception derived from `std::exception`, and `"unknown exception"` otherwise. The remaining observers still run, and the result is unaffected.
- An exception thrown by `on_observer_error` itself is caught and dropped. The count has already been incremented.
- `observer_error_count()` counts for the registry's lifetime. `clear` and `clear_all` do not reset it.
- **The pass.** The observers that receive a result are the ones registered when step 9 records it. Observers are called in registration order, and that call sequence is the result's *pass*. An observer added during a pass, by a check, an observer or another thread, receives results from the next pass on.
- **Removal** follows §17.3, with the pass in place of the evaluation. After `~observer_registration` starts, no new pass includes the observer. If passes that include it are running on other threads, the destructor waits for them to finish, including the other observers in them, and the callback is destroyed before it returns. If the calling thread is in such a pass, for example an observer removing itself, the removal is deferred until that pass ends, and the destructor returns immediately.
- An empty `observer` is a caller bug. Debug builds assert, and other builds never call it.
- An observer may call any registry operation (§17.1). Re-running the rule that triggered it yields a recursion error (§12.3). An observer may also ask a scheduler to run that rule later.
- `observer_registration` is move-only and `[[nodiscard]]`. Destroying it removes the observer, with the same wait/defer rules as rule removal (§17.3). `release()` detaches it.
- Per-rule filtering, thresholds ("report after N consecutive failures") and report-on-change are written inside the observer, using `result` fields and `snapshot()`. The core has no per-rule observer lists.

Examples of actions an observer can perform:

- Log a failure.
- Increment a metrics counter.
- Notify an application callback.
- Mark a subsystem unhealthy.
- Request a shutdown.
- Trigger a diagnostic snapshot.

The core MUST NOT perform automatic repair.

## 17. Concurrency and lifetime

### 17.1 Locking

1. A single registry mutex protects rule definitions, enabled flags, aggregates and history.
2. The mutex is never held while a user callback runs: a check, diagnose callback, or observer (§12.1).
3. A callback may call any registry operation. Changes take effect for evaluations that *start* afterwards. An evaluation already in flight completes using the definition it started with.
4. Snapshots and history reads return copies.

### 17.2 Concurrent evaluation

- Default execution is serial and caller-driven. The library never creates threads.
- The registry may be used from several threads. Concurrent `run` calls are permitted, including for the same rule.
- Each evaluation's state update (§12.1 step 9) is applied under the mutex, so aggregates stay consistent. Results are recorded in completion order, and each keeps its own sequence number.
- Whether a user callback is safe to run concurrently with itself is the application's responsibility. Watchtower cannot make application objects thread-safe.
- Recursion detection is per thread, so concurrent evaluations are never treated as recursion.

### 17.3 Removal and registration lifetime

```cpp
class [[nodiscard]] registration {                   // move-only
public:
    registration(registration&&) noexcept;
    registration& operator=(registration&&) noexcept;   // removes the currently held rule first
    ~registration();                                    // removes the rule unless released or moved-from
    rule_id id() const noexcept;
    rule_id release() noexcept;                         // detach: the rule stays registered
};
```

`remove(id)` — called directly or through `~registration` — behaves as follows:

- After the call starts, no new evaluation of the rule starts. New requests return `errc::unknown_rule`.
- If the rule is being evaluated on **other** threads, `remove` blocks until those evaluations finish, including their observers. It waits without holding the registry mutex. Once it returns, the rule's callbacks are guaranteed not to be running on another thread, which is what an object needs before it is destroyed.
- If the **calling** thread is itself evaluating the rule (e.g. a check or observer removes its own rule), removal is deferred until that evaluation completes, and `remove` returns immediately. It never deadlocks on itself. This holds even if other threads are evaluating the rule too, so in that case the guarantee in the previous point does not apply: those evaluations may still be running when `remove` returns.
- When `remove` waits, the rule's definition, including everything its callbacks captured, is destroyed before `remove` returns, on the calling thread. When removal is deferred, the definition is destroyed when the last evaluation ends, on the thread that ran it.
- Removing an already-removed rule returns `errc::unknown_rule`. `~registration` ignores that error.
- **Caveats (documented, as for `std::jthread::join`):**
  - A thread that calls `remove` while holding a lock that the rule's callback needs on another thread will deadlock.
  - Two callbacks on different threads that each remove the other's rule while both are running will deadlock, since each `remove` waits for the other evaluation to finish.
  - The same holds for observers, and the wait covers the whole pass (§16): removing an observer also waits for the observers after it in a pass on another thread.

Lifetime rules:

- The registry MUST outlive every `registration` and `observer_registration` issued by it. Destroying a registry while any of them are alive is undefined behaviour, and debug builds assert.
- The registry guarantees that a rule's definition stays valid for the duration of any evaluation of that rule, even while a removal is pending.
- The recommended pattern is to store the `registration` as the **last** data member of the object that its check captures. Members are destroyed in reverse order of declaration, so the rule is removed before anything it references is destroyed (§11.4).

## 18. Error handling

### 18.1 API errors

These are returned as `watchtower::expected` with `watchtower::error` (§11.3), and never thrown:

| `errc` | Raised by |
|---|---|
| `unknown_rule` | Any operation given an unknown or removed `rule_id` |
| `duplicate_name` | `add` |
| `invalid_definition` | `add`: invalid name or category, or empty `check` |
| `scheduler_config` | Scheduler configuration with invalid parameters |

`error::message` identifies the operation and the rule. For an unknown rule, it gives the requested ID.

### 18.2 Evaluation errors

These are recorded in a `result`, or returned as an unrecorded result, and never thrown to the caller of `run`:

| Cause | Effect |
|---|---|
| Check callback exception | Outcome `error`, with `exception` set (§12.2) |
| Check returned no verdict, or an invalid outcome | Outcome `error` (§10.2) |
| Recursive evaluation | Unrecorded `error` result (§12.3) |
| Diagnose callback exception | Outcome unchanged, with `diagnostics_error` set (§12.1 step 8) |
| Observer exception | No effect on any result; counted and passed to the hook (§16) |

## 19. Performance

- Registry lookup by `rule_id` MUST be O(1). Lookup by name SHOULD be efficient for many rules.
- A disabled rule MUST cost no more than one enabled-flag check when a category or scheduler run reaches it, and nothing when it is not requested.
- History MUST be bounded.
- Callback duration MUST be measured with a monotonic clock that is injectable for tests.
- Benchmarks should include small rule sets and thousands of registered rules.

No hard performance claims are made before benchmarks. Numeric targets (e.g. per-rule overhead of `run_category`, excluding the callback) will be set from a baseline measured at the end of M0.

## 20. Testing

The test framework is doctest. It is obtained through vcpkg's `tests` manifest feature (§22.1), only when tests are built, and it is never a dependency of core.

Required test categories:

1. Register, find and remove a rule.
2. Duplicate-name rejection, and invalid name, category and check rejection.
3. Pass/fail results from `bool` checks and from `verdict` checks. A default `verdict` is reported as `error`.
4. Exception-to-error behaviour, including exceptions not derived from `std::exception`.
5. Severity/outcome independence.
6. Enable/disable: a `disabled` result leaves aggregates, history and observers untouched, and batch runs skip disabled rules.
7. Run by category and run all, in registration order.
8. History and aggregate counters: streak semantics (fail and error extend the streak, pass resets it), and the mean duration.
9. Bounded retention: capacity, capacity 0, and `non_pass` mode.
10. Timing with injected steady and wall clocks.
11. Scheduler triggers: `signal`, `every_ticks`, `every` with `poll(fake_time)`, baseline and missed-period behaviour, at most one evaluation per call.
12. Sampling with a fixed seed.
13. Re-entrancy: direct and indirect recursion, and recursion via `run_category`.
14. Registry mutation from inside checks and observers.
15. Observer exceptions: the counter, the hook, and later observers still running.
16. Concurrent `run` of the same and of different rules, with consistent aggregates.
17. Deterministic tests using fake clocks and explicit scheduler advancement.
18. A diagnose exception preserves the outcome.
19. A stale `rule_id` after removal is reported as unknown, including after a new rule reuses the index.
20. `clear`/`clear_all` reset exactly what §14 specifies, preserve the enabled flag, and leave sequence numbering intact.
21. An observer that re-runs its triggering rule gets a recursion error.
22. `registration` behaviour:
    - Destruction removes the rule.
    - `release()` keeps it registered.
    - Move-assignment removes the previously held rule.
    - Destruction while the rule runs on another thread waits for that evaluation.
    - Self-removal from inside a check is deferred.
23. `observer_registration` destruction and `release()`.

CI (Linux, GCC and Clang) MUST:

- Run the suite under AddressSanitizer and UndefinedBehaviorSanitizer.
- Run the concurrency tests (14, 16, 22) under ThreadSanitizer.
- Build and test with `-fno-exceptions`.

MSVC and Windows CI are added in M6 (§23). Further quality-assurance measures that can be adopted are catalogued in §26.

### 20.1 Where tests live

- **Public-API tests** go in each target's `test/` directory, e.g. `core/test/`. They include only `<watchtower/...>` headers, and their test names start with the spec section they verify (§26.1).
- **Internal unit tests** may sit at the bottom of the `.cpp` file they exercise, inside `#ifdef WATCHTOWER_UNIT_TESTS`. This lets tests reach file-local helpers without widening any header. The library build never defines the macro, so core never includes doctest.
- The test executable compiles the target's sources a second time with `WATCHTOWER_UNIT_TESTS` defined, together with the `test/` files. It does not link the library.

## 21. Documentation

The user guide is [guide.md](guide.md) (D23). It covers:

- Quick-start rule registration, using `registration` as the last data member.
- Rule result, outcome and severity semantics.
- Runtime enable/disable.
- Category-based execution.
- Signal, tick and periodic scheduling, and sampling.
- Diagnostics and context.
- History, aggregates and reporting, including a staleness check in a reporter.
- Thread-safety and lifetime: §17, the member-ordering rule, and the `remove` deadlock caveat.
- Integration guide with observer examples: logging, metrics (OpenTelemetry/Prometheus counters), gRPC health serving status, and threshold/on-change notification.
- Guidance for writing cheap, side-effect-free checks.
- A recipe for applications that want to compile rules out of a build, e.g. wrapping their own registration code in `#if`.

## 22. Build and packaging

| Item | Decision |
|---|---|
| Library form | Compiled library. Static by default; honours `BUILD_SHARED_LIBS`. |
| Build system | CMake ≥ 3.24 and `CMakePresets.json` (Ninja). The presets use the vcpkg toolchain; the CMake project itself does not require vcpkg. |
| Targets | `watchtower::core`, `watchtower::scheduler` and `watchtower::json`. Integrations are examples, not targets (§8). |
| Dependencies | Every Watchtower target: the C++ standard library only (core by LOCKED-3, the others by D23). Tests: doctest, and nlohmann-json to parse the JSON target's output, through the vcpkg manifest's `tests` feature. |
| Compilers (initial) | GCC 11+ and Clang 14+ on Linux. Primary development is on WSL. |
| Windows / MSVC | MSVC 19.30+ (VS 2022) support and CI are their own milestone, M6 |
| Packaging | Added in M5 (D23). Install rules export `watchtower::core` and `watchtower::scheduler` for `find_package(watchtower)`, and are generated when `WATCHTOWER_INSTALL` is on, which by default it is only for the top-level project. Before 1.0 the package accepts only requests with the same minor version. `FetchContent` needs no setup, and builds none of Watchtower's tests, examples or benchmarks. |
| Versioning | SemVer. No ABI-stability promise before 1.0. |
| License | Boost Software License 1.0 (`BSL-1.0`, D23). Every source, CMake and script file carries an SPDX line, and the gate checks it. |
| Formatting | The owner's `.clang-format`, at the repository root |

### 22.1 Repository layout

```
watchtower/
├── CMakeLists.txt        top level: options, shared build settings, targets
├── CMakePresets.json     Linux presets: debug, asan, tsan, no-exceptions, gcc, libcxx, release
├── vcpkg.json            test-only dependencies, behind the `tests` feature
├── README.md, LICENSE, SECURITY.md
├── .clang-format
├── .clang-tidy          lint configuration (D17)
├── .githooks/pre-commit  the CI gate (D17)
├── cmake/                the package config file (D23)
├── json/                 watchtower::json, with the same shape as core (D23)
├── docs/                 this specification, the prior-art audit and the user guide
├── examples/             the warehouse application and the integration observers, built when Watchtower is the top-level project
├── test/package/         packaging smoke tests: a consumer project and the script that drives it (D23)
└── core/                 watchtower::core
    ├── CMakeLists.txt
    ├── include/watchtower/   public headers
    ├── src/                  sources and private headers
    ├── bench/                performance baseline (D17)
    └── test/                 public-API tests and the test main
        ├── consumer/         public headers compiled as user code (D17)
        └── diagnostics/      expected compiler diagnostics (D17)
```

- `scheduler/` is added in M3 with the same shape.
- Windows presets are added in M6.

**Build options** (all prefixed `WATCHTOWER_`):

| Option | Default | Meaning |
|---|---|---|
| `TESTS` | `ON` only when Watchtower is the top-level project | Build the test executables |
| `WERROR` | `OFF` | Treat warnings as errors |
| `SANITIZE` | empty | `address,undefined` or `thread` |
| `EXCEPTIONS` | `ON` | `OFF` builds with `-fno-exceptions` |

Warnings, sanitizer flags and the exception setting apply to Watchtower's own targets only. They never propagate to a project that consumes Watchtower.

## 23. Milestones

- **M0 — Core registry.**
  - Core types: `outcome`, `severity`, `verdict`, `context`, `rule`, `rule_id`, `result`, `expected`/`error`.
  - Registry operations: `add`, `find`, `enable`, `disable` and `remove`, with `registration` and the §17.3 removal policy.
  - Evaluation: synchronous `run`, `run_category` and `run_all`; exception conversion; re-entrancy detection; the §17 locking model.
  - Injectable clocks: `registry_options::steady_now` and `wall_now`, so that durations and timestamps can be tested. The other `registry_options` members arrive with the milestones that use them.
  - Project: CMake project, doctest, and the CI configurations from §20.
- **M1 — Results and state.** Diagnose callbacks, aggregates and `snapshot`, history, and the text reporter.
- **M2 — Configuration.** History capacity and retention, `clear` and `clear_all`. (Injectable clocks moved to M0.)
- **M3 — Scheduler.** The `watchtower::scheduler` target: signals, ticks, periods and sampling.
- **M4 — Observers.** `add_observer`, `observer_registration`, and observer error handling.
- **M5 — Integrations and hardening.** Optional output targets (e.g. JSON), observer integration examples, packaging, and performance work against the M0 baseline.
- **M6 — Windows.** MSVC support and Windows CI.

Before each milestone starts, the quality-assurance measures that apply to it are chosen from §26 and recorded in Appendix A (§26.10).

## 24. Differentiation and validation

The differentiating hypothesis is a runtime registry of application-level consistency checks with discoverability, scheduling, runtime controls, history, and structured diagnostics. This is distinct from conventional function contracts and assertion macros.

The prior-art audit was completed on 2026-11-25. The full report is [watchtower-prior-art.md](watchtower-prior-art.md). It covers:

- Service health-check frameworks: .NET, Dropwizard, Spring, MicroProfile, Go.
- C++ diagnostics inside larger frameworks: ROS 2 `diagnostic_updater`, F´, AUTOSAR PHM, gRPC.
- C++ contracts and assertions: C++26 contracts, Boost.Contract, libassert, BDE, Chromium, Unreal.
- Domain-specific verifiers: LLVM, MLIR, V8, PostgreSQL `amcheck`, SQLite, the Linux kernel.
- Runtime-verification tools and telemetry libraries.

**Finding: how Watchtower differs, and whether it is worth building.** No surveyed project provides Watchtower's model, and no C++ project provides even its registry part without a framework dependency.

The *concept* is proven. .NET, Java and Go each converged independently on registries of named checks with structured results. In C++, the closest equivalent (ROS 2 `diagnostic_updater`) requires ROS, runs only on a ROS timer, has no enable/disable, timing or history, holds its lock while user tasks run, and lets task exceptions escape. The managed-runtime frameworks answer a different question ("is this service healthy enough for traffic?"). They run checks on library-owned threads and keep no per-check history.

C++ projects do need what Watchtower provides, but each builds it in-house as single-purpose machinery:

- Domain verifiers: LLVM `-verify-each`, MLIR's verifier toggle, V8 `--verify-heap`, PostgreSQL `amcheck`, and the per-class `OK()` idiom.
- Non-fatal "observe and count" checking: C++26 `observe`, BDE review mode, Chromium `NotFatalUntil`, Unreal `ensure`.

Contracts and assertions remain call-site checks with no registry, scheduling or history, so Watchtower complements them rather than competing.

Watchtower's distinguishing combination is:

1. Caller-driven scheduling across signals, ticks, periods and sampling, with no library threads.
2. Per-rule history and streak aggregates.
3. Severity independent of outcome.
4. Diagnostics generated only on failure.
5. Documented re-entrancy, lifetime and locking guarantees.
6. A standard-library-only C++ core.

No surveyed project offers more than two of these together. A standalone library is therefore worth implementing. The main risk is that the basic idea is easy to approximate with a map of lambdas, so the value must come from items 1, 2 and 5, which ad-hoc versions omit or get wrong. Watchtower must stay small enough that adopting it is cheaper than writing that map.

The library should not proceed as a thin wrapper around assertions. The registry, scheduling, and history features must form the core value proposition.

## 25. Future extensions (designed for, not in v1)

Each of these was deliberately left out of v1. The v1 design keeps each one addable without breaking source compatibility. Implementations MUST NOT close these doors.

| Extension | Origin | What v1 does to keep it possible |
|---|---|---|
| Typed context values (`std::variant<std::int64_t, double, bool, std::string>`) | D1 iii | `context_value` is a class that stores text and already converts from strings, `bool` and numbers (D23). Readers use `watchtower::to_string`. Typed storage can replace the text without changing how context is built or read. |
| `degraded` outcome | D4 b | `outcome` is documented as open (§10.1). Streaks are defined as "non-pass", which would include `degraded`. |
| Per-evaluation severity override | D5 B | `result::severity` is already per-result. An `std::optional<severity>` can be added to `verdict` with a default. |
| Library-driven parallel evaluation | D7 C | Concurrent evaluation and concurrent observer calls are already permitted and specified (§16, §17.2). Batch functions can gain an execution-policy overload. |
| Scheduling fields on `rule` | D10 B | `rule` is constructed only with designated initialisers (§9), so members with defaults can be added. |
| Scheduler executor hook | D10 | The scheduler's batch functions return results, so an executor variant can be an added overload |
| Scheduler-computed staleness (`is_stale(id, now)` for periodic rules) | D16 B | `last_evaluated` (steady clock) is already recorded (§14) |
| Tags or prefix-matched categories | D6 | Categories are exact-match strings; tag or prefix queries can be added as new functions |
| Duration budgets (warn when a check overruns) | Audit §7.3 | `max_duration` and per-result `duration` already exist |
| "Common rules" and "common observers" helpers (frequency, freshness, heartbeat, threshold-then-report, report-on-change) | Audit §8 | These are plain rules and observers built on the public API |

## 26. Quality assurance (catalogue of options)

This section lists quality-assurance measures that **can** be applied to Watchtower. It is a menu, not a commitment. Which measures are adopted, in what form, and with what thresholds is decided when the relevant point is reached, usually when a milestone starts (§26.10). Adopted measures are recorded in Appendix A and only then become requirements.

RFC 2119 keywords are deliberately not used in this section, because nothing here is required until it is adopted. The test categories and CI configurations already required by §20 are not affected.

### 26.1 Requirements traceability

- Every MUST and MUST NOT in this specification can be mapped to at least one automated test. A requirement that can't be tested at runtime can instead map to a negative compile test (§26.2), a static check, or a documented review item.
- The mapping can live in `tests/requirements.md`: a table of spec section, requirement summary and covering test(s).
- Test names can start with the spec section they verify, e.g. `TEST_CASE("§17.3 remove waits for evaluations on other threads")`.
- A MUST without a covering test can be treated as blocking a milestone exit.

### 26.2 Test strategy

- **Unit tests** (doctest) cover the categories already required in §20.
- **Model-based tests.** A deliberately simple, single-threaded reference model of the registry can be kept in the test tree. It would use plain containers and no locks, and cover rules, IDs and generations, enable/disable, history, aggregates, sequence numbers and clear.
  - A harness would generate random operation sequences, apply them to both the real registry and the model, and compare every returned value and snapshot.
  - Sequences would be seeded, with the seed printed on failure so the run can be reproduced.
  - The harness can run a small budget of sequences on every change, and a larger one nightly.
  - The model can grow with each milestone.
- **Self-checks (dogfooding).** The test suite can register Watchtower rules that check Watchtower's own invariants after each test. Examples:
  - `evaluations == passes + failures + errors`.
  - History size never exceeds capacity.
  - Sequence numbers in history are strictly increasing.
  - The streak is zero whenever `last_outcome` is `pass`.
- **Negative compile tests.** CTest cases using `try_compile` or `WILL_FAIL` can assert that the following do not compile:
  - A check returning `int` or a pointer.
  - Copying a `registry`, `registration` or `observer_registration`.
  - Discarding a returned `expected` under `-Werror=unused-result`.
- **Documentation examples.** Every code example in the user documentation can be compiled, and where runnable executed, in CI.

### 26.3 Concurrency and lifetime verification

The removal protocol (§17.3) and the locking rules (§17.1) are where failures would be intermittent and severe (deadlock, use-after-free), so they are the strongest candidates for extra verification.

- **ThreadSanitizer** on every multi-threaded test. This is already required by §20 for the listed concurrency tests.
- **Stress tests.** Many threads run overlapping run, remove, registration-destruction and observer-registration operations for a fixed iteration budget.
- **Forced-interleaving tests.** The implementation can expose synchronisation hook points in test builds only, behind a `WATCHTOWER_TEST_HOOKS` macro that is off by default and compiles to nothing. Tests then force specific orderings, such as removal starting between §12.1 steps 2 and 4, and can cover every wait/defer branch of §17.3.
- **Protocol model.** A small TLA+ (or PlusCal) model of the in-flight count and removal protocol can be model-checked before §17.3 is implemented. It would show freedom from deadlock (apart from the documented caveat) and that no callback runs after `remove` returns on another thread.

### 26.4 Sanitizers and static analysis

- **Sanitizers.** ASan, UBSan and TSan are already required by §20. MemorySanitizer can be added (Clang with an instrumented libc++).
- **Warnings.** A strict warning set with `-Werror` can be used:
  - for example, `-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Wold-style-cast -Wnon-virtual-dtor -Woverloaded-virtual -Wcast-qual -Wnull-dereference`
  - on GCC, also `-Wuseless-cast -Wduplicated-cond -Wduplicated-branches -Wlogical-op`
- **Consumer-header check.** A translation unit that includes every public header and uses every public aggregate with designated initialisers can be compiled under that warning set, in C++20 and C++23 modes. This would catch public headers that warn in user code (as found with `-Wmissing-field-initializers`, §9).
- **clang-tidy.** Candidate checks are `bugprone-*`, `performance-*`, `concurrency-*`, and selected `modernize-*` and `cppcoreguidelines-*`. The configuration would be kept in the repository, and every `NOLINT` would carry a justification.
- **Formatting.** CI can check formatting with the project `.clang-format`.
- **include-what-you-use** can be run periodically.

### 26.5 Test strength

- **Coverage.** Line and branch coverage (llvm-cov or gcov) can be reported. If a floor is adopted, it can be a ratchet set from a measured baseline: allowed to rise, never to fall. Coverage would be a minimum bar, not a goal.
- **Mutation testing.** Mull (or an equivalent) can be run periodically, e.g. before milestone exits. Each surviving mutant would be either killed by a new test or recorded as equivalent.
- **Fuzzing.** libFuzzer harnesses can target name and category validation, and the operation-sequence harness from §26.2, sharing its model. Once the scheduler exists, they can also target scheduler configuration and sequences. Corpora would be kept in the repository.

### 26.6 Build matrix

These are the axes a CI matrix can cover. §20 and §22 already fix the minimum: GCC and Clang on Linux, plus `-fno-exceptions`.

| Axis | Possible values |
|---|---|
| Compiler | GCC 11 and the latest GCC; Clang 14 and the latest Clang; MSVC 19.30+ from M6 |
| Standard library | libstdc++; libc++ (with Clang) |
| Language mode | C++20; C++23, where `expected` becomes the `std::expected` alias (§11.3) and the same suite runs |
| Build type | Debug, Release |
| Linkage | Static, shared |
| Exceptions | Enabled; `-fno-exceptions` |

For shared builds:

- They can use `-fvisibility=hidden` with a `WATCHTOWER_EXPORT` macro.
- A test can link against the public API only, to catch missing exports.

### 26.7 Performance verification

- **Benchmarks.** A benchmark harness (e.g. nanobench) can measure:
  - `run` of a trivial check.
  - `run_category` and `run_all` over 10 and 10,000 rules.
  - Skipping disabled rules.
  - Contention with concurrent `run` calls.
  - Scheduler `signal`, `tick` and `poll` over many schedules.

  Results can be recorded per milestone and compared with the M0 baseline (§19). A regression threshold can be chosen when tracking starts.
- **Allocation-counting tests.** Replacing global `operator new`/`delete` in tests makes it possible to assert allocation counts per operation. This would turn §19's claim about disabled rules into a check: a batch run that skips a disabled rule allocates nothing. Other operations can be held to their measured counts, so that changes to them are deliberate.
- **Size and build cost.** Header compile time and core library binary size can be tracked.

### 26.8 API review and contract documentation

- Before an API freeze, and for later public additions, each public function can be reviewed against this checklist:
  - `[[nodiscard]]` where ignoring the result is a bug.
  - `noexcept` is accurate.
  - `const`-correctness.
  - Misuse is prevented at compile time or detected at runtime.
  - Consistent with §11.1 and with the standard library.
  - Compatible with the extensions in §25.
- The reference documentation for each public function can state:
  - preconditions
  - return value and possible `errc` values
  - complexity
  - thread-safety
  - exception guarantee
- **Header hygiene** can be checked:
  - No `using namespace` and no macros other than `WATCHTOWER_*`.
  - No implementation types in public headers.
  - Public headers include what they use.

### 26.9 Release and maintenance

- **Versioning.** SemVer, with a `CHANGELOG.md`. (SemVer itself was decided in D12.)
- **Deprecation.** A deprecation policy can be adopted, e.g. `[[deprecated]]` for at least one minor release before removal.
- **ABI.** ABI checking with libabigail or abi-compliance-checker can be used from 1.0.
- **Packaging smoke tests.** Once packaging lands (§22), a consumer project can be built against the installed package and through `FetchContent`.
- **Pinned dependencies.** Test and tool dependencies can be pinned: doctest by exact version with `URL_HASH`, and CI tool versions explicitly.
- **Repository files.** `CONTRIBUTING.md`, `SECURITY.md`, a review checklist based on §26.8, SPDX license headers (once the license is chosen), and required CI before merging to the main branch. M5 adds `README.md`, `LICENSE`, `SECURITY.md` and the SPDX headers (D23); the rest wait.

### 26.10 When measures are decided

Before each milestone starts, the measures to apply to it are chosen from this catalogue and recorded in Appendix A, together with any thresholds (coverage floor, regression limit, fuzzing budget). The table below shows where each measure first becomes *relevant*. It is not a schedule of commitments.

| Point | Measures that become relevant |
|---|---|
| Before M0 | Traceability (§26.1); warning set and clang-tidy (§26.4); build-matrix axes (§26.6); negative compile tests and model-based harness (§26.2); concurrency verification approach for §17.3, including whether to write the protocol model first (§26.3) |
| End of M0 | Coverage baseline and any floor (§26.5); benchmark baseline (§26.7); API review and contract docs for the M0 API (§26.8) |
| M1 | Model extended to history and aggregates; self-check rules; allocation-counting tests; compiled documentation examples |
| M2 | Model extended to retention modes, clocks and `clear` |
| M3 | Scheduler in the model-based and fuzz harnesses |
| M4 | Observers in the model-based and concurrency tests |
| M5 | Packaging smoke tests; repository files; performance comparison against the baseline |
| M6 | MSVC jobs and MSVC-supported sanitizers |
| 1.0 | ABI checking; deprecation policy |

## Appendix A — Decision record

These decisions were made on 2026-11-25, when the 0.1 review comments were turned into this specification. Each entry gives the question, the options considered, the outcome, and why that outcome was chosen. The body of this specification already reflects every outcome; this appendix keeps the reasoning.

New decisions are appended here, including the quality-assurance measures chosen for each milestone (§26.10).

Option letters (A/B/C, i/ii/iii, a/b) are kept from the original decision document, because §25 refers to them.

### D1 — Check callback signature and context

*Resolves OPEN-1 and OPEN-10. See §9, §10.2.*

- **Question.** What can a check callback return? How is structured context represented? What does the diagnose callback return?
- **Options.**
  - Return type: A `bool` only · B `verdict` only · C either.
  - Context: i message string only · ii ordered string key/value pairs · iii a map with typed (`variant`) values.
  - Diagnose callback: a returns `std::string` · b returns structured context.
- **Outcome.** C + ii + a. ii is implemented so that moving to iii later is straightforward: `context_value` is an alias, and readers use `to_string` (§25).

  From the audit: a default-constructed `verdict` is `error`, so a check that forgets to set its result never passes.
- **Why.**
  - C keeps one-line checks one line while allowing rich verdicts. It is realised through a `verdict` constructor constrained to exactly `bool`, which also rejects checks that return an integer or a pointer.
  - String pairs are ordered, printable and serialisable, and nothing needs typed values yet.
  - The check already has the data in scope for structured context. The diagnose callback exists only for expensive text.

### D2 — API error reporting

*See §11.3, §18.1.*

- **Question.** How do registry operations report misuse, such as an unknown rule or a duplicate name?
- **Options.** A throw exceptions · B return `watchtower::expected<T>` · C both · D treat misuse as a fatal precondition violation.
- **Outcome.** B. A minimal `expected`, source-compatible with `std::expected` and able to become an alias for it under C++23.
- **Why.** It works under `-fno-exceptions` (games, embedded, low-latency code). It migrates to the standard type with no source changes. A is unusable without exceptions, C doubles the API, and D kills the process over a recoverable mistake.

### D3 — Exceptions from callbacks

*Resolves OPEN-2. See §10.3, §12.2.*

- **Question.** Can exceptions be propagated, and how is exception information stored?
- **Options.**
  - Policy: A always catch and convert · B catch by default with an opt-in propagate.
  - Storage: i the `what()` string · ii `std::exception_ptr`.
- **Outcome.** A + i. Without exceptions the `try`/`catch` is compiled out.
- **Why.** Propagation has no clear meaning in the middle of a batch. A string is copyable, printable and serialisable. The audit found catch-and-convert in every mature framework; ROS, the exception, has a crash path because it doesn't catch.

### D4 — Outcome set and accounting of non-evaluations

*See §10.1, §10.3, §14.*

- **Question.** Keep `skipped`? Are `disabled` results counted, stored, or observed? Add `degraded`?
- **Options.**
  - `skipped`: A remove · B keep for "not sampled".
  - Accounting of `disabled`: i returned to the caller only · ii a separate counter · iii counted and stored like any result.
  - `degraded`: a no · b yes.
- **Outcome.** A + i + a. `outcome` is kept open so that b can be added later (§25).
- **Why.** `skipped` was never defined. Storing `disabled` results fills history with noise and distorts "evaluations". Severity already expresses "how bad", and only .NET among the audited libraries has `degraded`.

### D5 — Severity

*Resolves OPEN-3. See §9.*

- **Question.** Which severity values exist, and is severity fixed per rule?
- **Options.** A fixed per rule · B overridable per evaluation.
- **Outcome.** A, with `info`, `warning`, `error` and `critical`. B is kept addable later (§25).
- **Why.** Filtering and reporting by severity stay stable. Escalation is expressed as two rules.

### D6 — Rule identity, names and categories

*Resolves OPEN-7. See §9.*

- **Question.** What is a `rule_id`? What characters may names use? One category or several tags? Is there user metadata?
- **Options.**
  - ID: A name only · B index plus generation counter · C a `shared_ptr` handle.
  - Names: a any string · b a restricted character set.
  - Grouping: i one category, exact match · ii tags · iii prefix-matched categories.
  - User metadata: keep or drop.
- **Outcome.** B + b + i. User metadata is dropped.
- **Why.**
  - The generation counter turns a stale ID into `unknown_rule` instead of silently running another rule.
  - A restricted character set keeps names safe in every output format.
  - One category matches the original suggested direction. Tags and prefix matching can be added later without breaking anything.
  - Nothing consumed user metadata.

### D7 — Thread-safety model

*Resolves OPEN-5. See §17.1, §17.2.*

- **Question.** Can the registry be used from several threads? What can callbacks do to the registry? Can the same rule run concurrently?
- **Options.** A not thread-safe; the caller synchronises · B internally synchronised, with callbacks run unlocked · C B plus library-driven parallel evaluation.
- **Outcome.** B. C is kept addable later (§25).
- **Why.** Reading snapshots from another thread is a typical use. Running callbacks without the lock lets them call the registry freely; the audit found that ROS deadlocks here. C has no use case and strains LOCKED-10.

### D8 — Rule removal and registration lifetime

*Resolves OPEN-13. See §17.3.*

- **Question.** What does removing a running rule do? Does the library help tie a rule's lifetime to what its callback captures?
- **Options.**
  - Removal: A reject · B defer · C wait · D wait for other threads, and defer on the calling thread.
  - Lifetime helper: i raw IDs only · ii an RAII `registration` handle.
- **Outcome.** D + ii.
- **Why.** Only waiting guarantees that a callback is no longer running before the object it captured is destroyed. Deferring on the calling thread avoids self-deadlock. The handle, stored as the last data member, ties the lifetimes together automatically.

### D9 — Observers and actions

*Resolves OPEN-9. See §12.1, §16.*

- **Question.** Are observers and actions one concept or two? Global or per rule? Can an observer re-run the rule that triggered it?
- **Options.**
  - Model: A one global observer list · B global plus per-rule lists · C an action interface with policies.
  - Re-running: i the rule stays in flight while its observers run, so a re-run is recursion · ii allowed, with a depth limit.
- **Outcome.** A + i.
- **Why.** Every action example is "a callback that receives a result". Per-rule filtering is an `if` inside the observer. Option i reuses recursion detection, with no unbounded loops and no magic depth number.

### D10 — Scheduler design

*Resolves OPEN-6 and OPEN-14. See §13.*

- **Question.** Is the scheduler part of core? What are the triggers? How does sampling work? Is there an executor?
- **Options.**
  - Placement: A a separate target, with schedules stored in the scheduler · B schedule fields on `rule`, scheduler in core.
  - Triggers: i `signal` / `tick` / `poll(now)` · ii separate phase and event APIs.
  - Sampling: a fixed interval · b random probability, seeded · c both.
  - Executor: none, or a hook.
- **Outcome.** A (B kept addable later) + i + b. No executor until a need arises (§25).
- **Why.** Core stays small and the scheduler optional. Phases and events behave identically. A fixed interval is already covered by tick and period triggers. Passing the time in keeps tests deterministic.

### D11 — History and aggregates

*Resolves OPEN-4 and OPEN-11. See §14.*

- **Outcome.** As recommended:
  - a per-rule ring buffer
  - default capacity 32, registry-wide, with 0 disabling history
  - retention `all` or `non_pass`
  - the streak counts consecutive non-pass results and is reset by `pass`
  - mean duration is total ÷ count
  - clear resets history, counters and times, but keeps configuration and sequence numbering
  - registry-global sequence numbers
- **Why.** A noisy rule can't evict another rule's history. `error` means the invariant is not known to hold. Total ÷ count is exact and cheap. Global sequence numbers order results across rules.

### D12 — Build, packaging and dependencies

*Resolves OPEN-15. See §22.*

- **Outcome.** As recommended:
  - a compiled CMake library
  - a standard-library-only core (LOCKED-3)
  - `watchtower::core` and `watchtower::scheduler` targets
  - GCC 11+ and Clang 14+
  - doctest for tests
  - the evaluator internal to the registry
  - SemVer with no ABI promise before 1.0

  With three changes: packaging waits until a milestone needs it; MSVC and Windows get their own milestone (M6), because development is on WSL; and the license is chosen at the first release.
- **Why.** A compiled library keeps internals out of user headers. A standard-library-only core is the point of LOCKED-3. The deferrals keep early milestones focused on the library itself.

### D13 — v1 scope cuts

*Resolves OPEN-8 and OPEN-12. See §4, §6.*

- **Outcome.** All proposed cuts were accepted. Not in v1: dependency rules, async evaluation, library-driven parallel evaluation, an executor, compile-time stripping (a documented recipe instead), and retry. LOCKED-9 was rewritten to "never retries".
- **Why.** Each item lacked a use case, and each can be added later without breaking the v1 API. Built-in retry would hide flapping invariants, which are exactly what Watchtower exists to expose.

### D14 — Registry API surface

*See §11.2.*

- **Outcome.** As recommended:
  - `run`, `run_category` and `run_all`, returning `std::vector<result>` for batches
  - "run selected" and "update policy" dropped
  - batch runs in registration order
  - `registry` neither copyable nor movable
- **Why.** The caller can loop over `run`. Schedules live in the scheduler. Callbacks and handles hold references to the registry.

### D15 — Prior-art audit gate

*See §24.*

- **Outcome.** The audit was run before M0 and completed on 2026-11-25: [watchtower-prior-art.md](watchtower-prior-art.md). Verdict: proceed.

### D16 — Staleness

*See §15.*

- **Question.** Should Watchtower mark a scheduled rule's last result as stale when the rule hasn't run for a while?
- **Options.** A no staleness in core; expose the last evaluation time · B the scheduler computes staleness for periodic rules · C a `stale` outcome.
- **Outcome.** A for v1, with B as a compatible later addition (§25).
- **Why.** An "expected interval" only exists for periodic schedules. Staleness is a property of time since an evaluation, not an outcome of one.

### Naming style

*See LOCKED-11, §11.1.*

- **Outcome.** Public names follow standard-library style: lower-case `snake_case` for types, functions, enumerators, concepts and aliases. Template parameters follow standard-library practice. Macros are `WATCHTOWER_`-prefixed upper case. Formatting uses the owner's `.clang-format`.
- **Why.** Watchtower code should read like standard-library code.

### D17 — M0 quality-assurance measures and CI

*Decided 2026-11-26 (§26.10, "Before M0" and "End of M0" rows).*

- **Adopted.**
  - **Warning set (§26.4).** The full list, with `-Werror` in the test, consumer-check and release builds. On GCC, also `-Wuseless-cast -Wduplicated-cond -Wduplicated-branches -Wlogical-op`.
  - **clang-tidy (§26.4).** `bugprone-*`, `performance-*` and `concurrency-*` on `core/src` and the public headers, as errors. `performance-enum-size` is off, because enum widths are API and `outcome` must stay open. `bugprone-easily-swappable-parameters` is off: it fires only on the private `rule_id` constructor. Tests are not linted.
  - **Formatting check (§26.4)** with the project `.clang-format`.
  - **Consumer-header check (§26.4).** `core/test/consumer/consumer.cpp` includes every public header and builds `rule`, `registry_options` and `result` with designated initialisers. It is compiled under the warning set with `-Werror`, as C++20 and as C++23.
  - **Traceability (§26.1), light form.** Test names start with the spec section. There is no maintained table: at each milestone exit every MUST is checked against the tests.
  - **Negative compile tests (§26.2).** `core/test/diagnostics/` checks that discarding `expected<T>`, `expected<void>` or `registration` warns. `static_assert`s reject checks returning `int` or a pointer, and copying a `registry` or `registration`.
  - **Coverage baseline (§26.5), no floor.** Measured with llvm-cov at the end of M0: 96.1% of lines and 94.1% of branches in core. The remaining gaps are mostly unreachable in practice, such as the generation wrap after 2^32 removals.
  - **Benchmark baseline (§26.7).** `core/bench/bench.cpp`, built when Watchtower is the top-level project and measured from the release preset. It uses no dependency. The M0 baseline, from clang-18 RelWithDebInfo under WSL2:

    | Case | ns per op |
    |---|---|
    | `run`, trivial check | 66 |
    | `run`, 4 threads on one rule | 185 |
    | `run_all`, 10 rules, per rule | 84 |
    | `run_all`, 10,000 rules, per rule | 90 |
    | `run_all`, 10,000 disabled rules, per rule | 0.7 |

    These were taken after the M0 exit review. Before it, `run_all` did not reserve its vectors and cost 475 ns per rule at 10,000 rules. The 4-thread case rose from 165 ns when the evaluation's reference to the definition began to be released under the lock (§17.3).

  - **API review (§26.8)** of the M0 API, done as part of the M0 exit review.
- **Deferred.**
  - **Model-based harness (§26.2)** to M1, when history and aggregates make the state large enough to need a model.
  - **Forced-interleaving hooks (§26.3)** to M4, when observers lengthen the in-flight window. Until then, one ordering is guarded only by review: the in-flight count must be incremented in the same locked section as step 2.
  - **libc++ job and other build-matrix axes (§26.6)** to M5.
- **Not adopted.** A TLA+ model of §17.3: the protocol is small and is covered by TSan and stress tests. Formal mutation testing with Mull: each stage's tests were instead checked against planted bugs while M0 was written.
- **CI.** There is no CI host yet. `.githooks/pre-commit`, enabled with `git config core.hooksPath .githooks`, runs the formatting check, builds and tests the debug, asan, tsan, no-exceptions and gcc presets, builds release with `-Werror`, and runs clang-tidy. A hosted workflow can call the same script once a remote exists.
- **Deviation from §20.** GCC's AddressSanitizer does not run under WSL2, so ASan, UBSan and TSan run with Clang only. GCC builds and runs the suite without sanitizers.

### D18 — Choices made while applying the decisions

*Reviewed and accepted on 2026-11-26. These were not covered explicitly by D1–D16.*

- **Batch runs omit disabled rules.** This matches D4, where disabled results are not recorded, and keeps batches over mostly disabled registries cheap. `snapshot()` (M1) shows which rules are disabled.
- **Recursion rejections are returned to the caller but not recorded.** Recording would count a non-evaluation as an evaluation, and would notify observers of rejections. A separate `recursion_rejections` counter was considered and rejected for now.
- **The `last_*` times use the steady clock.** Staleness needs a clock that never jumps and must work without a wall clock. Wall-clock times are available from `started_at` in history. Optional wall-clock variants could be added later without breaking anything.
- **The scheduler is not thread-safe, and has `unschedule`.** It is driven from one loop, so a lock would cost every call and protect nothing. Thread-safety can be added later compatibly, but could not be removed. `unschedule` stops a periodic rule without removing it from the registry. To be looked at again when M3 starts.
- **The default severity is `error`.** An unclassified rule is treated as a real problem, not understated.
- **`errc::lifetime_conflict` was dropped.** Removal waits or defers and never rejects. A rejecting `remove` would push retry loops onto callers, and `~registration` could not report the error.
- **A `remove` on a thread that is evaluating the rule returns immediately, even when other threads are evaluating it too (§17.3).** Waiting for the others would deadlock whenever one of them waits on this thread.
- **A `rule_id` passed to a registry that did not issue it is not detected (§9).** A registry tag would make every ID bigger and every lookup slower to catch a rare bug, and a debug-only check would make debug and release layouts differ.

### D19 — M1 quality-assurance measures and scope

*Decided 2026-11-26 (§26.10, "M1" row).*

- **Adopted.**
  - **Model-based harness (§26.2).** A single-threaded reference model in `core/test/` covers rules, IDs and generations, enable and disable, sequence numbers, aggregates, history and diagnose callbacks. A harness applies seeded random operation sequences to the model and the registry and compares every returned value, with scripted check outcomes (including throws) and a fake steady clock. The seed is printed on failure. Every test run does 50 sequences of 200 operations, enough to stay quick under the sanitizers; `WATCHTOWER_MODEL_SEQUENCES` raises the budget for manual runs.
  - **Self-check rules (§26.2), inside the harness.** After every operation, a second registry evaluates Watchtower rules over the first one's `snapshot()` and `history()`: the counts add up, history stays within capacity with strictly increasing sequence numbers, the streak is zero after a pass, the mean is total over count, and unrecorded results change nothing.
  - **Allocation-counting tests (§26.7)** for the two §19 MUSTs: a batch reaching 10 or 10,000 disabled rules makes the same number of allocations, and live allocations stay flat once history is full. They are a separate test executable that replaces global `operator new`, and run only in presets without sanitizers.
  - **Exact-output tests for the text reporter**, with expected text inline and injected clocks.
  - **Concurrency tests extended to M1 state.** `snapshot()` and `history()` run concurrently with evaluations under TSan, and the final aggregates must equal the number of runs exactly (§20 test 16).
  - **Benchmarks extended** with `run` recording history, `snapshot()` over 10,000 rules, and a failing check with a diagnose callback. **First §19 target:** at 10,000 rules, the per-rule overhead of `run_all`, excluding the check, stays within twice the M0 baseline of 90 ns, with history recording. Re-measured at M1 exit.
  - **Carried over from D17:** the MUST audit, the §26.8 API review of the M1 additions, a coverage re-measure at milestone exit, and planted-bug checks of each stage's tests.
- **Deferred.** Compiled documentation examples, until user documentation exists (M5 at the latest); the warehouse example and the consumer check stand in for now. A coverage floor stays unadopted. Forced-interleaving hooks stay in M4.
- **Scope.** M1 history has a fixed capacity of 32 and keeps every recorded result. `history_capacity` and `history_retention` arrive in `registry_options` with M2. `to_string(outcome)` and `to_string(severity)` join M1, since the reporter needs them. The reporter API and format are in §15. The message used when a check throws stays "check threw an exception", and there is no "worst non-passing severity" helper in M1.
- **M1 exit review (2026-11-27).**
  - **MUST audit.** Every MUST and MUST NOT that applies to M1 maps to a test, a compile check or a review item. The one gap was that the consumer check did not build `rule_status` with designated initialisers; it does now.
  - **API review (§26.8)** of `snapshot`, `history`, `rule_status`, `to_string` and `report`. `rule_status::mean_duration` gained `[[nodiscard]]` and `noexcept`; nothing else changed.
  - **Coverage**, llvm-cov over core: 98.2% of lines and 97.5% of branches, up from 96.1% and 94.1% at M0. The gaps are the generation wrap and `expected` misuse paths.
  - **Benchmarks**, clang-18 release under WSL2, with every rule's history full before timing:

    | Case | ns per op |
    |---|---|
    | `run`, trivial check | 76 |
    | `run`, 4 threads on one rule | 236 |
    | `run`, failing check with diagnose | 108 |
    | `history`, 32 results | 1014 |
    | `snapshot`, 10,000 rules, per rule | 14 |
    | `run_all`, 10 rules, per rule | 90 to 100 |
    | `run_all`, 10,000 rules, per rule | 164 to 207, median 172 |
    | `run_all`, 10,000 disabled rules, per rule | 0.7 |

    The first §19 target, at most 180 ns per rule at 10,000 rules, is met by the median but not by every run. Full histories for 10,000 rules hold about 92 MB, since a `result` is 288 bytes, and each run copies one result into a slot that is likely out of cache.

### D20 — M2 quality-assurance measures and scope

*Decided 2026-11-27 (§26.10, "M2" row).*

- **Adopted.**
  - **Model-based harness extended (§26.2).** Each sequence picks a history capacity (0, 1, 2, 5 or 32) and a retention mode, and the operations gain `clear` and `clear_all`. The self-check rules use the configured capacity, and under `non_pass` they check that no `pass` is stored.
  - **Allocation test for capacity 0 (§26.7).** With history disabled, a run whose result needs the heap makes no more allocations than producing the result itself, so no history copy is made.
  - **Concurrency tests extended.** `clear` and `clear_all` race with `run_all`, `snapshot()` and `history()` under TSan. Counts still add up, and history never exceeds the capacity.
  - **Carried over from D19:** the MUST audit, the §26.8 API review of the M2 additions, a coverage re-measure and benchmarks at milestone exit, and planted-bug checks of each stage's tests.
- **Scope.**
  - `history_capacity` and `history_retention` are fixed when the registry is constructed (§11.2).
  - `clear` resets every aggregate, `last_outcome` included, and keeps history storage (§14).
  - An evaluation in flight across a `clear` is recorded when it finishes. Dropping it would need a per-rule epoch and a new kind of unrecorded result.
  - Library candidate 9, running a disabled rule on demand, is deferred to M3, where scheduled and unscheduled rules can be told apart.
- **M2 exit review (2026-11-27).**
  - **MUST audit.** The M2 MUSTs are "history MUST be bounded" (§19), now with a configurable capacity, and the `-fno-exceptions` build (§11.3). Both map to tests: the retention tests and the model's self-checks bound history at every capacity, the `clear` race checks the bound under TSan, and the gate builds without exceptions. §20 tests 9 and 20 are covered by the retention and clear tests. The consumer check now builds `registry_options` with all four members and calls `clear` and `clear_all`.
  - **API review (§26.8)** of `retention`, `registry_options::history_capacity` and `history_retention`, `clear` and `clear_all`. `clear` returns the `[[nodiscard]]` `expected<void>`, like `enable` and `disable`. Neither function is `noexcept`, since both lock a `std::mutex`. `non_pass` means "not `pass`", so a future `degraded` outcome (§25) would be kept. Nothing changed.
  - **Coverage**, llvm-cov over core's sources and headers with the main suite: 97.8% of lines and 96.7% of branches, against 97.7% and 96.0% for M1 measured the same way. The M1 figures recorded in D19 used a different file set. Every M2 line is covered. The gaps are unchanged: the generation wrap, `expected` misuse paths, and `to_string(outcome)` cases tested only at compile time.
  - **Benchmarks**, clang-18 release under WSL2, medians of 7 runs alternating with an M1 build in the same session:

    | Case | M1, ns per op | M2, ns per op |
    |---|---|---|
    | `run`, trivial check | 71 | 75 |
    | `run`, trivial check, capacity 0 | | 63 |
    | `run`, 4 threads on one rule | 227 | 222 |
    | `run`, failing check with diagnose | 107 | 115 |
    | `history`, 32 results | 979 | 1024 |
    | `snapshot`, 10,000 rules, per rule | 12 | 12 |
    | `run_all`, 10 rules, per rule | 90 | 96 |
    | `run_all`, 10,000 rules, per rule | 193 | 184 |
    | `run_all`, 10,000 rules, capacity 0, per rule | | 84 |
    | `run_all`, 10,000 disabled rules, per rule | 0.7 | 0.7 |

    M2 costs the same as M1 within noise. The first §19 target, at most 180 ns per rule at 10,000 rules, was missed by both builds' medians in this session. The machine was slower than at M1 exit, when M1's median was 172 ns. With history off the same batch costs 84 ns per rule, so about 100 ns of the 180 ns is copying results into history slots that are out of cache.

### D21 — M3 scope and quality-assurance measures

*Decided 2026-11-27 (§26.10, "M3" row).*

- **Scope.**
  - The scheduler is a friend of `registry` and uses a private batch helper. The public registry API does not grow for it, so the scheduler's needs can change freely before 1.0. The alternative was a public batch run over given IDs and a `contains(id)`.
  - Scheduling a rule again replaces its `every_ticks`, `every` or `sample`, and `on_signal` adds to a set (§13). The alternative, accumulating schedules, gave no way to remove only one of them.
  - A trigger that fires for a disabled or sampled-out rule still counts as fired, so re-enabling a periodic rule runs no backlog. Time running backwards makes nothing due.
  - Sampling uses a specified conversion from the generator's output, so a seed selects the same runs with every standard library.
  - The D18 choices stand: the scheduler is not thread-safe, and has `unschedule`.
  - Library candidate 9, running a disabled rule on demand, needs no API. An on-demand rule is enabled and left unscheduled, and the application calls `registry::run` for it. The warehouse example moves its periodic checks to `scheduler::poll`, so reconciliation stops toggling its rule.
- **Adopted.**
  - **Scheduler model harness (§26.2).** A plain reference model of the scheduler runs over a real registry. Seeded random sequences of scheduling calls, `signal`, `tick`, `poll` with a fake time, enable, disable and remove are applied to both, and every returned result list is compared. The seed is printed on failure.
  - **Benchmarks (§26.7)** for `signal`, `tick` and `poll` over 10 and 10,000 schedules, to check that the linear scan allowed by §13 is enough.
  - **Allocation test (§26.7).** A `tick` or `poll` with nothing due allocates nothing.
  - **Concurrency test.** Under TSan, one thread drives the scheduler while others disable, enable and remove its rules and run them directly. Removed rules' schedules are dropped and nothing races.
  - **Carried over from D20:** the MUST audit, the §26.8 API review of the scheduler, a coverage re-measure and benchmarks at milestone exit, and planted-bug checks of each stage's tests. The consumer check, clang-tidy and the gate extend to the scheduler target.
- **Not adopted.** A libFuzzer harness (§26.5). The model harness's random sequences cover the same operations, and fuzzing would need its own build and a stored corpus.
- **M3 exit review (2026-11-27).**
  - **MUST audit.** The MUSTs that apply to M3 map to tests, build checks or review:
    - "The registry MUST NOT require a scheduler" (§8): core builds and tests without the scheduler target.
    - Rules not triggering the whole registry (§12.3): the trigger and poll tests check that only scheduled, due rules run.
    - The disabled-rule cost (§19): reviewed in the batch helper, where a disabled rule costs one flag check. The tests check that a disabled rule is not evaluated and makes no sampling draw, and that a batch with nothing due allocates nothing.
    - `-fno-exceptions` and TSan (§20): the scheduler builds and passes in every preset, and its concurrency test runs under TSan.
    - "The registry MUST outlive the scheduler" (§13) is a precondition. The header now states it.
  - **API review (§26.8)** of `scheduler`:
    - The single-argument constructor is `explicit`, and a `const registry&` is rejected. Copying and moving are deleted.
    - `signal`, `tick` and `poll` are not `[[nodiscard]]`, like `run_all`, because their results are recorded anyway. The scheduling calls return `expected<void>`, which warns when discarded.
    - No function is `noexcept`, since every one may allocate or lock.
    - The registry's public API is unchanged. The scheduler uses private members through `friend`.
    - The §25 extensions stay open. An executor overload can be added next to the batch functions. Scheduler-computed staleness can use the period and last run the scheduler already keeps.
    - The scheduler's private record types are in its public header, as the registry's entry type is in its own.
    - Nothing changed apart from the precondition comment.
  - **Coverage**, llvm-cov:
    - Scheduler, over its own suite: 100% of lines and branches.
    - Core, over the core and scheduler suites together: 97.9% of lines and 96.8% of branches, against 97.8% and 96.7% at M2. The missed lines are unchanged. The scheduler suite is needed for the core figure, because only it reaches the registry's scheduler helpers.
  - **Benchmarks**, clang-18 release under WSL2, medians of 5 runs:

    | Case | 10 schedules | 10,000 schedules |
    |---|---|---|
    | `signal`, all due, per rule | 107 | 235 |
    | `tick`, all due, per rule | 102 | 243 |
    | `poll`, all due, per rule | 100 | 233 |
    | `signal`, none due, per schedule | 6.3 | 6.6 |
    | `tick`, none due, per schedule | 1.1 | 3.4 |
    | `poll`, none due, per schedule | 0.8 | 3.8 |

    A batch costs about what `run_all` does per rule, and an idle schedule costs a few nanoseconds to skip, so the linear scan allowed by §13 is enough and no index is needed.

    Core costs the same as at M2. Measured alternately with a build of the M2 commit, `run_all` at 10,000 rules has a median of 200 ns against M2's 207 ns. The first §19 target, at most 180 ns, was missed by both builds in this session, as at M2's exit. That makes it environmental for now, but the margin has gone in two sessions running, so the target should be looked at again when M5's performance work starts.

### D22 — M4 scope and quality-assurance measures

*Decided 2026-11-27 (§26.10, "M4" row).*

- **Scope.**
  - Removing an observer waits for whole passes (§16). The observer list is captured in step 9's existing locked section, and the pass ends in step 11's, so notifying observers takes no extra lock. The alternative was a per-observer in-flight count, which would let a removal skip observers not yet reached, but at the cost of two atomic operations per observer per result and a harder protocol to verify.
  - `on_observer_error` also receives the result, so the hook can say which rule the observer failed on (§11.2).
  - `observer_registration::release()` returns nothing. A released observer stays registered until the registry is destroyed. There is no observer ID and no `remove_observer`.
  - Library candidate 3, logging only changes of outcome, needs no library helper. The warehouse example's monitor becomes an observer that does it. "Common observers" helpers remain a §25 extension built on the public API.
- **Adopted.**
  - **Observers in the model-based harness (§26.2).** Observers are added, removed and released, some of them throwing. Every recorded result must reach exactly the observers live when it was recorded, in registration order, and `observer_error_count()` must match the model.
  - **Concurrency and stress tests (§26.3)** under TSan: observer registrations created and destroyed while other threads run rules, removal waiting for passes on other threads, and an observer removing itself.
  - **Allocation tests (§26.7).** With no observers, a run allocates no more than before. With observers registered, notifying them allocates nothing.
  - **Benchmarks** for `run` with 0, 1 and 10 observers.
  - **Carried over from D21:** the MUST audit, the §26.8 API review of the M4 additions, a coverage re-measure and benchmarks at milestone exit, and planted-bug checks of each stage's tests.
- **Not adopted.** Forced-interleaving hooks (§26.3), which D17 deferred to M4. The removal orderings are reached instead by checks and observers that block on flags, as in the M0 to M3 tests, together with TSan and the stress tests. The ordering D17 left to review still is: the in-flight count is incremented in the same locked section as step 2.
- **M4 exit review (2026-11-27).**
  - **MUST audit.** The MUSTs that apply to M4 map to tests, build checks or review:
    - No lock is held while an observer runs (§12.1, §17.1). Tests have observers call `snapshot`, `history`, `run`, `remove` and `add_observer`.
    - The registry MUST outlive every `observer_registration` (§17.3). Observer registrations count towards the live handles that the registry's destructor asserts on in debug builds, which is reviewed rather than tested, as for `registration`.
    - "Observer code MUST be safe" for concurrent calls (§16) is a requirement on users. The warehouse example's observer takes a mutex.
    - §20 tests 14, 15, 21 and 23 (mutation from observers, observer exceptions, re-running the triggering rule, and `observer_registration` destruction and `release`) are covered by the observer, observer-error and concurrency tests.
    - `-fno-exceptions`: everything builds and passes, and the observer error count stays 0.
  - **Orderings guarded by review.** Two orderings can't be forced without the hooks left out above:
    - The step 2 ordering from D17.
    - When a pass is the last holder of a replaced observer list, step 11 releases it after unlocking, then relocks to notify `idle_`. Without the relock, a waiting removal can miss its wakeup. The tests pass almost every time without it, so it is checked by review.
  - **API review (§26.8)** of `observer`, `observer_registration`, `add_observer`, `observer_error_count` and `on_observer_error`:
    - `observer_registration` is `[[nodiscard]]` (with a diagnostics test), move-only with `noexcept` moves, not default-constructible, and `release()` is `noexcept`.
    - `add_observer` and `observer_error_count` are `[[nodiscard]]`, and the count is `const noexcept`.
    - `on_observer_error` is the last member of `registry_options`, so existing designated initialisers stay valid.
    - The private `remove_observer` is `noexcept` but allocates the new list, so running out of memory there terminates, as it already does in rule removal.
    - The §25 extensions stay open: observer helpers are plain observers, and concurrent observer calls were already allowed.
    - No public change came out of the review. Internally, the pass marks lost an owner field, because an observer entry belongs to one registry's lists. A test checks that removing another registry's observer from inside a pass still waits.
  - **Coverage**, llvm-cov, core over the core and scheduler suites together: 97.9% of lines and 96.4% of branches, against 97.9% and 96.8% at M3. The new gaps are two guards in observer removal that a live `observer_registration` can't reach. The scheduler stays at 100%.
  - **Benchmarks**, clang-18 release under WSL2, medians of 12 runs alternating with a build of the M3 commit:

    | Case | M3, ns | M4, ns |
    |---|---|---|
    | `run`, trivial check | 76 | 76 |
    | `run`, trivial check, 1 observer | | 79 |
    | `run`, trivial check, 10 observers | | 98 |
    | `run_all`, 10 rules, per rule | 94 | 93 |
    | `run_all`, 10,000 rules, per rule | 179 | 194 |

    An observer costs about 2 ns per call, and a run with none costs the same as before. At 10,000 rules M4's median is 8% higher, but the ranges overlap almost entirely (165 to 209 ns against 168 to 231 ns). With no observers, the only work M4 adds per rule is copying and moving an empty `shared_ptr`. The first §19 target, at most 180 ns, was met by the M3 build and missed by M4 in this session, so it remains the item to look at when M5's performance work starts.

### D23 — M5 opening: performance work and macros

*Decided 2026-11-27 (§26.10, "M5" row). M5 opens with these two items. Its other items (JSON output, observer integration examples, packaging and its smoke tests, user documentation, repository files and the libc++ job) are decided when their stages start.*

- **Performance (§19, §26.7).**
  - **Measured at opening**, clang-18 release under WSL2, eight single runs of the M4 tree: `run` of a trivial check took 75 to 82 ns. `run_all` at 10,000 rules took 178 to 230 ns per rule, so a single run can meet or miss the first §19 target. With history off, the same batch takes about 85 ns. That makes copying results into out-of-cache history slots about 115 ns of the 10,000-rule figure. Uncontended locking is about 16% of the profile.
  - **Prototyped, not adopted.**
    - Storing history as a slimmer internal record: `run_all` at 10,000 rules fell to about 167 ns, and `history()` reads became about 40% slower.
    - Doing step 11's work inside step 9's locked section when no observers are registered: about 4 ns per run, at the cost of a second exit path that only review can check.
  - **Adopted.** Each benchmark case is timed 9 times and reports its median, with the minimum and maximum. The target is judged on the median. There is no library change, and the target stays at 180 ns.
  - **Stage 1 result (2026-11-27).** Eight runs of the core benchmark, alternating the working tree with a build of the M4 commit (ddc66c8). Both builds have the same library and the new benchmark:

    | Case | Medians over the 8 runs, ns |
    |---|---|
    | `run`, trivial check | 75.8 to 78.6 |
    | `run_all`, 10,000 rules, per rule | 184 to 228 |

    The median removes outliers within a run; one run's slowest sample was 367 ns. But the 10,000-rule median still moves by about 20% between runs, so most of the variation is between processes, not between samples. The target was missed in all 8 runs. `run` and the other cases that fit in cache are stable to within 4%.
  - **The miss is accepted (2026-11-27).** The first §19 target stays at 180 ns and is recorded as missed in this environment. The 10,000-rule case holds about 92 MB of history, so under WSL2 it measures memory placement as much as the library, and the change that would meet it, a slimmer history record, costs `history()` reads more than the target is worth. The benchmark still prints the verdict and exits non-zero on a miss. The case is re-measured at M5 exit and on the M6 Windows machines.
- **Macros: none.**
  - The spec allows `WATCHTOWER_`-prefixed macros (§11.1, §26.8). But LOCKED-4 rules out the usual registration macros, and C++20 already covers source locations and deferred evaluation. What remains is stringifying an expression or a name.
  - In the warehouse example, messages are written for people, and context keys mostly differ from the expressions that produce the values, so stringified text would read worse. A macro that returns a failing verdict also hides a `return`.
  - The verbosity the example does have is `std::to_string` on every context value, and `add(...).value()` in member initialisers. The first is handled without a macro in stage 2 (library candidate 6). The second goes into the quick-start guidance (candidate 7).
- **Context values from numbers (stage 2, library candidate 6).** `context_value` stops being an alias for `std::string` and becomes a class that holds text and converts implicitly from strings, `bool`, integers and floating-point values (§10.2). The other option was a factory function returning the pair. It would have been purely additive but saved only a few characters per entry. The class changes a public type, but only for code that used a value directly as a `std::string`, which §10.2 already said not to do. One of the repository's own tests did, and now calls `to_string`. It also moves context towards §25's typed values, because the constructors are already the ones typed values would need.
- **Stage 2 API review (§26.8), 2026-11-27.**
  - `to_string` is `[[nodiscard]]`. The constructors that copy or format text can allocate, so they aren't `noexcept`. The default constructor and `operator==` are implicitly `noexcept`.
  - Misuse is caught at compile time, and tests cover it: character types, pointers other than `const char*`, `nullptr`, and enumerations don't convert. A null `const char*` that isn't the literal `nullptr` is a precondition violation, as it is for `std::string`.
  - `context_number` is a new public name. It follows §11.1 and is named in §10.2, so users can constrain their own helpers with it.
  - `sizeof(context_value)` equals `sizeof(std::string)`, so `result` is unchanged. `verdict.h` now includes `<charconv>`.
  - §25 stays open. Typed storage can replace the text behind the same constructors and `to_string`.
  - The warehouse example drops all 17 `std::to_string` calls, and its output and exit status are unchanged.
- **Packaging (stage 3, §22, §26.9).** Install rules and a package config file for `find_package(watchtower)`, with both targets in one export set and no components. The package is versioned `SameMinorVersion` until 1.0, since a minor version may break the API before then, and `SameMajorVersion` after. Shared builds carry no `SOVERSION` before 1.0 (D12). `WATCHTOWER_INSTALL` defaults to on only for the top-level project.
  - **Adopted: packaging smoke tests (§26.9)** in the gate. `test/package/smoke.sh` builds a consumer project that links only `watchtower::scheduler`:
    - against static and shared installs
    - and through `FetchContent`
  - **What the smoke tests check:**
    - no installed text file names the source tree
    - requests for 0.0 and 0.2 both reject 0.1
    - a `FetchContent` build skips Watchtower's tests, examples and benchmarks
  - **Planted-bug checks of the smoke tests:** each of these was caught when planted in a reference build:
    - same-major compatibility
    - a missing namespace or export name
    - core linked privately to the scheduler
    - tests on by default
    - a missing version file
  - **Done (2026-11-27).** The smoke tests pass in the gate in about 22 s, and every other gate step is unchanged. Each target's headers are now a `FILE_SET HEADERS`, which also supplies its include path in the build tree.
- **JSON output (stage 4, §15).**
  - **The writer.** It is written by hand, with no dependency. A JSON library would make every consumer of `watchtower::json` provide it, and the package config would need `find_dependency`.
  - **Two functions.** `json::report` mirrors the text reporter. `json::line` serves observers that log JSON Lines.
  - **Rule status separate.** Rule status goes in its own `rules` array rather than being merged into each result as the text reporter does. Nothing is lost, and consumers join on `name`.
  - **Absent fields.** Optional members are left out rather than written as `null`, as the text reporter does.
  - **Invalid UTF-8** is replaced byte by byte, so the output is always valid.
  - **Adopted for testing:**
    - exact-output tests of every field and encoding rule
    - a seeded test that puts random bytes in every string field and parses the output
    - a parse of real registry output
    - a consumer-header check as C++20 and C++23
    - `watchtower::json` in the packaging smoke tests and in clang-tidy
  - **nlohmann-json is a test-only dependency** for parsing. It rejects invalid UTF-8 as well as invalid JSON, so the random-bytes test also proves the encoding.
  - **Planted-bug checks.** Each of these was caught in a reference build:
    - control characters written raw
    - an unescaped backslash
    - invalid UTF-8 passed through
    - surrogates accepted
    - a missing comma in context
    - a cast instead of a floor for times before 1970
    - `last_outcome` written as `null`
  - **API review (§26.8)** of `json::report` and `json::line`. Both are `[[nodiscard]]`, take their input by `const` span or reference, and are not `noexcept`, since both allocate. `report` has the text reporter's signature in its own namespace. A future `degraded` outcome (§25) would reach the output through `to_string`, needing no writer change. Nothing changed.
  - **Done (2026-11-27).** Every gate step passes, and the 16 JSON test cases make 3,015 assertions.
- **Integration examples and the user guide (stage 5, §8, §21).**
  - **Not targets.** §8 planned each integration as a separate target. An OpenTelemetry, Prometheus or gRPC target would put that library in vcpkg and in every gate preset, for an observer of about ten lines that calls the other library's API. Integrations are instead:
    - two observers in `examples/integrations/`, using only the standard library, built and tested in the gate
    - snippets in the user guide for metrics (prometheus-cpp, with a note for OpenTelemetry) and gRPC health, which are not compiled
  - **The observers.**
    - `json_lines(std::ostream&)` writes `json::line` and a newline for each result. It formats outside its lock and writes under a mutex shared by the observer's copies.
    - `after_consecutive_failures(n, notify)` calls `notify` once when a rule's run of consecutive non-pass results reaches `n`, and again only after a pass. It counts per `rule_id` itself, because `snapshot()` on every result would copy every rule's status. Its count can therefore differ from `failure_streak` after `clear`. It calls `notify` with no lock held.
  - **On-change notification** is already the warehouse's `health_monitor` (D22), so the guide points there.
  - **The user guide** is `docs/guide.md`, covering the §21 list. It includes the registration idiom and the `value()` caveat from library candidate 7, and the scheduler thread recipe from candidate 5.
  - **Builds without exceptions.** The integration example builds in every preset, including no-exceptions. The warehouse still needs exceptions.
  - **Adopted for testing:**
    - `json_lines`: the exact output against `json::line`, nothing for unrecorded results, and whole lines when four threads run rules at once
    - `after_consecutive_failures`: the result that reaches `n`, re-arming on a pass, errors counting, a streak per rule, `n == 1`, a `notify` that runs another rule (which deadlocks if a lock is held; the test has a 60 s timeout), and exact counts with four threads
    - the example program runs as a test
  - **Planted-bug checks.** Each of these was caught in a reference build:
    - `json_lines` without its mutex (tsan) or without the newline
    - `>=` for `==` at the threshold
    - no reset on a pass
    - errors resetting the count
    - one count for all rules
    - `notify` called under the lock
    - the count's map without its mutex (tsan)
  - **Done (2026-11-27).** Every gate step passes. The integration tests and the example run in all five presets, including no-exceptions.
- **License and repository files (stage 6, §22, §26.9).**
  - **BSL-1.0.** It is permissive, and it requires the notice only in source copies, not in binaries. Watchtower is linked statically by default, so it ends up inside other people's executables. MIT would make them credit it in product documentation. Apache-2.0's patent grant isn't needed here, and costs more paperwork.
  - **SPDX headers.** Every `.cpp`, `.h`, `CMakeLists.txt`, `.cmake` and `.sh` file, and the gate script, starts with the copyright line and `SPDX-License-Identifier: BSL-1.0`. A gate step fails on any file without it. The diagnostic tests now find their `// expect:` line by pattern, so it no longer has to be the first line.
  - **Installed.** `LICENSE` is installed to `share/doc/watchtower`, and the smoke tests check it. `vcpkg.json` carries `"license": "BSL-1.0"`.
  - **`SECURITY.md`** states that the project makes no claims or guarantees about security.
  - **`README.md`** covers what Watchtower is and isn't, an example with its output, the targets, how to consume it, the documentation, building and the gate, and the license.
  - **Deferred:** `CONTRIBUTING.md`, the §26.8 review checklist and `CHANGELOG.md` wait. Required CI waits for a hosted repository.
- **The libc++ job (stage 7, §26.6, carried from D17).**
  - **The preset.** `libcxx` is a Debug build with clang-18 and `-stdlib=libc++`, and it runs the whole suite in the gate. The test dependencies are header-only, so vcpkg is unchanged.
  - **`-fexperimental-library`.** libc++ 18 provides `std::jthread` and `<stop_token>` only behind this flag. Only the tests and the warehouse use them, not the library, so the flag is on the preset and nothing changes for users.
  - **Hardening.** Debug builds define `_LIBCPP_HARDENING_MODE_DEBUG` as well as `_GLIBCXX_ASSERTIONS`. Each standard library ignores the other's macro. A planted out-of-bounds `operator[]` aborts under the preset.
  - **Found.** Two tests built a wall-clock time by adding a steady-clock duration to `system_clock::time_point{}`. libstdc++'s `system_clock::duration` is nanoseconds, but libc++'s is microseconds, so the sum had a different type and didn't compile. Both now `duration_cast` to `system_clock::duration`. The library itself compiled unchanged.
  - **Floating-point `std::to_chars`**, which `context_value` uses, works on libc++ 18, and its tests pass.
- **M5 exit review (2026-11-28).**
  - **MUST audit.** The MUSTs that apply to M5 map to tests, build checks or review:
    - Machine-readable output MUST use a stable, versioned schema (§15). Every JSON output starts with `"schema_version":1`, exact-output tests fix every member and its order, and §15 states when the version changes.
    - Core depends only on the standard library (LOCKED-3), and by D23 so does every target. The package config has no `find_dependency`, and the smoke tests build a consumer against it with nothing else installed. The test-only dependencies sit behind vcpkg's `tests` feature.
    - The library MUST build and pass its tests under `-fno-exceptions` (§11.3). The no-exceptions preset now also covers `watchtower::json` and the integration example.
    - Documentation and examples MUST construct `rule` with designated initialisers (§9). The guide, the README and both examples do, by review.
    - Code that switches on `outcome` MUST handle unknown values (§10.1). The JSON writer goes through `to_string`, and a test writes an unknown value as `"unknown"`. The integration tests' `switch` has a `default:`.
    - Observer code MUST be safe for concurrent calls (§16). Both integration observers lock, and their four-thread tests run under TSan.
    - §25's extensions stay open (§25): `context_value` is a class, so typed values remain addable, a new JSON member keeps the schema version, and a `degraded` outcome reaches JSON through `to_string`.
    - The §20 CI MUSTs (ASan and UBSan, TSan, `-fno-exceptions`) are unchanged in the gate, which now also runs the `libcxx` preset and the license-header check.
  - **API review (§26.8).** `json.h`, in stage 4. The integration observers are examples, not public API. `context_value` was reviewed in stage 2.
  - **Coverage**, llvm-cov, core over the core and scheduler suites together: 98.2% of lines and 96.9% of branches, against 97.9% and 96.4% at M4. The rise comes from the `context_value` tests. The remaining gaps are `bad_expected_access` paths in `expected`'s other `value()` overloads, one `to_string` case, and the generation-wraparound guard in `registry.cpp`. `json.cpp` and the scheduler are at 100% of lines and branches over their own suites.
  - **Benchmarks**, clang-18 release under WSL2, medians of 8 runs alternating with a build of the M4 commit (ddc66c8). Both builds use the current benchmark sources:

    | Case | M0, ns | M4, ns | M5, ns |
    |---|---|---|---|
    | `run`, trivial check | 66 | 77 | 80 |
    | `run`, 4 threads on one rule | 185 | 236 | 238 |
    | `run_all`, 10 rules, per rule | 84 | 97 | 95 |
    | `run_all`, 10,000 rules, per rule | 90 | 206 | 197 |
    | `run_all`, 10,000 disabled rules, per rule | 0.7 | 0.7 | 0.7 |
    | `poll`, 10,000 due, per rule | | 229 | 229 |

    - **M4 to M5.** Every case is within the run-to-run spread, as expected: M5 changed no evaluation code. `context_value` affects only checks that build context.
    - **M0 to M5.** The M0 figures were single runs, before history (M1) existed, and the cost since is the history and aggregates M1 and M2 added. `run_all` at 10,000 rules with history off is 86 ns, against 90 at M0, and `run` with history off is 67 ns, against 66.
    - **The first §19 target**, at most 180 ns at 10,000 rules, was met in 1 of the 8 M5 runs and none of the M4 runs. It stays accepted as missed in this environment, as decided in stage 1, and is re-measured on the M6 Windows machines.
  - **Planted-bug checks** were done for each stage's tests, and are recorded with the stages above.
  - **M5 is complete.** `CONTRIBUTING.md`, the §26.8 review checklist and `CHANGELOG.md` remain deferred, and required CI waits for a hosted repository.
 the gate, a §26.8 API review of any public addition, the MUST audit, a coverage re-measure and benchmarks at milestone exit, and planted-bug checks of each stage's tests.

---

## Changes in 0.12

- Added D23, the M5 opening: benchmarks report medians, the first §19 target's miss is accepted as environmental, and the library adds no macros.
- §10.2 and §25: `context_value` is a class that converts from strings, `bool` and numbers.
- §22 and §22.1: packaging, the `cmake/` directory and the smoke tests.
- §8, §15, §22 and §22.1: the `watchtower::json` target and JSON schema version 1, and nlohmann-json as a test-only dependency.
- §8, §21, §22 and §22.1: integrations are examples in `examples/integrations/` and the user guide, `docs/guide.md`, rather than targets.
- §22, §22.1 and §26.9: the license is BSL-1.0, with SPDX headers, and the repository gains `README.md`, `LICENSE` and `SECURITY.md`.
- §22.1: the `libcxx` preset, run by the gate.
- D23: the M5 exit review. The document status is M0 to M5 implemented.

## Changes in 0.11

- Added D22, the M4 scope and quality-assurance measures, and the M4 exit review.
- §11.2: `on_observer_error` receives the result as well as the exception text.
- §16: the `observer_registration` declaration, the pass and when it is captured, observer removal, what an observer error passes to the hook, a throwing hook, the error count's lifetime, and empty observers.
- §17.3: the deadlock caveat covers observers.

## Changes in 0.10

- Added D21, the M3 scope and quality-assurance measures, and the M3 exit review.
- §13: what scheduling a rule again does, what a skipped run does to a period, time running backwards, the sampling draw, and calls to the scheduler from inside its own checks. The scheduler is neither copyable nor movable.

## Changes in 0.9

- Added D20, the M2 quality-assurance measures and scope, and the M2 exit review.
- §14: `clear` also resets `last_outcome`, keeps history storage, and records an evaluation that was in flight when it was called. `clear` of an unknown ID returns `unknown_rule`.

## Changes in 0.8

- §15: the text reporter API, `report(results, snapshot)`, and `to_string(outcome)` and `to_string(severity)`. The header line writes `FAIL` and `ERROR` in capitals.
- §12.2: how the library behaves when an allocation fails, including what step 9 can leave inconsistent.
- D19: the scope note now records the reporter decisions, and the M1 exit review is added, with the MUST audit, API review, coverage and benchmarks.
- D19: the model-based harness covers diagnose callbacks, and runs 50 sequences per test run, not 200.

## Changes in 0.7

- Added D19, the M1 quality-assurance measures and scope.
- §14: the `last_*` times are taken when an evaluation starts, and `snapshot()` lists rules in registration order.

## Changes in 0.6

- Injectable clocks (`steady_now`, `wall_now`) moved from M2 to M0 (§23).
- The `context` parameter of `verdict::fail` and `verdict::error` is named `ctx` (§10.2).
- Added D17, the M0 quality-assurance measures and CI, and the new files in §22.1.
- §17.3: a deferred `remove` returns immediately even when other threads also evaluate the rule. When `remove` waits, the definition is destroyed before it returns. Mutual removal by two running callbacks is a documented deadlock.
- §9: a `rule_id` is meaningful only to the registry that issued it.
- The "choices made while applying the decisions" were reviewed and accepted as D18.

## Changes in 0.5

- Folded the separate decisions document into Appendix A and deleted it. Moved this specification and the prior-art audit into `docs/`.
- Added the repository layout (§22.1) and the unit-test conventions (§20.1). doctest is now obtained through vcpkg's `tests` manifest feature.
- Header files use the `.h` extension (§11.1).

## Changes in 0.4

- Added §26, Quality assurance: a catalogue of measures that *can* be applied. Which are adopted is decided as each milestone is reached (§26.10).
- §20 and §23 now refer to it.

## Changes in 0.3

- Applied decisions D1–D14 and D16 (now Appendix A) and removed all Pending notes.
- Added LOCKED-11, standard-library naming style (§11.1). All API sketches now use `snake_case`.
- LOCKED-3 is now "standard library only". LOCKED-9 is rewritten so that Watchtower never retries.
- Replaced the OPEN table with the resolutions (§7).
- Specified these types: `rule`, `rule_id`, `verdict`, `context`, `result`, `rule_status`, `registry`, `registry_options`, `registration`, `observer_registration`, `expected`, `error`, `scheduler`.
- Removed `skipped`. `disabled` results and recursion rejections are now unrecorded.
- Dropped `errc::lifetime_conflict`: removal waits or defers, and never rejects.
- Specified the scheduler (§13) and observers (§16) in full.
- Added the full concurrency and lifetime model (§17), the build table (§22), the M6 Windows milestone (§23) and future extensions (§25).
- Removed MSVC from initial CI and added a `-fno-exceptions` build.
- Compile-checked the `verdict`/`rule` design with GCC 12.2 and Clang under `-Wall -Wextra -Werror`. This led to the rule that every member of a public aggregate has a default member initialiser (§9).

**Choices made while applying the decisions.** These are not covered explicitly by D1–D16 and should be reviewed:

- Batch runs (`run_category`, `run_all` and scheduler calls) omit disabled rules instead of returning `disabled` results.
- Recursion rejections are returned to the caller but not recorded.
- The `last_*` times use the steady clock.
- The scheduler is not thread-safe and has `unschedule`.
- The default rule severity is `error`.
- A bool-returning check converts through a `verdict` constructor constrained to exactly `bool`. This is how D1 option C is realised with a plain `std::function<verdict()>`.
