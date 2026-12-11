#pragma once

#include <cstdint>

namespace pocketledger {

std::int64_t addOnThread(std::int64_t lhs, std::int64_t rhs);
std::int64_t addWithAsync(std::int64_t lhs, std::int64_t rhs);
std::int64_t throwWithAsync();

}  // namespace pocketledger
