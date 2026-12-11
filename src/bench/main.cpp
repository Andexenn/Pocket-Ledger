#include <algorithm>
#include <chrono>
#include <cstddef>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

#include "pocketledger/domain/types.hpp"

namespace {

using namespace pocketledger;

template <class Map>
Map groupByCategory(const std::vector<Transaction>& transactions) {
    Map groups;
    for (const auto& transaction : transactions) {
        groups[transaction.category] += transaction.amount;
    }
    return groups;
}

template <class Fn>
double bestMicros(Fn&& fn, int repeats = 3) {
    double best = std::numeric_limits<double>::max();
    for (int run = 0; run < repeats; ++run) {
        const auto start = std::chrono::steady_clock::now();
        const auto groups = fn();
        const auto finish = std::chrono::steady_clock::now();
        const double elapsed =
            std::chrono::duration<double, std::micro>(finish - start).count();
        best = std::min(best, elapsed);
        if (groups.empty()) {
            return best;
        }
    }
    return best;
}

void printRow(const std::string& concept, const std::string& operations,
              double value, const std::string& unit) {
    std::cout << std::left << std::setw(32) << concept << std::right
              << std::setw(20) << operations << std::setw(12) << std::fixed
              << std::setprecision(1) << value << "  " << unit << '\n';
}

}  // namespace

int main() {
    std::cout << "PocketLedger benchmark\n";
    std::cout << std::left << std::setw(32) << "concept" << std::right
              << std::setw(20) << "operations" << std::setw(12) << "value"
              << "  unit\n";
    std::cout << std::string(32, '-') << ' ' << std::string(20, '-') << ' '
              << std::string(12, '-') << "  " << std::string(8, '-') << '\n';

    const std::vector<std::string> categories{
        "food",   "travel", "salary", "rent",      "utilities", "books",
        "coffee", "transport", "health", "gifts", "savings", "misc",
    };

    constexpr std::size_t kTransactions = 100000;
    std::vector<Transaction> transactions;
    transactions.reserve(kTransactions);
    for (std::size_t i = 0; i < kTransactions; ++i) {
        const auto amount = (i % 2 == 0) ? 1 : -1;
        transactions.push_back(Transaction{
            "tx-" + std::to_string(i),
            "acc-1",
            categories[i % categories.size()],
            Money::fromCents(amount * static_cast<std::int64_t>(i % 5000 + 1)),
            static_cast<Timestamp>(i),
            {},
        });
    }

    const double mapMicros = bestMicros([&transactions] {
        return groupByCategory<std::map<std::string, Money>>(transactions);
    });
    const double unorderedMicros = bestMicros([&transactions] {
        return groupByCategory<std::unordered_map<std::string, Money>>(
            transactions);
    });

    printRow("map vs unordered_map", "map / " + std::to_string(kTransactions) +
                                         " tx",
             mapMicros, "us");
    printRow("map vs unordered_map",
             "unordered_map / " + std::to_string(kTransactions) + " tx",
             unorderedMicros, "us");
    return 0;
}
