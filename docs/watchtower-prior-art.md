# Watchtower — Prior-Art Audit

**Companion to:** [watchtower.md](watchtower.md) §24 and [Appendix A](watchtower.md#appendix-a--decision-record) (D15)  
**Date:** 2026-11-25  
**Question:** Does any existing project already provide Watchtower's model? That model is: a dependency-free C++ registry of named application-level invariants, with runtime controls, caller-driven scheduling (manual, phase/event, tick, periodic, sampled), structured results, history, and observers. If nothing does, what should Watchtower borrow from the nearest neighbours?

---

## 1. Method

- **Web search** across six families: service health-check frameworks, C++ diagnostics inside larger frameworks, C++ contracts and assertions, domain-specific consistency verifiers, runtime-verification tools, and telemetry libraries. Targeted searches looked for C++ registry-style libraries on GitHub, vcpkg and Conan.
- **Source inspection.** Four projects were shallow-cloned at HEAD on 2026-11-25, read, then deleted:
  - `ros/diagnostics`: the `diagnostic_updater` headers and `src/diagnostic_updater.cpp`.
  - `dropwizard/metrics`: the `metrics-healthchecks` module.
  - `dotnet/aspnetcore`: `src/HealthChecks`.
  - `alexliesenfeld/health` (Go).

  Claims below marked **[src]** were confirmed in that source. Unmarked claims come from documentation found by search (§9).
- **Evaluation criteria.** These come from the spec's goals (§3):

| # | Criterion |
|---|---|
| C1 | Central registry of **named** checks, discoverable at runtime |
| C2 | Runtime **enable/disable** and grouping (category/tag) |
| C3 | **Caller-driven** execution, with no mandatory library threads (LOCKED-10) |
| C4 | Triggers beyond "on request": **phase/event, tick, periodic, sampled** |
| C5 | **Structured result**: pass/fail/error distinguished, message, key/value context, exception info |
| C6 | **Severity independent of outcome** |
| C7 | **Timing** per evaluation, with an injectable clock |
| C8 | **History and aggregates**: counts, streaks, last-pass/last-fail |
| C9 | **Lazy diagnostics**: an expensive description only on failure |
| C10 | **Observers/actions**, decoupled from evaluation |
| C11 | **Native C++**, no framework or middleware dependency |
| C12 | Documented **re-entrancy, lifetime and locking** semantics |

---

## 2. Service health-check frameworks (non-C++)

These are the nearest *conceptual* matches. They answer "is this service OK?" for a load balancer or orchestrator, whereas Watchtower answers "do my in-process invariants hold?". They are nonetheless the best API models.

### 2.1 .NET — `Microsoft.Extensions.Diagnostics.HealthChecks`

- **Model.** Checks implement `IHealthCheck.CheckHealthAsync` and are registered by name with `AddCheck`. **[src]** `HealthCheckRegistration` carries:
  - `Name`
  - `Tags` (`ISet<string>`)
  - `FailureStatus`: the status reported when the check throws
  - `Timeout`
  - per-registration `Delay` and `Period`
- **Result.** **[src]** `HealthCheckResult` carries a `Status`, `Description`, `Exception` and a `Data` dictionary. The status values are `Unhealthy = 0`, `Degraded = 1` and `Healthy = 2`. Factory helpers are `Healthy()`, `Degraded()` and `Unhealthy()`.
- **Execution.** **[src]** `DefaultHealthCheckService.CheckHealthAsync(predicate)` filters registrations, then starts **every check in parallel** with `Task.Run`. Each check is timed with a stopwatch. Exceptions are caught and converted to `FailureStatus`. A per-check timeout cancels via `CancellationTokenSource.CancelAfter`.
- **Scheduling.** **[src]** `HealthCheckPublisherHostedService` runs checks on **background timers**, grouped by `(Delay, Period)`, and pushes reports to `IHealthCheckPublisher`s. Per-registration `Delay`/`Period` override the global `HealthCheckPublisherOptions` (default: 5 s delay, 30 s period).
- **Fit.** It meets C1, C2 (tags, predicate), C5, C7 and C10 (publishers). It does not meet:
  - C3: it runs on background threads.
  - C4: periodic only; no phase, tick or sampling.
  - C6: no severity; `Degraded` is folded into the status.
  - C8: no history or streaks.
  - C9 and C11.
- **Lessons.**
  - Tags combined with an arbitrary predicate is a cheap and flexible grouping model.
  - `FailureStatus` lets a registration decide how bad an exception is.
  - A per-check timeout is only possible because .NET checks are async and cancellable. A synchronous C++ callback can't be cancelled (§7.3).

### 2.2 Java — Dropwizard Metrics `metrics-healthchecks`

- **Model.** **[src]** `HealthCheckRegistry.register(name, check)` throws `IllegalArgumentException` on a duplicate name. `unregister(name)` and `getNames()` (a sorted set) are also provided.
- **Execution.**
  - **[src]** `runHealthCheck(name)` throws `NoSuchElementException` for an unknown name.
  - `runHealthChecks()`, `runHealthChecks(HealthCheckFilter)`, and overloads taking an `ExecutorService` for parallel runs all return a `SortedMap<String, Result>`.
  - **[src]** `HealthCheck.execute()` catches `Exception` and converts it to `unhealthy(e)`. It times the check with a pluggable `Clock`, and *the duration covers `check()` only*.
- **Result.** **[src]** Healthy/unhealthy, message, `Throwable`, an ordered `details` map (`LinkedHashMap`), timestamp, and duration in milliseconds. A builder offers `withDetail(key, value)`. The `Clock` is injectable "useful for unit testing".
- **Async and scheduling.** **[src]** The `@Async` annotation has `period`, `scheduleType` (`FIXED_RATE` by default, or `FIXED_DELAY`), `initialDelay`, `initialState` (default `HEALTHY`) and `healthyTtl` (default 2 × period). Async checks run on a `ScheduledExecutorService` owned by the registry (pool size 2 by default). **[src]** `HealthCheckRegistryListener` is notified on add and remove.
- **Fit.** It meets C1, C5 (without a separate error state), C7 (with an injectable clock) and C10 (lifecycle listeners only, not per-result). It does not meet:
  - C2: no enable/disable.
  - C3: async checks run on library threads.
  - C4, C6, C8, C9 and C11.
- **Lessons.**
  - Duplicate name → error, and unknown name → error, both match the spec (§9, §18).
  - An ordered details map supports D1 option ii.
  - **`healthyTtl` is a staleness concept:** a cached healthy result expires if the async check stops running. The spec has no equivalent (§7.2).
  - Timing the check only, not the surrounding machinery, matches §12.1 step 7.

### 2.3 Java — Spring Boot Actuator

- **Model.** `HealthIndicator`/`HealthContributor` beans are collected in a `HealthContributorRegistry`, which supports registering and unregistering at runtime. **Health groups** expose subsets of checks, such as liveness and readiness, at `/actuator/health/{group}`. Statuses are extensible; a `StatusAggregator` combines them, and yields `UNKNOWN` when no indicator returns a recognised status.
- **Fit.** It meets C1, C2 (groups) and C5. It does not meet C3 or C4 (it is HTTP-request-driven), C6, C7, C8, C9 or C11. It also depends on the Spring container.
- **Lesson.** Named groups that are defined separately from the checks are another grouping model. It is equivalent to tags, configured from outside.

### 2.4 Java — Eclipse MicroProfile Health

- **Model.** A `HealthCheck` bean qualified with `@Liveness`, `@Readiness` or `@Startup` maps to `/health/live`, `/health/ready` and `/health/started`. The `HealthCheckResponse` has a name, UP/DOWN, and `withData` for string, long and boolean values. Startup checks gate liveness and readiness.
- **Fit.** It meets C1 and C5 (typed data values). Everything else is out of scope for it.
- **Lesson.** Typed context values (string, long, bool) are the only notable extension over string-only context. That is evidence for D1 option iii, but nothing more than evidence.

### 2.5 Go — `alexliesenfeld/health` (and the wider Go ecosystem)

- **Model.** **[src]** `Check` has:
  - `Name`
  - a check function
  - `Timeout`
  - **`MaxContiguousFails`** and **`MaxTimeInError`**: failure is reported only after N consecutive failures or T seconds in error
  - a per-check `StatusListener` that fires on status change
  - `Interceptors`: middleware around each check call

  **[src]** `CheckState` tracks `LastSuccessAt`, `LastFailureAt` and `ContiguousFails`. A **[src]** `recover()` turns panics into failures. Checks are synchronous or **periodic** (`WithPeriodicCheck(period, initialDelay, check)`) with results cached. An aggregate `WithStatusListener` fires when the overall status changes.
- **Other Go libraries.** `heptiolabs/healthcheck`, `etf1/health-check` (liveness vs readiness), `InVisionApp/go-health` (status listeners) and `schigh/health` all use the same pattern. They confirm that the model is common outside C++.
- **Fit.** It meets C1, C5, C8 (partially: streaks and last-* times, but no history) and C10 (change-triggered listeners). It does not meet:
  - C3: periodic checks run in goroutines.
  - C2, C4 (beyond periodic), C6, C9 and C11.
- **Lessons.**
  - `ContiguousFails`, `LastSuccessAt` and `LastFailureAt` independently match spec §14 (streak, last pass time, last failure time).
  - **Threshold-before-report** (`MaxContiguousFails`) and **on-change listeners** are features users want. Both can be built as observers on top of Watchtower's streak counter, without new core concepts (§7.4).

---

## 3. C++ diagnostics inside larger frameworks

These are the closest *C++* matches. Each is welded to its host framework.

### 3.1 ROS 2 — `diagnostic_updater` (`ros/diagnostics`)

This is the closest existing C++ implementation of the registry part of the idea.

- **Model.** **[src]**
  - `DiagnosticTaskVector::add(name, TaskFunction)` registers a named task; `add(DiagnosticTask&)` and member-function overloads also exist.
  - `removeByName(name)` removes the first match.
  - Task classes are `DiagnosticTask` (abstract `run(DiagnosticStatusWrapper&)`), `GenericFunctionDiagnosticTask` and `CompositeDiagnosticTask`, which merges child summaries.
  - **[src]** Ready-made tasks are `FrequencyStatus`, `TimeStampStatus` and `Heartbeat`.
- **Result.** `diagnostic_msgs/DiagnosticStatus` has:
  - a level: `OK`, `WARN`, `ERROR` and `STALE` (staleness is assigned by the aggregator)
  - name, message, hardware ID
  - a `KeyValue` list of string pairs
- **Execution.** **[src]** `Updater` is constructed from a ROS node, with a period defaulting to 1.0 s and overridable by the `diagnostic_updater.period` parameter. Updates run on a **ROS timer**. `force_update()` runs all tasks immediately. Results are **published on the `/diagnostics` topic**. `diagnostic_aggregator` groups them through configurable analyzers and marks stale entries.
- **Notable implementation details** **[src]**:
  - `Updater::update()` takes `std::unique_lock<std::mutex> lock(lock_)` with the comment "Make sure no adds happen while we are processing here", and **holds it while every task runs**. A task that calls `add()` or `removeByName()` on the same updater deadlocks (`std::mutex` is not recursive).
  - There is **no exception handling** around `iter->run(status)`. A throwing task propagates out of the timer callback.
  - Each status starts as `level = 2` (ERROR) with message "No message was set". A task that forgets to set a status therefore reports as an error, which is a sensible fail-safe default.
- **Fit.** It meets:
  - C1: named tasks, though duplicates are allowed and removal takes the first match.
  - C5: levels and key/value pairs.
  - C10: via the topic and aggregator.

  It does not meet:
  - C2: no enable/disable or categories in the updater; grouping happens downstream in the aggregator.
  - C3: periodic on a ROS timer only.
  - C4: no phase, tick or sampling.
  - C6: level conflates severity and outcome.
  - C7, C8, C9, C11 (requires `rclcpp` and a node), and C12 (lock held across callbacks, no exception safety).
- **Lessons.**
  - Validation of spec rules: D7's "never hold the registry lock while a callback runs", §12.2's catch-all, and §18.2's "evaluation errors never escape `run`" are not hypothetical. ROS gets all three wrong.
  - The "unset result defaults to error" idea is a good fail-safe for typed `Verdict` callbacks (D1).
  - Reusable *check templates* (frequency within bounds, timestamp freshness, heartbeat) are valuable. They belong in a later optional "common rules" module.
  - `STALE` is a staleness concept again (§7.2).

### 3.2 NASA/JPL F´ (F Prime) — `Svc.Health`

- **Model.** A single `Svc.Health` component pings each monitored active component over `pingIn`/`pingOut` ports. Missing responses raise a `WARNING_HI` event and then a `FATAL`. Timeouts are counted in **rate-group ticks**.
- **Fit.** It is a liveness/responsiveness monitor, not an invariant registry. It meets C3 and C4 (tick-driven) and C10 (events/fatal handling). It does not meet C5–C9. It is bound to the F´ component model.
- **Lesson.** Tick-based (rather than time-based) schedules are standard in flight and embedded software. This validates the spec's "every N ticks" trigger and its tick definition (§5).

### 3.3 AUTOSAR Adaptive — Platform Health Management (`ara::phm`)

- **Model.** Supervised Entities report **checkpoints**. PHM performs alive, deadline and logical supervision, and drives recovery actions and watchdogs. The specification evolves frequently: R22-11 replaced "Local Supervision" with "Elementary Supervision", R24-11 removed Health Channels, and a later release introduced a `WatchdogInterface`.
- **Fit.** It monitors control flow and timing ("did checkpoint B follow checkpoint A in time?"), not state invariants. It is a standardised automotive platform service, not a library.
- **Lesson.** Safety-critical C++ separates *supervision* (detection) from *recovery actions* (response). This matches LOCKED-5. Watchtower would be complementary: a Supervised Entity could report into PHM from a Watchtower observer.

### 3.4 gRPC C++ — `HealthCheckServiceInterface`

- **Model.** `SetServingStatus(service_name, bool)` per service, or for all. The server owns a `DefaultHealthCheckService` (enabled with `EnableDefaultHealthCheckService`). Shutdown sets everything to not serving.
- **Fit.** It is a *status flag store* for an RPC protocol. It evaluates nothing and meets only C11.
- **Lesson.** This is a natural *consumer* of Watchtower results. An observer could flip gRPC serving status when a critical rule fails. Worth showing in the integration guide (§21).

---

## 4. C++ contracts and assertion facilities

These are where users go today. All of them are **inline, per-call-site checks**: no registry, no scheduling, no history. They differ from each other mainly in what happens on violation.

| Facility | What it adds over `assert` | Relevance |
|---|---|---|
| **C++26 contracts (P2900)**: `pre`, `post`, `contract_assert` | Four evaluation semantics (`ignore`, `observe`, `enforce`, `quick-enforce`), chosen in an implementation-defined way, typically per build. A replaceable violation handler. | Formalises *non-fatal observation* (`observe`) of violated conditions. **Status (Nov 2026):** the C++26 DIS ballot failed in October 2026, largely over contracts. At the November 2026 Búzios meeting the committee declined NB requests to remove contracts and plans a second ballot. GCC 16 has an implementation (`-fcontracts`). |
| **Boost.Contract** | Pre/postconditions, class invariants checked at public-function entry/exit (and at exit on throw), static and volatile invariants, `BOOST_CONTRACT_NO_INVARIANTS` to compile out | The closest to "invariants" in C++, but invariants are tied to *one class's* public calls, not cross-component state, and are not schedulable |
| **Microsoft GSL** `Expects`/`Ensures` | Named precondition/postcondition macros | Call-site only |
| **libassert** | Expression decomposition, stack traces (cpptrace), rich formatting, a custom failure handler | Best-in-class *reporting* for one failed condition |
| **Bloomberg BDE** `bsls_assert` / `bsls_review` | Build-time assertion levels (`OPT`, `DEFAULT`, `SAFE`). *Review mode*: a violated check is logged and counted (`bsls::Review::updateCount`) instead of aborting, so new checks can be rolled out safely. | Production evidence for **"observe and count, don't crash"**, i.e. Watchtower's default stance |
| **Chromium** `CHECK`/`DCHECK`, `base::NotFatalUntil` | `CHECK(cond, base::NotFatalUntil::M120)` reports via `DumpWithoutCrashing` (throttled to one report per 30 days) until a milestone, then becomes fatal. `DCHECK` is for checks too expensive for production. | Same lesson as BDE, at very large scale. Also shows that *expensive* checks get compiled out rather than sampled. |
| **Unreal Engine** `check` / `verify` / `ensure` | `ensure` reports once per session and continues; `ensureAlways` reports every time; behaviour is tuned by cvars (`core.EnsureAlwaysEnabled`, `core.EnsuresAreErrors`) | Game engines want **runtime-tunable**, non-fatal checks, and they go through a global console-variable system to get them |
| **Abseil** `CHECK`/`DCHECK` | Logging-integrated fatal checks | Call-site only |
| **Per-class `OK()` / `dbg_check()` / `check_valid()` idiom** (GNU libg++, BlueBrain rdmini, folklore) | A member function validating a whole object's representation invariant | Exactly the kind of callback users would register with Watchtower. Today it is called by hand from tests or debuggers. |

**Conclusion for this family.** Contracts and assertions answer "is this condition true *here, now*, on this call?". None of them can answer:

- "Which consistency checks exist in this process?"
- "Turn the expensive one off at runtime."
- "Run these after every frame."
- "How many times has this failed, and since when?"

The spec's non-goal of replacing them (§4) is correct. The BDE, Chromium and Unreal evidence shows strong demand for **non-fatal, observable, runtime-controllable** checking. Each of those three projects built it in-house, as part of a much larger library.

---

## 5. Domain-specific consistency verifiers

These are in-house "Watchtower rules" written for one data structure each. They are evidence that the use case is real, and they show the patterns that scheduling must support.

| System | Mechanism | Pattern it validates |
|---|---|---|
| **LLVM** `-verify-each` | Since 2020 the new pass manager runs the IR verifier as a **pass instrumentation** after every pass (`StandardInstrumentations` / `VerifyInstrumentation`). Loop and CGSCC passes verify the enclosing function/module. The verifier is skipped after the verify pass itself. | **Phase-triggered** checks ("after every update"), hooked into an existing lifecycle. Also self-exclusion, the analogue of re-entrancy rules (§12.3). |
| **MLIR** | Per-op `verifyInvariants` hooks, `mlir::verify(op)` for regions/dominance, and `PassManager::enableVerifier(bool)` to verify after each pass. It is a runtime toggle, not a constructor flag, since 2020. A 2022 fix verifies only the parent op after adaptor passes, to avoid an "explosive increase in compile time". | Runtime enable/disable, and **cost control** of expensive invariants |
| **V8** `--verify-heap` | Iterates every GC space calling `ObjectVerify()`. It is compiled in under `VERIFY_HEAP` (on in debug builds) and gated at runtime by the flag. | Two-level control (compile-time availability plus runtime enable), as D13 discusses |
| **PostgreSQL** `amcheck` | `bt_index_check(index, heapallindexed)` checks B-tree structural invariants under a light lock. `bt_index_parent_check` is stronger, with a stronger lock. `heapallindexed` adds a costly heap cross-check. `pg_amcheck` is the command-line wrapper. | **Tiered cost** (cheap vs thorough variants of one invariant), and **on-demand** operator-triggered runs in production |
| **SQLite** `PRAGMA integrity_check` / `quick_check` | Full O(N log N) check vs a faster O(N) check that skips index-content verification. An error cap (default 100). Single-table partial checks since 3.33.0. Returns `ok` or a list of problems. | Same tiering. Also a **bounded diagnostic output**, as in §14's bounded history. |
| **Linux kernel** `debugobjects`, `lockdep` | Object-lifetime state tracking and lock-order validation. Enabled by Kconfig, with a boot-parameter runtime switch (`debug_objects`). | Kernel-scale evidence for always-available, runtime-switchable consistency checking |

**Conclusion for this family.** Every mature system with complex internal state grows its own verifier, its own enable switch and its own "run it after X" hook. None of them is reusable outside its system. Two patterns appear repeatedly: **tiered cost** (quick vs thorough) and **phase-triggered verification**. The spec's phases and sampling cover these. Tiering can be expressed as two rules in different categories (e.g. `index.quick`, `index.full`), so no new concept is needed.

---

## 6. Runtime verification (RV) and telemetry

- **NASA Copilot** is a Haskell-embedded stream language that generates C99 monitors with static memory, for hard real-time systems. **R2U2** monitors temporal-logic specifications in FPGA or C/C++ (and now verified Rust), and was selected for NASA's Lunar Gateway. These check **temporal properties over signal streams**, compiled from a specification language. They are far heavier to adopt than "register a lambda", and aimed at certification contexts. They are complementary, and not competitors for application developers.
- **OpenTelemetry C++ / prometheus-cpp** provide observable instruments whose callbacks run at collection time (OTel guidance: callbacks must not block). These are *metrics*, not pass/fail evaluations, and they have no registry of named invariants. They are **sinks** for Watchtower observers: a counter per rule failure, or a gauge for the current streak.

---

## 7. Cross-cutting findings

### 7.1 Comparison matrix

✓ = meets · ◐ = partially meets · ✗ = does not meet. C1–C12 are defined in §1.

| Project | C1 | C2 | C3 | C4 | C5 | C6 | C7 | C8 | C9 | C10 | C11 | C12 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| .NET HealthChecks | ✓ | ✓ | ✗ | ◐ | ✓ | ✗ | ✓ | ✗ | ✗ | ✓ | ✗ | ◐ |
| Dropwizard healthchecks | ✓ | ◐ | ◐ | ◐ | ◐ | ✗ | ✓ | ✗ | ✗ | ◐ | ✗ | ◐ |
| Spring Actuator | ✓ | ✓ | ✗ | ✗ | ✓ | ✗ | ✗ | ✗ | ✗ | ◐ | ✗ | ◐ |
| MicroProfile Health | ✓ | ◐ | ✗ | ✗ | ✓ | ✗ | ✗ | ✗ | ✗ | ✗ | ✗ | ◐ |
| Go `alexliesenfeld/health` | ✓ | ✗ | ◐ | ◐ | ✓ | ✗ | ◐ | ◐ | ✗ | ✓ | ✗ | ◐ |
| ROS 2 `diagnostic_updater` | ◐ | ✗ | ✗ | ◐ | ✓ | ✗ | ✗ | ✗ | ✗ | ✓ | ✗ | ✗ |
| F´ `Svc.Health` | ✗ | ✗ | ✓ | ◐ | ✗ | ✗ | ✗ | ✗ | ✗ | ✓ | ✗ | ◐ |
| AUTOSAR PHM | ◐ | ✗ | ◐ | ◐ | ✗ | ✗ | ✓ | ✗ | ✗ | ✓ | ✗ | ✓ |
| gRPC C++ health | ◐ | ✗ | ✓ | ✗ | ✗ | ✗ | ✗ | ✗ | ✗ | ✗ | ◐ | ◐ |
| C++26 contracts / Boost.Contract / libassert / BDE / Chromium / Unreal | ✗ | ◐ | ✓ | ✗ | ◐ | ✗ | ✗ | ◐ | ✗ | ◐ | ✓ | ✓ |
| LLVM / MLIR / V8 / amcheck / SQLite verifiers | ✗ | ◐ | ✓ | ◐ | ◐ | ✗ | ✗ | ✗ | ✗ | ✗ | ✓ | ✓ |
| Copilot / R2U2 | ✗ | ✗ | ✓ | ✓ | ◐ | ✗ | ✗ | ✗ | ✗ | ◐ | ◐ | ✓ |

Notes on the matrix:

- **C11 for C++ framework entries.** ROS, F´ and AUTOSAR are C++ but require their framework, so they are marked ✗.
- **The contracts/assertions row.** "C2 ◐" refers to BDE levels and Unreal cvars. "C8 ◐" refers to BDE's review count.
- **Searches with no result.** Targeted searches for a standalone C++ library on GitHub, vcpkg and Conan that combines C1 with C4 and C8 found nothing. The only registry-style "invariant" project found (`gustavo-oo/invariant`) is a TypeScript CLI for repository rules, unrelated to runtime state.

### 7.2 Staleness is a concept the spec lacks

Three independent projects have it:

- ROS: the `STALE` level.
- Dropwizard: `healthyTtl`.
- Go: `MaxTimeInError`, in reverse.

A *scheduled* rule's last result becomes untrustworthy if the rule stops being run. For example, the phase signal is no longer fired after a refactor, or the rule is disabled. Watchtower records "last evaluation time" (§14), which is enough for a *reporter* to flag staleness. Whether the library itself defines staleness is a new decision (**D16**).

### 7.3 Timeouts cannot be copied from managed runtimes

.NET and Go cancel slow checks through cancellation tokens or contexts. A synchronous C++ callback cannot be pre-empted safely. Watchtower can only *measure* duration (C7) and flag rules that overran a budget after the fact. The spec's existing "max observed duration" (§14) is the right primitive. A per-rule duration *budget* that produces a warning note is a possible later addition. It is not a v1 requirement and needs no decision now.

### 7.4 Threshold and on-change notification are observer patterns

Go's `MaxContiguousFails`/`MaxTimeInError` and on-change `StatusListener`, together with Unreal's "report once per session", are all *policies on top of* the per-rule streak and last-outcome state. With D9's observer model and §14's aggregates, each is a few lines in user code or in a later "common observers" helper. They do not require core changes. This supports keeping core small (D13).

### 7.5 Evidence on open decisions

| Decision | Evidence | Effect on recommendation |
|---|---|---|
| D1 (context) | Dropwizard uses an ordered details map; ROS uses a `KeyValue` string list; MicroProfile uses typed string/long/bool | Supports the ordered string pairs recommendation; typed values remain a compatible later extension |
| D1 (unset verdict) | ROS defaults an untouched status to ERROR, "No message was set" | Adopt: a default-constructed `Verdict` should be `error`, not `pass` |
| D3 | Dropwizard catches `Exception`, .NET catches all non-cancellation exceptions, Go `recover()`s. ROS doesn't catch, and is the outlier with a crash path. | Strongly supports catch-and-convert |
| D4 (`degraded`) | Only .NET has `Degraded`; Dropwizard, Spring, MicroProfile and Go are binary; ROS uses levels that conflate severity | Supports "no `degraded`"; severity covers it |
| D6 (grouping) | .NET tags and predicates; Spring external groups; ROS aggregator prefix matching | Single category is sufficient for v1, but demand for tags and prefix matching is real. Keep D6's "can be added later without breaking". |
| D7 (locking) | ROS holds its mutex across task execution, so a task calling `add` deadlocks | Strongly supports "no lock held during callbacks" |
| D9 (observers) | Go has per-check *and* aggregate listeners, on change only; Dropwizard listeners fire on add/remove | A global per-result observer is the simplest superset. Add/remove notifications are not needed. |
| D10 (scheduling) | F´ uses ticks; LLVM/MLIR use phase hooks; .NET, Dropwizard, Go and ROS use periodic only, on library threads | No surveyed library offers all of signal, tick, periodic and sampled under caller control. This is the clearest differentiator. |
| D11 (streaks, last-* times) | Go tracks `ContiguousFails`, `LastSuccessAt` and `LastFailureAt` | Confirms §14's field choices |
| D13 (compile-time stripping) | V8 `VERIFY_HEAP`, Boost.Contract `BOOST_CONTRACT_NO_INVARIANTS`, Chromium `DCHECK`, Unreal `USE_CHECKS_IN_SHIPPING` all strip at compile time | Demand is real. D13's "documented recipe, not a macro, in v1" is still the smallest viable answer, but it should be revisited after v1 feedback. |

---

## 8. Verdict

**Proceed.** No surveyed project provides Watchtower's combination of features, and none provides it in C++ without a framework.

- **The concept is proven elsewhere.** .NET, Java and Go converged independently on named, registered checks with structured results, and each ecosystem has several such libraries. C++ has none outside ROS, F´ and AUTOSAR, each of which is welded to its own middleware.
- **The C++ examples that do exist have real defects** that the spec already avoids. ROS `diagnostic_updater` holds its lock across callbacks and lets exceptions escape. This supports the spec's emphasis on lifetime and concurrency semantics (§12, §17).
- **The "invariant" use case is pervasive but always home-grown:** LLVM, MLIR, V8, PostgreSQL, SQLite, the kernel, and the per-class `OK()` idiom. So is "observe, don't crash": C++26 `observe`, BDE review mode, Chromium `NotFatalUntil`, Unreal `ensure`. Each project rebuilt the same machinery.
- **The clear differentiators**, present in no single surveyed project:
  1. Caller-driven scheduling across phase/event, tick, period and sampling.
  2. Per-rule history and streak aggregates.
  3. Severity independent of outcome.
  4. Lazy diagnostics.
  5. A standalone, std-only C++ core.
- **Main risk.** The idea is easy to approximate with a `std::map<std::string, std::function<bool()>>` and a loop, and many teams will. Watchtower's value must come from what that loop gets wrong or omits: the items listed above, plus re-entrancy, lifetime and thread-safety guarantees. This is the spec's own §24 conclusion, now backed by evidence. Keep the core small, and make the first five minutes as easy as writing that map.

**Recommended follow-ups:**

- Add **D16 (staleness)** to the decision record (§7.2). *Done: decided as Appendix A, D16.*
- Adopt "default `Verdict` is `error`" into D1 (§7.5).
- Mention gRPC health, OpenTelemetry and AUTOSAR PHM as observer integration examples in the §21 integration guide.
- Consider a post-v1 "common rules / common observers" module: frequency, freshness, heartbeat, threshold-then-report, report-on-change.

---

## 9. Sources

**Inspected source** (cloned at HEAD on 2026-11-25, then deleted):

- [ros/diagnostics](https://github.com/ros/diagnostics): `diagnostic_updater/include/diagnostic_updater/diagnostic_updater.hpp`, `update_functions.hpp`, `src/diagnostic_updater.cpp`
- [dropwizard/metrics](https://github.com/dropwizard/metrics): `metrics-healthchecks` (`HealthCheck.java`, `HealthCheckRegistry.java`, `Async.java`, `HealthCheckRegistryListener.java`)
- [dotnet/aspnetcore](https://github.com/dotnet/aspnetcore): `src/HealthChecks` (`HealthStatus.cs`, `HealthCheckResult.cs`, `HealthCheckRegistration.cs`, `DefaultHealthCheckService.cs`, `HealthCheckPublisherHostedService.cs`)
- [alexliesenfeld/health](https://github.com/alexliesenfeld/health): `config.go`, `check.go`

**Documentation and papers:**

- .NET: [HealthCheckPublisherOptions](https://learn.microsoft.com/en-us/dotnet/api/microsoft.extensions.diagnostics.healthchecks.healthcheckpublisheroptions), [per-registration period issue #42645](https://github.com/dotnet/aspnetcore/issues/42645)
- Dropwizard: [HealthCheckRegistry Javadoc](https://www.javadoc.io/static/io.dropwizard.metrics/metrics-healthchecks/4.2.11/com/codahale/metrics/health/HealthCheckRegistry.html)
- Spring Boot: [actuate.health package](https://docs.spring.io/spring-boot/api/java/org/springframework/boot/actuate/health/package-summary.html), [health groups issue #14022](https://github.com/spring-projects/spring-boot/issues/14022)
- MicroProfile: [Health 4.0.1 spec](https://download.eclipse.org/microprofile/microprofile-health-4.0.1/microprofile-health-spec-4.0.1.html)
- Go: [alexliesenfeld/health docs](https://pkg.go.dev/github.com/alexliesenfeld/health), [heptiolabs/healthcheck](https://pkg.go.dev/github.com/heptiolabs/healthcheck), [etf1/health-check](https://pkg.go.dev/github.com/etf1/health-check), [InVisionApp/go-health status listener](https://github.com/InVisionApp/go-health/blob/v2.1.0/examples/status-listener/README.md)
- ROS: [diagnostic_updater Updater](https://docs.ros.org/en/rolling/p/diagnostic_updater/generated/classdiagnostic__updater_1_1Updater.html), [diagnostic_aggregator](https://docs.ros.org/en/jazzy/p/diagnostic_aggregator/), [diagnostic_msgs](https://docs.ros.org/en/humble/p/diagnostic_msgs/), [ROSCon 2024 "How is my robot?"](https://roscon.ros.org/2024/talks/How_is_my_robot_-_On_the_state_of_ROS_Diagnostics.pdf)
- F´: [Health checking design pattern](https://fprime.jpl.nasa.gov/latest/docs/user-manual/design-patterns/health-checking/)
- AUTOSAR: [AP SWS Platform Health Management R24-11](https://autosar.org/fileadmin/standards/R24-11/AP/AUTOSAR_AP_SWS_PlatformHealthManagement.pdf)
- gRPC: [health_check_service_interface.h](https://fuchsia.googlesource.com/third_party/grpc/+/HEAD/include/grpcpp/health_check_service_interface.h)
- Contracts: [P2900R14](https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2025/p2900r14.pdf), [P4433R0 "Do not remove Contracts from C++26"](https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2026/p4433r0.pdf), [Herb Sutter, Nov 2026 trip report](https://herbsutter.com/2026/11/21/c26-is-done-again-trip-report-november-2026-iso-c-standards-meeting-buzios-brazil/), [C++26 failed the national bodies](https://herecomesthemoon.net/2026/11/cpp26-failed-the-national-bodies/)
- Boost.Contract: [overview](https://www.boost.org/latest/libs/contract/doc/html/boost_contract/contract_programming_overview.html)
- libassert: [jeremy-rifkin/libassert](https://github.com/jeremy-rifkin/libassert)
- BDE: [bsls_review](https://bloomberg.github.io/bde-resources/doxygen/bde_api_prod/bsls__review_8h_source.html), [bsls_assert](https://bloomberg.github.io/bde-resources/doxygen/bde_api_prod/group__bsls__assert.html)
- Chromium: [checks.md style guide](https://chromium.googlesource.com/chromium/src/+/main/styleguide/c++/checks.md), [base/check.cc](https://chromium.googlesource.com/chromium/src.git/+/refs/heads/main/base/check.cc), [ChromiumOS invariants and CHECKs](https://www.chromium.org/chromium-os/developer-library/reference/cpp/cpp-invariant-checks/)
- Unreal: [Asserts in Unreal Engine](https://dev.epicgames.com/documentation/unreal-engine/asserts-in-unreal-engine)
- LLVM: [D88764 "Use PassInstrumentation for -verify-each"](https://reviews.llvm.org/D88764)
- MLIR: [verifier at run() time commit](https://lists.llvm.org/pipermail/mlir-commits/2020-November/002229.html), [op verifiers discussion](https://discourse.llvm.org/t/connecting-op-verifiers-to-analyses/3553)
- V8: [VERIFY_HEAP depends on --verify-heap](https://chromium.googlesource.com/v8/v8/+/1a4b5ed9c665f074f324974110ff982e92f6ca89)
- PostgreSQL: [amcheck](https://www.postgresql.org/docs/18/amcheck.html)
- SQLite: [PRAGMA docs](https://www.sqlite.org/pragma.html)
- Linux: [lib/debugobjects.c history](https://grok.openbmc.org/history/openbmc/linux/lib/debugobjects.c)
- Runtime verification: [Copilot 3 (NASA TM-2020-220587)](https://ntrs.nasa.gov/citations/20200003164), [R2U2 / Lunar Gateway](https://ntrs.nasa.gov/citations/20230010722)
- Telemetry: [OTEP 0072 metric observer](https://github.com/open-telemetry/oteps/blob/master/text/metrics/0072-metric-observer.md)
- Per-class invariant idiom: [GNU libg++ representation invariants](https://www.math.utah.edu/docs/info/libg++_7.html), [BlueBrain rdmini validation API](https://bluebrain.github.io/rdmini/devel/validation_api.html), [HN discussion](https://news.ycombinator.com/item?id=34211482)
- C++ contract library: [alexeiz/contract](https://github.com/alexeiz/contract)
- Unrelated registry with a similar name: [gustavo-oo/invariant](https://github.com/gustavo-oo/invariant)
