# Resume Notes

## Project Title

C++20 Exchange-Style Matching Engine and Limit Order Book

## Short Resume Bullet

Built a C++20 exchange-style matching engine with multi-symbol limit order books, price-time priority, market/limit orders, cancel/replace, IOC/FOK/GTC, pre-trade risk controls, post-only validation, market-data output, event journaling, recovery snapshots, kill-switch controls, Docker packaging, CI validation, and latency/throughput benchmarks.

## Expanded Resume Bullets

- Implemented a deterministic multi-symbol matching engine supporting price-time priority, partial fills, market/limit orders, cancel/replace, and GTC/IOC/FOK order semantics.
- Added trading-system controls including pre-trade risk limits, tick/lot validation, post-only rejection, symbol halts, participant blocks, and participant kill-switch mass cancellation.
- Built operational outputs for trade tape, execution events, top-of-book market data, append-only event journals, live book snapshots, and recovery validation.
- Added CMake builds, Docker packaging, CI validation, smoke tests, generated evidence reports, and throughput/latency benchmark reporting.

## Interview Talking Points

- Matching correctness: price-time priority and invariant tests.
- Trading realism: risk controls and participant operations before book mutation.
- Auditability: event journal and lifecycle state store.
- Recovery: live snapshot reload of open interest.
- Performance: release benchmark with p50/p95/p99 latency metrics.
- Deployment: Dockerfile and GitHub Actions CI.
