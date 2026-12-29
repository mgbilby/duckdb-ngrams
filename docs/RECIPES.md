# Recipes

## 1. Relative frequency normalized by `total_counts`

```sql
SELECT n.year, n.token,
       n.match_count,
       n.match_count::DOUBLE / t.match_count AS rel_freq
FROM ngrams('test/data/sample_ngrams_v3.tsv') n
JOIN ngram_totals('test/data/sample_total_counts.txt') t USING (year)
WHERE n.token = 'analysis'
ORDER BY n.year;
```

## 2. Convert raw `.gz` shards once to sorted Zstd Parquet

```sql
COPY (
  SELECT token, pos_tag, ngram_order, year, match_count, volume_count
  FROM ngrams('1-00000-of-00024.gz')
  ORDER BY token, year
) TO 'eng_1gram.parquet' (FORMAT PARQUET, COMPRESSION ZSTD, ROW_GROUP_SIZE 65536);
```

## 3. Case-insensitive rolling 5-year average

```sql
WITH yearly AS (
  SELECT ngram_normalize(ngram) AS key, year, sum(match_count) AS hits
  FROM ngrams('test/data/sample_ngrams_v3.tsv')
  GROUP BY 1, 2
)
SELECT key, year, hits,
       avg(hits) OVER (PARTITION BY key ORDER BY year ROWS BETWEEN 2 PRECEDING AND 2 FOLLOWING) AS smoothed
FROM yearly
ORDER BY key, year;
```

## 4. Stream static 2-column frequency lists (Web 1T style)

```sql
SELECT token, pos_tag, match_count
FROM ngrams('test/data/sample_counts.tsv', format := 'counts')
ORDER BY match_count DESC;
```

## 5. Aggregate dependency patterns in Google Books Syntactic Ngrams

```sql
SELECT head_word, pos_tags, dep_labels, sum(count) AS hits
FROM syntactic_ngrams('test/data/sample_syntactic.tsv')
GROUP BY 1, 2, 3
ORDER BY hits DESC;
```

## 6. Filter timestamped GDELT TV/ASR-OCR trigrams across shards

```sql
SELECT source, raw_date, offset_sec, ngram, count
FROM gdelt_ngrams('test/data/IRINN_20260528_000000.ngrams.en.txt')
WHERE offset_sec IS NOT NULL
ORDER BY offset_sec;
```
