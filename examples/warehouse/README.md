# Warehouse: Watchtower at M0

A small order-fulfilment service. Customers place orders, worker threads take payment and ship them, a sweep redelivers orders whose worker seems to have died, and a health monitor evaluates every invariant while the work goes on. After the shift, customer service accepts a return and the books are reconciled.

The code contains three ordinary defects of the kind these invariants exist to catch, and during the shift the payment provider slows down and then fails. Watchtower reports all of it, and each report carries enough context to find the cause.

## Layout

The service is everything except `main.cpp`, which only drives it: it plays the customers, the payment provider and customer service.

| File | Part of the service |
|---|---|
| `inventory.*` | Stock levels per SKU: receipts, reservations, shipments and returns |
| `orders.*` | The order ledger and work queue, with the statistics shown on the dashboard |
| `payments.h` | The client for the payment provider's API |
| `fulfilment.*` | Worker threads that charge and ship orders, and the redelivery sweep |
| `health_monitor.*` | Evaluates every invariant on an interval and logs each change of outcome |
| `reconciliation.*` | The end-of-day check that inventory and the order book agree |
| `report.*` | Formats results for the log |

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

`reconciliation.books_balance` spans two components and is only meaningful when nothing is moving, so it is registered disabled and enabled only while the reconciliation runs.

## What it catches

A typical run (timings and counts vary a little):

```
shift (outcome changes seen by the health monitor):
  t+ 122ms  orders.backlog_within_limit        pass -> FAIL  backlog over limit {waiting=9, limit=6}
  t+ 158ms  payments.provider_reachable        pass -> ERROR  check threw an exception (threw: connect: connection refused (payments.internal:443))
  t+ 174ms  orders.backlog_within_limit        FAIL -> pass
  t+ 174ms  orders.stats_match_ledger          pass -> FAIL  dashboard statistics drifted from the ledger {shipped_shown=34, shipped_in_ledger=30, ...}
  t+ 204ms  payments.provider_reachable        ERROR -> pass
  t+ 281ms  inventory.stock_conserved          pass -> FAIL  units appeared or vanished {sku=widget.blue, on_hand=32, reserved=15, received=60, shipped=30, returned=0}

dashboard: placed 80, shipped 52, failed 34, returned 1

reconciliation:
  FAIL     critical reconciliation.books_balance       books do not balance {reserved_in_inventory=42, units_in_open_orders=0, shipped_by_inventory=78, shipped_by_orders=72, returned_to_inventory=0, returned_by_orders=2}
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
- **Rules can be disabled and enabled at runtime.** The reconciliation rule is registered disabled and enabled only while it runs (section 9).
- **Concurrent evaluation is safe.** The health monitor calls `run_all` every 5 ms while workers change the state. Checks take the component's own lock, and Watchtower never holds its lock while a check runs (section 17.1).
- **Category runs.** Reconciliation runs only the `reconciliation` category.
- **Wall-clock timestamps.** The registry is given `std::chrono::system_clock::now`, so every result carries `started_at`.

The health monitor logs only changes of outcome, which is the job observers will do from M4, and `report` stands in for the text reporter that arrives in M1.
