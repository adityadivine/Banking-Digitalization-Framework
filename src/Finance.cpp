#include "Finance.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace banking {
namespace {
void checkTerms(Money principal, int rate, int months) {
    if (principal <= 0 || principal > moneyLimit || rate < 0 || rate > 10'000 ||
        months < 1 || months > 360) {
        throw std::invalid_argument("Use a positive principal, a rate of 0-100%, and 1-360 months.");
    }
}

Money rounded(long double value) {
    if (!std::isfinite(value) || value > moneyLimit) {
        throw std::invalid_argument("Calculated amount exceeds the simulation limit.");
    }
    return std::llround(value);
}
}

Money parseMoney(std::string_view text) {
    const auto dot = text.find('.');
    const auto whole = text.substr(0, dot);
    Money rupees = 0;
    if (whole.empty() || whole.front() < '0' || whole.front() > '9') {
        throw std::invalid_argument("Enter a nonnegative amount, for example 125.50.");
    }
    const auto result = std::from_chars(whole.data(), whole.data() + whole.size(), rupees);
    if (result.ec != std::errc{} || result.ptr != whole.data() + whole.size() ||
        rupees > moneyLimit / 100) {
        throw std::invalid_argument("Invalid amount or amount exceeds the simulation limit.");
    }
    Money amount = rupees * 100;
    if (dot != std::string_view::npos) {
        const auto fraction = text.substr(dot + 1);
        if (fraction.empty() || fraction.size() > 2) {
            throw std::invalid_argument("Use one or two digits after the decimal point.");
        }
        for (char digit : fraction) {
            if (digit < '0' || digit > '9') {
                throw std::invalid_argument("Invalid decimal amount.");
            }
        }
        amount += (fraction.front() - '0') * 10;
        if (fraction.size() == 2) {
            amount += fraction.back() - '0';
        }
    }
    if (amount > moneyLimit) {
        throw std::invalid_argument("Amount exceeds the simulation limit.");
    }
    return amount;
}

std::string currency(Money amount) {
    std::ostringstream output;
    output << "INR " << amount / 100 << '.' << std::setw(2) << std::setfill('0')
           << amount % 100;
    return output.str();
}

Money simpleInterest(Money principal, int rate, int months) {
    checkTerms(principal, rate, months);
    const Money numerator = principal * rate * months;
    return (numerator + 60'000) / 120'000;
}

Money compoundMaturity(Money principal, int rate, int months) {
    checkTerms(principal, rate, months);
    return rounded(principal * std::pow(1 + rate / 120'000.0L, months));
}

Money monthlyPayment(Money principal, int rate, int months) {
    checkTerms(principal, rate, months);
    if (rate == 0) {
        return std::max<Money>(1, (principal + months / 2) / months);
    }
    const long double monthlyRate = rate / 120'000.0L;
    return std::max<Money>(1, rounded(principal * monthlyRate /
        (-std::expm1(-months * std::log1p(monthlyRate)))));
}
}
