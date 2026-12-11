#pragma once

#include <algorithm>
#include <cstddef>
#include <functional>
#include <list>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace pocketledger {

template <class K, class V, class Hash = std::hash<K>>
class HashTable {
  public:
    struct Entry {
        K key;
        V value;
    };

    using Bucket = std::list<Entry>;

    explicit HashTable(std::size_t bucketCount = 8,
                       double maxLoadFactor = 0.75)
        : buckets_(normaliseBucketCount(bucketCount)),
          maxLoadFactor_(normaliseLoadFactor(maxLoadFactor)) {}

    void insert(K key, V value) {
        auto& bucket = buckets_[bucketIndex(key)];
        for (auto& entry : bucket) {
            if (entry.key == key) {
                entry.value = std::move(value);
                return;
            }
        }
        bucket.push_back(Entry{std::move(key), std::move(value)});
        ++size_;
        if (loadFactor() > maxLoadFactor_) {
            rehash(buckets_.size() * 2);
        }
    }

    std::optional<V> find(const K& key) const {
        const auto& bucket = buckets_[bucketIndex(key)];
        for (const auto& entry : bucket) {
            if (entry.key == key) {
                return entry.value;
            }
        }
        return std::nullopt;
    }

    bool contains(const K& key) const {
        const auto& bucket = buckets_[bucketIndex(key)];
        for (const auto& entry : bucket) {
            if (entry.key == key) {
                return true;
            }
        }
        return false;
    }

    bool erase(const K& key) {
        auto& bucket = buckets_[bucketIndex(key)];
        for (auto it = bucket.begin(); it != bucket.end(); ++it) {
            if (it->key == key) {
                bucket.erase(it);
                --size_;
                return true;
            }
        }
        return false;
    }

    void rehash(std::size_t bucketCount) {
        const std::size_t count = normaliseBucketCount(bucketCount);
        if (count == buckets_.size()) {
            return;
        }

        std::vector<Bucket> replacement(count);
        for (auto& bucket : buckets_) {
            for (auto& entry : bucket) {
                const std::size_t index = hasher_(entry.key) % count;
                replacement[index].push_back(std::move(entry));
            }
        }
        buckets_.swap(replacement);
    }

    std::size_t size() const noexcept { return size_; }
    std::size_t bucketCount() const noexcept { return buckets_.size(); }
    double loadFactor() const noexcept {
        return buckets_.empty()
                   ? 0.0
                   : static_cast<double>(size_) /
                         static_cast<double>(buckets_.size());
    }
    double maxLoadFactor() const noexcept { return maxLoadFactor_; }

    const std::vector<Bucket>& buckets() const noexcept { return buckets_; }

    std::string dump() const {
        std::ostringstream out;
        out << "bucket_count = " << bucketCount() << ", size = " << size_
            << ", load_factor = " << loadFactor() << '\n';
        for (std::size_t index = 0; index < buckets_.size(); ++index) {
            if (buckets_[index].empty()) {
                continue;
            }
            out << '[' << index << ']';
            for (const auto& entry : buckets_[index]) {
                out << " -> (" << entry.key << ')';
            }
            out << '\n';
        }
        return out.str();
    }

  private:
    static std::size_t normaliseBucketCount(std::size_t count) {
        return std::max<std::size_t>(1, count);
    }

    static double normaliseLoadFactor(double value) {
        if (value <= 0.0) {
            throw std::invalid_argument("max load factor must be positive");
        }
        return value;
    }

    std::size_t bucketIndex(const K& key) const {
        return hasher_(key) % buckets_.size();
    }

    std::vector<Bucket> buckets_;
    std::size_t size_ = 0;
    double maxLoadFactor_;
    Hash hasher_{};
};

}  // namespace pocketledger
