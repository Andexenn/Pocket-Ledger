#include "pocketledger/concurrency/concurrency.hpp"

#include <future>
#include <stdexcept>
#include <thread>

namespace pocketledger {

std::int64_t addOnThread(std::int64_t lhs, std::int64_t rhs) {
    std::int64_t result = 0;
    std::thread worker([lhs, rhs, &result] { result = lhs + rhs; });
    worker.join();
    return result;
}

std::int64_t addWithAsync(std::int64_t lhs, std::int64_t rhs) {
    auto future = std::async(std::launch::async, [lhs, rhs] { return lhs + rhs; });
    return future.get();
}

std::int64_t throwWithAsync() {
    auto future = std::async(std::launch::async, []() -> std::int64_t {
        throw std::runtime_error("async failure");
    });
    return future.get();
}

}  // namespace pocketledger
