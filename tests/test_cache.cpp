#include <atomic>
#include <cassert>
#include <chrono>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

#include "latency_cache/lru_cache.hpp"
#include "latency_cache/sharded_cache.hpp"

using namespace latency_cache;

static int g_failures = 0;

#define CHECK(cond)                                                       \
    do {                                                                  \
        if (!(cond)) {                                                    \
            std::cerr << "FAIL: " << #cond << "  (line " << __LINE__      \
                      << ")\n";                                           \
            ++g_failures;                                                 \
        }                                                                 \
    } while (0)

static void test_basic_put_get() {
    LruCache<int, std::string> c(2);
    c.put(1, "a");
    c.put(2, "b");
    CHECK(c.get(1).value_or("") == "a");
    CHECK(c.get(2).value_or("") == "b");
    CHECK(!c.get(3).has_value());
}

static void test_eviction_order() {
    LruCache<int, int> c(2);
    c.put(1, 10);
    c.put(2, 20);
    (void)c.get(1);   // touch 1 -> 2 becomes least-recently-used
    c.put(3, 30);     // should evict 2
    CHECK(c.get(2) == std::nullopt);
    CHECK(c.get(1).value_or(-1) == 10);
    CHECK(c.get(3).value_or(-1) == 30);
}

static void test_update_moves_to_front() {
    LruCache<int, int> c(2);
    c.put(1, 1);
    c.put(2, 2);
    c.put(1, 100);    // update 1 -> now most-recently-used
    c.put(3, 3);      // should evict 2, not 1
    CHECK(c.get(2) == std::nullopt);
    CHECK(c.get(1).value_or(-1) == 100);
    CHECK(c.get(3).value_or(-1) == 3);
}

static void test_ttl_expiry() {
    LruCache<int, int> c(4);
    c.put(1, 1, std::chrono::milliseconds(20));
    CHECK(c.get(1).value_or(-1) == 1);
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
    CHECK(c.get(1) == std::nullopt);   // expired
}

static void test_stats() {
    LruCache<int, int> c(2);
    c.put(1, 1);
    (void)c.get(1);   // hit
    (void)c.get(9);   // miss
    CHECK(c.stats().hits == 1);
    CHECK(c.stats().misses == 1);
}

static void test_sharded_concurrent() {
    ShardedCache<int, int> c(1000, 16);
    const int threads = 8;
    const int per_thread = 5000;

    std::vector<std::thread> ts;
    for (int t = 0; t < threads; ++t) {
        ts.emplace_back([&, t] {
            for (int i = 0; i < per_thread; ++i) {
                const int k = (t * per_thread + i) % 2000;
                c.put(k, k);
                (void)c.get(k);
            }
        });
    }
    for (auto& th : ts) th.join();

    CHECK(c.size() <= 1000);   // capacity is never exceeded, even under races
    c.put(123456, 42);
    CHECK(c.get(123456).value_or(-1) == 42);
}

int main() {
    test_basic_put_get();
    test_eviction_order();
    test_update_moves_to_front();
    test_ttl_expiry();
    test_stats();
    test_sharded_concurrent();

    if (g_failures == 0) {
        std::cout << "All tests passed.\n";
        return 0;
    }
    std::cerr << g_failures << " check(s) failed.\n";
    return 1;
}
