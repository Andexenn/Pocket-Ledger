#pragma once

#include <memory>

#include <drogon/plugins/Plugin.h>

#include "pocketledger/app/ledger_service.hpp"

namespace pocketledger {

class LedgerPlugin : public drogon::Plugin<LedgerPlugin> {
  public:
    void initAndStart(const Json::Value& config) override;
    void shutdown() override;

    LedgerService& service();
    const LedgerService& service() const;

  private:
    std::unique_ptr<LedgerService> service_;
};

void registerHttpAdvice();

}  // namespace pocketledger
