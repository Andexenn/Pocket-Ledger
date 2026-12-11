#include <array>
#include <cstddef>
#include <memory>
#include <vector>

#include <gtest/gtest.h>

namespace {

TEST(Concept08VectorVsArray, VectorGrowsAndArrayDoesNotReallocate) {
    std::vector<int> vector;
    const int* initialData = vector.data();
    std::vector<std::size_t> capacities;

    for (int i = 0; i < 64; ++i) {
        vector.push_back(i);
        if (capacities.empty() || capacities.back() != vector.capacity()) {
            capacities.push_back(vector.capacity());
        }
        EXPECT_GE(vector.capacity(), vector.size());
    }

    EXPECT_GE(capacities.size(), 2U);
    EXPECT_NE(vector.data(), initialData);
    EXPECT_EQ(vector.size(), 64U);

    std::array<int, 64> array{};
    const int* before = array.data();
    for (std::size_t i = 0; i < array.size(); ++i) {
        array[i] = static_cast<int>(i);
    }
    EXPECT_EQ(array.data(), before);
    EXPECT_EQ(array.front(), 0);
    EXPECT_EQ(array.back(), 63);
}

TEST(Concept11SmartPointers, UseCountAndWeakPointerLock) {
    auto shared = std::make_shared<int>(42);
    EXPECT_EQ(shared.use_count(), 1);

    std::weak_ptr<int> weak = shared;
    EXPECT_FALSE(weak.expired());

    {
        auto copy = shared;
        EXPECT_EQ(shared.use_count(), 2);
        EXPECT_EQ(copy.use_count(), 2);
    }
    EXPECT_EQ(shared.use_count(), 1);
    EXPECT_EQ(*weak.lock(), 42);

    shared.reset();
    EXPECT_TRUE(weak.expired());
    EXPECT_EQ(weak.lock(), nullptr);
}

}  // namespace
