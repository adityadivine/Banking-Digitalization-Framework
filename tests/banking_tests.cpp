#include "Bank.hpp"

#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {
using namespace banking;
namespace fs = std::filesystem;

void require(bool condition, std::string_view message) {
    if (!condition) throw std::runtime_error(std::string(message));
}

template<class Exception = std::invalid_argument, class Action>
void rejects(Action action) {
    try {
        action();
    } catch (const Exception&) {
        return;
    }
    throw std::runtime_error("Expected operation to fail.");
}

class TestDirectory {
public:
    TestDirectory() {
        const auto suffix = std::chrono::steady_clock::now().time_since_epoch().count();
        path = fs::current_path() / ("bank-test-" + std::to_string(suffix));
        require(fs::create_directory(path), "Could not create test directory.");
    }
    ~TestDirectory() {
        std::error_code error;
        fs::remove_all(path, error);
    }
    fs::path path;
};

void financeCases() {
    require(parseMoney("120.5") == 12050, "One decimal digit.");
    require(parseMoney("0.01") == 1 && parseMoney("0") == 0, "Minor units.");
    require(parseMoney("1000000000") == moneyLimit, "Maximum input.");
    require(currency(12345) == "INR 123.45", "Currency formatting.");
    for (auto input : {"", "-1", "+1", "NaN", "1.", "1.001", "2e3", "1,000", "1000000000.01"}) {
        rejects([&] { parseMoney(input); });
    }
    require(simpleInterest(100000, 500, 12) == 5000, "Annual simple interest.");
    require(compoundMaturity(100000, 1200, 12) == 112683, "Monthly compounding.");
    require(monthlyPayment(10000000, 1200, 12) == 888488, "Known amortizing payment.");
    require(monthlyPayment(120000, 0, 12) == 10000, "Zero-rate payment.");
    rejects([] { monthlyPayment(500, 100, 0); });
    rejects([] { compoundMaturity(moneyLimit, 10000, 360); });
}

