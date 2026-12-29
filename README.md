# latency-cache

A small, header-only **thread-safe LRU cache** in modern C++17, built for
low-latency, high-throughput workloads. It gives you O(1) `get`/`put`,
optional per-entry TTL, hit/miss statistics, and a sharded design that scales
across threads without a single global lock.

I wrote this as a focused systems exercise: something small enough to reason
about end to end, but that exercises the parts that actually matter in a real
cache — recency tracking, expiry, and lock contention under concurrency.

## Why it's designed this way

- **O(1) `get` / `put`.** A doubly linked list keeps entries in recency order
  (front = most recently used, back = least). A hash map maps each key to its
  list node, so lookups are O(1) and touching an entry is an O(1) list splice
  with no element copies.
- **Eviction is free.** When the cache is full the least-recently-used entry is
  the node at the back of the list, so eviction is a single pop.
- **Optional TTL.** Each entry can carry an expiry. Expired entries are treated
  as misses and dropped lazily on access, so there's no background sweeper.
- **Concurrency by sharding, not one big lock.** A single global mutex would
  serialise every operation and dominate tail latency. `ShardedCache` hashes
  each key to one of N independent shards, each with its own small `LruCache`
  and mutex, so unrelated keys almost never contend. (Same idea as the classic
  striped-lock `ConcurrentHashMap`.)

## Layout

```
include/latency_cache/
  lru_cache.hpp       # single-threaded O(1) LRU core with TTL + stats
  sharded_cache.hpp   # thread-safe wrapper: N shards, one mutex each
tests/test_cache.cpp  # correctness: eviction order, TTL, stats, concurrency
bench/bench_cache.cpp # throughput benchmark, single- and multi-threaded
```

## Build & run

Needs a C++17 compiler and CMake (3.15+).

```bash
cmake -B build
cmake --build build
./build/cache_tests      # runs the test suite
./build/cache_bench      # prints throughput numbers
```

Or with ctest:

```bash
ctest --test-dir build --output-on-failure
```

## Usage

```cpp
#include "latency_cache/sharded_cache.hpp"
using namespace latency_cache;

ShardedCache<std::string, std::string> cache(/*total_capacity=*/100000,
                                             /*shards=*/64);

cache.put("user:42", "payload");
cache.put("session:7", "token", std::chrono::seconds(30));  // with TTL

if (auto v = cache.get("user:42")) {
    // hit -> *v
}
```

## Benchmark

Numbers below are from my machine (Apple Silicon M4, arm64, clang, `-O2`), a
uniform key distribution over 200k keys into a 100k-entry cache, 2M operations.
Median of four runs; run-to-run variance is roughly +/- 5%. Run
`./build/cache_bench` to reproduce on your own hardware.

| Setup | Throughput |
|---|---|
| Single thread (no lock) | ~5.4 M ops/s |
| 10 threads, **1 global lock** | ~1.3 M ops/s |
| 10 threads, **64 shards** | ~6.3 M ops/s |

The interesting result is the middle row: with one global mutex, ten threads are
*four times slower* than a single thread (~1.3 vs ~5.4 M ops/s). Every operation
serialises on the same lock, so the threads spend their time waiting on each
other and paying for the contention on top. Splitting into 64 shards removes
that bottleneck and the same ten threads reach ~6.3 M ops/s, roughly **4.8x**
the single-lock version. That gap is the whole point of the sharded design.

### On a 40-core Xeon

Same binary, unchanged: Intel Xeon Gold 6148 (2 x 20 cores, no SMT), one whole
node of IIT Kharagpur's PARAM Shakti cluster, Linux 3.10, GCC 13.4, Release
with `-O2`. Median of four runs, spread under ±1.2% on every row. The bench
sizes its thread count from `hardware_concurrency()`, so it ran **40 threads**
here against 10 on the M4. The workload is the same, the thread count is not.

| Setup | Throughput |
|---|---|
| Single thread (no lock) | ~6.1 M ops/s |
| 40 threads, **1 global lock** | ~0.44 M ops/s |
| 40 threads, **64 shards** | ~10.0 M ops/s |

Contention gets much worse with more cores. One lock under 40 threads is
**14x slower** than a single thread, and 64 shards beat it by **~23x**. But
40 threads still only reach 1.6x of one thread, and these 40 cores are all the
same. So the M4's slower efficiency cores are not the main reason for the small
scaling described below. The per-operation lock and hash probe are.

Worth being precise about what this does *not* show: ten threads only beat one
thread by about 1.2x, nowhere near 10x. The work per operation is small enough
that the per-shard mutex acquire/release and the hash-map probe dominate, and
this chip's efficiency cores are considerably slower than its performance cores,
so the threads are not equal. Sharding fixes contention; it does not make the
per-operation cost go away.

## What I'd do next

- Replace the per-shard `std::mutex` with a striped read-write lock (reads
  dominate most cache workloads).
- Add a lock-free fast path for `get` on hot keys.
- Pluggable eviction policies (LFU, W-TinyLFU) behind the same interface.
- A tiny HTTP/metrics endpoint so it can run as a standalone sidecar.

## Scope and limits

This is a work sample, not a battle-tested production cache. It favours clear,
correct code over squeezing out the last nanosecond. The design choices above
are the interesting part, and I'm happy to walk through any of them.
