#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ngram {

enum class NgramFormat {
	Auto,
	V3Wide,
	V2Tall,
	V1Tall,
	Counts,
};

struct NgramRow {
	std::string ngram;
	std::string token;
	std::string pos_tag;
	int64_t ngram_order = 0;
	bool has_year = true;
	int64_t year = 0;
	int64_t match_count = 0;
	bool has_volume_count = true;
	int64_t volume_count = 0;
	bool has_page_count = false;
	int64_t page_count = 0;
};

struct TotalCountRow {
	int64_t year = 0;
	int64_t match_count = 0;
	int64_t page_count = 0;
	int64_t volume_count = 0;
};

struct SyntacticNgramRow {
	std::string head_word;
	std::string syntactic_ngram;
	std::string tokens;
	std::string pos_tags;
	std::string dep_labels;
	int64_t total_count = 0;
	int64_t year = 0;
	int64_t count = 0;
};

struct GdeltNgramRow {
	std::string source;
	bool has_offset_sec = false;
	int64_t offset_sec = 0;
	std::string ngram;
	int64_t ngram_order = 0;
	int64_t count = 1;
	std::string raw_date;
};

//! Splits Google Universal POS suffixes (`_NOUN`, `_VERB`, `_ADJ`, etc.) from
//! each token without mangling normal underscores (`foo_bar`). Standalone
//! wildcard tokens (`_NOUN_`) keep their token verbatim and report the tag.
void SplitNgramPos(std::string_view raw, std::string &token_out, std::string &pos_out);

//! Counts ASCII-whitespace-separated tokens in an n-gram string.
int64_t CountNgramOrder(std::string_view raw);

//! Strips optional POS suffixes, lowercases ASCII letters, and collapses
//! whitespace into single spaces for case-insensitive aggregation.
std::string NormalizeNgram(std::string_view raw);

//! Parses space-separated Google Books Syntactic Ngram tokens
//! (`word/POS/dep/head_idx`), splitting from the right so slashes inside words
//! are preserved.
void SplitSyntacticTokens(std::string_view syn, std::string &tokens_out, std::string &pos_out, std::string &dep_out);

//! Parses a Google Books Ngrams line in v3 wide (`ngram\ty,m,v\t...`), v2 tall
//! (`ngram\ty\tm\tv`), v1 tall (`ngram\ty\tm\tp\tv`), or static 2-column
//! frequency-list (`ngram\tcount`, e.g. Web 1T) format. Returns rows appended.
size_t ParseNgramLine(std::string_view line, NgramFormat fmt, std::vector<NgramRow> &out);

//! Parses Google Books Ngrams `total_counts` lines — either comma-separated
//! quadruplets (`year,match,page,volume\t...`) or single tab-separated rows
//! (`year\tmatch\tpage\tvolume`). Returns the number of rows appended.
size_t ParseTotalCountsLine(std::string_view line, std::vector<TotalCountRow> &out);

//! Parses one Google Books Syntactic Ngrams wide TSV line:
//! `head_word\tsyntactic-ngram\ttotal_count\tyear,count\tyear,count\t...`
//! Returns the number of yearly rows appended (0 for blank/malformed lines).
size_t ParseSyntacticNgramLine(std::string_view line, std::vector<SyntacticNgramRow> &out);

//! Extracts `(station, date_stamp)` metadata from a GDELT filename such as
//! `IRINN_20260528_000000.ngrams.en.txt`. Leaves fields empty if unmatched.
void ParseGdeltFilename(std::string_view path, std::string &station_out, std::string &date_out);

//! Parses one GDELT TV/Web Ngram or 2026 ASR/OCR trigram line:
//!   - 2-col timestamped trigram: `offset_sec\ttrigram`
//!   - 3-col timestamped trigram: `offset_sec\ttrigram\tcount`
//!   - 4-col TV/Web summary:      `date\tstation\tngram\tcount`
//!   - 2-col generic count:       `ngram\tcount`
//! Returns false for blank/comment/malformed lines.
bool ParseGdeltNgramLine(std::string_view line, std::string_view default_source, std::string_view default_date,
                         GdeltNgramRow &out);

} // namespace ngram
