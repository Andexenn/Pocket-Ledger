#include "pocketledger/http/plugin.hpp"

#include <chrono>
#include <stdexcept>
#include <string>
#include <utility>

#include <drogon/drogon.h>
#include <drogon/utils/Utilities.h>

#include "pocketledger/store/store.hpp"

namespace pocketledger {
namespace {

constexpr const char* kRequestId = "requestId";
constexpr const char* kRequestStart = "requestStart";

}  // namespace

void LedgerPlugin::initAndStart(const Json::Value& config) {
    auto memory = std::make_unique<MemoryStore>();
    service_ = std::make_unique<LedgerService>(memory->accountStore(),
                                               memory->transactionStore());

    if (config.isMember("db_path")) {
        LOG_INFO << "PocketLedger db_path=" << config["db_path"].asString()
                 << " (SQLite adapter not built; using MemoryStore)";
    } else {
        LOG_INFO << "PocketLedger using MemoryStore";
    }
}

void LedgerPlugin::shutdown() { service_.reset(); }

LedgerService& LedgerPlugin::service() {
    if (!service_) {
        throw std::runtime_error("LedgerPlugin is not initialised");
    }
    return *service_;
}

const LedgerService& LedgerPlugin::service() const {
    if (!service_) {
        throw std::runtime_error("LedgerPlugin is not initialised");
    }
    return *service_;
}

void registerHttpAdvice() {
    using Clock = std::chrono::steady_clock;

    drogon::app().registerPreRoutingAdvice(
        [](const drogon::HttpRequestPtr& request, drogon::AdviceCallback&&,
           drogon::AdviceChainCallback&& chain) {
            request->attributes()->insert(kRequestId,
                                          drogon::utils::getUuid());
            request->attributes()->insert(kRequestStart, Clock::now());
            std::move(chain)();
        });

    drogon::app().registerPostHandlingAdvice(
        [](const drogon::HttpRequestPtr& request,
           const drogon::HttpResponsePtr& response) {
            const auto json = response->getJsonObject();
            if (!json || !json->isObject()) {
                return;
            }

            const auto& id = request->attributes()->get<std::string>(kRequestId);
            const auto start = request->attributes()->get<Clock::time_point>(
                kRequestStart);
            const auto elapsed =
                start == Clock::time_point{}
                    ? 0
                    : std::chrono::duration_cast<std::chrono::microseconds>(
                          Clock::now() - start)
                          .count();

            (*json)["meta"]["requestId"] = id;
            (*json)["meta"]["elapsedUs"] = static_cast<Json::Int64>(elapsed);
            response->setBody(json->toStyledString());
            LOG_INFO << "requestId=" << id << " elapsedUs=" << elapsed;
        });
}

}  // namespace pocketledger
