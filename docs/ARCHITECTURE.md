# Architecture

```text
CSV/order gateway -> matching engine -> per-symbol order book -> trade tape -> benchmark report
```

The first implementation target is deterministic price-time priority matching with correctness tests before performance tuning.
