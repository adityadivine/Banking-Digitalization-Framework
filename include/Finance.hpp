#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace banking {
using Money = std::int64_t;
inline constexpr Money moneyLimit = 100'000'000'000LL;
Money parseMoney(std::string_view text);
std::string currency(Money amount);
Money simpleInterest(Money principal, int basisPoints, int months);
Money compoundMaturity(Money principal, int basisPoints, int months);
Money monthlyPayment(Money principal, int basisPoints, int months);
}
