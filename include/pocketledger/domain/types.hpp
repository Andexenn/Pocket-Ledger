#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace pocketledger {

// Strong money type: integer cents, never floating point. The constructor is
// explicit so Money{} + 1 does not compile by accident.
class Money {
  public:
    constexpr Money() noexcept = default;
    constexpr explicit Money(std::int64_t cents) noexcept : cents_(cents) {}

    static constexpr Money fromCents(std::int64_t cents) noexcept {
        return Money{cents};
    }

    constexpr std::int64_t cents() const noexcept { return cents_; }

    constexpr Money operator-() const noexcept { return Money{-cents_}; }

    constexpr Money& operator+=(Money rhs) noexcept {
        cents_ += rhs.cents_;
        return *this;
    }

    constexpr Money& operator-=(Money rhs) noexcept {
        cents_ -= rhs.cents_;
        return *this;
    }

    friend constexpr Money operator+(Money lhs, Money rhs) noexcept {
        return lhs += rhs;
    }

    friend constexpr Money operator-(Money lhs, Money rhs) noexcept {
        return lhs -= rhs;
    }

    friend constexpr bool operator==(Money lhs, Money rhs) noexcept {
        return lhs.cents_ == rhs.cents_;
    }

    friend constexpr bool operator!=(Money lhs, Money rhs) noexcept {
        return !(lhs == rhs);
    }

    friend constexpr bool operator<(Money lhs, Money rhs) noexcept {
        return lhs.cents_ < rhs.cents_;
    }

    friend constexpr bool operator>(Money lhs, Money rhs) noexcept {
        return rhs < lhs;
    }

    friend constexpr bool operator<=(Money lhs, Money rhs) noexcept {
        return !(rhs < lhs);
    }

    friend constexpr bool operator>=(Money lhs, Money rhs) noexcept {
        return !(lhs < rhs);
    }

  private:
    std::int64_t cents_ = 0;
};

inline std::string to_string(Money money) {
    const std::int64_t cents = money.cents();
    const bool negative = cents < 0;
    const std::uint64_t magnitude =
        negative ? static_cast<std::uint64_t>(-(cents + 1)) + 1U
                 : static_cast<std::uint64_t>(cents);
    std::string value = negative ? "-" : "";
    value += std::to_string(magnitude / 100U);
    value += '.';
    const std::uint64_t fraction = magnitude % 100U;
    if (fraction < 10U) {
        value += '0';
    }
    value += std::to_string(fraction);
    return value;
}

using AccountId = std::string;
using TransactionId = std::string;
using Timestamp = std::int64_t;  // Unix seconds, UTC.

struct NewAccount {
    std::string name;
    Money balance{};
};

struct Account {
    AccountId id;
    std::string name;
    Money balance{};
};

struct NewTransaction {
    AccountId accountId;
    std::string category;
    Money amount{};
    Timestamp timestamp = 0;  // 0 means "use the current time".
    std::string note;
};

struct Transaction {
    TransactionId id;
    AccountId accountId;
    std::string category;
    Money amount{};
    Timestamp timestamp = 0;
    std::string note;
};

struct TransactionFilter {
    std::optional<AccountId> accountId;
    std::optional<std::string> category;
    std::optional<Timestamp> from;  // Inclusive.
    std::optional<Timestamp> to;    // Inclusive.
};

struct Transfer {
    AccountId from;
    AccountId to;
    Money amount{};
    TransactionId debitId;
    TransactionId creditId;
};

enum class GroupBy {
    Category,
    Month,
};

struct Summary {
    Money income{};
    Money expense{};  // Positive magnitude of all negative transaction amounts.
    std::map<std::string, Money> groups;

    constexpr Money net() const noexcept { return income - expense; }
};

}  // namespace pocketledger
