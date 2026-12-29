# Changelog

All notable changes to duckdb-ngrams. Versions follow [Semantic Versioning](https://semver.org/).

## [0.1.0]

Initial release of the dependency-free C++17 n-gram corpus DuckDB extension
(Google Books Ngrams v3 `20200217` wide rows, v2 `20120701`, v1 `20090715`,
`total_counts`, static 2-column frequency lists, Google Books Syntactic Ngrams,
and GDELT TV-NGRAM / ASR-OCR trigrams).

### Added
- **Scalars:** `ngram_token`, `ngram_pos`, `ngram_order`, `ngram_normalize`,
  `syn_tokens`.
- **Streaming readers:** `ngrams(path [, max_records := N, format := 'auto'|'v3'|'v2'|'v1'|'counts'])`,
  `ngram_totals(path [, max_records := N])`, `syntactic_ngrams(path [, max_records := N])`,
  and `gdelt_ngrams(path [, max_records := N])`.
- **Lateral twins:** `ngrams_line(line)`, `syntactic_ngrams_line(line)`,
  `gdelt_ngrams_line(line)`.
- **Docs & tests:** `README.md`, `description.yml`, `NOTICE`, `vcpkg.json`,
  `.github/FUNDING.yml`, `.github/workflows/MainDistributionPipeline.yml`,
  `docs/{REFERENCE,RECIPES,DUCKDB2,ECOSYSTEM}.md`, C++ `core_test`, synthetic
  fixtures in `test/data/`, and sqllogictest suite in `test/sql/ngram.test`.
