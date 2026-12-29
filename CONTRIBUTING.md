# Contributing

- Format C++ with `make format` and verify with `make format-check`.
- Run standalone core tests with `make core_test` and multi-compiler checks
  with `make portability_check`.
- Build and run sqllogictests with `GEN=ninja make release && make test`.
- Keep changes dependency-free C++17 and update `test/sql/ngram.test` when
  changing parser behavior or output schemas.
