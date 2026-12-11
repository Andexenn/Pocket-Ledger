#pragma once

#include <json/json.h>

#include "pocketledger/domain/error.hpp"
#include "pocketledger/domain/types.hpp"

namespace pocketledger::http::codec {

Result<NewAccount> parseNewAccount(const Json::Value& body);
Result<NewTransaction> parseNewTransaction(const Json::Value& body);

Json::Value toJson(const Account& account);
Json::Value toJson(const Transaction& transaction);

}  // namespace pocketledger::http::codec
