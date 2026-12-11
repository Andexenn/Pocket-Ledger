#include <memory>
#include <string>
#include <variant>
#include <vector>

#include <gtest/gtest.h>

#include "pocketledger/app/ledger_service.hpp"
#include "pocketledger/domain/error.hpp"
#include "pocketledger/domain/types.hpp"
#include "pocketledger/store/store.hpp"

namespace {

using namespace pocketledger;

template <class T>
T requireOk(Result<T> result, const char* what) {
    if (const auto* error = std::get_if<Error>(&result)) {
        ADD_FAILURE() << what << ": " << to_string(error->code) << " ("
                      << error->message << ')';
        return T{};
    }
    return std::get<T>(std::move(result));
}

template <class T>
void expectError(Result<T> result, ErrorCode code) {
    const auto* error = std::get_if<Error>(&result);
    ASSERT_NE(error, nullptr);
    EXPECT_EQ(error->code, code);
}

std::unique_ptr<LedgerService> makeService(MemoryStore& store) {
    return std::make_unique<LedgerService>(store.accountStore(),
                                           store.transactionStore());
}

TEST(Money, IsExactAndStronglyTyped) {
    const Money zero;
    const Money price = Money::fromCents(1234);
    const Money fee = Money::fromCents(66);

    EXPECT_EQ(price.cents(), 1234);
    EXPECT_EQ((price + fee).cents(), 1300);
    EXPECT_EQ((price - fee).cents(), 1168);
    EXPECT_EQ((-price).cents(), -1234);
    EXPECT_GT(price, fee);
    EXPECT_LT(fee, price);
    EXPECT_NE(price, zero);
    EXPECT_EQ(to_string(Money::fromCents(5)), "0.05");
    EXPECT_EQ(to_string(Money::fromCents(-5)), "-0.05");
    EXPECT_EQ(to_string(Money::fromCents(-123)), "-1.23");
}

TEST(MemoryStore, ViewsShareOneLifetime) {
    MemoryStore factory;
    auto writer = factory.accountStore();
    auto reader = factory.accountStore();
    auto ledger = factory.transactionStore();

    factory = MemoryStore{};  // The views must keep the shared state alive.

    writer->save(Account{"acc-1", "Cash", Money::fromCents(500)});
    const auto account = reader->find("acc-1");
    ASSERT_TRUE(account.has_value());
    EXPECT_EQ(account->name, "Cash");
    EXPECT_EQ(account->balance.cents(), 500);

    ledger->insert(Transaction{"tx-1", "acc-1", "food", Money::fromCents(-200),
                               100, "lunch"});
    EXPECT_TRUE(ledger->find("tx-1").has_value());
    EXPECT_EQ(ledger->all().size(), 1U);
    EXPECT_TRUE(ledger->erase("tx-1"));
    EXPECT_FALSE(ledger->erase("tx-1"));
}

TEST(LedgerService, OpensAndFindsAccounts) {
    MemoryStore store;
    auto service = makeService(store);

    const Account opened = requireOk(
        service->openAccount(NewAccount{"  Cash  ", Money::fromCents(10000)}),
        "openAccount");
    EXPECT_FALSE(opened.id.empty());
    EXPECT_EQ(opened.name, "Cash");
    EXPECT_EQ(opened.balance.cents(), 10000);

    const Account found = requireOk(service->account(opened.id), "account");
    EXPECT_EQ(found.id, opened.id);
    EXPECT_EQ(service->accounts().size(), 1U);

    expectError(service->account("missing"), ErrorCode::NotFound);
    expectError(service->openAccount(NewAccount{"", Money{}}),
                ErrorCode::InvalidState);
    expectError(service->openAccount(NewAccount{"Debt", Money::fromCents(-1)}),
                ErrorCode::InvalidAmount);
}

TEST(LedgerService, RecordsAndFiltersTransactions) {
    MemoryStore store;
    auto service = makeService(store);

    const Account account = requireOk(
        service->openAccount(NewAccount{"Cash", Money::fromCents(10000)}),
        "openAccount");

    const Transaction recorded = requireOk(
        service->record(NewTransaction{account.id, " food ", Money::fromCents(-2500),
                                       1000, "lunch"}),
        "record");
    EXPECT_EQ(recorded.category, "food");
    EXPECT_EQ(recorded.timestamp, 1000);
    EXPECT_EQ(recorded.amount.cents(), -2500);

    const Account updated = requireOk(service->account(account.id), "account");
    EXPECT_EQ(updated.balance.cents(), 7500);

    TransactionFilter filter;
    filter.accountId = account.id;
    filter.category = "food";
    filter.from = 1000;
    filter.to = 1000;
    const auto filtered = service->transactions(filter);
    ASSERT_EQ(filtered.size(), 1U);
    EXPECT_EQ(filtered.front().id, recorded.id);

    filter.category = "travel";
    EXPECT_TRUE(service->transactions(filter).empty());

    expectError(
        service->record(NewTransaction{"missing", "food", Money::fromCents(-1),
                                       0, {}}),
        ErrorCode::UnknownAccount);
    expectError(
        service->record(NewTransaction{account.id, "food", Money{}, 0, {}}),
        ErrorCode::InvalidAmount);
    expectError(
        service->record(NewTransaction{account.id, "  ", Money::fromCents(-1), 0,
                                       {}}),
        ErrorCode::InvalidState);
    expectError(
        service->record(NewTransaction{account.id, "food",
                                       Money::fromCents(-20000), 0, {}}),
        ErrorCode::InsufficientFunds);
}

TEST(LedgerService, DiscardReversesTheBalance) {
    MemoryStore store;
    auto service = makeService(store);

    const Account account = requireOk(
        service->openAccount(NewAccount{"Cash", Money::fromCents(10000)}),
        "openAccount");
    const Transaction transaction = requireOk(
        service->record(NewTransaction{account.id, "food", Money::fromCents(-2500),
                                       1000, "lunch"}),
        "record");

    EXPECT_EQ(service->discard(transaction.id), std::nullopt);
    const Account restored = requireOk(service->account(account.id), "account");
    EXPECT_EQ(restored.balance.cents(), 10000);
    EXPECT_TRUE(service->transactions({}).empty());

    const auto missing = service->discard(transaction.id);
    ASSERT_TRUE(missing.has_value());
    EXPECT_EQ(missing->code, ErrorCode::NotFound);
}

TEST(LedgerService, TransfersBetweenAccounts) {
    MemoryStore store;
    auto service = makeService(store);

    const Account from = requireOk(
        service->openAccount(NewAccount{"Cash", Money::fromCents(10000)}),
        "openAccount(from)");
    const Account to = requireOk(
        service->openAccount(NewAccount{"Bank", Money::fromCents(1000)}),
        "openAccount(to)");

    const Transfer transfer = requireOk(
        service->transfer(from.id, to.id, Money::fromCents(2500)), "transfer");
    EXPECT_EQ(transfer.from, from.id);
    EXPECT_EQ(transfer.to, to.id);
    EXPECT_NE(transfer.debitId, transfer.creditId);

    EXPECT_EQ(requireOk(service->account(from.id), "from").balance.cents(), 7500);
    EXPECT_EQ(requireOk(service->account(to.id), "to").balance.cents(), 3500);

    const auto rows = service->transactions({});
    ASSERT_EQ(rows.size(), 2U);
    int debits = 0;
    int credits = 0;
    for (const auto& row : rows) {
        EXPECT_EQ(row.category, "transfer");
        if (row.amount.cents() == -2500) {
            ++debits;
            EXPECT_EQ(row.accountId, from.id);
        } else if (row.amount.cents() == 2500) {
            ++credits;
            EXPECT_EQ(row.accountId, to.id);
        }
    }
    EXPECT_EQ(debits, 1);
    EXPECT_EQ(credits, 1);
}

TEST(LedgerService, RejectsInvalidTransfers) {
    MemoryStore store;
    auto service = makeService(store);

    const Account from = requireOk(
        service->openAccount(NewAccount{"Cash", Money::fromCents(1000)}),
        "openAccount(from)");
    const Account to = requireOk(
        service->openAccount(NewAccount{"Bank", Money::fromCents(1000)}),
        "openAccount(to)");

    expectError(service->transfer(from.id, from.id, Money::fromCents(1)),
                ErrorCode::SameAccount);
    expectError(service->transfer(from.id, to.id, Money::fromCents(5000)),
                ErrorCode::InsufficientFunds);
    expectError(service->transfer(from.id, to.id, Money::fromCents(-1)),
                ErrorCode::InvalidAmount);
    expectError(service->transfer(from.id, "missing", Money::fromCents(1)),
                ErrorCode::UnknownAccount);

    EXPECT_EQ(requireOk(service->account(from.id), "from").balance.cents(), 1000);
    EXPECT_EQ(requireOk(service->account(to.id), "to").balance.cents(), 1000);
}

TEST(LedgerService, SummarisesByCategoryAndMonth) {
    MemoryStore store;
    auto service = makeService(store);

    const Account account = requireOk(
        service->openAccount(NewAccount{"Cash", Money::fromCents(10000)}),
        "openAccount");
    requireOk(service->record(NewTransaction{account.id, "salary",
                                             Money::fromCents(5000), 1000000000,
                                             "pay"}),
              "record salary");
    requireOk(service->record(NewTransaction{account.id, "food",
                                             Money::fromCents(-2000), 1000000000,
                                             "market"}),
              "record food");
    requireOk(service->record(NewTransaction{account.id, "food",
                                             Money::fromCents(-500), 1000000000,
                                             "coffee"}),
              "record coffee");

    const Summary byCategory = service->summary(GroupBy::Category);
    EXPECT_EQ(byCategory.income.cents(), 5000);
    EXPECT_EQ(byCategory.expense.cents(), 2500);
    EXPECT_EQ(byCategory.net().cents(), 2500);
    ASSERT_EQ(byCategory.groups.size(), 2U);
    EXPECT_EQ(byCategory.groups.at("salary").cents(), 5000);
    EXPECT_EQ(byCategory.groups.at("food").cents(), -2500);

    const Summary byMonth = service->summary(GroupBy::Month);
    ASSERT_EQ(byMonth.groups.size(), 1U);
    EXPECT_EQ(byMonth.groups.at("2001-09").cents(), 2500);
}

}  // namespace
