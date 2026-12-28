#include "Storage.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <system_error>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#else
#include <fcntl.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace banking {
namespace fs = std::filesystem;
namespace {
constexpr int iterations = 600'000;
using Salt = std::array<unsigned char, 16>;
using Digest = std::array<unsigned char, 32>;

template<class Bytes>
std::string hex(const Bytes& bytes) {
    constexpr char digits[] = "0123456789abcdef";
    std::string result;
    for (auto byte : bytes) {
        result += digits[byte >> 4];
        result += digits[byte & 15];
    }
    return result;
}

Digest derive(const std::string& password, Salt salt) {
    Digest digest{};
#ifdef _WIN32
    struct Algorithm {
        BCRYPT_ALG_HANDLE handle{};
        ~Algorithm() { if (handle) BCryptCloseAlgorithmProvider(handle, 0); }
    } algorithm;
    if (BCryptOpenAlgorithmProvider(&algorithm.handle, BCRYPT_SHA256_ALGORITHM, nullptr,
                                    BCRYPT_ALG_HANDLE_HMAC_FLAG) < 0 ||
        BCryptDeriveKeyPBKDF2(algorithm.handle,
            reinterpret_cast<PUCHAR>(const_cast<char*>(password.data())),
            static_cast<ULONG>(password.size()), salt.data(), static_cast<ULONG>(salt.size()),
            iterations, digest.data(), static_cast<ULONG>(digest.size()), 0) < 0) {
#else
    if (PKCS5_PBKDF2_HMAC(password.data(), static_cast<int>(password.size()),
            salt.data(), static_cast<int>(salt.size()), iterations, EVP_sha256(),
            static_cast<int>(digest.size()), digest.data()) != 1) {
#endif
        throw std::runtime_error("Password derivation failed.");
    }
    return digest;
}

bool validCredential(const std::string& value) {
    return value.size() == 96 && value.find_first_not_of("0123456789abcdef") == std::string::npos;
}

[[noreturn]] void corrupt() {
    throw std::runtime_error("Bank snapshot is corrupt or unsupported. Original file preserved.");
}

template<class Record, class Map>
void insert(Map& records, Record record) {
    if (record.id <= 0 || !records.emplace(record.id, std::move(record)).second) {
        corrupt();
    }
}

template<class Enum>
Enum enumField(int value, int maximum) {
    if (value < 1 || value > maximum) corrupt();
    return static_cast<Enum>(value);
}

void validate(const State& state) {
    if (!validCredential(state.administrator)) corrupt();
    std::map<std::string, Id> emails;
    for (const auto& [id, record] : state.customers) {
        const auto& profile = record.profile;
        if (!validCredential(record.credential) || profile.name.empty() || profile.email.empty() ||
            profile.phone.empty() || !emails.emplace(profile.email, id).second) corrupt();
    }

    std::map<Id, Money> balances;
    for (const auto& [id, account] : state.accounts) {
        if (!state.customers.count(account.owner) || account.balance < 0 ||
            account.balance > moneyLimit ||
            (account.status == AccountStatus::Closed && account.balance != 0)) corrupt();
        balances.emplace(id, 0);
    }
    for (const auto& [id, tx] : state.transactions) {
        if (tx.amount <= 0 || tx.amount > moneyLimit || tx.timestamp <= 0 ||
            tx.timestamp > 253402300799LL || (tx.source && !balances.count(tx.source)) ||
            (tx.destination && !balances.count(tx.destination))) corrupt();
        switch (tx.kind) {
        case Kind::Deposit: case Kind::Redemption: case Kind::LoanCredit:
            if (tx.source || !tx.destination) corrupt();
            break;
        case Kind::Withdrawal: case Kind::FixedDeposit: case Kind::Repayment:
            if (!tx.source || tx.destination) corrupt();
            break;
        case Kind::Transfer:
            if (!tx.source || !tx.destination || tx.source == tx.destination) corrupt();
            break;
        }
        if (tx.source && (balances.at(tx.source) -= tx.amount) < 0) corrupt();
        if (tx.destination && (balances.at(tx.destination) += tx.amount) > moneyLimit) corrupt();
    }
    for (const auto& [id, account] : state.accounts) {
        if (balances.at(id) != account.balance) corrupt();
    }
    for (const auto& [id, deposit] : state.deposits) {
        if (!state.accounts.count(deposit.account) || deposit.opened <= 0 ||
            deposit.due > 253402300799LL || deposit.due <= deposit.opened ||
            deposit.maturity != compoundMaturity(deposit.principal, deposit.rate, deposit.months) ||
            (!deposit.redeemed && state.accounts.at(deposit.account).status == AccountStatus::Closed)) {
            corrupt();
        }
    }
    for (const auto& [id, loan] : state.loans) {
        const bool active = loan.status == LoanStatus::Active;
        const bool obligation = active || loan.status == LoanStatus::Pending ||
                                loan.status == LoanStatus::Approved;
        if (!state.accounts.count(loan.account) ||
            loan.emi != monthlyPayment(loan.principal, loan.rate, loan.months) ||
            (active ? loan.outstanding <= 0 || loan.outstanding > std::max(loan.principal, loan.emi * loan.months)
                    : loan.outstanding != 0) ||
            (obligation && state.accounts.at(loan.account).status == AccountStatus::Closed)) {
            corrupt();
        }
    }
}
}

std::string hashPassword(const std::string& password) {
    if (password.size() < 12 || password.size() > 256) {
        throw std::invalid_argument("Use a password between 12 and 256 characters.");
    }
    Salt salt{};
#ifdef _WIN32
    if (BCryptGenRandom(nullptr, salt.data(), static_cast<ULONG>(salt.size()),
                        BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) {
#else
    if (RAND_bytes(salt.data(), static_cast<int>(salt.size())) != 1) {
#endif
        throw std::runtime_error("Secure random generation failed.");
    }
    return hex(salt) + hex(derive(password, salt));
}

bool checkPassword(const std::string& password, const std::string& credential) {
    if (password.size() > 256 || !validCredential(credential)) return false;
    Salt salt{};
    for (std::size_t i = 0; i < salt.size(); ++i) {
        salt[i] = static_cast<unsigned char>(std::stoi(credential.substr(2 * i, 2), nullptr, 16));
    }
    const auto computed = hex(derive(password, salt));
    volatile unsigned difference = 0;
    for (std::size_t i = 0; i < computed.size(); ++i) {
        difference = difference | static_cast<unsigned>(computed[i] ^ credential[2 * salt.size() + i]);
    }
    return difference == 0;
}

struct Storage::Lock {
#ifdef _WIN32
    HANDLE handle = INVALID_HANDLE_VALUE;
    explicit Lock(const fs::path& path) {
        handle = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                             OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle == INVALID_HANDLE_VALUE) throw std::runtime_error("Cannot lock data directory.");
    }
    ~Lock() { CloseHandle(handle); }
#else
    int handle = -1;
    explicit Lock(const fs::path& path) {
        handle = open(path.c_str(), O_CREAT | O_RDWR, 0600);
        if (handle == -1) throw std::runtime_error("Cannot open data lock.");
        if (flock(handle, LOCK_EX | LOCK_NB) != 0) {
            close(handle);
            throw std::runtime_error("Cannot lock data directory.");
        }
    }
    ~Lock() { close(handle); }
#endif
};

Storage::Storage(const fs::path& directory) : path_(directory / "bank.txt") {
    const bool created = fs::create_directories(directory);
#ifndef _WIN32
    if (created) fs::permissions(directory, fs::perms::owner_all);
#else
    (void)created;
#endif
    lock_ = std::make_unique<Lock>(directory / "bank.lock");
}
Storage::~Storage() = default;

State Storage::load() const {
    State result;
    const auto snapshot = fs::symlink_status(path_);
    if (fs::exists(snapshot) && !fs::is_regular_file(snapshot)) {
        throw std::runtime_error("Bank snapshot must be a regular file.");
    }
    if (!fs::exists(snapshot)) {
        if (fs::exists(path_.parent_path() / "bank.tmp")) {
            throw std::runtime_error("An interrupted first save left bank.tmp. Review it before starting a new bank.");
        }
        return result;
    }
    std::ifstream input(path_);
    std::string line;
    if (!input) throw std::runtime_error("Cannot read bank snapshot.");
    if (!std::getline(input, line) || line != "BANK 1") corrupt();
    bool ended = false;
    while (std::getline(input, line)) {
        if (ended) corrupt();
        std::istringstream row(line);
        char tag{};
        row >> tag;
        int type{}, status{};
        switch (tag) {
        case 'A':
            if (!result.administrator.empty() || !(row >> result.administrator)) corrupt();
            break;
        case 'C': {
            CustomerRecord record;
            auto& p = record.profile;
            if (!(row >> p.id >> std::quoted(p.name) >> std::quoted(p.email) >>
                  std::quoted(p.phone) >> record.credential)) corrupt();
            if (p.id <= 0 || !result.customers.emplace(p.id, std::move(record)).second) corrupt();
            break;
        }
        case 'B': {
            Account account;
            if (!(row >> account.id >> account.owner >> type >> status >> account.balance)) corrupt();
            account.type = enumField<AccountType>(type, 2);
            account.status = enumField<AccountStatus>(status, 3);
            insert(result.accounts, account);
            break;
        }
        case 'T': {
            Transaction tx;
            if (!(row >> tx.id >> type >> tx.amount >> tx.timestamp >> tx.source >> tx.destination)) corrupt();
            tx.kind = enumField<Kind>(type, 7);
            insert(result.transactions, tx);
            break;
        }
        case 'D': {
            FixedDeposit deposit;
            if (!(row >> deposit.id >> deposit.account >> deposit.principal >> deposit.maturity >>
                  deposit.rate >> deposit.months >> deposit.opened >> deposit.due >> deposit.redeemed)) corrupt();
            insert(result.deposits, deposit);
            break;
        }
        case 'L': {
            Loan loan;
            if (!(row >> loan.id >> loan.account >> type >> status >> loan.principal >> loan.emi >>
                  loan.outstanding >> loan.rate >> loan.months)) corrupt();
            loan.type = enumField<LoanType>(type, 3);
            loan.status = enumField<LoanStatus>(status, 5);
            insert(result.loans, loan);
            break;
        }
        case 'Z': {
            std::size_t customers{}, accounts{}, transactions{}, deposits{}, loans{};
            if (!(row >> customers >> accounts >> transactions >> deposits >> loans) ||
                customers != result.customers.size() || accounts != result.accounts.size() ||
                transactions != result.transactions.size() || deposits != result.deposits.size() ||
                loans != result.loans.size()) corrupt();
            ended = true;
            break;
        }
        default: corrupt();
        }
        if (!(row >> std::ws).eof()) corrupt();
    }
    if (!input.eof() || !ended) corrupt();
    validate(result);
    return result;
}

void Storage::save(const State& state) const {
    const auto temporary = path_.parent_path() / "bank.tmp";
    if (fs::is_symlink(temporary) || (fs::exists(temporary) && !fs::is_regular_file(temporary))) {
        throw std::runtime_error("Unsafe temporary bank file.");
    }
    std::ofstream output(temporary, std::ios::trunc);
    if (!output) throw std::runtime_error("Cannot write temporary bank file.");
    output << "BANK 1\nA " << state.administrator << '\n';
    for (const auto& [id, record] : state.customers) {
        const auto& p = record.profile;
        output << "C " << id << ' ' << std::quoted(p.name) << ' ' << std::quoted(p.email) << ' '
               << std::quoted(p.phone) << ' ' << record.credential << '\n';
    }
    for (const auto& [id, a] : state.accounts) {
        output << "B " << id << ' ' << a.owner << ' ' << static_cast<int>(a.type) << ' '
               << static_cast<int>(a.status) << ' ' << a.balance << '\n';
    }
    for (const auto& [id, t] : state.transactions) {
        output << "T " << id << ' ' << static_cast<int>(t.kind) << ' ' << t.amount << ' '
               << t.timestamp << ' ' << t.source << ' ' << t.destination << '\n';
    }
    for (const auto& [id, d] : state.deposits) {
        output << "D " << id << ' ' << d.account << ' ' << d.principal << ' ' << d.maturity << ' '
               << d.rate << ' ' << d.months << ' ' << d.opened << ' ' << d.due << ' ' << d.redeemed << '\n';
    }
    for (const auto& [id, l] : state.loans) {
        output << "L " << id << ' ' << l.account << ' ' << static_cast<int>(l.type) << ' '
               << static_cast<int>(l.status) << ' ' << l.principal << ' ' << l.emi << ' '
               << l.outstanding << ' ' << l.rate << ' ' << l.months << '\n';
    }
    output << "Z " << state.customers.size() << ' ' << state.accounts.size() << ' '
           << state.transactions.size() << ' ' << state.deposits.size() << ' ' << state.loans.size() << '\n';
    output.close();
    if (!output) throw std::runtime_error("Could not finish writing bank data.");

#ifdef _WIN32
    HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        throw std::system_error(static_cast<int>(GetLastError()), std::system_category(),
                                "Cannot open temporary snapshot for sync");
    }
    const BOOL synced = FlushFileBuffers(file);
    CloseHandle(file);
    if (!synced) throw std::runtime_error("Cannot sync temporary bank snapshot.");
    if (!MoveFileExW(temporary.c_str(), path_.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        throw std::runtime_error("Could not replace bank data. Previous snapshot preserved.");
    }
#else
    const int file = open(temporary.c_str(), O_RDONLY);
    if (file == -1) throw std::runtime_error("Cannot open temporary snapshot for sync.");
    const int synced = fsync(file);
    close(file);
    if (synced != 0) throw std::runtime_error("Cannot sync temporary bank snapshot.");
    fs::rename(temporary, path_);
#endif
}
}
