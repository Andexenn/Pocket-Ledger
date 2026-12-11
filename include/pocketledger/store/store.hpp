#pragma once

#include <memory>
#include <optional>
#include <vector>

#include "pocketledger/domain/types.hpp"

namespace pocketledger {

class IAccountStore {
  public:
    virtual ~IAccountStore() = default;

    // Insert or replace an account. The service serialises mutations.
    virtual void save(const Account& account) = 0;
    virtual bool erase(const AccountId& id) = 0;
    virtual std::optional<Account> find(const AccountId& id) const = 0;
    virtual std::vector<Account> all() const = 0;
};

class ITransactionStore {
  public:
    virtual ~ITransactionStore() = default;

    virtual void insert(const Transaction& transaction) = 0;
    virtual bool erase(const TransactionId& id) = 0;
    virtual std::optional<Transaction> find(const TransactionId& id) const = 0;
    virtual std::vector<Transaction> all() const = 0;
};

namespace detail {
struct MemoryState;
}

// In-memory adapter pair. The two views share one state, which is kept alive
// even after the factory object goes out of scope.
class MemoryStore {
  public:
    MemoryStore();
    ~MemoryStore();

    MemoryStore(const MemoryStore&) = delete;
    MemoryStore& operator=(const MemoryStore&) = delete;
    MemoryStore(MemoryStore&&) noexcept;
    MemoryStore& operator=(MemoryStore&&) noexcept;

    std::unique_ptr<IAccountStore> accountStore();
    std::unique_ptr<ITransactionStore> transactionStore();

  private:
    std::shared_ptr<detail::MemoryState> state_;
};
}  // namespace pocketledger
