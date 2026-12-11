#pragma once

#include <json/json.h>

#include <drogon/drogon.h>

#include "pocketledger/domain/error.hpp"

namespace pocketledger::http::envelope {

drogon::HttpStatusCode statusFor(ErrorCode code);

drogon::HttpResponsePtr make(const drogon::HttpRequestPtr& request,
                             Json::Value data,
                             drogon::HttpStatusCode status);

drogon::HttpResponsePtr ok(const drogon::HttpRequestPtr& request,
                           Json::Value data,
                           drogon::HttpStatusCode status =
                               drogon::k200OK);

drogon::HttpResponsePtr error(const drogon::HttpRequestPtr& request,
                              const Error& error);

}  // namespace pocketledger::http::envelope
