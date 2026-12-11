#include <chrono>
#include <memory>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include "pocketledger/core/instrumentation.hpp"

namespace {

using namespace pocketledger;

struct Tracked {
    explicit Tracked(Tracker* sink) : tracker(sink) {
        tracker->record(LifecycleEvent::Constructed);
    }

    Tracked(const Tracked& other) : tracker(other.tracker) {
        tracker->record(LifecycleEvent::Copied);
    }

    ~Tracked() { tracker->record(LifecycleEvent::Destroyed); }

    Tracker* tracker;
};

struct Node {
    explicit Node(LiveCounter* sink) : counter(sink) {
        counter->onConstruct();
    }

    ~Node() { counter->onDestroy(); }

    std::shared_ptr<Node> next;
    LiveCounter* counter;
};

struct Counted {
    explicit Counted(LiveCounter* sink) : counter(sink) {
        counter->onConstruct();
    }

    ~Counted() { counter->onDestroy(); }

    LiveCounter* counter;
};

TEST(Concept07ScopedTimer, ReportsElapsedTimeForItsScope) {
    ScopedTimer timer;
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    const double elapsed = timer.elapsedUs();

    EXPECT_GT(elapsed, 0.0);
}

TEST(Concept07Tracker, RecordsConstructionCopyAndDestructionOrder) {
    Tracker tracker;
    {
        Tracked first{&tracker};
        Tracked second{first};
    }

    const auto& events = tracker.events();
    ASSERT_EQ(events.size(), 4U);
    EXPECT_EQ(events[0], LifecycleEvent::Constructed);
    EXPECT_EQ(events[1], LifecycleEvent::Copied);
    EXPECT_EQ(events[2], LifecycleEvent::Destroyed);
    EXPECT_EQ(events[3], LifecycleEvent::Destroyed);
}

TEST(Concept05LiveCounter, TracksLiveCreatedAndDestroyedObjects) {
    LiveCounter counter;
    {
        Counted first{&counter};
        Counted second{&counter};
        (void)first;
        (void)second;
    }

    EXPECT_EQ(counter.alive(), 0U);
    EXPECT_EQ(counter.created(), 2U);
    EXPECT_EQ(counter.destroyed(), 2U);

    counter.reset();
    EXPECT_EQ(counter.alive(), 0U);
    EXPECT_EQ(counter.created(), 0U);
    EXPECT_EQ(counter.destroyed(), 0U);
}

TEST(Concept05LiveCounter, SharedPointerCycleLeaksAndWeakPointerBreaksIt) {
    LiveCounter counter;
    std::weak_ptr<Node> weak;

    {
        auto first = std::make_shared<Node>(&counter);
        auto second = std::make_shared<Node>(&counter);
        first->next = second;
        second->next = first;
        weak = first;
    }

    EXPECT_EQ(counter.alive(), 2U);
    EXPECT_EQ(counter.created(), 2U);
    EXPECT_EQ(counter.destroyed(), 0U);

    {
        auto first = weak.lock();
        ASSERT_TRUE(first);
        first->next.reset();
    }

    EXPECT_EQ(counter.alive(), 0U);
    EXPECT_EQ(counter.destroyed(), 2U);
}

}  // namespace
