#include "Bank.hpp"

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <sstream>
#include <string_view>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <termios.h>
#include <unistd.h>
#endif

namespace {
using namespace banking;
namespace fs = std::filesystem;
using Session = Bank::Session;

struct EndOfInput {};

class EchoGuard {
public:
    EchoGuard() {
#ifdef _WIN32
        input_ = GetStdHandle(STD_INPUT_HANDLE);
        active_ = GetConsoleMode(input_, &mode_) &&
                  SetConsoleMode(input_, mode_ & ~ENABLE_ECHO_INPUT);
#else
        if (tcgetattr(STDIN_FILENO, &mode_) == 0) {
            auto hidden = mode_;
            hidden.c_lflag &= static_cast<tcflag_t>(~ECHO);
            active_ = tcsetattr(STDIN_FILENO, TCSANOW, &hidden) == 0;
        }
#endif
    }

    ~EchoGuard() {
        if (!active_) return;
#ifdef _WIN32
        SetConsoleMode(input_, mode_);
#else
        tcsetattr(STDIN_FILENO, TCSANOW, &mode_);
#endif
    }

    EchoGuard(const EchoGuard&) = delete;
    EchoGuard& operator=(const EchoGuard&) = delete;

private:
    bool active_{};
#ifdef _WIN32
    HANDLE input_{};
    DWORD mode_{};
#else
    termios mode_{};
#endif
};

std::optional<std::string> environment(const char* name) {
#ifdef _MSC_VER
    char* raw = nullptr;
    if (_dupenv_s(&raw, nullptr, name) != 0) throw std::runtime_error("Cannot read environment.");
    const std::unique_ptr<char, decltype(&std::free)> value(raw, std::free);
    if (value) return std::string(value.get());
#else
    if (const char* value = std::getenv(name)) return std::string(value);
#endif
    return std::nullopt;
}
class TerminalColors {
public:
    TerminalColors() {
        if (environment("NO_COLOR")) return;
#ifdef _WIN32
        output_ = GetStdHandle(STD_OUTPUT_HANDLE);
        enabled = GetConsoleMode(output_, &mode_) &&
                  SetConsoleMode(output_, mode_ | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
#else
        const auto term = environment("TERM");
        enabled = isatty(STDOUT_FILENO) && term && *term != "dumb";
#endif
    }

    ~TerminalColors() {
#ifdef _WIN32
        if (enabled) SetConsoleMode(output_, mode_);
#endif
    }

    bool enabled{};
private:
#ifdef _WIN32
    HANDLE output_{};
    DWORD mode_{};
#endif
};

bool useColors = false;

void message(std::string_view text, const char* color) {
    if (useColors) std::cout << color;
    std::cout << text;
    if (useColors) std::cout << "\033[0m";
    std::cout << '\n';
}

void heading(std::string_view text) {
    std::cout << '\n';
    message(text, "\033[1;36m");
    std::cout << std::string(text.size(), '=') << '\n';
}

void success(std::string_view text = "Saved.") { message(text, "\033[32m"); }

std::string line(std::string_view prompt) {
    std::cout << prompt << std::flush;
    std::string value;
    if (!std::getline(std::cin, value)) throw EndOfInput{};
    return value;
}

std::string password(std::string_view prompt) {
    const EchoGuard guard;
    auto answer = line(prompt);
    std::cout << '\n';
    return answer;
}

std::string newPassword() {
    auto first = password("New password (12-256 characters): ");
    if (first != password("Repeat password: ")) throw std::invalid_argument("Passwords differ.");
    return first;
}

bool confirm(std::string_view question) {
    const auto response = line(std::string(question) + " [y/N] ");
    if (response == "y" || response == "Y") return true;
    std::cout << "Cancelled.\n";
    return false;
}

int integer(std::string_view prompt, int minimum = 1, int maximum = std::numeric_limits<int>::max()) {
    const auto text = line(prompt);
    int value{};
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
    if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() ||
        value < minimum || value > maximum) {
        throw std::invalid_argument("Enter a whole number in the displayed range.");
    }
    return value;
}

Money amount(std::string_view prompt = "Amount (INR): ") { return parseMoney(line(prompt)); }

int rate(std::string_view input) {
    const auto points = parseMoney(input);
    if (points > 10'000) throw std::invalid_argument("Annual rate must be between 0% and 100%.");
    return static_cast<int>(points);
}

std::string percentage(int points) { return currency(points).substr(4) + "%"; }

int configuredRate(const char* name, int fallback) {
    const auto value = environment(name);
    return value ? rate(*value) : fallback;
}

Profile profileFields() {
    return {0, line("Name: "), line("Email: "), line("Phone: ")};
}

void showProfile(const Profile& p) {
    std::cout << "Customer " << p.id << " | " << p.name << " | " << p.email << " | " << p.phone << '\n';
}

constexpr const char* kinds[] = {"", "Deposit", "Withdrawal", "Transfer", "FD funding",
    "FD redemption", "Loan credit", "Loan repayment"};
constexpr const char* accountStatuses[] = {"", "Open", "Frozen", "Closed"};
constexpr const char* loanTypes[] = {"", "Personal", "Education", "Home"};
constexpr const char* loanStatuses[] = {"", "Pending", "Approved", "Rejected", "Active", "Repaid"};

std::string accountId(Id id) { return id ? std::to_string(id) : "-"; }

void showAccounts(const std::vector<Account>& accounts) {
    std::cout << std::left << std::setw(12) << "Account" << std::setw(12) << "Customer"
              << std::setw(12) << "Type" << std::setw(12) << "Status" << "Balance\n";
    for (const auto& a : accounts) {
        std::cout << std::setw(12) << a.id << std::setw(12) << a.owner
                  << std::setw(12) << (a.type == AccountType::Savings ? "Savings" : "Current")
                  << std::setw(12) << accountStatuses[static_cast<int>(a.status)] << currency(a.balance) << '\n';
    }
    if (accounts.empty()) std::cout << "No accounts found.\n";
}

void showLoans(const std::vector<Loan>& loans) {
    std::cout << std::left << std::setw(12) << "Loan" << std::setw(12) << "Account"
              << std::setw(12) << "Type" << std::setw(12) << "Status" << std::setw(20) << "Principal"
              << std::setw(10) << "Rate" << std::setw(9) << "Months" << std::setw(20) << "EMI"
              << "Outstanding\n";
    for (const auto& l : loans) {
        std::cout << std::setw(12) << l.id << std::setw(12) << l.account
                  << std::setw(12) << loanTypes[static_cast<int>(l.type)]
                  << std::setw(12) << loanStatuses[static_cast<int>(l.status)]
                  << std::setw(20) << currency(l.principal) << std::setw(10) << percentage(l.rate)
                  << std::setw(9) << l.months << std::setw(20) << currency(l.emi)
                  << currency(l.outstanding) << '\n';
    }
    if (loans.empty()) std::cout << "No loans found.\n";
}

struct Totals {
    Money deposits{}, withdrawals{}, transfers{};
    std::size_t count{};

    void add(const Transaction& tx) {
        ++count;
        switch (tx.kind) {
        case Kind::Deposit: deposits += tx.amount; break;
        case Kind::Withdrawal: withdrawals += tx.amount; break;
        case Kind::Transfer: transfers += tx.amount; break;
        default: break;
        }
    }

    void show() const {
        std::cout << count << " transactions | Deposits " << currency(deposits)
                  << " | Withdrawals " << currency(withdrawals)
                  << " | Transfers " << currency(transfers) << '\n';
    }
};

void showTransactions(const std::vector<Transaction>& transactions) {
    std::cout << std::left << std::setw(12) << "ID" << std::setw(22) << "Date and time (UTC)"
              << std::setw(18) << "Type" << std::setw(12) << "Source" << std::setw(12) << "Destination"
              << std::setw(20) << "Amount" << "Status\n";
    Totals totals;
    for (const auto& tx : transactions) {
        std::cout << std::setw(12) << tx.id << std::setw(22) << timestamp(tx.timestamp)
                  << std::setw(18) << kinds[static_cast<int>(tx.kind)]
                  << std::setw(12) << accountId(tx.source) << std::setw(12) << accountId(tx.destination)
                  << std::setw(20) << currency(tx.amount) << "Posted\n";
        totals.add(tx);
    }
    totals.show();
}

void exportTransactions(const fs::path& directory, const std::vector<Transaction>& transactions) {
    fs::path path;
    for (std::size_t number = 1; ; ++number) {
        path = directory / ("transactions-" + std::to_string(number) + ".csv");
        if (!fs::exists(fs::symlink_status(path))) break;
    }
    std::ofstream output(path);
    if (!output) throw std::runtime_error("Cannot open CSV export.");
    output << "id,timestamp_utc,type,source,destination,amount_paise,status\n";
    for (const auto& tx : transactions) {
        output << tx.id << ',' << timestamp(tx.timestamp) << ',' << kinds[static_cast<int>(tx.kind)]
               << ',' << (tx.source ? std::to_string(tx.source) : "") << ','
               << (tx.destination ? std::to_string(tx.destination) : "") << ',' << tx.amount
               << ",Posted\n";
    }
    output.close();
    if (!output) throw std::runtime_error("CSV export could not be completed.");
    success("Exported to " + path.string());
}

void transactionMenu(const Bank& bank, const Session& session, const fs::path& directory) {
    heading("Transaction history");
    std::cout << "1 All   2 By type   3 By ID   4 By UTC date   0 Back\n";
    const int filter = integer("Filter: ", 0, 4);
    if (!filter) return;
    auto transactions = bank.history(session);
    if (filter == 2) {
        for (int i = 1; i <= 7; ++i) std::cout << i << ' ' << kinds[i] << '\n';
        const int kind = integer("Type: ", 1, 7);
        transactions.erase(std::remove_if(transactions.begin(), transactions.end(),
            [kind](const Transaction& t) { return static_cast<int>(t.kind) != kind; }), transactions.end());
    } else if (filter == 3) {
        const Id id = integer("Transaction ID: ");
        transactions.erase(std::remove_if(transactions.begin(), transactions.end(),
            [id](const Transaction& t) { return t.id != id; }), transactions.end());
    } else if (filter == 4) {
        const auto date = line("Date (YYYY-MM-DD): ");
        if (date.size() != 10 || date[4] != '-' || date[7] != '-' ||
            date.find_first_not_of("0123456789-") != std::string::npos ||
            std::count(date.begin(), date.end(), '-') != 2) {
            throw std::invalid_argument("Use YYYY-MM-DD.");
        }
        const int year = std::stoi(date.substr(0, 4));
        const int month = std::stoi(date.substr(5, 2));
        const int day = std::stoi(date.substr(8, 2));
        const int days[] = {0, 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
        const bool leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
        if (!year || month < 1 || month > 12 || day < 1 ||
            day > days[month] + (month == 2 && leap)) throw std::invalid_argument("Invalid calendar date.");
        transactions.erase(std::remove_if(transactions.begin(), transactions.end(),
            [&](const Transaction& t) { return timestamp(t.timestamp).substr(0, 10) != date; }), transactions.end());
    }
    showTransactions(transactions);
    if (!transactions.empty() && confirm("Export displayed rows to CSV?")) {
        exportTransactions(directory, transactions);
    }
}

void pay(Bank& bank, const Session& session, Kind kind) {
    Id source{}, destination{};
    if (kind != Kind::Deposit) source = integer("Source account: ");
    if (kind != Kind::Withdrawal) destination = integer("Destination account: ");
    const auto value = amount();
    std::cout << kinds[static_cast<int>(kind)] << " | " << accountId(source) << " -> "
              << accountId(destination) << " | " << currency(value) << '\n';
    if (confirm("Post this transaction?")) {
        success("Posted transaction " + std::to_string(bank.moveMoney(session, kind, source, destination, value)));
    }
}

void fixedDeposits(Bank& bank, const Session& session) {
    heading("Fixed deposits");
    std::cout << "New deposits earn " << percentage(bank.fixedDepositRate()) << " annually.\n"
              << "1 List   2 Open   3 Redeem   0 Back\n";
    switch (integer("Choice: ", 0, 3)) {
    case 1: {
        const auto deposits = bank.fixedDeposits(session);
        if (deposits.empty()) std::cout << "No fixed deposits found.\n";
        for (const auto& d : deposits) {
            std::cout << "FD #" << d.id << " | Account " << d.account << " | " << currency(d.principal)
                      << " at " << percentage(d.rate) << " for " << d.months << " months | "
                      << currency(d.maturity) << " due " << timestamp(d.due) << " UTC | "
                      << (d.redeemed ? "Redeemed" : "Open") << '\n';
        }
        break;
    }
    case 2: {
        const Id account = integer("Funding account: ");
        const Money principal = amount("Principal (INR): ");
        const int months = integer("Tenure (1-360 months): ", 1, 360);
        std::cout << "Maturity amount " << currency(compoundMaturity(principal, bank.fixedDepositRate(), months)) << '\n';
        if (confirm("Open this fixed deposit?")) {
            success("Opened fixed deposit #" + std::to_string(bank.openFixedDeposit(session, account, principal, months)));
        }
        break;
    }
    case 3: {
        const Id id = integer("Fixed deposit ID: ");
        if (confirm("Redeem this deposit into its funding account?")) {
            bank.redeemFixedDeposit(session, id);
            success();
        }
        break;
    }
    }
}

void customerLoans(Bank& bank, const Session& session) {
    heading("Loans");
    std::cout << "1 List   2 Apply   3 Activate approved loan   4 Repay   0 Back\n";
    switch (integer("Choice: ", 0, 4)) {
    case 1: showLoans(bank.loans(session)); break;
    case 2: {
        const auto type = static_cast<LoanType>(integer("1 Personal   2 Education   3 Home: ", 1, 3));
        const Id account = integer("Settlement account: ");
        const Money principal = amount("Principal (INR): ");
        const int months = integer("Tenure (1-360 months): ", 1, 360);
        const auto entered = line("Requested annual rate % (Enter for " + percentage(bank.loanRate(type)) + "): ");
        const int annual = entered.empty() ? bank.loanRate(type) : rate(entered);
        std::cout << "Estimated monthly payment " << currency(monthlyPayment(principal, annual, months)) << '\n';
        if (confirm("Submit for administrator review?")) {
            success("Submitted loan #" + std::to_string(bank.applyForLoan(session, account, type, principal, months, annual)));
        }
        break;
    }
    case 3: {
        const Id id = integer("Loan ID: ");
        if (confirm("Activate and credit the principal to the settlement account?")) {
            bank.activateLoan(session, id);
            success();
        }
        break;
    }
    case 4: {
        const Id id = integer("Loan ID: ");
        const Money payment = amount();
        if (confirm("Repay from the settlement account?")) {
            bank.repayLoan(session, id, payment);
            success();
        }
        break;
    }
    }
}

void summary(const Bank& bank, const Session& session, bool administrator) {
    heading(administrator ? "Bank statistics" : "Financial summary");
    const auto accounts = bank.accounts(session);
    const auto loans = bank.loans(session);
    const auto history = bank.history(session);
    Money balance{}, outstanding{}, fixedPrincipal{};
    std::size_t active{}, pending{}, deposits{};
    for (const auto& account : accounts) balance += account.balance;
    for (const auto& loan : loans) {
        outstanding += loan.outstanding;
        active += loan.status == LoanStatus::Active;
        pending += loan.status == LoanStatus::Pending;
    }

    std::cout << accounts.size() << " accounts | Total balance " << currency(balance) << '\n'
              << active << " active loans | " << pending << " pending | Outstanding " << currency(outstanding) << '\n';
    if (administrator) {
        std::cout << bank.customers(session).size() << " customers\n";
    } else {
        for (const auto& deposit : bank.fixedDeposits(session)) {
            if (!deposit.redeemed) {
                ++deposits;
                fixedPrincipal += deposit.principal;
            }
        }
        std::cout << deposits << " active fixed deposits | Principal " << currency(fixedPrincipal) << '\n';
    }
    Totals overall;
    std::map<std::string, Totals> months;
    for (const auto& tx : history) {
        overall.add(tx);
        months[timestamp(tx.timestamp).substr(0, 7)].add(tx);
    }
    overall.show();
    if (!administrator && !months.empty()) {
        std::cout << "\nMonthly activity (UTC)\n";
        for (auto it = months.rbegin(); it != months.rend(); ++it) {
            std::cout << it->first << " | ";
            it->second.show();
        }
    }
}

void changePassword(Bank& bank, const Session& session) {
    const auto current = password("Current password: ");
    const auto replacement = newPassword();
    bank.changePassword(session, current, replacement);
    success("Password changed.");
}

template<class Action>
void attempt(Action action) {
    try {
        action();
    } catch (const std::exception& error) {
        message(std::string("Error: ") + error.what(), "\033[31m");
    }
}

void customerMenu(Bank& bank, const Session& session, const fs::path& directory) {
    for (;;) {
        heading("Customer dashboard");
        std::cout << "1 Profile          2 Update profile     3 Change password\n"
                  << "4 Open account     5 Accounts           6 Close account\n"
                  << "7 Deposit          8 Withdraw           9 Transfer\n"
                  << "10 History         11 Fixed deposits    12 Loans\n"
                  << "13 Summary         14 Account details   0 Logout\n";
        bool logout = false;
        attempt([&] {
            switch (integer("Choice: ", 0, 14)) {
            case 0: logout = true; break;
            case 1: showProfile(bank.profile(session)); break;
            case 2: bank.updateProfile(session, profileFields()); success(); break;
            case 3: changePassword(bank, session); break;
            case 4: {
                const auto type = static_cast<AccountType>(integer("1 Savings   2 Current: ", 1, 2));
                success("Opened account " + std::to_string(bank.openAccount(session, type)));
                break;
            }
            case 5: showAccounts(bank.accounts(session)); break;
            case 6: {
                const Id account = integer("Account to close: ");
                if (confirm("Permanently close this account?")) {
                    bank.closeAccount(session, account);
                    success("Account closed.");
                }
                break;
            }
            case 7: pay(bank, session, Kind::Deposit); break;
            case 8: pay(bank, session, Kind::Withdrawal); break;
            case 9: pay(bank, session, Kind::Transfer); break;
            case 10: transactionMenu(bank, session, directory); break;
            case 11: fixedDeposits(bank, session); break;
            case 12: customerLoans(bank, session); break;
            case 13: summary(bank, session, false); break;
            case 14: {
                const Id id = integer("Account number: ");
                const auto accounts = bank.accounts(session);
                const auto found = std::find_if(accounts.begin(), accounts.end(),
                    [id](const Account& a) { return a.id == id; });
                if (found == accounts.end()) throw std::invalid_argument("Account unavailable.");
                showAccounts({*found});
                break;
            }
            }
        });
        if (logout) return;
    }
}

void administratorMenu(Bank& bank, const Session& session, const fs::path& directory) {
    for (;;) {
        heading("Administrator dashboard");
        std::cout << "1 Customers       2 Search customers   3 Accounts\n"
                  << "4 Transactions    5 Review loans       6 Freeze/reactivate account\n"
                  << "7 Statistics      8 Change password    0 Logout\n";
        bool logout = false;
        attempt([&] {
            switch (integer("Choice: ", 0, 8)) {
            case 0: logout = true; break;
            case 1:
                for (const auto& profile : bank.customers(session)) showProfile(profile);
                break;
            case 2: {
                const auto query = line("Name, email, or customer ID: ");
                bool matched = false;
                for (const auto& p : bank.customers(session)) {
                    if (p.name.find(query) != std::string::npos || p.email.find(query) != std::string::npos ||
                        std::to_string(p.id) == query) {
                        showProfile(p);
                        matched = true;
                    }
                }
                if (!matched) std::cout << "No customers match.\n";
                break;
            }
            case 3: showAccounts(bank.accounts(session)); break;
            case 4: transactionMenu(bank, session, directory); break;
            case 5: {
                showLoans(bank.loans(session));
                const Id id = integer("Pending loan ID (0 Back): ", 0);
                if (id) {
                    const int choice = integer("1 Approve   2 Reject   0 Back: ", 0, 2);
                    if (choice && confirm(choice == 1 ? "Approve this loan?" : "Reject this loan?")) {
                        bank.reviewLoan(session, id, choice == 1);
                        success();
                    }
                }
                break;
            }
            case 6: {
                const Id id = integer("Account ID: ");
                const int choice = integer("1 Freeze   2 Reactivate   0 Back: ", 0, 2);
                if (choice && confirm(choice == 1 ? "Freeze this account?" : "Reactivate this account?")) {
                    bank.setFrozen(session, id, choice == 1);
                    success();
                }
                break;
            }
            case 7: summary(bank, session, true); break;
            case 8: changePassword(bank, session); break;
            }
        });
        if (logout) return;
    }
}

void calculator(const Bank& bank) {
    heading("Financial calculators");
    std::cout << "1 Simple interest   2 Compound interest   3 FD maturity   4 EMI   0 Back\n";
    const int choice = integer("Choice: ", 0, 4);
    if (!choice) return;
    const Money principal = amount("Principal (INR): ");
    const int months = integer("Tenure (1-360 months): ", 1, 360);
    const int annual = choice == 3 ? bank.fixedDepositRate() : rate(line("Annual rate (%): "));
    if (choice == 1) {
        const auto interest = simpleInterest(principal, annual, months);
        std::cout << "Interest " << currency(interest) << " | Total " << currency(principal + interest) << '\n';
    } else if (choice == 4) {
        std::cout << "Monthly payment " << currency(monthlyPayment(principal, annual, months)) << '\n';
    } else {
        const auto maturity = compoundMaturity(principal, annual, months);
        std::cout << "Annual rate " << percentage(annual) << " | Interest " << currency(maturity - principal)
                  << " | Maturity " << currency(maturity) << '\n';
    }
}

void reviewLegacy(const fs::path& path) {
    std::ifstream input(path);
    if (!input) throw std::runtime_error("Cannot read legacy account file.");

    struct LegacyAccount {
        std::string name, balance;
    };
    std::map<Id, LegacyAccount> accounts;
    for (;;) {
        input >> std::ws;
        if (input.eof()) break;
        Id id{};
        std::string first, last, balance;
        if (!(input >> id >> first >> last >> balance) || id <= 0) {
            throw std::runtime_error("Invalid legacy account record.");
        }
        std::istringstream value(balance);
        double parsed{};
        if (!(value >> parsed) || !value.eof() || !std::isfinite(parsed) ||
            !accounts.emplace(id, LegacyAccount{first + " " + last, balance}).second) {
            throw std::runtime_error("Invalid legacy balance or duplicate account ID.");
        }
    }
    heading("Legacy account review");
    std::cout << std::left << std::setw(14) << "Old account" << std::setw(30) << "Name" << "Balance (INR)\n";
    for (const auto& [id, entry] : accounts) {
        std::cout << std::setw(14) << id << std::setw(30) << entry.name << entry.balance << '\n';
    }
}
void run(Bank& bank, const fs::path& directory) {
    while (bank.needsAdministrator()) {
        heading("First run / Administrator setup");
        std::cout << "Set the local administrator password for this data directory.\n";
        attempt([&] { bank.initializeAdministrator(newPassword()); success(); });
    }

    for (;;) {
        heading("Banking Digitalization Framework");
        std::cout << "1 Register customer   2 Customer login   3 Administrator login\n"
                  << "4 Financial calculators   5 About   0 Exit\n";
        bool exit = false;
        attempt([&] {
            switch (integer("Choice: ", 0, 5)) {
            case 0: exit = true; break;
            case 1: {
                auto profile = profileFields();
                const Id id = bank.registerCustomer(std::move(profile), newPassword());
                success("Registered customer #" + std::to_string(id));
                break;
            }
            case 2: {
                const auto email = line("Email: ");
                customerMenu(bank, bank.loginCustomer(email, password("Password: ")), directory);
                break;
            }
            case 3: administratorMenu(bank, bank.loginAdministrator(password("Password: ")), directory); break;
            case 4: calculator(bank); break;
            case 5:
                std::cout << "Local educational banking simulation. Use fictional data only.\n"
                          << "Data directory " << fs::absolute(directory).string() << '\n';
                break;
            }
        });
        if (exit) return;
    }
}
}

int main(int argc, char* argv[]) {
    try {
        const TerminalColors colors;
        useColors = colors.enabled;
        if (argc == 3 && std::string_view(argv[1]) == "--review-legacy") {
            reviewLegacy(argv[2]);
            return 0;
        }
        if (argc > 2 || (argc == 2 && (std::string_view(argv[1]) == "--help" ||
                                     std::string_view(argv[1]) == "--review-legacy"))) {
            std::cout << "Usage: banking [data-directory]\n       banking --review-legacy <Bank.data>\n";
            return argc == 2 && std::string_view(argv[1]) == "--help" ? 0 : 1;
        }
        const fs::path directory = argc == 2 ? argv[1] : "data";
        if (fs::exists("Bank.data") || fs::exists(directory / "Bank.data")) {
            std::cout << "Legacy Bank.data found. See README for reviewing legacy records.\n";
        }
        Rates rates;
        rates.fixedDeposit = configuredRate("BANK_FD_RATE", rates.fixedDeposit);
        rates.personal = configuredRate("BANK_PERSONAL_RATE", rates.personal);
        rates.education = configuredRate("BANK_EDUCATION_RATE", rates.education);
        rates.home = configuredRate("BANK_HOME_RATE", rates.home);
        Bank bank(directory, rates);
        run(bank, directory);
    } catch (const EndOfInput&) {
        std::cout << "\nInput closed.\n";
    } catch (const std::exception& error) {
        std::cerr << "Startup error: " << error.what() << '\n';
        return 1;
    }
    std::cout << "Goodbye.\n";
}
