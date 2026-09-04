#pragma once

#include <chrono>
#include <cstddef>
#include <list>
#include <optional>
#include <unordered_map>
#include <utility>

namespace latency_cache {

using Clock = std::chrono::steady_clock;

// A single-threaded LRU cache with O(1) get/put and optional per-entry TTL.
//
// Design:
//   - A doubly linked list holds entries in recency order (front = most
//     recently used, back = least recently used).
//   - A hash map from key -> list iterator gives O(1) lookup.
//   - get()/put() splice the touched node to the front in O(1) (no copies).
//   - When size exceeds capacity we drop the node at the back (the LRU one).
//
// Thread-safety: this class is NOT thread-safe on its own. Wrap it with
// ShardedCache (see sharded_cache.hpp) for concurrent workloads.
template <typename Key, typename Value>
class LruCache {
public:
    struct Stats {
        std::size_t hits = 0;
        std::size_t misses = 0;
        std::size_t evictions = 0;
    };

    explicit LruCache(std::size_t capacity)
        : capacity_(capacity == 0 ? 1 : capacity) {}

    // Insert a new entry or update an existing one, marking it most-recent.
    // ttl == 0 means the entry never expires.
    void put(const Key& key, Value value,
             std::chrono::milliseconds ttl = std::chrono::milliseconds::zero()) {
        const TimePoint expiry =
            (ttl.count() > 0) ? Clock::now() + ttl : TimePoint::max();

        auto it = index_.find(key);
        if (it != index_.end()) {
            it->second->value = std::move(value);
            it->second->expiry = expiry;
            entries_.splice(entries_.begin(), entries_, it->second);
            return;
        }

        entries_.push_front(Entry{key, std::move(value), expiry});
        index_[key] = entries_.begin();
        if (index_.size() > capacity_) {
            evict_one();
        }
    }

    // Return the value if present and not expired, marking it most-recent.
    std::optional<Value> get(const Key& key) {
        auto it = index_.find(key);
        if (it == index_.end()) {
            ++stats_.misses;
            return std::nullopt;
        }

        const ListIt node = it->second;
        if (is_expired(*node)) {
            index_.erase(it);
            entries_.erase(node);
            ++stats_.misses;
            return std::nullopt;
        }

        entries_.splice(entries_.begin(), entries_, node);
        ++stats_.hits;
        return node->value;
    }

    bool contains(const Key& key) const {
        auto it = index_.find(key);
        if (it == index_.end()) return false;
        return !is_expired(*it->second);
    }

    std::size_t size() const { return index_.size(); }
    std::size_t capacity() const { return capacity_; }
    const Stats& stats() const { return stats_; }

    void clear() {
        entries_.clear();
        index_.clear();
    }

private:
    using TimePoint = Clock::time_point;

    struct Entry {
        Key key;
        Value value;
        TimePoint expiry;
    };

    using ListIt = typename std::list<Entry>::iterator;

    static bool is_expired(const Entry& e) {
        if (e.expiry == TimePoint::max()) return false;
        return Clock::now() >= e.expiry;
    }

    void evict_one() {
        const Entry& lru = entries_.back();
        index_.erase(lru.key);
        entries_.pop_back();
        ++stats_.evictions;
    }

    std::size_t capacity_;
    std::list<Entry> entries_;              // front = MRU, back = LRU
    std::unordered_map<Key, ListIt> index_; // key -> node
    Stats stats_;
};

}  // namespace latency_cache
