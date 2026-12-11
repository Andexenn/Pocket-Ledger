#include <cstddef>
#include <string>

#include <gtest/gtest.h>

#include "pocketledger/core/hash_table.hpp"
#include "pocketledger/core/transaction_index.hpp"
#include "pocketledger/domain/types.hpp"

namespace {

using namespace pocketledger;

struct ConstantHash {
    std::size_t operator()(const std::string&) const noexcept { return 0; }
};

TEST(Concept10HashTable, CollidingKeysShareBucketAndDumpShowsChain) {
    HashTable<std::string, int, ConstantHash> table(4, 10.0);

    table.insert("alpha", 1);
    table.insert("beta", 2);
    table.insert("gamma", 3);

    EXPECT_EQ(table.size(), 3U);
    EXPECT_EQ(table.bucketCount(), 4U);
    ASSERT_EQ(table.buckets()[0].size(), 3U);
    EXPECT_TRUE(table.contains("alpha"));
    EXPECT_TRUE(table.contains("beta"));
    EXPECT_TRUE(table.contains("gamma"));

    const std::string dump = table.dump();
    EXPECT_NE(dump.find("bucket_count = 4, size = 3"), std::string::npos);
    EXPECT_NE(dump.find("[0] -> (alpha) -> (beta) -> (gamma)"),
              std::string::npos);
}

TEST(Concept10HashTable, RehashPreservesEveryEntry) {
    HashTable<std::string, int> table(2, 0.75);

    for (int i = 0; i < 40; ++i) {
        table.insert("key-" + std::to_string(i), i);
    }

    EXPECT_EQ(table.size(), 40U);
    EXPECT_GT(table.bucketCount(), 2U);
    EXPECT_LE(table.loadFactor(), table.maxLoadFactor());

    for (int i = 0; i < 40; ++i) {
        const auto found = table.find("key-" + std::to_string(i));
        ASSERT_TRUE(found.has_value()) << i;
        EXPECT_EQ(*found, i);
    }

    table.insert("key-0", 100);
    EXPECT_EQ(table.size(), 40U);
    EXPECT_EQ(table.find("key-0"), 100);

    EXPECT_TRUE(table.erase("key-7"));
    EXPECT_FALSE(table.contains("key-7"));
    EXPECT_FALSE(table.erase("key-7"));
    EXPECT_EQ(table.size(), 39U);
}

TEST(Concept10HashTable, TransactionIndexStaysConsistent) {
    TransactionIndex index(2);

    for (int i = 0; i < 20; ++i) {
        index.add(Transaction{"tx-" + std::to_string(i), "acc-1", "food",
                              Money::fromCents(i), i, {}});
    }

    EXPECT_EQ(index.size(), 20U);
    EXPECT_GT(index.buckets(), 2U);
    EXPECT_TRUE(index.contains("tx-0"));
    ASSERT_TRUE(index.get("tx-3").has_value());
    EXPECT_EQ(index.get("tx-3")->amount.cents(), 3);

    const std::size_t bucketsBeforeRemoval = index.buckets();
    EXPECT_TRUE(index.remove("tx-3"));
    EXPECT_FALSE(index.contains("tx-3"));
    EXPECT_FALSE(index.get("tx-3").has_value());
    EXPECT_FALSE(index.remove("tx-3"));
    EXPECT_EQ(index.size(), 19U);
    EXPECT_EQ(index.buckets(), bucketsBeforeRemoval);
    EXPECT_TRUE(index.contains("tx-19"));
    EXPECT_NE(index.dump().find("bucket_count"), std::string::npos);
}

}  // namespace
