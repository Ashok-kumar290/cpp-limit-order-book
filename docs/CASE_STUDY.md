# Case Study: C++ Exchange-Style Matching Engine

## Problem

Trading systems need deterministic, low-latency order handling while preserving auditability, risk controls, market-data visibility, and recoverability. A matching engine must decide whether orders trade, rest, expire, or reject, then make that state inspectable.

## Solution

This project implements a C++20 exchange-style matching engine with per-symbol limit order books, price-time priority, lifecycle tracking, risk controls, operational controls, and reporting commands.

## Architecture

```text
CSV order flow
  -> command parser
  -> pre-trade validation and risk controls
  -> per-symbol matching engine
  -> order state store
  -> trade tape / execution events / market data / journal / snapshot
```

## Implemented Capabilities

- Limit and market orders
- Multi-symbol books
- Price-time priority
- Partial and full fills
- Cancel and cancel/replace
- GTC, IOC, and FOK time-in-force
- Self-trade prevention
- Post-only protection
- Tick-size and lot-size validation
- Symbol allowlist, symbol halt, and participant block controls
- Participant kill-switch mass cancel
- Order lifecycle state store
- Execution event stream
- Market-data top-of-book output
- Append-only event journal
- Live book snapshot and reload
- Throughput and latency benchmark report
- Unit and invariant tests
- Docker and CI validation

## Evidence Commands

```bash
scripts/validate_all.sh
./build-release/orderbook replay-events data/advanced_orders.csv
./build-release/orderbook risk-demo data/risk_orders.csv
./build-release/orderbook market-data data/advanced_orders.csv
./build-release/orderbook event-journal data/advanced_orders.csv reports/event_journal.csv
./build-release/orderbook kill-participant data/multi_symbol_orders.csv PM1 999
./build-release/orderbook bench-report 100000 3 reports/benchmark_release.csv
```

## What This Demonstrates

The project is not just a data-structure exercise. It models the operational surface around a trading venue: rejects, order state, risk controls, participant controls, event evidence, recovery snapshots, and performance measurements.
