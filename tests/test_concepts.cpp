#include <cstdlib>

#include <gtest/gtest.h>

namespace {


struct CountedLifecycle {
    static int constructions;
    static int destructions;

    CountedLifecycle() { ++constructions; }
    ~CountedLifecycle() { ++destructions; }
};

int CountedLifecycle::constructions = 0;
int CountedLifecycle::destructions = 0;

TEST(Concept01CppVsC, NewRunsConstructorMallocDoesNot) {
    CountedLifecycle::constructions = 0;
    CountedLifecycle::destructions = 0;

    auto* object = new CountedLifecycle();
    EXPECT_EQ(CountedLifecycle::constructions, 1);
    delete object;
    EXPECT_EQ(CountedLifecycle::destructions, 1);

    void* raw = std::malloc(sizeof(CountedLifecycle));
    ASSERT_NE(raw, nullptr);
    EXPECT_EQ(CountedLifecycle::constructions, 1);
    EXPECT_EQ(CountedLifecycle::destructions, 1);
    std::free(raw);
}

}  // namespace
