#pragma once

#include <cstddef>
#include <optional>
#include <string>

#include "pocketledger/core/hash_table.hpp"
#include "pocketledger/domain/types.hpp"

namespace pocketledger {

class TransactionIndex {
  public:
    explicit TransactionIndex(std::size_t bucketCount = 64);

    void add(const Transaction& transaction);
    std::optional<Transaction> get(const TransactionId& id) const;
    bool remove(const TransactionId& id);
    bool contains(const TransactionId& id) const;

    std::size_t size() const noexcept;
    std::size_t buckets() const noexcept;
    double loadFactor() const noexcept;
    std::string dump() const;

  private:
    HashTable<TransactionId, Transaction> table_;
};

}  // namespace pocketledger
