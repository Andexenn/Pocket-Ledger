#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <string_view>
#include <vector>

namespace pocketledger {

enum class LifecycleEvent {
    Constructed,
    Copied,
    Moved,
    Destroyed,
};

std::string_view to_string(LifecycleEvent event) noexcept;

class ScopedTimer {
  public:
    using Clock = std::chrono::steady_clock;

    ScopedTimer();

    ScopedTimer(const ScopedTimer&) = delete;
    ScopedTimer& operator=(const ScopedTimer&) = delete;
    ScopedTimer(ScopedTimer&&) = delete;
    ScopedTimer& operator=(ScopedTimer&&) = delete;

    double elapsedUs() const noexcept;
    void reset() noexcept;

  private:
    Clock::time_point start_;
};

class LiveCounter {
  public:
    void onConstruct() noexcept;
    void onDestroy() noexcept;

    std::size_t alive() const noexcept;
    std::size_t created() const noexcept;
    std::size_t destroyed() const noexcept;
    void reset() noexcept;

  private:
    std::atomic<std::size_t> alive_{0};
    std::atomic<std::size_t> created_{0};
    std::atomic<std::size_t> destroyed_{0};
};

class Tracker {
  public:
    void record(LifecycleEvent event);
    const std::vector<LifecycleEvent>& events() const noexcept;
    void clear() noexcept;

  private:
    std::vector<LifecycleEvent> events_;
};

}  // namespace pocketledger
