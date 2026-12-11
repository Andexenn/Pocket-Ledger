#include "pocketledger/app/ledger_service.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <ctime>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace pocketledger {
namespace {

Error makeError(ErrorCode code, std::string message) {
    return Error{code, std::move(message)};
}

std::string trim(std::string_view value) {
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) {
        return {};
    }
    const auto last = value.find_last_not_of(" \t\r\n");
    return std::string{value.substr(first, last - first + 1)};
}

std::string nextId(std::string_view prefix) {
    static std::atomic<std::uint64_t> counter{0};
    return std::string{prefix} + "-" + std::to_string(++counter);
}

Timestamp nowSeconds() {
    const auto now = std::chrono::system_clock::now();
    return std::chrono::duration_cast<std::chrono::seconds>(
               now.time_since_epoch())
        .count();
}

std::string monthKey(Timestamp timestamp) {
    const std::time_t seconds = static_cast<std::time_t>(timestamp);
    std::tm broken_down{};
#if defined(_WIN32)
    if (gmtime_s(&broken_down, &seconds) != 0) {
        return "unknown";
    }
#else
    if (gmtime_r(&seconds, &broken_down) == nullptr) {
        return "unknown";
    }
#endif
    char buffer[8] = {};
    if (std::strftime(buffer, sizeof(buffer), "%Y-%m", &broken_down) == 0) {
        return "unknown";
    }
    return buffer;
}

bool matches(const Transaction& transaction, const TransactionFilter& filter) {
    if (filter.accountId && transaction.accountId != *filter.accountId) {
        return false;
    }
    if (filter.category && transaction.category != *filter.category) {
        return false;
    }
    if (filter.from && transaction.timestamp < *filter.from) {
        return false;
    }
    if (filter.to && transaction.timestamp > *filter.to) {
        return false;
    }
    return true;
}

}  // namespace

LedgerService::LedgerService(std::unique_ptr<IAccountStore> accounts,
                             std::unique_ptr<ITransactionStore> transactions)
    : accounts_(std::move(accounts)), transactions_(std::move(transactions)) {
    if (!accounts_ || !transactions_) {
        throw std::invalid_argument("LedgerService requires both stores");
    }
}

Result<Account> LedgerService::openAccount(const NewAccount& account) {
    const std::string name = trim(account.name);
    if (name.empty()) {
        return makeError(ErrorCode::InvalidState, "account name is required");
    }
    if (account.balance < Money{}) {
        return makeError(ErrorCode::InvalidAmount,
                         "opening balance cannot be negative");
    }

    const Account created{nextId("acc"), name, account.balance};
    std::unique_lock lock{mu_};
    accounts_->save(created);
    return created;
}

std::vector<Account> LedgerService::accounts() const {
    std::shared_lock lock{mu_};
    auto result = accounts_->all();
    std::sort(result.begin(), result.end(),
              [](const Account& lhs, const Account& rhs) {
                  return lhs.id < rhs.id;
              });
    return result;
}

Result<Account> LedgerService::account(const AccountId& id) const {
    std::shared_lock lock{mu_};
    auto found = accounts_->find(id);
    if (!found) {
        return makeError(ErrorCode::NotFound, "account not found: " + id);
    }
    return *found;
}

Result<Transaction> LedgerService::record(const NewTransaction& transaction) {
    if (transaction.accountId.empty()) {
        return makeError(ErrorCode::UnknownAccount, "accountId is required");
    }
    if (transaction.amount == Money{}) {
        return makeError(ErrorCode::InvalidAmount, "amount cannot be zero");
    }

    const std::string category = trim(transaction.category);
    if (category.empty()) {
        return makeError(ErrorCode::InvalidState, "category is required");
    }

    std::unique_lock lock{mu_};
    auto account = accounts_->find(transaction.accountId);
    if (!account) {
        return makeError(ErrorCode::UnknownAccount,
                         "account not found: " + transaction.accountId);
    }

    const Transaction created{nextId("tx"),
                              transaction.accountId,
                              category,
                              transaction.amount,
                              transaction.timestamp == 0 ? nowSeconds()
                                                         : transaction.timestamp,
                              transaction.note};
    account->balance += created.amount;
    accounts_->save(*account);
    transactions_->insert(created);
    return created;
}

std::vector<Transaction> LedgerService::transactions(
    const TransactionFilter& filter) const {
    std::shared_lock lock{mu_};
    auto result = transactions_->all();
    result.erase(std::remove_if(result.begin(), result.end(),
                                [&filter](const Transaction& transaction) {
                                    return !matches(transaction, filter);
                                }),
                 result.end());
    std::sort(result.begin(), result.end(),
              [](const Transaction& lhs, const Transaction& rhs) {
                  if (lhs.timestamp != rhs.timestamp) {
                      return lhs.timestamp < rhs.timestamp;
                  }
                  return lhs.id < rhs.id;
              });
    return result;
}

Status LedgerService::discard(const TransactionId& id) {
    std::unique_lock lock{mu_};
    auto transaction = transactions_->find(id);
    if (!transaction) {
        return makeError(ErrorCode::NotFound, "transaction not found: " + id);
    }
    if (!transactions_->erase(id)) {
        return makeError(ErrorCode::NotFound, "transaction not found: " + id);
    }

    auto account = accounts_->find(transaction->accountId);
    if (!account) {
        return makeError(ErrorCode::UnknownAccount,
                         "account not found: " + transaction->accountId);
    }
    account->balance -= transaction->amount;
    accounts_->save(*account);
    return std::nullopt;
}

Result<Transfer> LedgerService::transfer(const AccountId& from,
                                         const AccountId& to, Money amount) {
    if (amount <= Money{}) {
        return makeError(ErrorCode::InvalidAmount,
                         "transfer amount must be positive");
    }
    if (from == to) {
        return makeError(ErrorCode::SameAccount,
                         "cannot transfer to the same account");
    }

    std::unique_lock lock{mu_};
    auto source = accounts_->find(from);
    if (!source) {
        return makeError(ErrorCode::UnknownAccount, "account not found: " + from);
    }
    auto destination = accounts_->find(to);
    if (!destination) {
        return makeError(ErrorCode::UnknownAccount, "account not found: " + to);
    }
    if (source->balance < amount) {
        return makeError(ErrorCode::InsufficientFunds,
                         "insufficient funds in account: " + from);
    }

    const Timestamp timestamp = nowSeconds();
    const Transaction debit{nextId("tx"), from, "transfer", -amount, timestamp,
                            "to " + to};
    const Transaction credit{nextId("tx"), to, "transfer", amount, timestamp,
                             "from " + from};

    source->balance -= amount;
    destination->balance += amount;
    accounts_->save(*source);
    accounts_->save(*destination);
    transactions_->insert(debit);
    transactions_->insert(credit);

    return Transfer{from, to, amount, debit.id, credit.id};
}

Summary LedgerService::summary(GroupBy by) const {
    std::shared_lock lock{mu_};
    Summary summary;

    for (const auto& transaction : transactions_->all()) {
        if (transaction.amount > Money{}) {
            summary.income += transaction.amount;
        } else if (transaction.amount < Money{}) {
            summary.expense -= transaction.amount;
        }

        const std::string key = by == GroupBy::Month
                                    ? monthKey(transaction.timestamp)
                                    : transaction.category;
        summary.groups[key] += transaction.amount;
    }
    return summary;
}

}  // namespace pocketledger
