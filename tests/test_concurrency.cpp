#include <atomic>
#include <cstddef>
#include <stdexcept>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include "pocketledger/app/ledger_service.hpp"
#include "pocketledger/concurrency/concurrency.hpp"
#include "pocketledger/domain/error.hpp"
#include "pocketledger/domain/types.hpp"
#include "pocketledger/store/store.hpp"

namespace {

using namespace pocketledger;

TEST(Concept06ThreadVsAsync, ProduceTheSameResult) {
    EXPECT_EQ(addOnThread(17, 25), addWithAsync(17, 25));
    EXPECT_EQ(addOnThread(17, 25), 42);
}

TEST(Concept06ThreadVsAsync, ExceptionPropagatesThroughFuture) {
    EXPECT_THROW(throwWithAsync(), std::runtime_error);
}

TEST(Concept06ThreadVsAsync, ConcurrentLedgerAccessStaysConsistent) {
    MemoryStore store;
    LedgerService service(store.accountStore(), store.transactionStore());

    const auto opened =
        service.openAccount(NewAccount{"Concurrent", Money::fromCents(0)});
    ASSERT_TRUE(std::holds_alternative<Account>(opened));
    const Account account = std::get<Account>(opened);

    constexpr int kWriterThreads = 4;
    constexpr int kRecordsPerWriter = 50;
    constexpr Money kAmount = Money::fromCents(100);

    std::atomic<int> failures{0};
    std::vector<std::thread> threads;
    threads.reserve(kWriterThreads + 2);

    for (int writer = 0; writer < kWriterThreads; ++writer) {
        threads.emplace_back([&service, &failures, account, writer] {
            for (int i = 0; i < kRecordsPerWriter; ++i) {
                const auto result = service.record(NewTransaction{
                    account.id, "concurrent", kAmount, writer * 1000 + i, {}});
                if (!std::holds_alternative<Transaction>(result)) {
                    failures.fetch_add(1, std::memory_order_relaxed);
                }
            }
        });
    }

    for (int reader = 0; reader < 2; ++reader) {
        threads.emplace_back([&service] {
            for (int i = 0; i < 200; ++i) {
                (void)service.accounts();
                (void)service.summary(GroupBy::Category);
            }
        });
    }

    for (auto& thread : threads) {
        thread.join();
    }

    EXPECT_EQ(failures.load(), 0);

    const auto finalAccount = service.account(account.id);
    ASSERT_TRUE(std::holds_alternative<Account>(finalAccount));
    EXPECT_EQ(std::get<Account>(finalAccount).balance.cents(),
              kWriterThreads * kRecordsPerWriter * kAmount.cents());
    EXPECT_EQ(service.transactions({}).size(),
              static_cast<std::size_t>(kWriterThreads * kRecordsPerWriter));
}

}  // namespace
