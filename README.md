# duckdb-ngrams

[![DOI](https://zenodo.org/badge/DOI/10.5281/zenodo.25807100.svg)](https://doi.org/10.5281/zenodo.25807100)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)
![GitHub Release](https://img.shields.io/github/v/release/mgbilby/duckdb-ngrams)
![GitHub Actions Workflow Status](https://img.shields.io/github/actions/workflow/status/mgbilby/duckdb-ngrams/.github%2Fworkflows%2FMainDistributionPipeline.yml)
[![DuckDB](https://img.shields.io/static/v1?label=duckdb&message=v2.0.1&color=blue)](https://github.com/duckdb/duckdb/releases)
[![Community downloads per week](https://img.shields.io/badge/dynamic/json?url=https%3A%2F%2Fcommunity-extensions.duckdb.org%2Fdownloads-last-week.json&query=%24.ngram&label=downloads%2Fweek&color=brightgreen)](https://duckdb.org/community_extensions/download_metrics)
[![Total downloads](https://img.shields.io/badge/dynamic/json?url=https%3A%2F%2Fraw.githubusercontent.com%2Fmgbilby%2Fduckdb-ngrams%2Fmain%2Fstats%2Ftotal-downloads.json&query=%24.ngram&label=downloads%2Ftotal&color=blue)](https://duckdb.org/community_extensions/download_metrics)

Streaming, dependency-free C++17 **DuckDB Community Extension** for querying
**Google Books Ngrams**, **Google Books Syntactic Ngrams**, static 2-column
frequency lists (Web 1T style), and **GDELT TV-NGRAM / ASR-OCR trigram** dumps
directly as typed relational tables in constant O(1) memory.

| area | coverage | functions |
|---|---|---|
| **Scalars** | strip/extract Universal POS suffixes without mangling internal underscores, count n-gram order, normalize case, extract words from syntactic tokens | `ngram_token`, `ngram_pos`, `ngram_order`, `ngram_normalize`, `syn_tokens` |
| **Corpus readers** | stream v3 wide, v2 tall, v1 tall, 2-col `counts` (Web 1T style), `total_counts`, Syntactic Ngrams, and GDELT TV/ASR/OCR trigrams (`.gz`/`.zst`, globs, `httpfs`, `max_records := N`, projection pushdown) | `ngrams`, `ngram_totals`, `syntactic_ngrams`, `gdelt_ngrams` |
| **Lateral twins** | flatten raw lines already held in a DuckDB column | `ngrams_line`, `syntactic_ngrams_line`, `gdelt_ngrams_line` |

- Pure C++17 with zero external dependencies (no `zlib`, no `vcpkg`)
- Auto-detects v3 wide (`ngram\tyear,match,vol\t...`), v2 tall (`ngram\tyear\tmatch\tvol`), v1 tall (`ngram\tyear\tmatch\tpage\tvol`), and 2-col static frequency counts (`ngram\tcount`, e.g. Web 1T)
- Splits Syntactic Ngram tokens (`word/POS/dep/head_idx`) from the right so slashes inside words stay intact
- Extracts station and timestamp metadata directly from GDELT filenames (`<STATION>_<YYYYMMDD>_<HHMMSS>.ngrams.*`)
- Zero network requests; reads bulk dumps you obtain yourself

Current status: **0.1.0** — built and tested against DuckDB `v2.0.1`.

## Installation

Once published to DuckDB Community Extensions:

```sql
INSTALL ngram FROM community;
LOAD ngram;
```

## Quick start

```sql
SELECT ngram_token('analysis_NOUN');            -- analysis
SELECT ngram_pos('analysis_NOUN');              -- NOUN
SELECT ngram_order('in_ADP the_DET dark_NOUN'); -- 3
SELECT ngram_normalize('Analysis_NOUN');        -- analysis
SELECT syn_tokens('in/IN/ROOT/0 a/b/NN/pobj/1'); -- in a/b

-- Flatten Google Books Ngrams v3 wide rows into typed yearly rows
SELECT ngram, token, pos_tag, year, match_count, volume_count
FROM ngrams('test/data/sample_ngrams_v3.tsv')
ORDER BY ngram, year;

-- Stream static 2-column frequency lists (Web 1T style)
SELECT token, pos_tag, match_count
FROM ngrams('test/data/sample_counts.tsv', format := 'counts')
ORDER BY match_count DESC;

-- Query Google Books Syntactic Ngrams (dependency trees)
SELECT head_word, tokens, pos_tags, dep_labels, year, count
FROM syntactic_ngrams('test/data/sample_syntactic.tsv')
ORDER BY head_word, year;

-- Query GDELT TV-NGRAM / 2026 ASR-OCR trigram files (auto-extracts station/date from filename)
SELECT source, offset_sec, ngram, count, raw_date
FROM gdelt_ngrams('test/data/IRINN_20260528_000000.ngrams.en.txt')
ORDER BY ngram;

-- Relative frequency by joining against total_counts
SELECT n.year, n.token, n.match_count::DOUBLE / t.match_count AS rel_freq
FROM ngrams('test/data/sample_ngrams_v3.tsv') n
JOIN ngram_totals('test/data/sample_total_counts.txt') t USING (year)
WHERE n.token = 'analysis'
ORDER BY n.year;
```

> **Not affiliated with Google or the GDELT Project.** `duckdb-ngrams` is an
> independent open-source project. It is not affiliated with, endorsed by, or
> sponsored by Google or the GDELT Project.

## Documentation

| document | what it holds |
|---|---|
| [docs/REFERENCE.md](docs/REFERENCE.md) | function signatures, output columns, format detection, POS-tag rules |
| [docs/RECIPES.md](docs/RECIPES.md) | relative frequencies, Parquet conversion, diachronic smoothing, POS pivots |
| [docs/ECOSYSTEM.md](docs/ECOSYSTEM.md) | composing `ngram` with `httpfs`, Parquet, and full-text/DH workflows |
| [docs/DUCKDB2.md](docs/DUCKDB2.md) | DuckDB v1.5.x and v2.0 compatibility shims in `ngram/compat.hpp` |
| [NOTICE](NOTICE) | format documentation, non-affiliation statement, test-data provenance |

## Building

```sh
make core_test          # standalone C++17 core tests (no DuckDB required)
make portability_check  # g++ & clang++ strict -Werror checks
GEN=ninja make release  # full DuckDB extension build
make test               # sqllogictest suite
```

## License

MIT — see [`LICENSE`](LICENSE). Synthetic fixtures in `test/data/` are MIT
licensed; see [`NOTICE`](NOTICE).
