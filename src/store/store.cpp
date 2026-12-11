#include "pocketledger/store/store.hpp"

#include <unordered_map>
#include <utility>

namespace pocketledger {
namespace detail {

struct MemoryState {
    std::unordered_map<AccountId, Account> accounts;
    std::unordered_map<TransactionId, Transaction> transactions;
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
}  // namespace pocketledger
