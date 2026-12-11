#include "pocketledger/http/codec.hpp"

#include <string>

namespace pocketledger::http::codec {
namespace {

Error invalid(std::string message) {
    return Error{ErrorCode::InvalidState, std::move(message)};
}

}  // namespace

Result<NewAccount> parseNewAccount(const Json::Value& body) {
    if (!body.isObject()) {
        return invalid("request body must be a JSON object");
    }
    if (!body["name"].isString() || body["name"].asString().empty()) {
        return invalid("name is required");
    }
    if (!body["balance"].isInt64()) {
        return Error{ErrorCode::InvalidAmount,
                     "balance must be an integer number of cents"};
    }

    NewAccount account;
    account.name = body["name"].asString();
    account.balance = Money::fromCents(body["balance"].asInt64());
    return account;
}

Result<NewTransaction> parseNewTransaction(const Json::Value& body) {
    if (!body.isObject()) {
        return invalid("request body must be a JSON object");
    }
    if (!body["accountId"].isString() || body["accountId"].asString().empty()) {
        return Error{ErrorCode::UnknownAccount, "accountId is required"};
    }
    if (!body["category"].isString() || body["category"].asString().empty()) {
        return invalid("category is required");
    }
    if (!body["amount"].isInt64()) {
        return Error{ErrorCode::InvalidAmount,
                     "amount must be an integer number of cents"};
    }

    NewTransaction transaction;
    transaction.accountId = body["accountId"].asString();
    transaction.category = body["category"].asString();
    transaction.amount = Money::fromCents(body["amount"].asInt64());
    transaction.note = body.get("note", "").asString();

    if (body.isMember("timestamp")) {
        if (!body["timestamp"].isInt64()) {
            return invalid("timestamp must be an integer");
        }
        transaction.timestamp = body["timestamp"].asInt64();
    }
    return transaction;
}

Json::Value toJson(const Account& account) {
    Json::Value value;
    value["id"] = account.id;
    value["name"] = account.name;
    value["balance"] = static_cast<Json::Int64>(account.balance.cents());
    return value;
}

Json::Value toJson(const Transaction& transaction) {
    Json::Value value;
    value["id"] = transaction.id;
    value["accountId"] = transaction.accountId;
    value["category"] = transaction.category;
    value["amount"] = transaction.amount.cents();
    value["timestamp"] = static_cast<Json::Int64>(transaction.timestamp);
    value["note"] = transaction.note;
    return value;
}

}  // namespace pocketledger::http::codec
