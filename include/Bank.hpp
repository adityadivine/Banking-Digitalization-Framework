#pragma once

#include "Finance.hpp"

#include <ctime>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace banking {
using Id = int;

enum class AccountType { Savings = 1, Current };
enum class AccountStatus { Open = 1, Frozen, Closed };
enum class Kind { Deposit = 1, Withdrawal, Transfer, FixedDeposit, Redemption, LoanCredit, Repayment };
enum class LoanType { Personal = 1, Education, Home };
enum class LoanStatus { Pending = 1, Approved, Rejected, Active, Repaid };

struct Profile {
    Id id{};
    std::string name, email, phone;
};

struct Account {
    Id id{}, owner{};
    AccountType type{};
    AccountStatus status{};
    Money balance{};
};

struct Transaction {
    Id id{};
    Kind kind{};
    Money amount{};
    std::time_t timestamp{};
    Id source{}, destination{};
};

struct FixedDeposit {
    Id id{}, account{};
    Money principal{}, maturity{};
    int rate{}, months{};
    std::time_t opened{}, due{};
    bool redeemed{};
};

struct Loan {
    Id id{}, account{};
    LoanType type{};
    LoanStatus status{};
    Money principal{}, emi{}, outstanding{};
    int rate{}, months{};
};

struct Rates {
    int fixedDeposit = 650;
    int personal = 1200;
    int education = 850;
    int home = 900;
};

class Bank {
public:
    class Session {
        friend class Bank;
        Session(const Bank* bank, Id customer) : bank_(bank), customer_(customer) {}
        const Bank* bank_;
        Id customer_;
    };

    explicit Bank(const std::filesystem::path& directory, Rates rates = {});
    ~Bank();
    Bank(const Bank&) = delete;
    Bank& operator=(const Bank&) = delete;

    bool needsAdministrator() const;
    void initializeAdministrator(const std::string& password);
    Session loginAdministrator(const std::string& password) const;
    Session loginCustomer(std::string email, const std::string& password) const;
    Id registerCustomer(Profile profile, const std::string& password);
    Profile profile(const Session&) const;
    void updateProfile(const Session&, Profile profile);
    void changePassword(const Session&, const std::string& current, const std::string& replacement);
    std::vector<Profile> customers(const Session&) const;

    Id openAccount(const Session&, AccountType);
    std::vector<Account> accounts(const Session&) const;
    void setFrozen(const Session&, Id account, bool frozen);
    void closeAccount(const Session&, Id account);
    Id moveMoney(const Session&, Kind, Id source, Id destination, Money amount);
    std::vector<Transaction> history(const Session&) const;

    int fixedDepositRate() const;
    Id openFixedDeposit(const Session&, Id account, Money principal, int months);
    void redeemFixedDeposit(const Session&, Id deposit);
    std::vector<FixedDeposit> fixedDeposits(const Session&) const;

    int loanRate(LoanType) const;
    Id applyForLoan(const Session&, Id account, LoanType, Money principal, int months, int rate);
    void reviewLoan(const Session&, Id loan, bool approve);
    void activateLoan(const Session&, Id loan);
    void repayLoan(const Session&, Id loan, Money amount);
    std::vector<Loan> loans(const Session&) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    Rates rates_;
    Id actor(const Session&) const;
    Id customer(const Session&) const;
    void requireAdministrator(const Session&) const;
};

std::string timestamp(std::time_t time);
}
