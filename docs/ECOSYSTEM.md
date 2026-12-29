# Ecosystem

`duckdb-ngrams` focuses strictly on streaming and normalizing flat n-gram corpus
exports (Google Books Ngrams `v3`/`v2`/`v1`/`total_counts`, static 2-column
frequency lists, Google Books Syntactic Ngrams, and GDELT TV/ASR-OCR trigrams).
It composes cleanly with:

- **`httpfs`:** stream shards or `total_counts` directly over HTTP/S3 without
  downloading the entire multi-terabyte corpus.
- **Parquet (`COPY ... TO ...`):** materialize filtered subsets (e.g. a single
  century or vocabulary list) into sorted Zstd Parquet for sub-second repeat
  analysis.
- **Digital humanities / lexical workflows:** pair with DuckDB window functions
  for diachronic smoothing, burst detection, and POS-shift comparisons.
