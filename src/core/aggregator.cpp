#include "pocketledger/core/aggregator.hpp"

#include <ctime>

namespace pocketledger {

Summary Aggregator::aggregate(const std::vector<Transaction>& transactions,
                              GroupBy by) {
    Summary summary;
    for (const auto& transaction : transactions) {
        if (transaction.amount > Money{}) {
            summary.income += transaction.amount;
        } else if (transaction.amount < Money{}) {
            summary.expense -= transaction.amount;
        }
        summary.groups[groupKey(transaction, by)] += transaction.amount;
    }
    return summary;
}

Money Aggregator::sumIf(const std::vector<Transaction>& transactions,
                        const TransactionPredicate& predicate) {
    Money total;
    for (const auto& transaction : transactions) {
        if (predicate(transaction)) {
            total += transaction.amount;
        }
    }
    return total;
}

std::string Aggregator::groupKey(const Transaction& transaction, GroupBy by) {
    if (by == GroupBy::Month) {
        return monthKey(transaction.timestamp);
    }
    return transaction.category;
}

std::string Aggregator::monthKey(Timestamp timestamp) {
    const std::time_t seconds = static_cast<std::time_t>(timestamp);
    std::tm broken_down{};
#if defined(_WIN32)
    if (gmtime_s(&broken_down, &seconds) != 0) {
        return "unknown";
    }
#else
    if (gmtime_r(&seconds, &broken_down) == nullptr) {
        return "unknown";
    }
#endif
    char buffer[8] = {};
    if (std::strftime(buffer, sizeof(buffer), "%Y-%m", &broken_down) == 0) {
        return "unknown";
    }
    return buffer;
}

}  // namespace pocketledger
