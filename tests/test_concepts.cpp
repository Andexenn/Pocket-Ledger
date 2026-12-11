#include <cstdlib>
#include <memory>
#include <optional>
#include <variant>

#include <gtest/gtest.h>

#include "pocketledger/app/ledger_service.hpp"
#include "pocketledger/domain/types.hpp"
#include "pocketledger/store/store.hpp"

namespace {

using namespace pocketledger;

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

TEST(Concept02PointerVsReference, ReferenceSeesMutationAndOptionalIsNotAPointer) {
    Account account{"acc-1", "Cash", Money::fromCents(100)};
    Account& reference = account;
    reference.balance += Money::fromCents(50);
    EXPECT_EQ(account.balance.cents(), 150);

    std::optional<Account> maybe;
    EXPECT_FALSE(maybe.has_value());

    maybe = Account{"acc-2", "Bank", Money::fromCents(250)};
    ASSERT_TRUE(maybe.has_value());
    EXPECT_EQ(maybe->id, "acc-2");
    EXPECT_EQ(maybe->balance.cents(), 250);
}

struct VirtualBase {
    explicit VirtualBase(bool* destroyed) : destroyed_(destroyed) {}
    virtual ~VirtualBase() { *destroyed_ = true; }
    virtual int value() const { return 1; }

  private:
    bool* destroyed_;
};

struct VirtualDerived : VirtualBase {
    using VirtualBase::VirtualBase;
    ~VirtualDerived() override { derived_destroyed = true; }
    int value() const override { return 2; }

    static bool derived_destroyed;
};

bool VirtualDerived::derived_destroyed = false;

TEST(Concept03Virtual, DispatchAndBaseDeleteRunTheDerivedDestructor) {
    bool base_destroyed = false;
    VirtualDerived::derived_destroyed = false;

    VirtualBase* object = new VirtualDerived(&base_destroyed);
    EXPECT_EQ(object->value(), 2);
    delete object;

    EXPECT_TRUE(base_destroyed);
    EXPECT_TRUE(VirtualDerived::derived_destroyed);
}

TEST(InstrumentedStore, CountsCallsInFrontOfMemoryStore) {
    MemoryStore memory;
    InstrumentedStore instrumented(memory.accountStore(),
                                   memory.transactionStore());
    LedgerService service(instrumented.accountStore(),
                          instrumented.transactionStore());

    const auto opened =
        service.openAccount(NewAccount{"Cash", Money::fromCents(1000)});
    ASSERT_TRUE(std::holds_alternative<Account>(opened));
    const Account account = std::get<Account>(opened);
    EXPECT_EQ(instrumented.counts().accountSave, 1U);

    const auto fetched = service.account(account.id);
    ASSERT_TRUE(std::holds_alternative<Account>(fetched));
    EXPECT_EQ(instrumented.counts().accountFind, 1U);

    EXPECT_EQ(service.accounts().size(), 1U);
    EXPECT_EQ(instrumented.counts().accountAll, 1U);

    const auto recorded =
        service.record(NewTransaction{account.id, "food", Money::fromCents(-250),
                                      1000, "lunch"});
    ASSERT_TRUE(std::holds_alternative<Transaction>(recorded));
    const Transaction transaction = std::get<Transaction>(recorded);
    EXPECT_EQ(instrumented.counts().accountFind, 2U);
    EXPECT_EQ(instrumented.counts().accountSave, 2U);
    EXPECT_EQ(instrumented.counts().transactionInsert, 1U);

    EXPECT_EQ(service.transactions({}).size(), 1U);
    EXPECT_EQ(instrumented.counts().transactionAll, 1U);

    EXPECT_EQ(service.discard(transaction.id), std::nullopt);
    EXPECT_EQ(instrumented.counts().transactionFind, 1U);
    EXPECT_EQ(instrumented.counts().transactionErase, 1U);
    EXPECT_EQ(instrumented.counts().accountFind, 3U);
    EXPECT_EQ(instrumented.counts().accountSave, 3U);
}

}  // namespace
