#include "ngram/parser.hpp"

#include <cstdlib>

namespace ngram {

namespace {

bool IsUniversalPosTag(std::string_view tag) {
	static constexpr std::string_view TAGS[] = {
	    ".", "ADJ", "ADP", "ADV", "CONJ", "DET", "NOUN", "NUM", "PRON", "PRT", "VERB", "X",
	};
	for (std::string_view t : TAGS) {
		if (tag == t) {
			return true;
		}
	}
	return false;
}

std::string_view TrimRightCr(std::string_view s) {
	while (!s.empty() && (s.back() == '\r' || s.back() == '\n')) {
		s.remove_suffix(1);
	}
	return s;
}

std::string_view StripBom(std::string_view s) {
	if (s.size() >= 3 && static_cast<unsigned char>(s[0]) == 0xEF && static_cast<unsigned char>(s[1]) == 0xBB &&
	    static_cast<unsigned char>(s[2]) == 0xBF) {
		s.remove_prefix(3);
	}
	return s;
}

bool ParseInt64(std::string_view s, int64_t &out) {
	while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) {
		s.remove_prefix(1);
	}
	while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) {
		s.remove_suffix(1);
	}
	if (s.empty()) {
		return false;
	}
	bool neg = false;
	size_t i = 0;
	if (s[0] == '-') {
		neg = true;
		i = 1;
	} else if (s[0] == '+') {
		i = 1;
	}
	if (i >= s.size()) {
		return false;
	}
	uint64_t acc = 0;
	for (; i < s.size(); i++) {
		const char c = s[i];
		if (c < '0' || c > '9') {
			return false;
		}
		acc = acc * 10u + static_cast<uint64_t>(c - '0');
	}
	out = neg ? -static_cast<int64_t>(acc) : static_cast<int64_t>(acc);
	return true;
}

bool IsAllDigits(std::string_view s) {
	if (s.empty()) {
		return false;
	}
	for (char c : s) {
		if (c < '0' || c > '9') {
			return false;
		}
	}
	return true;
}

void SplitSingleTokenPos(std::string_view tok, std::string_view &base_out, std::string_view &tag_out) {
	base_out = tok;
	tag_out = {};
	// Standalone wildcard POS tag (e.g. `_NOUN_`, `_ADJ_`).
	if (tok.size() >= 3 && tok.front() == '_' && tok.back() == '_') {
		std::string_view inner = tok.substr(1, tok.size() - 2);
		if (IsUniversalPosTag(inner)) {
			base_out = tok;
			tag_out = inner;
			return;
		}
	}
	const size_t pos = tok.rfind('_');
	if (pos == std::string_view::npos || pos == 0 || pos + 1 >= tok.size()) {
		return;
	}
	std::string_view suffix = tok.substr(pos + 1);
	if (IsUniversalPosTag(suffix)) {
		base_out = tok.substr(0, pos);
		tag_out = suffix;
	}
}

void SplitByChar(std::string_view s, char delim, std::vector<std::string_view> &out) {
	out.clear();
	size_t start = 0;
	while (start <= s.size()) {
		const size_t p = s.find(delim, start);
		if (p == std::string_view::npos) {
			out.push_back(s.substr(start));
			break;
		}
		out.push_back(s.substr(start, p - start));
		start = p + 1;
	}
}

void MakeBaseRow(std::string_view raw_ngram, NgramRow &row) {
	row.ngram.assign(raw_ngram.data(), raw_ngram.size());
	SplitNgramPos(raw_ngram, row.token, row.pos_tag);
	row.ngram_order = CountNgramOrder(raw_ngram);
}

} // namespace

void SplitNgramPos(std::string_view raw, std::string &token_out, std::string &pos_out) {
	token_out.clear();
	pos_out.clear();
	bool has_any_tag = false;
	std::vector<std::string_view> tags;
	size_t i = 0;
	bool first = true;
	while (i < raw.size()) {
		while (i < raw.size() && (raw[i] == ' ' || raw[i] == '\t')) {
			i++;
		}
		if (i >= raw.size()) {
			break;
		}
		const size_t start = i;
		while (i < raw.size() && raw[i] != ' ' && raw[i] != '\t') {
			i++;
		}
		std::string_view tok = raw.substr(start, i - start);
		std::string_view base;
		std::string_view tag;
		SplitSingleTokenPos(tok, base, tag);
		if (!first) {
			token_out.push_back(' ');
		}
		first = false;
		token_out.append(base.data(), base.size());
		tags.push_back(tag);
		if (!tag.empty()) {
			has_any_tag = true;
		}
	}
	if (has_any_tag) {
		for (size_t k = 0; k < tags.size(); k++) {
			if (k > 0) {
				pos_out.push_back(' ');
			}
			if (tags[k].empty()) {
				pos_out.push_back('-');
			} else {
				pos_out.append(tags[k].data(), tags[k].size());
			}
		}
	}
}

