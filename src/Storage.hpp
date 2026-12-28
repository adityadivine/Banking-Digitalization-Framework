#pragma once

#include "Bank.hpp"

#include <map>

namespace banking {
struct CustomerRecord {
    Profile profile;
    std::string credential;
};

struct State {
    std::string administrator;
    std::map<Id, CustomerRecord> customers;
    std::map<Id, Account> accounts;
    std::map<Id, Transaction> transactions;
    std::map<Id, FixedDeposit> deposits;
    std::map<Id, Loan> loans;
};

class Storage {
public:
    explicit Storage(const std::filesystem::path& directory);
    ~Storage();
    Storage(const Storage&) = delete;
    Storage& operator=(const Storage&) = delete;
    State load() const;
    void save(const State&) const;

private:
    std::filesystem::path path_;
    struct Lock;
    std::unique_ptr<Lock> lock_;
};

std::string hashPassword(const std::string& password);
bool checkPassword(const std::string& password, const std::string& credential);
}
