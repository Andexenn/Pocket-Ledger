#pragma once

#include <memory>
#include <shared_mutex>
#include <vector>

#include "pocketledger/domain/error.hpp"
#include "pocketledger/domain/types.hpp"
#include "pocketledger/store/store.hpp"

namespace pocketledger {

class LedgerService {
  public:
    LedgerService(std::unique_ptr<IAccountStore> accounts,
                  std::unique_ptr<ITransactionStore> transactions);

    LedgerService(const LedgerService&) = delete;
    LedgerService& operator=(const LedgerService&) = delete;
    LedgerService(LedgerService&&) = delete;
    LedgerService& operator=(LedgerService&&) = delete;

    Result<Account> openAccount(const NewAccount& account);
    std::vector<Account> accounts() const;
    Result<Account> account(const AccountId& id) const;

    Result<Transaction> record(const NewTransaction& transaction);
    std::vector<Transaction> transactions(const TransactionFilter& filter) const;
    Status discard(const TransactionId& id);

    Result<Transfer> transfer(const AccountId& from, const AccountId& to,
                              Money amount);
    Summary summary(GroupBy by) const;

  private:
    mutable std::shared_mutex mu_;
    std::unique_ptr<IAccountStore> accounts_;
    std::unique_ptr<ITransactionStore> transactions_;
};

}  // namespace pocketledger