int64_t CountNgramOrder(std::string_view raw) {
	int64_t count = 0;
	bool in_tok = false;
	for (char c : raw) {
		if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
			in_tok = false;
		} else if (!in_tok) {
			in_tok = true;
			count++;
		}
	}
	return count;
}

std::string NormalizeNgram(std::string_view raw) {
	std::string tok;
	std::string pos;
	SplitNgramPos(raw, tok, pos);
	for (char &c : tok) {
		if (c >= 'A' && c <= 'Z') {
			c = static_cast<char>(c - 'A' + 'a');
		}
	}
	return tok;
}

void SplitSyntacticTokens(std::string_view syn, std::string &tokens_out, std::string &pos_out, std::string &dep_out) {
	tokens_out.clear();
	pos_out.clear();
	dep_out.clear();
	bool first = true;
	bool any_pos = false;
	bool any_dep = false;
	std::vector<std::string_view> pos_parts;
	std::vector<std::string_view> dep_parts;

	size_t i = 0;
	while (i < syn.size()) {
		while (i < syn.size() && (syn[i] == ' ' || syn[i] == '\t')) {
			i++;
		}
		if (i >= syn.size()) {
			break;
		}
		const size_t start = i;
		while (i < syn.size() && syn[i] != ' ' && syn[i] != '\t') {
			i++;
		}
		std::string_view item = syn.substr(start, i - start);
		std::string_view word = item;
		std::string_view pos;
		std::string_view dep;

		// Split `word/POS/dep/head_idx` from the right so slashes inside `word` stay intact.
		const size_t s3 = item.rfind('/');
		if (s3 != std::string_view::npos && s3 > 0) {
			const size_t s2 = item.rfind('/', s3 - 1);
			if (s2 != std::string_view::npos && s2 > 0) {
				const size_t s1 = item.rfind('/', s2 - 1);
				if (s1 != std::string_view::npos && s1 > 0) {
					word = item.substr(0, s1);
					pos = item.substr(s1 + 1, s2 - s1 - 1);
					dep = item.substr(s2 + 1, s3 - s2 - 1);
					if (!pos.empty()) {
						any_pos = true;
					}
					if (!dep.empty()) {
						any_dep = true;
					}
				}
			}
		}
		if (!first) {
			tokens_out.push_back(' ');
		}
		first = false;
		tokens_out.append(word.data(), word.size());
		pos_parts.push_back(pos);
		dep_parts.push_back(dep);
	}
	if (any_pos) {
		for (size_t k = 0; k < pos_parts.size(); k++) {
			if (k > 0) {
				pos_out.push_back(' ');
			}
			pos_out.append(pos_parts[k].empty() ? "-" : pos_parts[k]);
		}
	}
	if (any_dep) {
		for (size_t k = 0; k < dep_parts.size(); k++) {
			if (k > 0) {
				dep_out.push_back(' ');
			}
			dep_out.append(dep_parts[k].empty() ? "-" : dep_parts[k]);
		}
	}
}

