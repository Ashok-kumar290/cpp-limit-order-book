FROM ubuntu:24.04 AS build

RUN apt-get update     && apt-get install -y --no-install-recommends build-essential cmake ninja-build ca-certificates     && rm -rf /var/lib/apt/lists/*

WORKDIR /app
COPY . .

RUN cmake -S . -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release     && cmake --build build-release     && ctest --test-dir build-release --output-on-failure

FROM ubuntu:24.04 AS runtime

RUN apt-get update     && apt-get install -y --no-install-recommends ca-certificates     && rm -rf /var/lib/apt/lists/*

WORKDIR /app
COPY --from=build /app/build-release/orderbook /usr/local/bin/orderbook
COPY data ./data
COPY README.md ./README.md

ENTRYPOINT ["orderbook"]
CMD ["book-summary", "data/multi_symbol_orders.csv"]
