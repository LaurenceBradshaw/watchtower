# Warehouse: Watchtower at M0

A small order-fulfilment service. Customers place orders, three worker threads take payment and ship them, and a monitor thread evaluates every invariant while the work goes on. The code contains three real defects of the kind these invariants exist to catch, and the shift runs into two operational problems. Watchtower reports all five, and each report carries enough context to find the cause.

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

The program exits with status 1 because critical invariants are broken. It is not built with `-fno-exceptions`, because the payment client signals failure by throwing.

## The invariants

| Rule | Severity | Owner | What it asserts |
|---|---|---|---|
| `inventory.levels_valid` | error | `inventory` | No SKU has negative stock, negative reservations, or more reserved than on hand |
| `inventory.stock_conserved` | critical | `inventory` | For every SKU, on hand plus shipped equals received |
| `payments.gateway_reachable` | error | `payment_gateway` | The gateway answers a ping. The check lets the client's exception escape |
| `orders.backlog_within_limit` | warning | `order_book` | No more than 6 orders are waiting to ship |
| `orders.counters_match_ledger` | error | `order_book` | The incrementally kept dashboard counters agree with the order ledger |
| `audit.books_balance` | critical | `main` | Reserved and shipped units agree between inventory and the order book |

`audit.books_balance` spans two components and is only meaningful when nothing is moving, so it is registered disabled and enabled for the end-of-shift reconciliation.

## What it catches

A typical run (timings and counts vary a little between runs):

```
shift (outcome changes seen by the monitor):
  t+ 122ms  orders.backlog_within_limit        pass -> FAIL  backlog over limit {waiting=8, limit=6}
  t+ 158ms  payments.gateway_reachable         pass -> ERROR  check threw an exception (threw: connect: connection refused (payments.internal:443))
  t+ 174ms  orders.backlog_within_limit        FAIL -> pass
  t+ 174ms  orders.counters_match_ledger       pass -> FAIL  dashboard counters drifted from the ledger {shipped_counter=34, shipped_in_ledger=30, ...}
  t+ 205ms  payments.gateway_reachable         ERROR -> pass
  t+ 282ms  inventory.stock_conserved          pass -> FAIL  units appeared or vanished {sku=widget.blue, on_hand=32, reserved=15, shipped=30, received=60}

reconciliation:
  FAIL     critical audit.books_balance                books do not balance {reserved_in_inventory=42, units_in_open_orders=0, shipped_by_inventory=78, shipped_by_orders=70}
```

**Defect 1: at-least-once redelivery ships orders twice.** [`order_book::requeue_stalled`](orders.cpp#L105) puts any order a worker has held for more than 25 ms back on the queue. While the gateway is slow, a charge takes 40 ms, so a second worker picks up an order the first is still processing, and both ship it. `orders.counters_match_ledger` fails mid-shift: the shipped counter is ahead of the ledger by the number of duplicate shipments. At reconciliation, `audit.books_balance` shows inventory shipping more units than the order book sold. The fix is to make completion idempotent, or to give each attempt a lease that a requeue revokes.

**Defect 2: a failed payment leaks its reservation.** When the gateway is down, the worker calls [`order_book::fail`](orders.cpp#L84), which marks the order failed but never calls `inventory::release`. Those units stay reserved for orders that will never ship. No single component looks wrong, so only the cross-component audit can see it: `reserved_in_inventory=42` against `units_in_open_orders=0`. The fix is one line in `fail`.

**Defect 3: a refund puts goods back on the shelf.** After the shift, customer service refunds order 2. [`inventory::refund`](inventory.cpp#L87) adds the units back to `on_hand` although the customer kept them. `inventory.stock_conserved`, a critical rule, fails at once and names the SKU: on hand plus shipped is now 62 against 60 received. The fix is to record a return only when goods actually come back.

**Operational: the gateway goes down.** The payment client throws, and the check lets the exception escape. Watchtower records an `error` result with the exception text, rather than crashing the monitor, and the rule recovers by itself when the gateway does.

**Operational: the backlog grows.** While payments are slow, orders arrive faster than the workers can ship them. The warning-severity backlog rule fails with the queue depth and recovers once the gateway is fast again.

## How it uses Watchtower

- **Each component owns its invariants.** The constructor registers its rules, and the `registration` members are declared last, so the rules are removed before the state they read is destroyed (spec sections 11.4 and 17.3).
- **Checks return verdicts with context.** A failure says which SKU, and which counters disagree, not only that something is wrong (section 10.2).
- **Exceptions become errors.** `payments.gateway_reachable` throws when the gateway is down and is reported, not propagated (section 12.2).
- **Severity is separate from outcome.** The backlog is a warning and conservation is critical. The exit status is decided by severity.
- **Rules can be disabled and enabled at runtime.** The audit is registered disabled and enabled when it is safe to run (section 9).
- **Concurrent evaluation is safe.** The monitor calls `run_all` every 5 ms while workers mutate the state. Checks take the component's own lock, and Watchtower never holds its lock while a check runs (section 17.1).
- **Category runs.** The reconciliation runs only the `audit` category.
- **Wall-clock timestamps.** The registry is given `std::chrono::system_clock::now`, so every result carries `started_at`.

The monitor prints a line only when a rule's outcome changes, which is the job observers will do from M4. `print` is a stand-in for the text reporter that arrives in M1.
