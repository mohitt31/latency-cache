#include <algorithm>
#include <atomic>
#include <chrono>
#include <iostream>
#include <random>
#include <thread>
#include <vector>

#include "latency_cache/lru_cache.hpp"
#include "latency_cache/sharded_cache.hpp"

using namespace latency_cache;
using namespace std::chrono;

namespace {

constexpr std::size_t kCapacity = 100000;
constexpr int kKeySpace = 200000;   // ~half the keys fit -> realistic hit rate
constexpr std::size_t kOps = 2000000;

void bench_single_thread() {
    LruCache<int, int> cache(kCapacity);
    std::mt19937 rng(42);
    std::uniform_int_distribution<int> dist(0, kKeySpace - 1);

    for (std::size_t i = 0; i < kCapacity; ++i) {
        cache.put(dist(rng), static_cast<int>(i));   // warm up
    }

    const auto start = steady_clock::now();
    for (std::size_t i = 0; i < kOps; ++i) {
        const int k = dist(rng);
        if (!cache.get(k)) cache.put(k, k);   // read-through on miss
    }
    const auto end = steady_clock::now();

    const double secs = duration_cast<duration<double>>(end - start).count();
    const auto& st = cache.stats();
    std::cout << "[single-thread LruCache]\n"
              << "  ops:        " << kOps << "\n"
              << "  time:       " << secs << " s\n"
              << "  throughput: " << (kOps / secs / 1e6) << " M ops/s\n"
              << "  hit-rate:   "
              << (100.0 * st.hits / (st.hits + st.misses)) << " %\n";
}

// Run the same concurrent workload against a cache with `shards` shards.
// With shards == 1 this is effectively a single global mutex, which lets us
// measure exactly how much lock contention the sharding removes.
void bench_multi_thread(int threads, std::size_t shards) {
    ShardedCache<int, int> cache(kCapacity, shards);

    std::atomic<bool> go{false};
    auto worker = [&](int seed) {
        std::mt19937 rng(seed);
        std::uniform_int_distribution<int> dist(0, kKeySpace - 1);
        while (!go.load(std::memory_order_acquire)) { /* spin */ }
        for (std::size_t i = 0; i < kOps / threads; ++i) {
            const int k = dist(rng);
            if (!cache.get(k)) cache.put(k, k);
        }
    };

    std::vector<std::thread> ts;
    ts.reserve(threads);
    for (int t = 0; t < threads; ++t) ts.emplace_back(worker, t + 1);

    const auto start = steady_clock::now();
    go.store(true, std::memory_order_release);
    for (auto& th : ts) th.join();
    const auto end = steady_clock::now();

    const double secs = duration_cast<duration<double>>(end - start).count();
    std::cout << "\n[multi-thread] threads=" << threads
              << " shards=" << cache.shard_count() << "\n"
              << "  time:       " << secs << " s\n"
              << "  throughput: " << (kOps / secs / 1e6) << " M ops/s\n";
}

}  // namespace

int main() {
    const int threads =
        static_cast<int>(std::max(2u, std::thread::hardware_concurrency()));

    bench_single_thread();
    bench_multi_thread(threads, /*shards=*/1);   // one global lock
    bench_multi_thread(threads, /*shards=*/64);  // striped locks
    return 0;
}
