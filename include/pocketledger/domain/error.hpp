#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <variant>

namespace pocketledger {

enum class ErrorCode {
    NotFound,
    UnknownAccount,
    InvalidAmount,
    InvalidState,
    SameAccount,
    InsufficientFunds,
    StorageFailure,
};

struct Error {
    ErrorCode code;
    std::string message;
};

template <typename T>
using Result = std::variant<T, Error>;

using Status = std::optional<Error>;

inline std::string_view to_string(ErrorCode code) noexcept {
    switch (code) {
        case ErrorCode::NotFound:
            return "not_found";
        case ErrorCode::UnknownAccount:
            return "unknown_account";
        case ErrorCode::InvalidAmount:
            return "invalid_amount";
        case ErrorCode::InvalidState:
            return "invalid_state";
        case ErrorCode::SameAccount:
            return "same_account";
        case ErrorCode::InsufficientFunds:
            return "insufficient_funds";
        case ErrorCode::StorageFailure:
            return "storage_failure";
    }
    return "unknown_error";
}

inline bool is_error(ErrorCode code, const Error& error) noexcept {
    return error.code == code;
}

}  // namespace pocketledger
