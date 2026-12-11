#include "pocketledger/core/transaction_index.hpp"

#include <utility>

namespace pocketledger {

TransactionIndex::TransactionIndex(std::size_t bucketCount)
    : table_(bucketCount) {}

void TransactionIndex::add(const Transaction& transaction) {
    table_.insert(transaction.id, transaction);
}

std::optional<Transaction> TransactionIndex::get(
    const TransactionId& id) const {
    return table_.find(id);
}

bool TransactionIndex::remove(const TransactionId& id) {
    return table_.erase(id);
}

bool TransactionIndex::contains(const TransactionId& id) const {
    return table_.contains(id);
}

std::size_t TransactionIndex::size() const noexcept { return table_.size(); }

std::size_t TransactionIndex::buckets() const noexcept {
    return table_.bucketCount();
}

double TransactionIndex::loadFactor() const noexcept {
    return table_.loadFactor();
}

std::string TransactionIndex::dump() const { return table_.dump(); }

}  // namespace pocketledger
