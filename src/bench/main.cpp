#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <future>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "pocketledger/core/transaction_index.hpp"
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
        fn();
        const auto finish = std::chrono::steady_clock::now();
        const double elapsed =
            std::chrono::duration<double, std::micro>(finish - start).count();
        best = std::min(best, elapsed);
    }
    return best;
}

void printRow(const std::string& concept, const std::string& operations,
              double value, const std::string& unit) {
    std::cout << std::left << std::setw(32) << concept << std::right
              << std::setw(26) << operations << std::setw(12) << std::fixed
              << std::setprecision(1) << value << "  " << unit << '\n';
}

}  // namespace

int main() {
    std::cout << "PocketLedger benchmark\n";
    std::cout << std::left << std::setw(32) << "concept" << std::right
              << std::setw(26) << "operations" << std::setw(12) << "value"
              << "  unit\n";
    std::cout << std::string(32, '-') << ' ' << std::string(26, '-') << ' '
              << std::string(12, '-') << "  " << std::string(8, '-') << '\n';

    const std::vector<std::string> categories{
        "food",      "travel", "salary", "rent",  "utilities", "books",
        "coffee",    "transport", "health", "gifts", "savings", "misc",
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

    volatile std::size_t checksum = 0;
    const double mapMicros = bestMicros([&transactions, &checksum] {
        const auto groups =
            groupByCategory<std::map<std::string, Money>>(transactions);
        checksum += groups.size();
    });
    const double unorderedMicros = bestMicros([&transactions, &checksum] {
        const auto groups =
            groupByCategory<std::unordered_map<std::string, Money>>(
                transactions);
        checksum += groups.size();
    });

    const double insertMicros = bestMicros([&transactions, &checksum] {
        TransactionIndex index(262144);
        for (const auto& transaction : transactions) {
            index.add(transaction);
        }
        checksum += index.size();
    });

    TransactionIndex index(262144);
    for (const auto& transaction : transactions) {
        index.add(transaction);
    }
    const double findMicros = bestMicros([&transactions, &index, &checksum] {
        std::size_t found = 0;
        for (const auto& transaction : transactions) {
            if (index.get(transaction.id)) {
                ++found;
            }
        }
        checksum += found;
    });

    const auto workload = [] {
        std::int64_t total = 0;
        for (std::int64_t i = 0; i < 1000000; ++i) {
            total += i % 7;
        }
        return total;
    };

    const double threadMicros = bestMicros([&workload, &checksum] {
        std::int64_t result = 0;
        std::thread worker([&workload, &result] { result = workload(); });
        worker.join();
        checksum += static_cast<std::size_t>(result);
    });
    const double asyncMicros = bestMicros([&workload, &checksum] {
        auto future = std::async(std::launch::async, workload);
        checksum += static_cast<std::size_t>(future.get());
    });

    const double vectorMicros = bestMicros([&checksum] {
        std::vector<int> values;
        for (int i = 0; i < 100000; ++i) {
            values.push_back(i);
        }
        checksum += values.capacity();
    });
    const double uniqueMicros = bestMicros([&checksum] {
        for (int i = 0; i < 100000; ++i) {
            auto value = std::make_unique<int>(i);
            checksum += static_cast<std::size_t>(*value);
        }
    });
    const double sharedMicros = bestMicros([&checksum] {
        for (int i = 0; i < 100000; ++i) {
            auto value = std::make_shared<int>(i);
            checksum += static_cast<std::size_t>(*value);
        }
    });

    printRow("map vs unordered_map",
             "map / " + std::to_string(kTransactions) + " tx", mapMicros, "us");
    printRow("map vs unordered_map",
             "unordered_map / " + std::to_string(kTransactions) + " tx",
             unorderedMicros, "us");
    printRow("hash insert",
             std::to_string(kTransactions) + " inserts", insertMicros, "us");
    printRow("hash find", std::to_string(kTransactions) + " finds", findMicros,
             "us");
    printRow("thread vs async", "thread / 1000000 ops", threadMicros, "us");
    printRow("thread vs async", "async / 1000000 ops", asyncMicros, "us");
    printRow("vector growth", "100000 push_backs", vectorMicros, "us");
    printRow("make_unique vs make_shared", "make_unique / 100000", uniqueMicros,
             "us");
    printRow("make_unique vs make_shared", "make_shared / 100000", sharedMicros,
             "us");

    std::cout << "no metric: Concept01 C++ vs C, Concept02 pointer vs reference, "
                 "Concept03 virtual dispatch, Concept04 lambda capture, "
                 "Concept05 leak counting, Concept07 ctor/dtor order\n";
    std::cout << "checksum " << checksum << '\n';
    return 0;
}