void bankCases() {
    const TestDirectory directory;
    constexpr auto adminPassword = "Fictional admin 2027";
    constexpr auto customerPassword = "Fictional customer 2027";
    constexpr auto newPassword = "New customer password";
    Id primary{}, secondary{}, loan{}, deposit{};
    std::size_t entries{};

    {
        Bank bank(directory.path);
        require(bank.needsAdministrator(), "Initial administrator setup expected.");
        rejects<std::runtime_error>([&] { Bank second(directory.path); });
        rejects([&] { bank.initializeAdministrator("short"); });
        bank.initializeAdministrator(adminPassword);
        const auto admin = bank.loginAdministrator(adminPassword);
        rejects([&] { bank.loginAdministrator("incorrect password"); });
        rejects([&] { bank.initializeAdministrator(customerPassword); });

        require(bank.registerCustomer({0, "Tara Example", "tara@example.test", "+91 1111111111"},
                                      customerPassword) == 1, "First customer ID.");
        bank.registerCustomer({0, "Dev Example", "dev@example.test", "2222222222"}, customerPassword);
        rejects([&] {
            bank.registerCustomer({0, "Duplicate", "TARA@example.test", "3333333333"}, customerPassword);
        });
        const auto tara = bank.loginCustomer("TARA@example.test", customerPassword);
        const auto dev = bank.loginCustomer("dev@example.test", customerPassword);
        rejects([&] { bank.customers(tara); });
        rejects([&] { bank.openAccount(admin, AccountType::Savings); });

        bank.updateProfile(tara, {0, "Tara \"Test\" Example", "tara.updated@example.test", "123456789"});
        bank.changePassword(tara, customerPassword, newPassword);
        rejects([&] { bank.loginCustomer("tara.updated@example.test", customerPassword); });
        primary = bank.openAccount(tara, AccountType::Savings);
        secondary = bank.openAccount(dev, AccountType::Current);
        require(primary != secondary && bank.accounts(tara).size() == 1, "Owned accounts only.");
        rejects([&] { bank.moveMoney(dev, Kind::Deposit, 0, primary, 1); });
        rejects([&] { bank.moveMoney(dev, Kind::Withdrawal, primary, 0, 1); });
        rejects([&] { bank.moveMoney(tara, Kind::Transfer, primary, 9999, 1); });
        rejects([&] { bank.moveMoney(tara, Kind::Transfer, primary, primary, 1); });
        rejects([&] { bank.moveMoney(tara, Kind::Deposit, 0, primary, -1); });
        rejects([&] { bank.moveMoney(tara, Kind::Withdrawal, primary, 0, 1); });
        require(bank.history(admin).empty(), "Rejected requests did not post.");

        bank.moveMoney(tara, Kind::Deposit, 0, primary, 100000);
        rejects([&] { bank.moveMoney(tara, Kind::Deposit, 0, primary, 100000); });
        rejects([&] { bank.closeAccount(tara, primary); });
        bank.moveMoney(tara, Kind::Withdrawal, primary, 0, 1000);
        bank.moveMoney(tara, Kind::Transfer, primary, secondary, 2000);
        require(bank.accounts(tara).front().balance == 97000 &&
                bank.accounts(dev).front().balance == 2000, "Fund transfer debits and credits.");
        require(bank.history(tara).size() == 3 && bank.history(dev).size() == 1,
                "Transaction history authorization.");

        const auto blocked = directory.path / "bank.tmp";
        fs::create_directory(blocked);
        rejects<std::runtime_error>([&] { bank.moveMoney(tara, Kind::Transfer, primary, secondary, 3000); });
        fs::remove(blocked);
        require(bank.history(admin).size() == 3 && bank.accounts(tara).front().balance == 97000 &&
                bank.accounts(dev).front().balance == 2000, "Failed save changed live state.");

        bank.setFrozen(admin, secondary, true);
        rejects([&] { bank.moveMoney(tara, Kind::Transfer, primary, secondary, 3000); });
        rejects([&] { bank.setFrozen(dev, secondary, false); });
        require(bank.accounts(tara).front().balance == 97000, "Rejected credit did not debit.");
        bank.setFrozen(admin, secondary, false);
        bank.moveMoney(dev, Kind::Withdrawal, secondary, 0, 2000);
        bank.closeAccount(dev, secondary);
        rejects([&] { bank.setFrozen(admin, secondary, false); });

        deposit = bank.openFixedDeposit(tara, primary, 5000, 12);
        require(bank.fixedDeposits(tara).front().maturity == compoundMaturity(5000, bank.fixedDepositRate(), 12),
                "Fixed deposit uses the shared calculator.");
        rejects([&] { bank.redeemFixedDeposit(tara, deposit); });
        rejects([&] { bank.redeemFixedDeposit(dev, deposit); });

        loan = bank.applyForLoan(tara, primary, LoanType::Education, 10000, 12, 0);
        rejects([&] { bank.activateLoan(tara, loan); });
        rejects([&] { bank.reviewLoan(tara, loan, true); });
        bank.reviewLoan(admin, loan, true);
        rejects([&] { bank.activateLoan(dev, loan); });
        bank.activateLoan(tara, loan);
        rejects([&] { bank.activateLoan(tara, loan); });
        rejects([&] { bank.repayLoan(tara, loan, 10001); });
        bank.repayLoan(tara, loan, 3333);
        require(bank.loans(tara).front().outstanding == 6667, "Partial repayment.");
        bank.repayLoan(tara, loan, 6667);
        require(bank.loans(tara).front().status == LoanStatus::Repaid, "Loan paid in full.");
        const auto rejected = bank.applyForLoan(tara, primary, LoanType::Home, 20000, 12, 900);
        bank.reviewLoan(admin, rejected, false);
        rejects([&] { bank.activateLoan(tara, rejected); });
        entries = bank.history(tara).size();
    }
    {
        Bank bank(directory.path);
        const auto tara = bank.loginCustomer("tara.updated@example.test", newPassword);
        const auto admin = bank.loginAdministrator(adminPassword);
        require(bank.profile(tara).name == "Tara \"Test\" Example", "Quoted profile round trip.");
        require(bank.history(tara).size() == entries && bank.accounts(tara).front().balance == 92000,
                "Ledger and balances reload after restart.");
        require(bank.loans(tara).front().status == LoanStatus::Repaid, "Loan reload.");
        require(bank.fixedDeposits(tara).front().id == deposit, "Deposit reload.");
        require(bank.openAccount(tara, AccountType::Current) > secondary, "Account IDs never reused.");
        require(bank.accounts(admin).size() == 3, "Administrator sees all accounts.");
    }

    const auto snapshot = directory.path / "bank.txt";
    std::ifstream input(snapshot);
    const std::string contents((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    input.close();
    require(contents.find(adminPassword) == std::string::npos &&
            contents.find(customerPassword) == std::string::npos &&
            contents.find(newPassword) == std::string::npos, "Plaintext credential was persisted.");

    std::ofstream damaged(snapshot, std::ios::app);
    damaged << "bad record\n";
    damaged.close();
    const auto originalSize = fs::file_size(snapshot);
    rejects<std::runtime_error>([&] { Bank bank(directory.path); });
    require(fs::file_size(snapshot) == originalSize, "Corrupt snapshot was overwritten.");
}
}

int main() {
    try {
        financeCases();
        bankCases();
        std::cout << "Finance and banking checks passed.\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
