#include <chrono>
#include <functional>
#include <string>
#include <utility>
#include <variant>

#include <drogon/HttpController.h>

#include "pocketledger/domain/error.hpp"
#include "pocketledger/http/codec.hpp"
#include "pocketledger/http/envelope.hpp"
#include "pocketledger/http/plugin.hpp"

namespace {

using namespace drogon;
using namespace pocketledger;

const auto kStartedAt = std::chrono::steady_clock::now();

Error storageError(const std::exception& error) {
    return Error{ErrorCode::StorageFailure, error.what()};
}

class HealthController : public drogon::HttpController<HealthController> {
  public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(HealthController::health, "/api/health", Get);
    METHOD_LIST_END

    void health(const HttpRequestPtr& request,
                std::function<void(const HttpResponsePtr&)>&& callback) {
        const auto uptime = std::chrono::duration_cast<std::chrono::seconds>(
                                std::chrono::steady_clock::now() - kStartedAt)
                                .count();
        Json::Value data;
        data["ok"] = true;
        data["uptimeS"] = static_cast<Json::Int64>(uptime);
        callback(http::envelope::ok(request, std::move(data)));
    }
};

class AccountController : public drogon::HttpController<AccountController> {
  public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(AccountController::create, "/api/accounts", Post);
    ADD_METHOD_TO(AccountController::get, "/api/accounts/{}", Get);
    METHOD_LIST_END

    void create(const HttpRequestPtr& request,
                std::function<void(const HttpResponsePtr&)>&& callback) {
        try {
            const auto body = request->getJsonObject();
            if (!body) {
                callback(http::envelope::error(
                    request,
                    Error{ErrorCode::InvalidState,
                          "request body must be a JSON object"}));
                return;
            }

            auto parsed = http::codec::parseNewAccount(*body);
            if (const auto* error = std::get_if<Error>(&parsed)) {
                callback(http::envelope::error(request, *error));
                return;
            }

            auto* plugin = app().getPlugin<LedgerPlugin>();
            if (!plugin) {
                callback(http::envelope::error(
                    request, Error{ErrorCode::StorageFailure,
                                   "LedgerPlugin is unavailable"}));
                return;
            }

            auto result = plugin->service().openAccount(
                std::get<NewAccount>(std::move(parsed)));
            if (const auto* error = std::get_if<Error>(&result)) {
                callback(http::envelope::error(request, *error));
                return;
            }
            callback(http::envelope::ok(
                request, http::codec::toJson(std::get<Account>(result)),
                k201Created));
        } catch (const std::exception& error) {
            callback(http::envelope::error(request, storageError(error)));
        }
    }

    void get(const HttpRequestPtr& request,
             std::function<void(const HttpResponsePtr&)>&& callback,
             std::string id) {
        try {
            auto* plugin = app().getPlugin<LedgerPlugin>();
            if (!plugin) {
                callback(http::envelope::error(
                    request, Error{ErrorCode::StorageFailure,
                                   "LedgerPlugin is unavailable"}));
                return;
            }

            auto result = plugin->service().account(id);
            if (const auto* error = std::get_if<Error>(&result)) {
                callback(http::envelope::error(request, *error));
                return;
            }

            Json::Value data =
                http::codec::toJson(std::get<Account>(result));
            TransactionFilter filter;
            filter.accountId = id;
            Json::Value rows(Json::arrayValue);
            for (const auto& transaction :
                 plugin->service().transactions(filter)) {
                rows.append(http::codec::toJson(transaction));
            }
            data["transactions"] = std::move(rows);
            callback(http::envelope::ok(request, std::move(data)));
        } catch (const std::exception& error) {
            callback(http::envelope::error(request, storageError(error)));
        }
    }
};

class TransactionController
    : public drogon::HttpController<TransactionController> {
  public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(TransactionController::create, "/api/transactions", Post);
    METHOD_LIST_END

    void create(const HttpRequestPtr& request,
                std::function<void(const HttpResponsePtr&)>&& callback) {
        try {
            const auto body = request->getJsonObject();
            if (!body) {
                callback(http::envelope::error(
                    request,
                    Error{ErrorCode::InvalidState,
                          "request body must be a JSON object"}));
                return;
            }

            auto parsed = http::codec::parseNewTransaction(*body);
            if (const auto* error = std::get_if<Error>(&parsed)) {
                callback(http::envelope::error(request, *error));
                return;
            }

            auto* plugin = app().getPlugin<LedgerPlugin>();
            if (!plugin) {
                callback(http::envelope::error(
                    request, Error{ErrorCode::StorageFailure,
                                   "LedgerPlugin is unavailable"}));
                return;
            }

            auto result = plugin->service().record(
                std::get<NewTransaction>(std::move(parsed)));
            if (const auto* error = std::get_if<Error>(&result)) {
                callback(http::envelope::error(request, *error));
                return;
            }
            callback(http::envelope::ok(
                request, http::codec::toJson(std::get<Transaction>(result)),
                k201Created));
        } catch (const std::exception& error) {
            callback(http::envelope::error(request, storageError(error)));
        }
    }
};

}  // namespace