size_t ParseNgramLine(std::string_view line, NgramFormat fmt, std::vector<NgramRow> &out) {
	line = TrimRightCr(StripBom(line));
	if (line.empty()) {
		return 0;
	}
	std::vector<std::string_view> cols;
	SplitByChar(line, '\t', cols);
	if (cols.size() < 2 || cols[0].empty()) {
		return 0;
	}

	const size_t before = out.size();
	std::string_view raw_ngram = cols[0];
	std::string token;
	std::string pos_tag;
	SplitNgramPos(raw_ngram, token, pos_tag);
	const int64_t order = CountNgramOrder(raw_ngram);

	const bool looks_v3 = cols[1].find(',') != std::string_view::npos;
	if (fmt == NgramFormat::Counts || (fmt == NgramFormat::Auto && cols.size() == 2 && !looks_v3)) {
		int64_t count = 0;
		if (!ParseInt64(cols[1], count)) {
			return 0;
		}
		NgramRow row;
		row.ngram.assign(raw_ngram.data(), raw_ngram.size());
		row.token = std::move(token);
		row.pos_tag = std::move(pos_tag);
		row.ngram_order = order;
		row.has_year = false;
		row.match_count = count;
		row.has_volume_count = false;
		row.has_page_count = false;
		out.push_back(std::move(row));
		return 1;
	}

	if (fmt == NgramFormat::V3Wide || (fmt == NgramFormat::Auto && looks_v3)) {
		std::vector<std::string_view> parts;
		for (size_t i = 1; i < cols.size(); i++) {
			if (cols[i].empty()) {
				continue;
			}
			SplitByChar(cols[i], ',', parts);
			if (parts.size() < 3) {
				continue;
			}
			int64_t year = 0;
			int64_t matches = 0;
			int64_t volumes = 0;
			if (!ParseInt64(parts[0], year) || !ParseInt64(parts[1], matches) || !ParseInt64(parts[2], volumes)) {
				continue;
			}
			NgramRow row;
			row.ngram.assign(raw_ngram.data(), raw_ngram.size());
			row.token = token;
			row.pos_tag = pos_tag;
			row.ngram_order = order;
			row.has_year = true;
			row.year = year;
			row.match_count = matches;
			row.has_volume_count = true;
			row.volume_count = volumes;
			out.push_back(std::move(row));
		}
		return out.size() - before;
	}

	if (fmt == NgramFormat::V1Tall || (fmt == NgramFormat::Auto && cols.size() >= 5)) {
		if (cols.size() < 5) {
			return 0;
		}
		int64_t year = 0;
		int64_t matches = 0;
		int64_t pages = 0;
		int64_t volumes = 0;
		if (!ParseInt64(cols[1], year) || !ParseInt64(cols[2], matches) || !ParseInt64(cols[3], pages) ||
		    !ParseInt64(cols[4], volumes)) {
			return 0;
		}
		NgramRow row;
		MakeBaseRow(raw_ngram, row);
		row.has_year = true;
		row.year = year;
		row.match_count = matches;
		row.has_page_count = true;
		row.page_count = pages;
		row.has_volume_count = true;
		row.volume_count = volumes;
		out.push_back(std::move(row));
		return 1;
	}

	// V2 tall format: ngram \t year \t match_count \t volume_count
	if (cols.size() < 4) {
		return 0;
	}
	int64_t year = 0;
	int64_t matches = 0;
	int64_t volumes = 0;
	if (!ParseInt64(cols[1], year) || !ParseInt64(cols[2], matches) || !ParseInt64(cols[3], volumes)) {
		return 0;
	}
	NgramRow row;
	MakeBaseRow(raw_ngram, row);
	row.has_year = true;
	row.year = year;
	row.match_count = matches;
	row.has_volume_count = true;
	row.volume_count = volumes;
	out.push_back(std::move(row));
	return 1;
}

size_t ParseTotalCountsLine(std::string_view line, std::vector<TotalCountRow> &out) {
	line = TrimRightCr(StripBom(line));
	if (line.empty()) {
		return 0;
	}
	const size_t before = out.size();
	if (line.find(',') != std::string_view::npos) {
		// v2/v3 total_counts: tab-separated `year,match_count,page_count,volume_count` quads.
		std::vector<std::string_view> quads;
		SplitByChar(line, '\t', quads);
		std::vector<std::string_view> parts;
		for (std::string_view q : quads) {
			if (q.empty()) {
				continue;
			}
			SplitByChar(q, ',', parts);
			if (parts.size() < 4) {
				continue;
			}
			TotalCountRow row;
			if (ParseInt64(parts[0], row.year) && ParseInt64(parts[1], row.match_count) &&
			    ParseInt64(parts[2], row.page_count) && ParseInt64(parts[3], row.volume_count)) {
				out.push_back(row);
			}
		}
		return out.size() - before;
	}
	// v1 tab-separated single-row totals: year \t match_count \t page_count \t volume_count
	std::vector<std::string_view> cols;
	SplitByChar(line, '\t', cols);
	if (cols.size() >= 4) {
		TotalCountRow row;
		if (ParseInt64(cols[0], row.year) && ParseInt64(cols[1], row.match_count) &&
		    ParseInt64(cols[2], row.page_count) && ParseInt64(cols[3], row.volume_count)) {
			out.push_back(row);
			return 1;
		}
	}
	return 0;
}

