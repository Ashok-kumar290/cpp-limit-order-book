#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT_DIR"

mkdir -p reports

: "${BUILD_DIR:=build}"
: "${RELEASE_DIR:=build-release}"
: "${BENCH_ORDERS:=100000}"
: "${BENCH_RUNS:=3}"

echo "== Configure debug =="
cmake -S . -B "$BUILD_DIR"

echo "== Build debug =="
cmake --build "$BUILD_DIR"

echo "== Test debug =="
ctest --test-dir "$BUILD_DIR" --output-on-failure

echo "== Configure release =="
cmake -S . -B "$RELEASE_DIR" -DCMAKE_BUILD_TYPE=Release

echo "== Build release =="
cmake --build "$RELEASE_DIR"

echo "== Test release =="
ctest --test-dir "$RELEASE_DIR" --output-on-failure

BIN="./$RELEASE_DIR/orderbook"

echo "== Smoke: replay =="
$BIN replay data/sample_orders.csv > reports/trade_tape.csv

echo "== Smoke: events =="
$BIN replay-events data/advanced_orders.csv > reports/execution_events.csv

echo "== Smoke: risk =="
$BIN risk-demo data/risk_orders.csv > reports/risk_events.csv

echo "== Smoke: market data =="
$BIN market-data data/advanced_orders.csv > reports/market_data.csv

echo "== Smoke: event journal =="
rm -f reports/event_journal.csv
$BIN event-journal data/advanced_orders.csv reports/event_journal.csv

echo "== Smoke: snapshot recovery =="
$BIN save-snapshot data/multi_symbol_orders.csv reports/live_snapshot.csv > reports/snapshot_save.txt
$BIN load-snapshot reports/live_snapshot.csv AAPL > reports/snapshot_load.csv

echo "== Smoke: multi-symbol summary =="
$BIN book-summary data/multi_symbol_orders.csv > reports/book_summary.csv

echo "== Smoke: participant kill switch =="
$BIN kill-participant data/multi_symbol_orders.csv PM1 999 > reports/kill_switch.csv

echo "== Smoke: benchmark report =="
$BIN bench-report "$BENCH_ORDERS" "$BENCH_RUNS" reports/benchmark_release.csv

echo "== Done =="
echo "reports/ contains generated evidence files"
