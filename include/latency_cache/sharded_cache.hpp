#pragma once

#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

#include "latency_cache/lru_cache.hpp"

namespace latency_cache {

// A thread-safe LRU cache built by sharding many small LruCache instances,
// each behind its own mutex.
//
// Why shard instead of one big lock? Under concurrency a single global mutex
// serialises every get/put and becomes the bottleneck (high tail latency).
// By hashing the key to one of N shards, unrelated keys touch different locks
// and threads rarely contend. This is the same idea Java's old
// ConcurrentHashMap and many in-memory caches use.
template <typename Key, typename Value, typename Hash = std::hash<Key>>
class ShardedCache {
public:
    ShardedCache(std::size_t total_capacity, std::size_t shard_count = 16)
        : shard_count_(shard_count == 0 ? 1 : shard_count) {
        std::size_t per_shard = total_capacity / shard_count_;
        if (per_shard == 0) per_shard = 1;
        shards_.reserve(shard_count_);
        for (std::size_t i = 0; i < shard_count_; ++i) {
            shards_.push_back(std::make_unique<Shard>(per_shard));
        }
    }

    void put(const Key& key, Value value,
             std::chrono::milliseconds ttl = std::chrono::milliseconds::zero()) {
        Shard& s = shard_for(key);
        std::lock_guard<std::mutex> lock(s.mtx);
        s.cache.put(key, std::move(value), ttl);
    }

    std::optional<Value> get(const Key& key) {
        Shard& s = shard_for(key);
        std::lock_guard<std::mutex> lock(s.mtx);
        return s.cache.get(key);
    }

    std::size_t size() const {
        std::size_t total = 0;
        for (const auto& s : shards_) {
            std::lock_guard<std::mutex> lock(s->mtx);
            total += s->cache.size();
        }
        return total;
    }

    typename LruCache<Key, Value>::Stats aggregated_stats() const {
        typename LruCache<Key, Value>::Stats total;
        for (const auto& s : shards_) {
            std::lock_guard<std::mutex> lock(s->mtx);
            const auto& st = s->cache.stats();
            total.hits += st.hits;
            total.misses += st.misses;
            total.evictions += st.evictions;
        }
        return total;
    }

    std::size_t shard_count() const { return shard_count_; }

private:
    struct Shard {
        explicit Shard(std::size_t cap) : cache(cap) {}
        mutable std::mutex mtx;
        LruCache<Key, Value> cache;
    };

    Shard& shard_for(const Key& key) {
        const std::size_t h = Hash{}(key);
        return *shards_[h % shard_count_];
    }

    std::size_t shard_count_;
    std::vector<std::unique_ptr<Shard>> shards_;
};

}  // namespace latency_cache
