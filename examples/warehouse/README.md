# Warehouse: Watchtower at M4

A small order-fulfilment service. Customers place orders, worker threads take payment and ship them, a sweep redelivers orders whose worker seems to have died, and a health monitor evaluates the invariants on a schedule while the work goes on. After the shift, customer service accepts a return and the books are reconciled.

The code contains three ordinary defects of the kind these invariants exist to catch, and during the shift the payment provider slows down and then fails. Watchtower reports all of it, and each report carries enough context to find the cause.

## Layout

The service is everything except `main.cpp`, which only drives it: it plays the customers, the payment provider and customer service.

| File | Part of the service |
|---|---|
| `inventory.*` | Stock levels per SKU: receipts, reservations, shipments and returns |
| `orders.*` | The order ledger and work queue, with the statistics shown on the dashboard |
| `payments.h` | The client for the payment provider's API |
| `fulfilment.*` | Worker threads that charge and ship orders, and the redelivery sweep |
| `health_monitor.*` | Puts the inventory, payments and orders invariants on a `watchtower::scheduler` period and polls it, and an observer logs each change of outcome |
| `reconciliation.*` | The end-of-day check that inventory and the order book agree |

## Running it

From the repository root, with any of the presets that build tests:

```
cmake --build --preset debug
./build/debug/bin/warehouse
```

It also builds as a standalone project, which pulls Watchtower in from the repository root:

```
cmake -S examples/warehouse -B /tmp/warehouse -G Ninja
cmake --build /tmp/warehouse && /tmp/warehouse/warehouse
```

The program exits with status 1 because critical invariants are broken. It is not built with `-fno-exceptions`, because the payment API reports failures by throwing.

## The invariants

| Rule | Severity | Owner | What it asserts |
|---|---|---|---|
| `inventory.levels_valid` | error | `inventory` | No SKU has negative stock, negative reservations, or more reserved than on hand |
| `inventory.stock_conserved` | critical | `inventory` | For every SKU, on hand plus shipped equals received plus returned |
| `payments.provider_reachable` | error | `payment_client` | The provider answers a ping. The check lets the API's exception escape |
| `orders.backlog_within_limit` | warning | `order_book` | No more than 6 orders are waiting to ship |
| `orders.stats_match_ledger` | error | `order_book` | The dashboard statistics, kept incrementally, agree with the order ledger |
| `reconciliation.books_balance` | critical | `reconciliation` | Reserved, shipped and returned units agree between inventory and the order book |

`reconciliation.books_balance` spans two components and is only meaningful when nothing is moving, so the health monitor never schedules it. It runs only when the reconciliation calls `registry::run` for it.

## What it catches

A typical run (timings and counts vary a little):

```
shift (outcome changes seen by the health monitor):
t+122ms, pass -> fail:
FAIL     warning  orders.backlog_within_limit [orders] 0.002ms 2026-11-27T01:28:38.135Z
    backlog over limit {waiting=9, limit=6}
    failures 1, streak 1
t+158ms, pass -> error:
ERROR    error    payments.provider_reachable [payments] 0.082ms 2026-11-27T01:28:38.170Z
    check threw an exception
    failures 1, streak 1
    threw: connect: connection refused (payments.internal:443)
t+173ms, fail -> pass:
pass     warning  orders.backlog_within_limit [orders] 0.000ms 2026-11-27T01:28:38.186Z
    failures 10, streak 0
t+173ms, pass -> fail:
FAIL     error    orders.stats_match_ledger [orders] 0.007ms 2026-11-27T01:28:38.186Z
    dashboard statistics drifted from the ledger {shipped_shown=34, shipped_in_ledger=30, failed_shown=27, failed_in_ledger=27}
    failures 1, streak 1
t+204ms, error -> pass:
pass     error    payments.provider_reachable [payments] 0.000ms 2026-11-27T01:28:38.217Z
    failures 9, streak 0
t+281ms, pass -> fail:
FAIL     critical inventory.stock_conserved [inventory] 0.003ms 2026-11-27T01:28:38.293Z
    units appeared or vanished {sku=widget.blue, on_hand=32, reserved=15, received=60, shipped=30, returned=0}
    failures 1, streak 1

dashboard: placed 80, shipped 52, failed 34, returned 1

reconciliation:
FAIL     critical reconciliation.books_balance [reconciliation] 0.006ms 2026-11-27T01:28:38.314Z
    books do not balance {reserved_in_inventory=42, units_in_open_orders=0, shipped_by_inventory=78, shipped_by_orders=72, returned_to_inventory=0, returned_by_orders=2}
    failures 1, streak 1
```

