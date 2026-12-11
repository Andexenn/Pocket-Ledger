#pragma once

#include <functional>
#include <string>
#include <vector>

#include "pocketledger/domain/types.hpp"

namespace pocketledger {

using TransactionPredicate = std::function<bool(const Transaction&)>;

class Aggregator {
  public:
    static Summary aggregate(const std::vector<Transaction>& transactions,
                             GroupBy by);
    static Money sumIf(const std::vector<Transaction>& transactions,
                       const TransactionPredicate& predicate);

  private:
    static std::string groupKey(const Transaction& transaction, GroupBy by);
    static std::string monthKey(Timestamp timestamp);
};

}  // namespace pocketledger
