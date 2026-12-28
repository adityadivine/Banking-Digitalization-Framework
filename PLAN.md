# Banking Digitalization Framework plan

## Baseline audit

- [x] Clone upstream and preserve its history.
- [x] Inspect the single translation unit and README. Build and run the original with Clang on Windows.
- [x] Inventory account opening, enquiry, deposit, withdrawal, closure, account listing, password prompt, personal details and loan menu.
- [x] Identify defects. Map indexing creates phantom accounts, failed inputs poison the menu, the account sequence reads an uninitialized field on an empty store, and Windows truncates the hardcoded identity number. Negative amounts can reverse money flows. The password is reset each run, details are shared globals, and loans have no records. Destructor-time truncation can lose data and can't report failures safely.

## Design

Keep the Bank service and account model. Put records, service interfaces and financial helpers in include/, implementations and terminal menus in src/, and automated tests in tests/. Use C++17 value types, scoped enums and an encapsulated Bank for service operations. The account balance and journal share the same commit. Use composition for records and avoid a hierarchy for account products that share behavior.

Persist a versioned, quoted text snapshot with a process lock, strict loading and same-directory replacement. Use integer paise, checked operations and UTC transaction timestamps. Keep the old Bank.data format untouched and provide a path to review legacy balances. Use platform cryptographic libraries for salted PBKDF2 credentials.

## Milestones and completion checklist

- [x] Audit and write the plan before implementation.
- [x] Split the C++ modules and establish a warning-enabled CMake build.
- [x] Implement registration, profile, passwords, account ownership, transfers and account lifecycle.
- [x] Implement searchable and exportable history, calculators, analytics, fixed deposits and loans.
- [x] Implement administrator reviews, account freezing and startup/storage safeguards.
- [x] Exercise valid and invalid operations, reloads, ownership, interest and EMI in CTest.
- [x] Run the terminal through customer and administrator workflows and document setup, legacy records and limitations.

## Verification

- [x] Windows MSVC Release build completed with warnings enabled.
- [x] CTest passed on Windows. The Clang AddressSanitizer build also passed the banking and finance suite.
- [x] Scripted terminal run covered customer registration, invalid menu input, payments, filtered CSV export, administrator approval, loan activation and repayment, fixed deposit funding, reload and legacy review.
- Linux runtime verification was unavailable on the Windows development machine.