The dashboard is visibly wrong: more orders shipped or failed than were placed. Nothing else in the service would have said so.

**Defect 1: redelivery ships orders twice.** [`order_book::redeliver_stalled`](orders.cpp#L110) gives an order to another worker once its worker has held it past the 25 ms visibility timeout. While the provider is slow, a charge takes 40 ms, so a second worker picks up an order the first is still processing, and [`order_book::complete`](orders.cpp#L72) ships it again. `orders.stats_match_ledger` fails mid-shift, because the shipped statistic counts each duplicate. Reconciliation then shows inventory shipping more units than the order book sold. The fix is to make completion idempotent, or to give each attempt a lease that redelivery revokes.

**Defect 2: a failed payment leaks its reservation.** When the provider is down, the worker calls [`order_book::fail`](orders.cpp#L85), which marks the order failed but never releases the stock reserved for it. No single component looks wrong, so only reconciliation sees it: `reserved_in_inventory=42` against `units_in_open_orders=0`. Those 42 units can no longer be sold, which is also why some later orders were turned away as out of stock. The fix is one call to `inventory::release` in `fail`.

**Defect 3: a return is put on the shelf but not booked.** [`inventory::restock`](inventory.cpp#L88) adds the returned units to `on_hand` but never records them as returned. `inventory.stock_conserved`, a critical rule, fails as soon as the return is accepted and names the SKU: on hand plus shipped is 62, against 60 received and 0 returned. Reconciliation agrees, with `returned_to_inventory=0` against `returned_by_orders=2`.

**Operational: the provider goes down.** The payment API throws, and the check lets the exception escape. Watchtower records an `error` result with the exception text rather than letting the monitor crash, and the rule recovers by itself when the provider does.

**Operational: the backlog grows.** While payments are slow, orders arrive faster than the workers can ship them. The warning-severity backlog rule fails with the queue depth, and recovers once payments are fast again.

## How it uses Watchtower

- **Each component owns its invariants.** The constructor registers its rules, and the `registration` members are declared last, so the rules are removed before the state they read is destroyed (spec sections 11.4 and 17.3).
- **Checks return verdicts with context.** A failure says which SKU, and which numbers disagree, not only that something is wrong (section 10.2).
- **Exceptions become errors.** `payments.provider_reachable` throws when the provider is down, and is reported, not propagated (section 12.2).
- **Severity is separate from outcome.** The backlog is a warning, and conservation is critical. The exit status is decided by severity.
- **Scheduled and on-demand rules.** The health monitor gives each monitored rule a period with `scheduler::every` and calls `scheduler::poll` in its loop (section 13). The reconciliation rule is left unscheduled and run on demand, so it never needs to be disabled and re-enabled (D21).
- **Concurrent evaluation is safe.** The health monitor's rules run every 5 ms while workers change the state. The scheduler is used only from the monitor's thread, since it is not thread-safe. Checks take the component's own lock, and Watchtower never holds its lock while a check runs (section 17.1).
- **Category runs.** The end-of-shift report runs the monitored categories, leaving reconciliation to report on its own.
- **Wall-clock timestamps.** The registry is given `std::chrono::system_clock::now`, so every result carries `started_at`.
- **The text reporter.** Every log line comes from `watchtower::report`, given the results and a `snapshot()`, so each result shows its failure count and streak (section 15).
- **Observers.** The health monitor's thread only polls the scheduler. An observer registered with `add_observer` receives every recorded result, on whichever thread recorded it, and logs the changes of outcome, so it guards its map with a mutex (section 16). Its `observer_registration` is the monitor's last member, so the observer is removed, after any pass still running it, before the state it uses is destroyed.
