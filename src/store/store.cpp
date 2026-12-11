#include "pocketledger/store/store.hpp"

#include <stdexcept>
#include <unordered_map>
#include <utility>

namespace pocketledger {
namespace detail {

struct MemoryState {
    std::unordered_map<AccountId, Account> accounts;
    std::unordered_map<TransactionId, Transaction> transactions;
};

struct InstrumentedState {
    std::unique_ptr<IAccountStore> accounts;
    std::unique_ptr<ITransactionStore> transactions;
    StoreCallCounts counts;
};

}  // namespace detail

namespace {

class MemoryAccountStore final : public IAccountStore {
  public:
    explicit MemoryAccountStore(std::shared_ptr<detail::MemoryState> state)
        : state_(std::move(state)) {}

    void save(const Account& account) override {
        state_->accounts.insert_or_assign(account.id, account);
    }

    bool erase(const AccountId& id) override {
        return state_->accounts.erase(id) != 0;
    }

    std::optional<Account> find(const AccountId& id) const override {
        const auto it = state_->accounts.find(id);
        if (it == state_->accounts.end()) {
            return std::nullopt;
        }
        return it->second;
    }

    std::vector<Account> all() const override {
        std::vector<Account> result;
        result.reserve(state_->accounts.size());
        for (const auto& entry : state_->accounts) {
            result.push_back(entry.second);
        }
        return result;
    }

  private:
    std::shared_ptr<detail::MemoryState> state_;
};

class MemoryTransactionStore final : public ITransactionStore {
  public:
    explicit MemoryTransactionStore(std::shared_ptr<detail::MemoryState> state)
        : state_(std::move(state)) {}

    void insert(const Transaction& transaction) override {
        state_->transactions.insert_or_assign(transaction.id, transaction);
    }

    bool erase(const TransactionId& id) override {
        return state_->transactions.erase(id) != 0;
    }

    std::optional<Transaction> find(const TransactionId& id) const override {
        const auto it = state_->transactions.find(id);
        if (it == state_->transactions.end()) {
            return std::nullopt;
        }
        return it->second;
    }

    std::vector<Transaction> all() const override {
        std::vector<Transaction> result;
        result.reserve(state_->transactions.size());
        for (const auto& entry : state_->transactions) {
            result.push_back(entry.second);
        }
        return result;
    }

  private:
    std::shared_ptr<detail::MemoryState> state_;
};

class InstrumentedAccountStore final : public IAccountStore {
  public:
    explicit InstrumentedAccountStore(
        std::shared_ptr<detail::InstrumentedState> state)
        : state_(std::move(state)) {}

    void save(const Account& account) override {
        ++state_->counts.accountSave;
        state_->accounts->save(account);
    }

    bool erase(const AccountId& id) override {
        ++state_->counts.accountErase;
        return state_->accounts->erase(id);
    }

    std::optional<Account> find(const AccountId& id) const override {
        ++state_->counts.accountFind;
        return state_->accounts->find(id);
    }

    std::vector<Account> all() const override {
        ++state_->counts.accountAll;
        return state_->accounts->all();
    }

  private:
    std::shared_ptr<detail::InstrumentedState> state_;
};

class InstrumentedTransactionStore final : public ITransactionStore {
  public:
    explicit InstrumentedTransactionStore(
        std::shared_ptr<detail::InstrumentedState> state)
        : state_(std::move(state)) {}

    void insert(const Transaction& transaction) override {
        ++state_->counts.transactionInsert;
        state_->transactions->insert(transaction);
    }

    bool erase(const TransactionId& id) override {
        ++state_->counts.transactionErase;
        return state_->transactions->erase(id);
    }

    std::optional<Transaction> find(const TransactionId& id) const override {
        ++state_->counts.transactionFind;
        return state_->transactions->find(id);
    }

    std::vector<Transaction> all() const override {
        ++state_->counts.transactionAll;
        return state_->transactions->all();
    }

  private:
    std::shared_ptr<detail::InstrumentedState> state_;
};

}  // namespace

MemoryStore::MemoryStore() : state_(std::make_shared<detail::MemoryState>()) {}

MemoryStore::~MemoryStore() = default;

MemoryStore::MemoryStore(MemoryStore&&) noexcept = default;

MemoryStore& MemoryStore::operator=(MemoryStore&&) noexcept = default;

std::unique_ptr<IAccountStore> MemoryStore::accountStore() {
    return std::make_unique<MemoryAccountStore>(state_);
}

std::unique_ptr<ITransactionStore> MemoryStore::transactionStore() {
    return std::make_unique<MemoryTransactionStore>(state_);
}

InstrumentedStore::InstrumentedStore(
    std::unique_ptr<IAccountStore> accounts,
    std::unique_ptr<ITransactionStore> transactions)
    : state_(std::make_shared<detail::InstrumentedState>()) {
    if (!accounts || !transactions) {
        throw std::invalid_argument("InstrumentedStore requires both stores");
    }
    state_->accounts = std::move(accounts);
    state_->transactions = std::move(transactions);
}

InstrumentedStore::~InstrumentedStore() = default;

InstrumentedStore::InstrumentedStore(InstrumentedStore&&) noexcept = default;

InstrumentedStore& InstrumentedStore::operator=(InstrumentedStore&&) noexcept =
    default;

std::unique_ptr<IAccountStore> InstrumentedStore::accountStore() {
    return std::make_unique<InstrumentedAccountStore>(state_);
}

std::unique_ptr<ITransactionStore> InstrumentedStore::transactionStore() {
    return std::make_unique<InstrumentedTransactionStore>(state_);
}

const StoreCallCounts& InstrumentedStore::counts() const noexcept {
    return state_->counts;
}

}  // namespace pocketledger
