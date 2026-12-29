# Reference

## Scalar functions

| function | return type | behavior |
|---|---|---|
| `ngram_token(ngram VARCHAR)` | `VARCHAR` | Strips trailing Google Universal POS suffixes (`_ADJ`, `_ADP`, `_ADV`, `_CONJ`, `_DET`, `_NOUN`, `_NUM`, `_PRON`, `_PRT`, `_VERB`, `_X`, `_.`) from each token without modifying normal underscores (`foo_bar`). Standalone wildcard tags (`_NOUN_`) keep their token verbatim. |
| `ngram_pos(ngram VARCHAR)` | `VARCHAR` | Extracts the Universal POS tag(s) separated by spaces (`-` for untagged tokens inside a tagged multi-word n-gram), or `NULL` if no token carries a POS tag. |
| `ngram_order(ngram VARCHAR)` | `BIGINT` | Counts ASCII-whitespace-separated tokens in the n-gram. |
| `ngram_normalize(ngram VARCHAR)` | `VARCHAR` | Calls `ngram_token` and lowercases ASCII letters for case-insensitive aggregation. |
| `syn_tokens(syntactic_ngram VARCHAR)` | `VARCHAR` | Extracts space-separated surface words from Google Books Syntactic Ngram tokens (`word/POS/dep/head_idx`), splitting from the right so slashes inside words stay intact. |

## Table functions

### `ngrams(path [, max_records := N, format := 'auto'|'v3'|'v2'|'v1'|'counts'])`

Streams local files, `.gz`/`.zst` archives (auto-detected via DuckDB's `FileSystem`), globs, and `httpfs` URLs in constant O(1) memory. Aliases `'web1t'` and `'freq'` are also accepted for `'counts'`.

| # | column | type | notes |
|---|---|---|---|
| 1 | `ngram` | `VARCHAR` | raw n-gram string from column 1 |
| 2 | `token` | `VARCHAR` | POS-stripped n-gram string (`ngram_token`) |
| 3 | `pos_tag` | `VARCHAR` | extracted Universal POS tag(s), or `NULL` |
| 4 | `ngram_order` | `BIGINT` | token count |
| 5 | `year` | `BIGINT` | publication year; `NULL` for static 2-col `counts` |
| 6 | `match_count` | `BIGINT` | total occurrences (in `year`, or across corpus for `counts`) |
| 7 | `volume_count` | `BIGINT` | distinct books containing the n-gram; `NULL` for `counts` |
| 8 | `page_count` | `BIGINT` | populated for v1 (`20090715`) only; `NULL` for v2/v3/`counts` |

`max_records := N` bounds the number of **input lines** parsed (useful for rapid sampling over multi-gigabyte shards).

### `ngram_totals(path [, max_records := N])`

Reads Google Books Ngrams `total_counts` files (both v2/v3 tab-separated `year,match,page,volume` quadruplets and v1 tab-separated single-row `year\tmatch\tpage\tvolume`).

| # | column | type |
|---|---|---|
| 1 | `year` | `BIGINT` |
| 2 | `match_count` | `BIGINT` |
| 3 | `page_count` | `BIGINT` |
| 4 | `volume_count` | `BIGINT` |

### `syntactic_ngrams(path [, max_records := N])`

Flattens Google Books Syntactic Ngrams wide TSV lines (`head_word\tsyntactic-ngram\ttotal_count\tyear,count\t...`).

| # | column | type | notes |
|---|---|---|---|
| 1 | `head_word` | `VARCHAR` | syntactic head word |
| 2 | `syntactic_ngram` | `VARCHAR` | raw `word/POS/dep/head_idx` sequence |
| 3 | `tokens` | `VARCHAR` | space-separated surface words (slashes inside words preserved) |
| 4 | `pos_tags` | `VARCHAR` | space-separated POS tags, or `NULL` |
| 5 | `dep_labels` | `VARCHAR` | space-separated dependency labels, or `NULL` |
| 6 | `total_count` | `BIGINT` | corpus-wide count for the syntactic n-gram |
| 7 | `year` | `BIGINT` | publication year |
| 8 | `count` | `BIGINT` | occurrences in `year` |

### `gdelt_ngrams(path [, max_records := N])`

Streams GDELT TV-NGRAM and ASR/OCR trigram text files. Supports 2-col timestamped (`offset_sec\ttrigram`), 3-col timestamped (`offset_sec\ttrigram\tcount`), 4-col TV/Web summaries (`date\tstation\tngram\tcount`), and 2-col generic counts (`ngram\tcount`). Comment lines starting with `#` are skipped. Station and timestamp defaults are extracted from filenames matching `<STATION>_<YYYYMMDD>_<HHMMSS>.ngrams.*`.

| # | column | type | notes |
|---|---|---|---|
| 1 | `source` | `VARCHAR` | station/source from column 2 (4-col) or filename, or `NULL` |
| 2 | `offset_sec` | `BIGINT` | broadcast offset in seconds (2/3-col timestamped), or `NULL` |
| 3 | `ngram` | `VARCHAR` | raw n-gram or trigram text |
| 4 | `ngram_order` | `BIGINT` | whitespace-separated token count |
| 5 | `count` | `BIGINT` | occurrence count (defaults to `1` for 2-col timestamped lines) |
| 6 | `raw_date` | `VARCHAR` | date string from column 1 (4-col) or filename stamp, or `NULL` |

### Lateral twins

| function | schema |
|---|---|
| `ngrams_line(line VARCHAR)` | same 8 columns as `ngrams(...)` |
| `syntactic_ngrams_line(line VARCHAR)` | same 8 columns as `syntactic_ngrams(...)` |
| `gdelt_ngrams_line(line VARCHAR)` | same 6 columns as `gdelt_ngrams(...)` |
