#include "pocketledger/core/instrumentation.hpp"

namespace pocketledger {

std::string_view to_string(LifecycleEvent event) noexcept {
    switch (event) {
        case LifecycleEvent::Constructed:
            return "constructed";
        case LifecycleEvent::Copied:
            return "copied";
        case LifecycleEvent::Moved:
            return "moved";
        case LifecycleEvent::Destroyed:
            return "destroyed";
    }
    return "unknown";
}

ScopedTimer::ScopedTimer() : start_(Clock::now()) {}

double ScopedTimer::elapsedUs() const noexcept {
    const auto elapsed = Clock::now() - start_;
    return std::chrono::duration<double, std::micro>(elapsed).count();
}

void ScopedTimer::reset() noexcept { start_ = Clock::now(); }

void LiveCounter::onConstruct() noexcept {
    alive_.fetch_add(1, std::memory_order_relaxed);
    created_.fetch_add(1, std::memory_order_relaxed);
}

void LiveCounter::onDestroy() noexcept {
    alive_.fetch_sub(1, std::memory_order_relaxed);
    destroyed_.fetch_add(1, std::memory_order_relaxed);
}

std::size_t LiveCounter::alive() const noexcept {
    return alive_.load(std::memory_order_relaxed);
}

std::size_t LiveCounter::created() const noexcept {
    return created_.load(std::memory_order_relaxed);
}

std::size_t LiveCounter::destroyed() const noexcept {
    return destroyed_.load(std::memory_order_relaxed);
}

void LiveCounter::reset() noexcept {
    alive_.store(0, std::memory_order_relaxed);
    created_.store(0, std::memory_order_relaxed);
    destroyed_.store(0, std::memory_order_relaxed);
}

void Tracker::record(LifecycleEvent event) { events_.push_back(event); }

const std::vector<LifecycleEvent>& Tracker::events() const noexcept {
    return events_;
}

void Tracker::clear() noexcept { events_.clear(); }

}  // namespace pocketledger
