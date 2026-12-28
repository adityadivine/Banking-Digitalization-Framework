# Banking Digitalization Framework

A C++17 terminal application for practicing banking workflows with fictional customers and rupee balances. It is an educational simulation and must never process real funds or personal information.

## What you can do

- **Customer** — Register and sign in with an email address, edit your profile, change your password, and open, inspect or close savings and current accounts.
- **Payments** — Deposit, withdraw and transfer funds. Filter posted transactions by ID, type or UTC date, export selected rows to CSV, and see monthly activity.
- **Fixed deposits** — Review the current rate, preview maturity, fund a deposit and redeem it after its due date.
- **Loans** — Request a personal, education or home loan, select the rate and tenure, activate an approved loan and repay from the settlement account.
- **Administrator** — Find customers, inspect accounts and transactions, review loan applications, freeze or reactivate accounts, and see bank-wide statistics.
- **Calculators** — Compute simple interest, compound interest, fixed-deposit maturity and EMI using the same functions as the banking workflows.

## Build and run

Install CMake 3.16 or later and a C++17 compiler. On Windows, install Visual Studio or Build Tools with the Desktop development with C++ workload. The application links to Windows CNG. On Linux, install a C++ toolchain and the OpenSSL development package (for example, `libssl-dev` on Debian or Ubuntu).

```sh
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

With the Visual Studio generator, run from the project root in PowerShell:

```powershell
.\build\Release\banking.exe
```

With a single-config generator on Linux, run:

```sh
./build/banking
```

Pass a directory as the first argument to use separate records, for example `./build/banking data/demo`. With no argument, records and exports go in `data/` relative to your working directory. Set `NO_COLOR` to disable color.

## Try it with fictional data

1. Start with a fresh data directory and set an administrator password of at least 12 characters. The project has no preset credentials.
2. Register **Tara Example**, email `tara@example.test` and phone `1111111111`. Pick a separate fictional password.
3. Log in, open a Savings and a Current account, then deposit `1000.00` into Savings. Transfer `200.00` to Current and use **History** to export the transfer. Both accounts show the transfer, and Tara's history counts it once.
4. Use **Fixed deposits** to preview a 12-month deposit of `500.00` from Savings. The deposit becomes eligible for redemption on the displayed UTC date.
5. Apply for an Education loan. Log out, sign in as administrator and approve the application. Return to the customer dashboard, activate the loan to receive the funds, then make a partial or full repayment.
6. To close an account, withdraw or transfer out its balance and settle any outstanding products. Closure preserves the account number and history.

```text
Banking Digitalization Framework
================================
1 Register customer   2 Customer login   3 Administrator login
4 Financial calculators   5 About   0 Exit
Choice:
```

## Calculation and transaction rules

- Money is stored as integer paise. Individual inputs and balances are capped at INR 1,000,000,000. Deposits, withdrawals and transfers require positive amounts. A confirmed identical payment is blocked for ten seconds. CSV stores amounts in paise.
- Simple interest uses principal × annual rate × months / 12. Compound interest and fixed deposits use monthly compounding, principal × (1 + annual rate / 12)^months. The payout is rounded to the nearest paise, and each fixed-deposit month is 30 days for eligibility.
- EMI uses the standard amortizing monthly payment and is rounded to a paise. Zero-rate payments divide the principal by the number of months. For this simulation, the debt on activation is the greater of principal or rounded EMI × months, and repayments reduce that total directly. There are no penalties, schedules, prepayment rebates or interest recalculations.
- The default annual rates are 6.50% for fixed deposits, 12.00% for personal loans, 8.50% for education loans and 9.00% for home loans. Set `BANK_FD_RATE`, `BANK_PERSONAL_RATE`, `BANK_EDUCATION_RATE` or `BANK_HOME_RATE` to a percentage such as `7.25` before launching. Existing terms are stored with each product.
- Savings and Current accounts share the same balance and transaction rules. Both allow a zero balance. Freezing blocks financial activity until an administrator reactivates the account.

## Storage and legacy records

The original `Bank.data` held account IDs, names and floating-point balances. The older format has no reliable ownership or authentication information. Review a copy with `banking --review-legacy path/to/Bank.data` using the appropriate executable path above. The review command displays balances as recorded, checks for malformed records and duplicate IDs, and leaves the file intact. To carry fictional balances forward, verify the owners, register them and record the verified opening amounts as deposits in new accounts. The original application remains available in Git history.

The application writes a single versioned `bank.txt` containing the account ledger, customer records, products and salted PBKDF2-HMAC-SHA-256 credentials. Windows uses CNG and Linux uses OpenSSL. Every successful change is saved before it is reported as complete. A local lock prevents two running instances from updating one data directory. Invalid snapshots stop startup. Keep backups of `bank.txt`, and retain any `bank.tmp` left after an interrupted first save until you have reviewed it. Use an OS-private directory and a local filesystem. File permissions and backups are your responsibility. The snapshot is neither encrypted nor tamper-evident, and saving a snapshot is not a substitute for power-loss recovery or database durability guarantees.

## Source layout

| Path | Purpose |
| --- | --- |
| `include/Bank.hpp` | Records, authenticated sessions and banking operations |
| `src/Bank.cpp` | Account, customer, transaction and product rules |
| `src/Storage.cpp` | Local snapshot, locking and platform password functions |
| `include/Finance.hpp` and `src/Finance.cpp` | Currency parsing, formatting and financial formulas |
| `src/main.cpp` | Terminal menus, summaries, CSV and legacy review |
| `tests/banking_tests.cpp` | Automated financial, authorization, workflow and storage checks |
| `PLAN.md` | Original audit, implementation plan and verification |
