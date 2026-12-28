#include "Storage.hpp"

#include <algorithm>
#include <cctype>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace banking {
namespace {
template<class Map>
Id nextId(const Map& records) {
    if (records.empty()) return 1;
    if (records.rbegin()->first == std::numeric_limits<Id>::max()) {
        throw std::runtime_error("No identifiers remain.");
    }
    return records.rbegin()->first + 1;
}

template<class Map>
decltype(auto) record(Map& records, Id id, const char* message) {
    const auto found = records.find(id);
    if (found == records.end()) throw std::invalid_argument(message);
    return (found->second);
}

Account& accountFor(State& state, Id id, Id owner, bool mustBeOpen) {
    auto& account = record(state.accounts, id, "Account unavailable.");
    if (owner && account.owner != owner) throw std::invalid_argument("Account unavailable.");
    if (mustBeOpen && account.status != AccountStatus::Open) {
        throw std::invalid_argument("Account must be open and unfrozen.");
    }
    return account;
}

std::string normalizedEmail(std::string email) {
    for (char& ch : email) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return email;
}

void validateProfile(Profile& profile) {
    profile.email = normalizedEmail(profile.email);
    const auto at = profile.email.find('@');
    const auto printable = [](unsigned char ch) { return ch >= 32 && ch != 127; };
    if (profile.name.empty() || profile.name.size() > 100 ||
        profile.name.find_first_not_of(' ') == std::string::npos ||
        !std::all_of(profile.name.begin(), profile.name.end(), printable)) {
        throw std::invalid_argument("Enter a name of 1-100 characters.");
    }
    if (profile.email.size() > 120 || at == std::string::npos || at == 0 ||
        at + 1 == profile.email.size() || profile.email.find('@', at + 1) != std::string::npos ||
        !std::all_of(profile.email.begin(), profile.email.end(),
            [](unsigned char ch) { return ch > 32 && ch < 127; })) {
        throw std::invalid_argument("Enter a valid email address.");
    }
    if (profile.phone.size() < 7 || profile.phone.size() > 20 ||
        profile.phone.find_first_not_of("0123456789+ -()") != std::string::npos ||
        std::count_if(profile.phone.begin(), profile.phone.end(),
            [](char ch) { return ch >= '0' && ch <= '9'; }) < 7) {
        throw std::invalid_argument("Enter a phone number containing at least seven digits.");
    }
}

void uniqueEmail(const State& state, const Profile& profile) {
    for (const auto& [id, record] : state.customers) {
        if (id != profile.id && record.profile.email == profile.email) {
            throw std::invalid_argument("Email address is already registered.");
        }
    }
}

void positive(Money amount) {
    if (amount <= 0 || amount > moneyLimit) {
        throw std::invalid_argument("Amount must be positive and within the simulation limit.");
    }
}

Id post(State& state, Kind kind, Id source, Id destination, Money amount) {
    positive(amount);
    const auto now = std::time(nullptr);
    if (now <= 0) throw std::runtime_error("System clock unavailable.");
    if (kind == Kind::Deposit || kind == Kind::Withdrawal || kind == Kind::Transfer) {
        for (auto it = state.transactions.rbegin(); it != state.transactions.rend(); ++it) {
            const auto& tx = it->second;
            if (now - tx.timestamp >= 10) break;
            if (tx.kind == kind && tx.source == source && tx.destination == destination &&
                tx.amount == amount && now >= tx.timestamp) {
                throw std::invalid_argument("Identical payment just posted. Wait ten seconds to repeat it.");
            }
        }
    }
    if (source) {
        auto& account = accountFor(state, source, 0, true);
        if (account.balance < amount) throw std::invalid_argument("Insufficient balance.");
        account.balance -= amount;
    }
    if (destination) {
        auto& account = accountFor(state, destination, 0, true);
        if (account.balance > moneyLimit - amount) {
            throw std::invalid_argument("Destination balance would exceed the simulation limit.");
        }
        account.balance += amount;
    }
    const Id id = nextId(state.transactions);
    state.transactions.emplace(id, Transaction{id, kind, amount, now, source, destination});
    return id;
}

bool unresolved(LoanStatus status) {
    return status == LoanStatus::Pending || status == LoanStatus::Approved ||
           status == LoanStatus::Active;
}
}

