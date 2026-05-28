# C++ Limit Order Book & Matching Engine

A C++20 matching engine that models exchange-style price-time priority, order cancellation/modification, trade generation, and performance benchmarking.

## Problem

Trading venues and trading systems must process orders deterministically and quickly while maintaining an accurate view of best bid/ask and market depth.

## Planned Capabilities

- limit order handling
- market order execution
- time-in-force semantics: GTC, IOC, and FOK
- self-trade prevention by participant ID
- order cancellation and cancel/replace modification
- price-time priority matching
- trade tape generation
- best bid/ask, spread, depth, and multi-symbol book summaries
- CSV order replay with explicit rejects
- pre-trade risk controls
- symbol halt and participant block controls
- participant kill-switch mass cancel
- tick-size and lot-size validation
- post-only order protection
- market-data top-of-book feed output
- order lifecycle statuses and execution reports
- append-only audit/event journal export
- live book snapshot export and recovery
- throughput and latency benchmarks
- unit tests for matching correctness
- generated invariant/property tests

## Structure

```text
include/lob/  public headers
src/          implementation and CLI
tests/        correctness tests
benchmarks/   performance tests
data/         sample and multi-symbol order flow
docs/         architecture, case study, and resume notes
scripts/      validation and report generation
reports/      generated evidence outputs
```

## Validate Everything

```bash
scripts/validate_all.sh
```

For a faster CI-style run:

```bash
BENCH_ORDERS=10000 BENCH_RUNS=2 scripts/validate_all.sh
```

The validation script builds debug and release targets, runs tests, exercises replay/risk/market-data/journal/snapshot/kill-switch flows, and writes evidence files into `reports/`.

## Docker

```bash
docker build -t cpp-limit-order-book .
docker run --rm cpp-limit-order-book book-summary data/multi_symbol_orders.csv
```

## CLI

```bash
./build/orderbook replay data/sample_orders.csv
./build/orderbook replay-events data/sample_orders.csv
./build/orderbook risk-demo data/risk_orders.csv
./build/orderbook replay-events data/advanced_orders.csv
./build/orderbook market-data data/advanced_orders.csv
./build/orderbook event-journal data/advanced_orders.csv reports/event_journal.csv
./build/orderbook audit-log data/sample_orders.csv reports/audit.csv
./build/orderbook save-snapshot data/sample_orders.csv reports/live_snapshot.csv
./build/orderbook load-snapshot reports/live_snapshot.csv AAPL
./build/orderbook order-state data/sample_orders.csv 1001
./build/orderbook snapshot data/sample_orders.csv AAPL
./build/orderbook book-summary data/multi_symbol_orders.csv
./build/orderbook kill-participant data/multi_symbol_orders.csv PM1 999
./build/orderbook depth data/sample_orders.csv AAPL 5
./build/orderbook bench 100000
./build/orderbook bench-report 100000 5 reports/benchmark.csv
```

The replay command emits a CSV trade tape and supports ADD, CANCEL, and REPLACE actions. ADD rows may include optional `tif` and `participant` columns; omitted TIF defaults to `GTC`, and omitted participant disables self-trade checks. The benchmark command reports elapsed time, orders per second, and p50/p95/p99/max per-command latency in nanoseconds. The bench-report command writes repeatable throughput and latency evidence to CSV.

The `data/multi_symbol_orders.csv` scenario covers 12 tickers: `AAPL`, `MSFT`, `GOOGL`, `AMZN`, `NVDA`, `TSLA`, `META`, `JPM`, `XOM`, `SPY`, `QQQ`, and `IWM`. Use `book-summary` to inspect all live books after replay instead of querying one ticker at a time.

## Performance Evidence

Release benchmark command:

```bash
cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release
cmake --build build-release
./build-release/orderbook bench-report 1000000 5 reports/benchmark_release.csv
```

Latest local Release benchmark:

```text
orders=1,000,000
trades=731,953
orders_per_second=931,239
latency_p50_ns=590
latency_p95_ns=2,306
latency_p99_ns=4,230
```

Benchmark results are machine-dependent and should be compared only under the same build type, hardware, and workload. Latency metrics are per-command wall-clock measurements around the submit path and include p50, p95, p99, and max nanosecond values.