size_t ParseSyntacticNgramLine(std::string_view line, std::vector<SyntacticNgramRow> &out) {
	line = TrimRightCr(StripBom(line));
	if (line.empty()) {
		return 0;
	}
	std::vector<std::string_view> cols;
	SplitByChar(line, '\t', cols);
	if (cols.size() < 4 || cols[1].empty()) {
		return 0;
	}
	int64_t total_count = 0;
	if (!ParseInt64(cols[2], total_count)) {
		return 0;
	}
	std::string tokens;
	std::string pos_tags;
	std::string dep_labels;
	SplitSyntacticTokens(cols[1], tokens, pos_tags, dep_labels);

	const size_t before = out.size();
	std::vector<std::string_view> parts;
	for (size_t i = 3; i < cols.size(); i++) {
		if (cols[i].empty()) {
			continue;
		}
		SplitByChar(cols[i], ',', parts);
		if (parts.size() < 2) {
			continue;
		}
		int64_t year = 0;
		int64_t count = 0;
		if (!ParseInt64(parts[0], year) || !ParseInt64(parts[1], count)) {
			continue;
		}
		SyntacticNgramRow row;
		row.head_word.assign(cols[0].data(), cols[0].size());
		row.syntactic_ngram.assign(cols[1].data(), cols[1].size());
		row.tokens = tokens;
		row.pos_tags = pos_tags;
		row.dep_labels = dep_labels;
		row.total_count = total_count;
		row.year = year;
		row.count = count;
		out.push_back(std::move(row));
	}
	return out.size() - before;
}

void ParseGdeltFilename(std::string_view path, std::string &station_out, std::string &date_out) {
	station_out.clear();
	date_out.clear();
	const size_t slash = path.find_last_of("/\\");
	std::string_view base = (slash == std::string_view::npos) ? path : path.substr(slash + 1);
	const size_t dot = base.find('.');
	if (dot != std::string_view::npos) {
		base = base.substr(0, dot);
	}
	// Pattern: <STATION>_<YYYYMMDD>_<HHMMSS>
	const size_t u2 = base.rfind('_');
	if (u2 == std::string_view::npos || u2 == 0) {
		return;
	}
	std::string_view time_part = base.substr(u2 + 1);
	const size_t u1 = base.rfind('_', u2 - 1);
	if (u1 == std::string_view::npos || u1 == 0) {
		return;
	}
	std::string_view date_part = base.substr(u1 + 1, u2 - u1 - 1);
	if (date_part.size() == 8 && time_part.size() == 6 && IsAllDigits(date_part) && IsAllDigits(time_part)) {
		station_out.assign(base.data(), u1);
		date_out.assign(date_part.data(), date_part.size());
		date_out.push_back('_');
		date_out.append(time_part.data(), time_part.size());
	}
}

bool ParseGdeltNgramLine(std::string_view line, std::string_view default_source, std::string_view default_date,
                         GdeltNgramRow &out) {
	out = GdeltNgramRow {};
	line = TrimRightCr(StripBom(line));
	if (line.empty() || line.front() == '#') {
		return false;
	}
	std::vector<std::string_view> cols;
	SplitByChar(line, '\t', cols);
	if (cols.size() < 2) {
		return false;
	}
	if (cols.size() >= 4) {
		// 4-col TV/Web summary: date \t station \t ngram \t count
		int64_t count = 0;
		if (!ParseInt64(cols[3], count) || cols[2].empty()) {
			return false;
		}
		out.raw_date.assign(cols[0].data(), cols[0].size());
		out.source.assign(cols[1].data(), cols[1].size());
		out.ngram.assign(cols[2].data(), cols[2].size());
		out.ngram_order = CountNgramOrder(out.ngram);
		out.count = count;
		return true;
	}
	int64_t offset = 0;
	if (ParseInt64(cols[0], offset) && !cols[1].empty()) {
		// 2- or 3-col timestamped ASR/OCR trigram: offset_sec \t trigram [\t count]
		int64_t count = 1;
		if (cols.size() >= 3 && !ParseInt64(cols[2], count)) {
			return false;
		}
		out.source.assign(default_source.data(), default_source.size());
		out.raw_date.assign(default_date.data(), default_date.size());
		out.has_offset_sec = true;
		out.offset_sec = offset;
		out.ngram.assign(cols[1].data(), cols[1].size());
		out.ngram_order = CountNgramOrder(out.ngram);
		out.count = count;
		return true;
	}
	// 2-col generic count: ngram \t count
	int64_t count = 0;
	if (cols.size() == 2 && !cols[0].empty() && ParseInt64(cols[1], count)) {
		out.source.assign(default_source.data(), default_source.size());
		out.raw_date.assign(default_date.data(), default_date.size());
		out.ngram.assign(cols[0].data(), cols[0].size());
		out.ngram_order = CountNgramOrder(out.ngram);
		out.count = count;
		return true;
	}
	return false;
}

} // namespace ngram
