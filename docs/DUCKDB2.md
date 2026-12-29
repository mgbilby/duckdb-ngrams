# DuckDB v1.5.x and v2.0 compatibility

All version-dependent DuckDB API calls live in `src/include/ngram/compat.hpp`
(`NGRAM_DUCKDB_V2`), mirroring `mgbilby/duckdb-yorc` and `mgbilby/duckdb-viaf`:

- `NgramBindNames` (`vector<string>` on v1.5, `vector<Identifier>` on v2.0)
- `NgramFlatData` (`GetData` vs `GetDataMutable`)
- `NgramSetCardinality` (`SetCardinality` vs `SetChildCardinality`)
- `NgramUnaryWithNulls` (`ExecuteWithNulls` vs `optional<T>` `Execute`)
- `NgramAddNamedParameter` (`named_parameters` vs `TypedKwargs`)
- `NgramRegisterReader` (single `TableFunction` vs `TableFunctionMultiFileWrapper`)
