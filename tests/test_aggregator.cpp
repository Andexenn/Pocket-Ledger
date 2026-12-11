#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include <gtest/gtest.h>

#include "pocketledger/core/aggregator.hpp"
#include "pocketledger/domain/types.hpp"

namespace {

using namespace pocketledger;

std::unordered_map<std::string, Money> aggregateUnordered(
    const std::vector<Transaction>& transactions) {
    std::unordered_map<std::string, Money> groups;
    for (const auto& transaction : transactions) {
        groups[transaction.category] += transaction.amount;
    }
    return groups;
}

TEST(Concept04Lambda, CaptureByValueCopiesAndCaptureByReferenceSeesChange) {
    Money threshold = Money::fromCents(100);
    auto byValue = [threshold](const Transaction& transaction) {
        return transaction.amount > threshold;
    };
    auto byReference = [&threshold](const Transaction& transaction) {
        return transaction.amount > threshold;
    };

    const std::vector<Transaction> transactions{
        Transaction{"tx-1", "acc-1", "food", Money::fromCents(500), 1, {}},
        Transaction{"tx-2", "acc-1", "salary", Money::fromCents(2000), 2, {}},
        Transaction{"tx-3", "acc-1", "coffee", Money::fromCents(50), 3, {}},
    };

    threshold = Money::fromCents(1000);
    EXPECT_EQ(Aggregator::sumIf(transactions, byValue).cents(), 2500);
    EXPECT_EQ(Aggregator::sumIf(transactions, byReference).cents(), 2000);
}

TEST(Concept09MapVsUnorderedMap, SameTotalsWithContainerSpecificOrdering) {
    const std::vector<Transaction> transactions{
        Transaction{"tx-1", "acc-1", "food", Money::fromCents(-200), 1, {}},
        Transaction{"tx-2", "acc-1", "travel", Money::fromCents(-300), 2, {}},
        Transaction{"tx-3", "acc-1", "salary", Money::fromCents(5000), 3, {}},
        Transaction{"tx-4", "acc-1", "rent", Money::fromCents(-1500), 4, {}},
        Transaction{"tx-5", "acc-1", "utilities", Money::fromCents(-250), 5, {}},
        Transaction{"tx-6", "acc-1", "books", Money::fromCents(-100), 6, {}},
        Transaction{"tx-7", "acc-1", "coffee", Money::fromCents(-50), 7, {}},
        Transaction{"tx-8", "acc-1", "transport", Money::fromCents(-75), 8, {}},
        Transaction{"tx-9", "acc-1", "food", Money::fromCents(-100), 9, {}},
    };

    const Summary summary = Aggregator::aggregate(transactions, GroupBy::Category);
    const auto unordered = aggregateUnordered(transactions);

    ASSERT_EQ(summary.groups.size(), unordered.size());
    for (const auto& [category, total] : summary.groups) {
        const auto found = unordered.find(category);
        ASSERT_NE(found, unordered.end()) << category;
        EXPECT_EQ(found->second, total) << category;
    }

    std::vector<std::string> mapOrder;
    mapOrder.reserve(summary.groups.size());
    for (const auto& entry : summary.groups) {
        mapOrder.push_back(entry.first);
    }

    std::vector<std::string> unorderedOrder;
    unorderedOrder.reserve(unordered.size());
    for (const auto& entry : unordered) {
        unorderedOrder.push_back(entry.first);
    }

    EXPECT_TRUE(std::is_sorted(mapOrder.begin(), mapOrder.end()));
    EXPECT_EQ(std::multiset<std::string>(mapOrder.begin(), mapOrder.end()),
              std::multiset<std::string>(unorderedOrder.begin(),
                                         unorderedOrder.end()));
    // unordered_map iteration order is unspecified and may match map's order;
    // only the totals are part of the contract.
}

}  // namespace
