# Watchtower

A runtime invariant registry for C++20. Your components register named checks of the things that must always be true about their state. Your application runs those checks when it chooses: on demand, on a signal, every N ticks, on a period, or sampled. Watchtower records each result with its context, keeps history and counts, and reports them as text or JSON or passes them to your observers.

```cpp
#include <watchtower/registry.h>
#include <watchtower/text_reporter.h>

class connection_pool
{
public:
    explicit connection_pool( watchtower::registry& checks )
        : within_limit_ { checks.add( {
              .name     = "pool.within_limit",
              .category = "pool",
              .check    = [this]() -> watchtower::verdict {
                  if( open_.size() > limit_ )
                  {
                      return watchtower::verdict::fail( "over limit", { { "open", open_.size() }, { "limit", limit_ } } );
                  }
                  return watchtower::verdict::pass();
              },
          } ).value() }
    {
    }

private:
    std::vector<connection>  open_;
    std::size_t              limit_ = 64;
    watchtower::registration within_limit_; // last, so the rule is removed before what it reads
};

// elsewhere
const auto results = checks.run_category( "pool" );
std::fputs( watchtower::report( results, checks.snapshot() ).c_str(), stdout );
```

```
FAIL     error    pool.within_limit [pool] 0.001ms
    over limit {open=65, limit=64}
    failures 1, streak 1
```

## What it is, and isn't

- **Thread-safe.** Several threads may run checks at once. No lock is held while your callbacks run, and destroying a registration waits for any evaluation still running on another thread.
- **No threads of its own, no dependencies.** Every target needs only the C++ standard library. You decide when checks run.
- **Not a test framework or an assertion macro.** Checks are ordinary callables that stay in production builds, can be enabled and disabled at run time, and report rather than abort.
- **Not a metrics or monitoring system.** Observers connect it to the one you have. See the user guide for logging, Prometheus and gRPC health.

## Targets

| Target | Header | Contains |
|---|---|---|
| `watchtower::core` | `<watchtower/registry.h>`, `<watchtower/text_reporter.h>` | The registry, results, history and counts, observers, the text reporter |
| `watchtower::scheduler` | `<watchtower/scheduler.h>` | Signals, ticks, periods and sampling |
| `watchtower::json` | `<watchtower/json.h>` | JSON output with a versioned schema |

## Using it

With an installed copy:

```cmake
find_package(watchtower 1.0 REQUIRED)
target_link_libraries(app PRIVATE watchtower::core)
```

Or from source:

```cmake
include(FetchContent)
FetchContent_Declare(watchtower GIT_REPOSITORY <url> GIT_TAG <tag>)
FetchContent_MakeAvailable(watchtower)
```

It needs CMake 3.24 or later and GCC 11+ or Clang 14+ on Linux. MSVC support is planned. Releases follow SemVer: see the [changelog](CHANGELOG.md) for what each kind of release keeps compatible.

## Documentation

- [User guide](docs/guide.md): how to register, run, schedule and report on checks, threads and lifetime, and integrations.
- [Specification](docs/watchtower.md): exact behaviour, and the decision record.
- [Changelog](CHANGELOG.md): changes from 1.0.0 on, and the compatibility and deprecation promises.
- [Examples](examples/): `warehouse`, a small service with real defects for Watchtower to catch, and `integrations`, observers for JSON Lines logging and failure thresholds.

## Building and testing

The presets in `CMakePresets.json` expect clang 18 and a vcpkg checkout in `~/vcpkg`, which provides the test-only dependencies, doctest and nlohmann-json. The library itself doesn't need vcpkg. Then:

```
cmake --preset debug
cmake --build --preset debug
ctest --preset debug
```

The other presets are `asan`, `tsan`, `no-exceptions`, `gcc`, `libcxx` and `release`. `./.githooks/pre-commit` runs the whole gate: formatting, license headers, every preset, the packaging smoke tests, the ABI check and clang-tidy. To run it on each commit, enable it once with `git config core.hooksPath .githooks`.

## License

[Boost Software License 1.0](LICENSE). See also [SECURITY.md](SECURITY.md).
