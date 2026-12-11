#include "pocketledger/http/envelope.hpp"

#include <chrono>
#include <string>
#include <utility>

namespace pocketledger::http::envelope {
namespace {

std::string requestId(const drogon::HttpRequestPtr& request) {
    const auto& value =
        request->attributes()->get<std::string>("requestId");
    return value.empty() ? "unknown" : value;
}

long long elapsedUs(const drogon::HttpRequestPtr& request) {
    using Clock = std::chrono::steady_clock;
    const auto start = request->attributes()->get<Clock::time_point>(
        "requestStart");
    if (start == Clock::time_point{}) {
        return 0;
    }
    return std::chrono::duration_cast<std::chrono::microseconds>(
               Clock::now() - start)
        .count();
}

Json::Value meta(const drogon::HttpRequestPtr& request) {
    Json::Value value;
    value["requestId"] = requestId(request);
    value["elapsedUs"] = static_cast<Json::Int64>(elapsedUs(request));
    return value;
}

}  // namespace

drogon::HttpStatusCode statusFor(ErrorCode code) {
    switch (code) {
        case ErrorCode::NotFound:
        case ErrorCode::UnknownAccount:
            return drogon::k404NotFound;
        case ErrorCode::InvalidAmount:
        case ErrorCode::InvalidState:
        case ErrorCode::SameAccount:
            return drogon::k400BadRequest;
        case ErrorCode::InsufficientFunds:
            return drogon::k409Conflict;
        case ErrorCode::StorageFailure:
            return drogon::k500InternalServerError;
    }
    return drogon::k500InternalServerError;
}

drogon::HttpResponsePtr make(const drogon::HttpRequestPtr& request,
                             Json::Value data,
                             drogon::HttpStatusCode status) {
    Json::Value root;
    root["ok"] = static_cast<int>(status) < 400;
    root["data"] = std::move(data);
    root["meta"] = meta(request);

    auto response = drogon::HttpResponse::newHttpJsonResponse(root);
    response->setStatusCode(status);
    return response;
}

drogon::HttpResponsePtr ok(const drogon::HttpRequestPtr& request,
                           Json::Value data, drogon::HttpStatusCode status) {
    return make(request, std::move(data), status);
}

drogon::HttpResponsePtr error(const drogon::HttpRequestPtr& request,
                              const Error& error) {
    Json::Value data;
    data["code"] = std::string{to_string(error.code)};
    data["message"] = error.message;
    return make(request, std::move(data), statusFor(error.code));
}

}  // namespace pocketledger::http::envelope