struct Bank::Impl {
    explicit Impl(const std::filesystem::path& directory) : storage(directory), state(storage.load()) {}
    Storage storage;
    State state;

    template<class Action>
    auto commit(Action action) {
        State draft = state;
        auto result = action(draft);
        storage.save(draft);
        state = std::move(draft);
        return result;
    }
};

Bank::Bank(const std::filesystem::path& directory, Rates rates)
    : impl_(std::make_unique<Impl>(directory)), rates_(rates) {
    for (int rate : {rates.fixedDeposit, rates.personal, rates.education, rates.home}) {
        if (rate < 0 || rate > 10'000) throw std::invalid_argument("Configured rate is out of range.");
    }
}
Bank::~Bank() = default;

Id Bank::actor(const Session& session) const {
    if (session.bank_ != this) throw std::invalid_argument("Invalid banking session.");
    return session.customer_;
}

Id Bank::customer(const Session& session) const {
    const Id id = actor(session);
    if (!id) throw std::invalid_argument("Customer login required.");
    return id;
}

void Bank::requireAdministrator(const Session& session) const {
    if (actor(session) != 0) throw std::invalid_argument("Administrator login required.");
}

bool Bank::needsAdministrator() const { return impl_->state.administrator.empty(); }

void Bank::initializeAdministrator(const std::string& password) {
    if (!needsAdministrator()) throw std::invalid_argument("Administrator already configured.");
    impl_->commit([&](State& draft) { draft.administrator = hashPassword(password); return true; });
}

Bank::Session Bank::loginAdministrator(const std::string& password) const {
    if (!checkPassword(password, impl_->state.administrator)) {
        throw std::invalid_argument("Incorrect credentials.");
    }
    return Session(this, 0);
}

Bank::Session Bank::loginCustomer(std::string email, const std::string& password) const {
    email = normalizedEmail(std::move(email));
    for (const auto& [id, record] : impl_->state.customers) {
        if (record.profile.email == email && checkPassword(password, record.credential)) {
            return Session(this, id);
        }
    }
    throw std::invalid_argument("Incorrect credentials.");
}

Id Bank::registerCustomer(Profile profile, const std::string& password) {
    if (needsAdministrator()) throw std::invalid_argument("Set up the administrator first.");
    validateProfile(profile);
    return impl_->commit([&](State& draft) {
        profile.id = nextId(draft.customers);
        uniqueEmail(draft, profile);
        draft.customers.emplace(profile.id, CustomerRecord{profile, hashPassword(password)});
        return profile.id;
    });
}

Profile Bank::profile(const Session& session) const {
    return impl_->state.customers.at(customer(session)).profile;
}

void Bank::updateProfile(const Session& session, Profile profile) {
    profile.id = customer(session);
    validateProfile(profile);
    impl_->commit([&](State& draft) {
        uniqueEmail(draft, profile);
        draft.customers.at(profile.id).profile = profile;
        return true;
    });
}

void Bank::changePassword(const Session& session, const std::string& current,
                          const std::string& replacement) {
    const Id id = actor(session);
    impl_->commit([&](State& draft) {
        auto& credential = id ? draft.customers.at(id).credential : draft.administrator;
        if (!checkPassword(current, credential)) throw std::invalid_argument("Incorrect password.");
        credential = hashPassword(replacement);
        return true;
    });
}

std::vector<Profile> Bank::customers(const Session& session) const {
    requireAdministrator(session);
    std::vector<Profile> result;
    for (const auto& [id, record] : impl_->state.customers) result.push_back(record.profile);
    return result;
}

Id Bank::openAccount(const Session& session, AccountType type) {
    const Id owner = customer(session);
    if (type != AccountType::Savings && type != AccountType::Current) {
        throw std::invalid_argument("Unknown account type.");
    }
    return impl_->commit([&](State& draft) {
        const Id id = nextId(draft.accounts);
        draft.accounts.emplace(id, Account{id, owner, type, AccountStatus::Open, 0});
        return id;
    });
}

std::vector<Account> Bank::accounts(const Session& session) const {
    const Id owner = actor(session);
    std::vector<Account> result;
    for (const auto& [id, account] : impl_->state.accounts) {
        if (!owner || account.owner == owner) result.push_back(account);
    }
    return result;
}

void Bank::setFrozen(const Session& session, Id id, bool frozen) {
    requireAdministrator(session);
    impl_->commit([&](State& draft) {
        auto& account = accountFor(draft, id, 0, false);
        if (account.status == AccountStatus::Closed) throw std::invalid_argument("Account is closed.");
        account.status = frozen ? AccountStatus::Frozen : AccountStatus::Open;
        return true;
    });
}

void Bank::closeAccount(const Session& session, Id id) {
    const Id owner = customer(session);
    impl_->commit([&](State& draft) {
        auto& account = accountFor(draft, id, owner, true);
        if (account.balance != 0) throw std::invalid_argument("Account balance must be zero.");
        for (const auto& [number, deposit] : draft.deposits) {
            if (deposit.account == id && !deposit.redeemed) {
                throw std::invalid_argument("Account has an unredeemed fixed deposit.");
            }
        }
        for (const auto& [number, loan] : draft.loans) {
            if (loan.account == id && unresolved(loan.status)) {
                throw std::invalid_argument("Account has an unresolved loan.");
            }
        }
        account.status = AccountStatus::Closed;
        return true;
    });
}

Id Bank::moveMoney(const Session& session, Kind kind, Id source, Id destination, Money amount) {
    const Id owner = customer(session);
    return impl_->commit([&](State& draft) {
        switch (kind) {
        case Kind::Deposit:
            if (source) throw std::invalid_argument("Deposit cannot have a source account.");
            accountFor(draft, destination, owner, true);
            break;
        case Kind::Withdrawal:
            if (destination) throw std::invalid_argument("Withdrawal cannot have a destination account.");
            accountFor(draft, source, owner, true);
            break;
        case Kind::Transfer:
            if (source == destination) throw std::invalid_argument("Choose a different destination.");
            accountFor(draft, source, owner, true);
            accountFor(draft, destination, 0, true);
            break;
        default: throw std::invalid_argument("Unsupported transfer operation.");
        }
        return post(draft, kind, source, destination, amount);
    });
}

std::vector<Transaction> Bank::history(const Session& session) const {
    const Id owner = actor(session);
    const auto& state = impl_->state;
    std::vector<Transaction> result;
    for (const auto& [id, tx] : state.transactions) {
        if (!owner || (tx.source && state.accounts.at(tx.source).owner == owner) ||
            (tx.destination && state.accounts.at(tx.destination).owner == owner)) {
            result.push_back(tx);
        }
    }
    return result;
}

int Bank::fixedDepositRate() const { return rates_.fixedDeposit; }

Id Bank::openFixedDeposit(const Session& session, Id account, Money principal, int months) {
    const auto maturity = compoundMaturity(principal, rates_.fixedDeposit, months);
    const Id owner = customer(session);
    return impl_->commit([&](State& draft) {
        accountFor(draft, account, owner, true);
        const Id tx = post(draft, Kind::FixedDeposit, account, 0, principal);
        const auto opened = draft.transactions.at(tx).timestamp;
        const Id id = nextId(draft.deposits);
        draft.deposits.emplace(id, FixedDeposit{id, account, principal, maturity, rates_.fixedDeposit,
            months, opened, opened + static_cast<std::time_t>(months) * 30 * 24 * 60 * 60, false});
        return id;
    });
}

void Bank::redeemFixedDeposit(const Session& session, Id id) {
    const Id owner = customer(session);
    impl_->commit([&](State& draft) {
        auto& deposit = record(draft.deposits, id, "Fixed deposit unavailable.");
        accountFor(draft, deposit.account, owner, true);
        if (deposit.redeemed) throw std::invalid_argument("Fixed deposit has been redeemed.");
        if (std::time(nullptr) < deposit.due) throw std::invalid_argument("Fixed deposit has not matured.");
        post(draft, Kind::Redemption, 0, deposit.account, deposit.maturity);
        deposit.redeemed = true;
        return true;
    });
}

std::vector<FixedDeposit> Bank::fixedDeposits(const Session& session) const {
    const Id owner = customer(session);
    std::vector<FixedDeposit> result;
    for (const auto& [id, deposit] : impl_->state.deposits) {
        if (impl_->state.accounts.at(deposit.account).owner == owner) result.push_back(deposit);
    }
    return result;
}

int Bank::loanRate(LoanType type) const {
    switch (type) {
    case LoanType::Personal: return rates_.personal;
    case LoanType::Education: return rates_.education;
    case LoanType::Home: return rates_.home;
    }
    throw std::invalid_argument("Unknown loan type.");
}

Id Bank::applyForLoan(const Session& session, Id account, LoanType type, Money principal,
                      int months, int rate) {
    const Id owner = customer(session);
    loanRate(type);
    const Money emi = monthlyPayment(principal, rate, months);
    if (std::max(principal, emi * months) > moneyLimit) {
        throw std::invalid_argument("Scheduled repayments exceed the simulation limit.");
    }
    return impl_->commit([&](State& draft) {
        accountFor(draft, account, owner, true);
        const Id id = nextId(draft.loans);
        draft.loans.emplace(id, Loan{id, account, type, LoanStatus::Pending,
            principal, emi, 0, rate, months});
        return id;
    });
}

void Bank::reviewLoan(const Session& session, Id id, bool approve) {
    requireAdministrator(session);
    impl_->commit([&](State& draft) {
        auto& loan = record(draft.loans, id, "Loan unavailable.");
        if (loan.status != LoanStatus::Pending) throw std::invalid_argument("Loan is not pending.");
        loan.status = approve ? LoanStatus::Approved : LoanStatus::Rejected;
        return true;
    });
}

void Bank::activateLoan(const Session& session, Id id) {
    const Id owner = customer(session);
    impl_->commit([&](State& draft) {
        auto& loan = record(draft.loans, id, "Loan unavailable.");
        accountFor(draft, loan.account, owner, true);
        if (loan.status != LoanStatus::Approved) throw std::invalid_argument("Loan is not approved.");
        post(draft, Kind::LoanCredit, 0, loan.account, loan.principal);
        loan.status = LoanStatus::Active;
        loan.outstanding = std::max(loan.principal, loan.emi * loan.months);
        return true;
    });
}

void Bank::repayLoan(const Session& session, Id id, Money amount) {
    const Id owner = customer(session);
    impl_->commit([&](State& draft) {
        auto& loan = record(draft.loans, id, "Loan unavailable.");
        accountFor(draft, loan.account, owner, true);
        if (loan.status != LoanStatus::Active || amount > loan.outstanding) {
            throw std::invalid_argument("Repayment requires an active loan and cannot exceed the amount due.");
        }
        post(draft, Kind::Repayment, loan.account, 0, amount);
        loan.outstanding -= amount;
        if (!loan.outstanding) loan.status = LoanStatus::Repaid;
        return true;
    });
}

std::vector<Loan> Bank::loans(const Session& session) const {
    const Id owner = actor(session);
    std::vector<Loan> result;
    for (const auto& [id, loan] : impl_->state.loans) {
        if (!owner || impl_->state.accounts.at(loan.account).owner == owner) result.push_back(loan);
    }
    return result;
}

std::string timestamp(std::time_t time) {
    std::tm utc{};
#ifdef _WIN32
    if (gmtime_s(&utc, &time) != 0) return "Unavailable";
#else
    if (!gmtime_r(&time, &utc)) return "Unavailable";
#endif
    std::ostringstream result;
    result << std::put_time(&utc, "%Y-%m-%d %H:%M:%S");
    return result.str();
}
}