## Engine Semantics

The matching engine now validates command flow before mutating state:

- rejects duplicate order IDs
- rejects cancel/replace for unknown orders
- rejects zero quantity
- rejects invalid limit and market prices
- tracks order ownership by symbol
- emits reject reason codes for bad replay commands
- blocks risk violations before book mutation

Risk demo example:

```bash
./build/orderbook risk-demo data/risk_orders.csv
```

The demo applies a restrictive risk profile with max order quantity, max order notional, max open orders per participant, max gross exposure per participant, and a symbol allowlist. Risk rejects include:

```text
SYMBOL_NOT_ALLOWED
MAX_ORDER_QUANTITY_EXCEEDED
MAX_ORDER_NOTIONAL_EXCEEDED
MAX_OPEN_ORDERS_EXCEEDED
MAX_GROSS_EXPOSURE_EXCEEDED
INVALID_TICK_SIZE
INVALID_LOT_SIZE
POST_ONLY_WOULD_CROSS
SYMBOL_HALTED
PARTICIPANT_BLOCKED
```

Operational kill-switch example:

```bash
./build/orderbook kill-participant data/multi_symbol_orders.csv PM1 999
```

This replays an order file, cancels all live orders for the participant, and prints the resulting multi-symbol book summary.

Advanced order-flow example:

```bash
./build/orderbook replay-events data/advanced_orders.csv
./build/orderbook market-data data/advanced_orders.csv
```

This demonstrates post-only protection and market-data snapshots after each command. The market-data command emits best bid, best ask, spread, depth-level counts, and live resting-order count per affected symbol.

Invalid replay example:

```bash
./build/orderbook replay data/invalid_orders.csv
```

Expected reject:

```text
line 3: add rejected: DUPLICATE_ORDER_ID
```

Time-in-force example:

```bash
./build/orderbook replay-events data/tif_orders.csv
./build/orderbook snapshot data/tif_orders.csv AAPL
```

This demonstrates IOC residual cancellation and FOK all-or-none execution.

Self-trade prevention example:

```bash
./build/orderbook replay-events data/stp_orders.csv
./build/orderbook depth data/stp_orders.csv AAPL 5
```

This demonstrates `CancelNewest` behavior: an incoming order from the same participant expires instead of trading against that participant's resting liquidity.

## Execution Reports

```bash
./build/orderbook replay-events data/sample_orders.csv
```

This emits an auditable event stream with command outcomes, FILL rows, and terminal lifecycle events. The trade-only replay is still available through `replay`.

Lifecycle statuses include:

```text
NEW, PARTIALLY_FILLED, FILLED, CANCELED, REPLACED, EXPIRED, REJECTED
```

Order-state query example:

```bash
./build/orderbook order-state data/stp_orders.csv 4001
./build/orderbook order-state data/rejected_order_state.csv 5001
```

The state store tracks original quantity, filled quantity, remaining quantity, status, participant, and timestamps after replay.

Audit/event journal export example:

```bash
./build/orderbook event-journal data/advanced_orders.csv reports/event_journal.csv
./build/orderbook audit-log data/stp_orders.csv reports/audit_stp.csv
./build/orderbook audit-log data/rejected_order_state.csv reports/audit_rejected.csv
```

The journal is append-only CSV with sequence number, command/fill/terminal event type, order state, reject reason, trade price, trade quantity, and contra order ID. `event-journal` is the explicit operational name; `audit-log` remains as a compatibility alias.

## Recovery Snapshot

```bash
./build/orderbook save-snapshot data/stp_orders.csv reports/live_snapshot.csv
./build/orderbook load-snapshot reports/live_snapshot.csv AAPL
```

The snapshot command writes only live resting orders with their remaining quantities. Loading the snapshot reconstructs a fresh book and prints the same top-of-book summary, which demonstrates restart recovery from persisted open interest. This is a state recovery snapshot, not a full historical audit replay; use `audit-log` when command history and lifecycle evidence are required.

Invariant coverage includes:

```text
best bid never crosses best ask
depth order counts equal resting order count
bid depth is strictly descending by price
ask depth is strictly ascending by price
filled quantity never exceeds original quantity
terminal order states have zero remaining quantity
order update timestamps never precede create timestamps
```
