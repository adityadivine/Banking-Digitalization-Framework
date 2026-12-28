# Development guide

Keep the Banking Digitalization Framework a small, C++17 terminal simulation. Use the standard library for application logic, Windows CNG or OpenSSL for password verification, and local snapshot storage. Use fictional information in examples and test fixtures.

- Keep UI prompts in `src/main.cpp`, service authorization and money movement in `src/Bank.cpp`, and persistence in `src/Storage.cpp`.
- Keep identifiers stable and monetary values in paise. Route postings through the journal update inside the same snapshot commit as product and balance changes.
- Prefer scoped enums, value types, RAII and const-correct interfaces. Keep compiler warnings enabled. Give user-correctable errors a short message and leave existing data intact on failure.
- If a snapshot format changes, preserve existing records with a versioned load or migration path. Preserve `Bank.data` files during legacy review.
- Build with `cmake -S . -B build` and `cmake --build build --config Release`.
- Test with `ctest --test-dir build -C Release --output-on-failure`. Exercise revised UI flows against a separate fictional data directory.
- Keep the README and plan aligned with product behavior, formulas, and verification results.
