#define DUCKDB_EXTENSION_MAIN

//! DuckDB binding layer over the dependency-free n-gram corpus core in
//! src/core/:
//!
//! Scalars:
//!   ngram_token(ngram)             -> VARCHAR (strips Universal POS suffixes)
//!   ngram_pos(ngram)               -> VARCHAR (extracted Universal POS tag(s), or NULL)
//!   ngram_order(ngram)             -> BIGINT  (whitespace-separated token count)
//!   ngram_normalize(ngram)         -> VARCHAR (POS-stripped, lowercased)
//!   syn_tokens(syntactic_ngram)    -> VARCHAR (space-joined words from word/POS/dep/head)
//!
//! Streaming file readers (local paths, .gz/.zst auto-detect, globs, httpfs URLs;
//! optional `max_records := N`, projection pushdown):
//!   ngrams(path [, max_records := N, format := 'auto'|'v3'|'v2'|'v1'|'counts'])
//!   ngram_totals(path [, max_records := N])
//!   syntactic_ngrams(path [, max_records := N])
//!   gdelt_ngrams(path [, max_records := N])
//!
//! Lateral twins (for raw lines already held in a DuckDB column):
//!   ngrams_line(line)
//!   syntactic_ngrams_line(line)
//!   gdelt_ngrams_line(line)
//!
//! All DuckDB v1.5.x vs v2.0 differences live in ngram/compat.hpp.

#include "ngram_extension.hpp"

#include "ngram/compat.hpp"
#include "ngram/parser.hpp"

#include "duckdb.hpp"
#include "duckdb/common/exception.hpp"
#include "duckdb/common/file_system.hpp"
#include "duckdb/main/extension/extension_loader.hpp"

#include <algorithm>
#include <deque>
#include <string>
#include <utility>
#include <vector>

namespace duckdb {

static constexpr size_t READ_BUF_BYTES = 64 * 1024;
static constexpr size_t MAX_LINE_BYTES = 16 * 1024 * 1024;

// ---------------------------------------------------------------------------
// Scalars
// ---------------------------------------------------------------------------

static void NgramTokenFun(DataChunk &args, ExpressionState &, Vector &result) {
	UnaryExecutor::Execute<string_t, string_t>(args.data[0], result, args.size(), [&](string_t s) {
		std::string tok;
		std::string pos;
		ngram::SplitNgramPos(s.GetString(), tok, pos);
		return StringVector::AddString(result, tok);
	});
}

static void NgramPosFun(DataChunk &args, ExpressionState &, Vector &result) {
	NgramUnaryWithNulls<string_t, string_t>(args.data[0], result, args.size(), [&](string_t s, bool &is_null) {
		std::string tok;
		std::string pos;
		ngram::SplitNgramPos(s.GetString(), tok, pos);
		if (pos.empty()) {
			is_null = true;
			return string_t();
		}
		return StringVector::AddString(result, pos);
	});
}

static void NgramOrderFun(DataChunk &args, ExpressionState &, Vector &result) {
	UnaryExecutor::Execute<string_t, int64_t>(args.data[0], result, args.size(),
	                                          [](string_t s) { return ngram::CountNgramOrder(s.GetString()); });
}

static void NgramNormalizeFun(DataChunk &args, ExpressionState &, Vector &result) {
	UnaryExecutor::Execute<string_t, string_t>(args.data[0], result, args.size(), [&](string_t s) {
		return StringVector::AddString(result, ngram::NormalizeNgram(s.GetString()));
	});
}

static void SynTokensFun(DataChunk &args, ExpressionState &, Vector &result) {
	UnaryExecutor::Execute<string_t, string_t>(args.data[0], result, args.size(), [&](string_t s) {
		std::string toks;
		std::string pos;
		std::string dep;
		ngram::SplitSyntacticTokens(s.GetString(), toks, pos, dep);
		return StringVector::AddString(result, toks);
	});
}

// ---------------------------------------------------------------------------
// Helpers & Schemas
// ---------------------------------------------------------------------------

static void SetVarcharOrNull(Vector &vec, idx_t row, const std::string &val) {
	if (val.empty()) {
		FlatVector::SetNull(vec, row, true);
	} else {
		NgramFlatData<string_t>(vec)[row] = StringVector::AddString(vec, val);
	}
}

static void AddNgramSchema(vector<LogicalType> &types, NgramBindNames &names) {
	names.emplace_back("ngram");
	types.push_back(LogicalType::VARCHAR);
	names.emplace_back("token");
	types.push_back(LogicalType::VARCHAR);
	names.emplace_back("pos_tag");
	types.push_back(LogicalType::VARCHAR);
	names.emplace_back("ngram_order");
	types.push_back(LogicalType::BIGINT);
	names.emplace_back("year");
	types.push_back(LogicalType::BIGINT);
	names.emplace_back("match_count");
	types.push_back(LogicalType::BIGINT);
	names.emplace_back("volume_count");
	types.push_back(LogicalType::BIGINT);
	names.emplace_back("page_count");
	types.push_back(LogicalType::BIGINT);
}

static void WriteNgramRow(DataChunk &out, idx_t row, const ngram::NgramRow &rec, const vector<column_t> *projection) {
	auto emit_col = [&](idx_t out_idx, idx_t col_idx) {
		auto &vec = out.data[out_idx];
		switch (col_idx) {
		case 0:
			SetVarcharOrNull(vec, row, rec.ngram);
			break;
		case 1:
			SetVarcharOrNull(vec, row, rec.token);
			break;
		case 2:
			SetVarcharOrNull(vec, row, rec.pos_tag);
			break;
		case 3:
			NgramFlatData<int64_t>(vec)[row] = rec.ngram_order;
			break;
		case 4:
			if (rec.has_year) {
				NgramFlatData<int64_t>(vec)[row] = rec.year;
			} else {
				FlatVector::SetNull(vec, row, true);
			}
			break;
		case 5:
			NgramFlatData<int64_t>(vec)[row] = rec.match_count;
			break;
		case 6:
			if (rec.has_volume_count) {
				NgramFlatData<int64_t>(vec)[row] = rec.volume_count;
			} else {
				FlatVector::SetNull(vec, row, true);
			}
			break;
		case 7:
			if (rec.has_page_count) {
				NgramFlatData<int64_t>(vec)[row] = rec.page_count;
			} else {
				FlatVector::SetNull(vec, row, true);
			}
			break;
		default:
			FlatVector::SetNull(vec, row, true);
			break;
		}
	};
	const idx_t n =
	    projection ? MinValue<idx_t>(projection->size(), out.ColumnCount()) : MinValue<idx_t>(8, out.ColumnCount());
	for (idx_t i = 0; i < n; i++) {
		emit_col(i, projection ? (*projection)[i] : i);
	}
}

static void WriteTotalRow(DataChunk &out, idx_t row, const ngram::TotalCountRow &rec,
                          const vector<column_t> *projection) {
	auto emit_col = [&](idx_t out_idx, idx_t col_idx) {
		auto &vec = out.data[out_idx];
		switch (col_idx) {
		case 0:
			NgramFlatData<int64_t>(vec)[row] = rec.year;
			break;
		case 1:
			NgramFlatData<int64_t>(vec)[row] = rec.match_count;
			break;
		case 2:
			NgramFlatData<int64_t>(vec)[row] = rec.page_count;
			break;
		case 3:
			NgramFlatData<int64_t>(vec)[row] = rec.volume_count;
			break;
		default:
			FlatVector::SetNull(vec, row, true);
			break;
		}
	};
	const idx_t n =
	    projection ? MinValue<idx_t>(projection->size(), out.ColumnCount()) : MinValue<idx_t>(4, out.ColumnCount());
	for (idx_t i = 0; i < n; i++) {
		emit_col(i, projection ? (*projection)[i] : i);
	}
}

static void AddSyntacticSchema(vector<LogicalType> &types, NgramBindNames &names) {
	names.emplace_back("head_word");
	types.push_back(LogicalType::VARCHAR);
	names.emplace_back("syntactic_ngram");
	types.push_back(LogicalType::VARCHAR);
	names.emplace_back("tokens");
	types.push_back(LogicalType::VARCHAR);
	names.emplace_back("pos_tags");
	types.push_back(LogicalType::VARCHAR);
	names.emplace_back("dep_labels");
	types.push_back(LogicalType::VARCHAR);
	names.emplace_back("total_count");
	types.push_back(LogicalType::BIGINT);
	names.emplace_back("year");
	types.push_back(LogicalType::BIGINT);
	names.emplace_back("count");
	types.push_back(LogicalType::BIGINT);
}

static void WriteSyntacticRow(DataChunk &out, idx_t row, const ngram::SyntacticNgramRow &rec,
                              const vector<column_t> *projection) {
	auto emit_col = [&](idx_t out_idx, idx_t col_idx) {
		auto &vec = out.data[out_idx];
		switch (col_idx) {
		case 0:
			SetVarcharOrNull(vec, row, rec.head_word);
			break;
		case 1:
			SetVarcharOrNull(vec, row, rec.syntactic_ngram);
			break;
		case 2:
			SetVarcharOrNull(vec, row, rec.tokens);
			break;
		case 3:
			SetVarcharOrNull(vec, row, rec.pos_tags);
			break;
		case 4:
			SetVarcharOrNull(vec, row, rec.dep_labels);
			break;
		case 5:
			NgramFlatData<int64_t>(vec)[row] = rec.total_count;
			break;
		case 6:
			NgramFlatData<int64_t>(vec)[row] = rec.year;
			break;
		case 7:
			NgramFlatData<int64_t>(vec)[row] = rec.count;
			break;
		default:
			FlatVector::SetNull(vec, row, true);
			break;
		}
	};
	const idx_t n =
	    projection ? MinValue<idx_t>(projection->size(), out.ColumnCount()) : MinValue<idx_t>(8, out.ColumnCount());
	for (idx_t i = 0; i < n; i++) {
		emit_col(i, projection ? (*projection)[i] : i);
	}
}

static void AddGdeltSchema(vector<LogicalType> &types, NgramBindNames &names) {
	names.emplace_back("source");
	types.push_back(LogicalType::VARCHAR);
	names.emplace_back("offset_sec");
	types.push_back(LogicalType::BIGINT);
	names.emplace_back("ngram");
	types.push_back(LogicalType::VARCHAR);
	names.emplace_back("ngram_order");
	types.push_back(LogicalType::BIGINT);
	names.emplace_back("count");
	types.push_back(LogicalType::BIGINT);
	names.emplace_back("raw_date");
	types.push_back(LogicalType::VARCHAR);
}

static void WriteGdeltRow(DataChunk &out, idx_t row, const ngram::GdeltNgramRow &rec,
                          const vector<column_t> *projection) {
	auto emit_col = [&](idx_t out_idx, idx_t col_idx) {
		auto &vec = out.data[out_idx];
		switch (col_idx) {
		case 0:
			SetVarcharOrNull(vec, row, rec.source);
			break;
		case 1:
			if (rec.has_offset_sec) {
				NgramFlatData<int64_t>(vec)[row] = rec.offset_sec;
			} else {
				FlatVector::SetNull(vec, row, true);
			}
			break;
		case 2:
			SetVarcharOrNull(vec, row, rec.ngram);
			break;
		case 3:
			NgramFlatData<int64_t>(vec)[row] = rec.ngram_order;
			break;
		case 4:
			NgramFlatData<int64_t>(vec)[row] = rec.count;
			break;
		case 5:
			SetVarcharOrNull(vec, row, rec.raw_date);
			break;
		default:
			FlatVector::SetNull(vec, row, true);
			break;
		}
	};
	const idx_t n =
	    projection ? MinValue<idx_t>(projection->size(), out.ColumnCount()) : MinValue<idx_t>(6, out.ColumnCount());
	for (idx_t i = 0; i < n; i++) {
		emit_col(i, projection ? (*projection)[i] : i);
	}
}

static ngram::NgramFormat ParseFormatParam(const string &val) {
	std::string lower = StringUtil::Lower(val);
	if (lower == "auto") {
		return ngram::NgramFormat::Auto;
	}
	if (lower == "v3" || lower == "wide" || lower == "2020") {
		return ngram::NgramFormat::V3Wide;
	}
	if (lower == "v2" || lower == "2012") {
		return ngram::NgramFormat::V2Tall;
	}
	if (lower == "v1" || lower == "2009") {
		return ngram::NgramFormat::V1Tall;
	}
	if (lower == "counts" || lower == "web1t" || lower == "freq") {
		return ngram::NgramFormat::Counts;
	}
	throw InvalidInputException("ngram: unknown format '%s' (expected 'auto', 'v3', 'v2', 'v1', or 'counts')", val);
}

// ---------------------------------------------------------------------------
// Buffered streaming line reader (constant O(1) memory)
// ---------------------------------------------------------------------------

struct StreamLineReader {
	unique_ptr<FileHandle> handle;
	char buf[READ_BUF_BYTES];
	size_t pos = 0;
	size_t end = 0;
	bool eof = false;

	bool NextLine(std::string &out) {
		out.clear();
		while (true) {
			if (pos >= end) {
				if (eof) {
					return !out.empty();
				}
				const int64_t n = handle->Read(buf, sizeof(buf));
				if (n <= 0) {
					eof = true;
					return !out.empty();
				}
				pos = 0;
				end = static_cast<size_t>(n);
			}
			for (size_t i = pos; i < end; i++) {
				if (buf[i] == '\n') {
					out.append(buf + pos, i - pos);
					pos = i + 1;
					if (out.size() > MAX_LINE_BYTES) {
						throw InvalidInputException("ngram: input line exceeds maximum size");
					}
					return true;
				}
			}
			out.append(buf + pos, end - pos);
			pos = end;
			if (out.size() > MAX_LINE_BYTES) {
				throw InvalidInputException("ngram: input line exceeds maximum size");
			}
		}
	}
};

// ---------------------------------------------------------------------------
// File reader: ngrams(path [, max_records := N, format := 'auto'])
// ---------------------------------------------------------------------------

struct NgramBindData : public TableFunctionData {
	vector<string> paths;
	int64_t max_records = -1;
	ngram::NgramFormat format = ngram::NgramFormat::Auto;
};

struct NgramGlobalState : public GlobalTableFunctionState {
	size_t file_idx = 0;
	bool has_open_file = false;
	StreamLineReader reader;
	std::deque<ngram::NgramRow> pending;
	int64_t records_read = 0;
	bool done = false;
	vector<column_t> projection;

	idx_t MaxThreads() const override {
		return 1;
	}
};

static unique_ptr<FunctionData> NgramBind(ClientContext &context, TableFunctionBindInput &input,
                                          vector<LogicalType> &return_types, NgramBindNames &names) {
	AddNgramSchema(return_types, names);
	auto data = make_uniq<NgramBindData>();
	const string pattern = input.inputs[0].GetValue<string>();
	if (NgramReaderGlobsItself() && FileSystem::HasGlob(pattern)) {
		auto &fs = FileSystem::GetFileSystem(context);
		for (auto &m : fs.Glob(pattern)) {
			data->paths.push_back(m.path);
		}
		std::sort(data->paths.begin(), data->paths.end());
	} else {
		data->paths.push_back(pattern);
	}
	auto mkv = input.named_parameters.find("max_records");
	if (mkv != input.named_parameters.end() && !mkv->second.IsNull()) {
		int64_t lim = mkv->second.GetValue<int64_t>();
		if (lim < 0) {
			throw InvalidInputException("ngram: max_records must be >= 0");
		}
		data->max_records = lim;
	}
	auto fkv = input.named_parameters.find("format");
	if (fkv != input.named_parameters.end() && !fkv->second.IsNull()) {
		data->format = ParseFormatParam(fkv->second.GetValue<string>());
	}
	return std::move(data);
}

static unique_ptr<GlobalTableFunctionState> NgramInit(ClientContext &, TableFunctionInitInput &input) {
	auto state = make_uniq<NgramGlobalState>();
	if (input.CanRemoveFilterColumns()) {
		state->projection = input.column_indexes.empty() ? vector<column_t>() : input.column_ids;
	} else {
		state->projection = input.column_ids;
	}
	return std::move(state);
}

static void NgramScan(ClientContext &context, TableFunctionInput &data_p, DataChunk &output) {
	auto &bind = data_p.bind_data->Cast<NgramBindData>();
	auto &state = data_p.global_state->Cast<NgramGlobalState>();
	auto &fs = FileSystem::GetFileSystem(context);
	std::string line;
	std::vector<ngram::NgramRow> parsed;
	idx_t out_count = 0;

	while (out_count < STANDARD_VECTOR_SIZE) {
		if (!state.pending.empty()) {
			WriteNgramRow(output, out_count++, state.pending.front(),
			              state.projection.empty() ? nullptr : &state.projection);
			state.pending.pop_front();
			continue;
		}
		if (state.done) {
			break;
		}
		if (bind.max_records >= 0 && state.records_read >= bind.max_records) {
			state.done = true;
			break;
		}
		if (!state.has_open_file) {
			if (state.file_idx >= bind.paths.size()) {
				state.done = true;
				break;
			}
			const auto &path = bind.paths[state.file_idx++];
			state.reader = StreamLineReader {};
			state.reader.handle = fs.OpenFile(path, FileFlags::FILE_FLAGS_READ | FileCompressionType::AUTO_DETECT);
			state.has_open_file = true;
		}
		if (!state.reader.NextLine(line)) {
			state.has_open_file = false;
			continue;
		}
		parsed.clear();
		if (ngram::ParseNgramLine(line, bind.format, parsed) > 0) {
			for (auto &r : parsed) {
				state.pending.push_back(std::move(r));
			}
			state.records_read++;
		}
	}
	NgramSetCardinality(output, out_count);
}

// ---------------------------------------------------------------------------
// File reader: ngram_totals(path [, max_records := N])
// ---------------------------------------------------------------------------

struct TotalGlobalState : public GlobalTableFunctionState {
	size_t file_idx = 0;
	bool has_open_file = false;
	StreamLineReader reader;
	std::deque<ngram::TotalCountRow> pending;
	int64_t records_read = 0;
	bool done = false;
	vector<column_t> projection;

	idx_t MaxThreads() const override {
		return 1;
	}
};

static unique_ptr<FunctionData> TotalBind(ClientContext &context, TableFunctionBindInput &input,
                                          vector<LogicalType> &return_types, NgramBindNames &names) {
	names.emplace_back("year");
	return_types.push_back(LogicalType::BIGINT);
	names.emplace_back("match_count");
	return_types.push_back(LogicalType::BIGINT);
	names.emplace_back("page_count");
	return_types.push_back(LogicalType::BIGINT);
	names.emplace_back("volume_count");
	return_types.push_back(LogicalType::BIGINT);
	auto data = make_uniq<NgramBindData>();
	const string pattern = input.inputs[0].GetValue<string>();
	if (NgramReaderGlobsItself() && FileSystem::HasGlob(pattern)) {
		auto &fs = FileSystem::GetFileSystem(context);
		for (auto &m : fs.Glob(pattern)) {
			data->paths.push_back(m.path);
		}
		std::sort(data->paths.begin(), data->paths.end());
	} else {
		data->paths.push_back(pattern);
	}
	auto mkv = input.named_parameters.find("max_records");
	if (mkv != input.named_parameters.end() && !mkv->second.IsNull()) {
		int64_t lim = mkv->second.GetValue<int64_t>();
		if (lim < 0) {
			throw InvalidInputException("ngram: max_records must be >= 0");
		}
		data->max_records = lim;
	}
	return std::move(data);
}

static unique_ptr<GlobalTableFunctionState> TotalInit(ClientContext &, TableFunctionInitInput &input) {
	auto state = make_uniq<TotalGlobalState>();
	if (input.CanRemoveFilterColumns()) {
		state->projection = input.column_indexes.empty() ? vector<column_t>() : input.column_ids;
	} else {
		state->projection = input.column_ids;
	}
	return std::move(state);
}

static void TotalScan(ClientContext &context, TableFunctionInput &data_p, DataChunk &output) {
	auto &bind = data_p.bind_data->Cast<NgramBindData>();
	auto &state = data_p.global_state->Cast<TotalGlobalState>();
	auto &fs = FileSystem::GetFileSystem(context);
	std::string line;
	std::vector<ngram::TotalCountRow> parsed;
	idx_t out_count = 0;

	while (out_count < STANDARD_VECTOR_SIZE) {
		if (!state.pending.empty()) {
			WriteTotalRow(output, out_count++, state.pending.front(),
			              state.projection.empty() ? nullptr : &state.projection);
			state.pending.pop_front();
			continue;
		}
		if (state.done) {
			break;
		}
		if (bind.max_records >= 0 && state.records_read >= bind.max_records) {
			state.done = true;
			break;
		}
		if (!state.has_open_file) {
			if (state.file_idx >= bind.paths.size()) {
				state.done = true;
				break;
			}
			const auto &path = bind.paths[state.file_idx++];
			state.reader = StreamLineReader {};
			state.reader.handle = fs.OpenFile(path, FileFlags::FILE_FLAGS_READ | FileCompressionType::AUTO_DETECT);
			state.has_open_file = true;
		}
		if (!state.reader.NextLine(line)) {
			state.has_open_file = false;
			continue;
		}
		parsed.clear();
		if (ngram::ParseTotalCountsLine(line, parsed) > 0) {
			for (auto &r : parsed) {
				state.pending.push_back(r);
				state.records_read++;
				if (bind.max_records >= 0 && state.records_read >= bind.max_records) {
					break;
				}
			}
		}
	}
	NgramSetCardinality(output, out_count);
}

// ---------------------------------------------------------------------------
// Lateral twin: ngrams_line(line)
// ---------------------------------------------------------------------------

struct NgramLineLocalState : public LocalTableFunctionState {
	std::deque<ngram::NgramRow> pending;
	bool parsed = false;
};

static unique_ptr<FunctionData> NgramLineBind(ClientContext &, TableFunctionBindInput &,
                                              vector<LogicalType> &return_types, NgramBindNames &names) {
	AddNgramSchema(return_types, names);
	return nullptr;
}

static unique_ptr<LocalTableFunctionState> NgramLineInitLocal(ExecutionContext &, TableFunctionInitInput &,
                                                              GlobalTableFunctionState *) {
	return make_uniq<NgramLineLocalState>();
}

static OperatorResultType NgramLineInOut(ExecutionContext &, TableFunctionInput &data_p, DataChunk &input,
                                         DataChunk &output) {
	auto &state = data_p.local_state->Cast<NgramLineLocalState>();
	if (!state.parsed) {
		state.parsed = true;
		std::vector<ngram::NgramRow> rows;
		auto &col = input.data[0];
		for (idx_t i = 0; i < input.size(); i++) {
			auto val = col.GetValue(i);
			if (val.IsNull()) {
				continue;
			}
			rows.clear();
			ngram::ParseNgramLine(val.GetValue<string>(), ngram::NgramFormat::Auto, rows);
			for (auto &r : rows) {
				state.pending.push_back(std::move(r));
			}
		}
	}
	if (state.pending.empty()) {
		NgramSetCardinality(output, 0);
		state.parsed = false;
		return OperatorResultType::NEED_MORE_INPUT;
	}
	idx_t out_count = 0;
	while (out_count < STANDARD_VECTOR_SIZE && !state.pending.empty()) {
		WriteNgramRow(output, out_count++, state.pending.front(), nullptr);
		state.pending.pop_front();
	}
	NgramSetCardinality(output, out_count);
	return OperatorResultType::HAVE_MORE_OUTPUT;
}

// ---------------------------------------------------------------------------
// File reader: syntactic_ngrams(path [, max_records := N])
// ---------------------------------------------------------------------------

struct SyntacticGlobalState : public GlobalTableFunctionState {
	size_t file_idx = 0;
	bool has_open_file = false;
	StreamLineReader reader;
	std::deque<ngram::SyntacticNgramRow> pending;
	int64_t records_read = 0;
	bool done = false;
	vector<column_t> projection;

	idx_t MaxThreads() const override {
		return 1;
	}
};

static unique_ptr<FunctionData> SyntacticBind(ClientContext &context, TableFunctionBindInput &input,
                                              vector<LogicalType> &return_types, NgramBindNames &names) {
	AddSyntacticSchema(return_types, names);
	auto data = make_uniq<NgramBindData>();
	const string pattern = input.inputs[0].GetValue<string>();
	if (NgramReaderGlobsItself() && FileSystem::HasGlob(pattern)) {
		auto &fs = FileSystem::GetFileSystem(context);
		for (auto &m : fs.Glob(pattern)) {
			data->paths.push_back(m.path);
		}
		std::sort(data->paths.begin(), data->paths.end());
	} else {
		data->paths.push_back(pattern);
	}
	auto mkv = input.named_parameters.find("max_records");
	if (mkv != input.named_parameters.end() && !mkv->second.IsNull()) {
		int64_t lim = mkv->second.GetValue<int64_t>();
		if (lim < 0) {
			throw InvalidInputException("ngram: max_records must be >= 0");
		}
		data->max_records = lim;
	}
	return std::move(data);
}

static unique_ptr<GlobalTableFunctionState> SyntacticInit(ClientContext &, TableFunctionInitInput &input) {
	auto state = make_uniq<SyntacticGlobalState>();
	if (input.CanRemoveFilterColumns()) {
		state->projection = input.column_indexes.empty() ? vector<column_t>() : input.column_ids;
	} else {
		state->projection = input.column_ids;
	}
	return std::move(state);
}

static void SyntacticScan(ClientContext &context, TableFunctionInput &data_p, DataChunk &output) {
	auto &bind = data_p.bind_data->Cast<NgramBindData>();
	auto &state = data_p.global_state->Cast<SyntacticGlobalState>();
	auto &fs = FileSystem::GetFileSystem(context);
	std::string line;
	std::vector<ngram::SyntacticNgramRow> parsed;
	idx_t out_count = 0;

	while (out_count < STANDARD_VECTOR_SIZE) {
		if (!state.pending.empty()) {
			WriteSyntacticRow(output, out_count++, state.pending.front(),
			                  state.projection.empty() ? nullptr : &state.projection);
			state.pending.pop_front();
			continue;
		}
		if (state.done) {
			break;
		}
		if (bind.max_records >= 0 && state.records_read >= bind.max_records) {
			state.done = true;
			break;
		}
		if (!state.has_open_file) {
			if (state.file_idx >= bind.paths.size()) {
				state.done = true;
				break;
			}
			const auto &path = bind.paths[state.file_idx++];
			state.reader = StreamLineReader {};
			state.reader.handle = fs.OpenFile(path, FileFlags::FILE_FLAGS_READ | FileCompressionType::AUTO_DETECT);
			state.has_open_file = true;
		}
		if (!state.reader.NextLine(line)) {
			state.has_open_file = false;
			continue;
		}
		parsed.clear();
		if (ngram::ParseSyntacticNgramLine(line, parsed) > 0) {
			for (auto &r : parsed) {
				state.pending.push_back(std::move(r));
			}
			state.records_read++;
		}
	}
	NgramSetCardinality(output, out_count);
}

// ---------------------------------------------------------------------------
// File reader: gdelt_ngrams(path [, max_records := N])
// ---------------------------------------------------------------------------

struct GdeltGlobalState : public GlobalTableFunctionState {
	size_t file_idx = 0;
	bool has_open_file = false;
	std::string current_station;
	std::string current_date;
	StreamLineReader reader;
	int64_t records_read = 0;
	bool done = false;
	vector<column_t> projection;

	idx_t MaxThreads() const override {
		return 1;
	}
};

static unique_ptr<FunctionData> GdeltBind(ClientContext &context, TableFunctionBindInput &input,
                                          vector<LogicalType> &return_types, NgramBindNames &names) {
	AddGdeltSchema(return_types, names);
	auto data = make_uniq<NgramBindData>();
	const string pattern = input.inputs[0].GetValue<string>();
	if (NgramReaderGlobsItself() && FileSystem::HasGlob(pattern)) {
		auto &fs = FileSystem::GetFileSystem(context);
		for (auto &m : fs.Glob(pattern)) {
			data->paths.push_back(m.path);
		}
		std::sort(data->paths.begin(), data->paths.end());
	} else {
		data->paths.push_back(pattern);
	}
	auto mkv = input.named_parameters.find("max_records");
	if (mkv != input.named_parameters.end() && !mkv->second.IsNull()) {
		int64_t lim = mkv->second.GetValue<int64_t>();
		if (lim < 0) {
			throw InvalidInputException("ngram: max_records must be >= 0");
		}
		data->max_records = lim;
	}
	return std::move(data);
}

static unique_ptr<GlobalTableFunctionState> GdeltInit(ClientContext &, TableFunctionInitInput &input) {
	auto state = make_uniq<GdeltGlobalState>();
	if (input.CanRemoveFilterColumns()) {
		state->projection = input.column_indexes.empty() ? vector<column_t>() : input.column_ids;
	} else {
		state->projection = input.column_ids;
	}
	return std::move(state);
}

static void GdeltScan(ClientContext &context, TableFunctionInput &data_p, DataChunk &output) {
	auto &bind = data_p.bind_data->Cast<NgramBindData>();
	auto &state = data_p.global_state->Cast<GdeltGlobalState>();
	auto &fs = FileSystem::GetFileSystem(context);
	std::string line;
	ngram::GdeltNgramRow row;
	idx_t out_count = 0;

	while (out_count < STANDARD_VECTOR_SIZE) {
		if (state.done) {
			break;
		}
		if (bind.max_records >= 0 && state.records_read >= bind.max_records) {
			state.done = true;
			break;
		}
		if (!state.has_open_file) {
			if (state.file_idx >= bind.paths.size()) {
				state.done = true;
				break;
			}
			const auto &path = bind.paths[state.file_idx++];
			ngram::ParseGdeltFilename(path, state.current_station, state.current_date);
			state.reader = StreamLineReader {};
			state.reader.handle = fs.OpenFile(path, FileFlags::FILE_FLAGS_READ | FileCompressionType::AUTO_DETECT);
			state.has_open_file = true;
		}
		if (!state.reader.NextLine(line)) {
			state.has_open_file = false;
			continue;
		}
		if (ngram::ParseGdeltNgramLine(line, state.current_station, state.current_date, row)) {
			WriteGdeltRow(output, out_count++, row, state.projection.empty() ? nullptr : &state.projection);
			state.records_read++;
		}
	}
	NgramSetCardinality(output, out_count);
}

// ---------------------------------------------------------------------------
// Lateral twins: syntactic_ngrams_line(line), gdelt_ngrams_line(line)
// ---------------------------------------------------------------------------

struct SyntacticLineLocalState : public LocalTableFunctionState {
	std::deque<ngram::SyntacticNgramRow> pending;
	bool parsed = false;
};

static unique_ptr<FunctionData> SyntacticLineBind(ClientContext &, TableFunctionBindInput &,
                                                  vector<LogicalType> &return_types, NgramBindNames &names) {
	AddSyntacticSchema(return_types, names);
	return nullptr;
}

static unique_ptr<LocalTableFunctionState> SyntacticLineInitLocal(ExecutionContext &, TableFunctionInitInput &,
                                                                  GlobalTableFunctionState *) {
	return make_uniq<SyntacticLineLocalState>();
}

static OperatorResultType SyntacticLineInOut(ExecutionContext &, TableFunctionInput &data_p, DataChunk &input,
                                             DataChunk &output) {
	auto &state = data_p.local_state->Cast<SyntacticLineLocalState>();
	if (!state.parsed) {
		state.parsed = true;
		std::vector<ngram::SyntacticNgramRow> rows;
		auto &col = input.data[0];
		for (idx_t i = 0; i < input.size(); i++) {
			auto val = col.GetValue(i);
			if (val.IsNull()) {
				continue;
			}
			rows.clear();
			ngram::ParseSyntacticNgramLine(val.GetValue<string>(), rows);
			for (auto &r : rows) {
				state.pending.push_back(std::move(r));
			}
		}
	}
	if (state.pending.empty()) {
		NgramSetCardinality(output, 0);
		state.parsed = false;
		return OperatorResultType::NEED_MORE_INPUT;
	}
	idx_t out_count = 0;
	while (out_count < STANDARD_VECTOR_SIZE && !state.pending.empty()) {
		WriteSyntacticRow(output, out_count++, state.pending.front(), nullptr);
		state.pending.pop_front();
	}
	NgramSetCardinality(output, out_count);
	return OperatorResultType::HAVE_MORE_OUTPUT;
}

struct GdeltLineLocalState : public LocalTableFunctionState {
	std::deque<ngram::GdeltNgramRow> pending;
	bool parsed = false;
};

static unique_ptr<FunctionData> GdeltLineBind(ClientContext &, TableFunctionBindInput &,
                                              vector<LogicalType> &return_types, NgramBindNames &names) {
	AddGdeltSchema(return_types, names);
	return nullptr;
}

static unique_ptr<LocalTableFunctionState> GdeltLineInitLocal(ExecutionContext &, TableFunctionInitInput &,
                                                              GlobalTableFunctionState *) {
	return make_uniq<GdeltLineLocalState>();
}

static OperatorResultType GdeltLineInOut(ExecutionContext &, TableFunctionInput &data_p, DataChunk &input,
                                         DataChunk &output) {
	auto &state = data_p.local_state->Cast<GdeltLineLocalState>();
	if (!state.parsed) {
		state.parsed = true;
		ngram::GdeltNgramRow row;
		auto &col = input.data[0];
		for (idx_t i = 0; i < input.size(); i++) {
			auto val = col.GetValue(i);
			if (val.IsNull()) {
				continue;
			}
			if (ngram::ParseGdeltNgramLine(val.GetValue<string>(), "", "", row)) {
				state.pending.push_back(std::move(row));
			}
		}
	}
	if (state.pending.empty()) {
		NgramSetCardinality(output, 0);
		state.parsed = false;
		return OperatorResultType::NEED_MORE_INPUT;
	}
	idx_t out_count = 0;
	while (out_count < STANDARD_VECTOR_SIZE && !state.pending.empty()) {
		WriteGdeltRow(output, out_count++, state.pending.front(), nullptr);
		state.pending.pop_front();
	}
	NgramSetCardinality(output, out_count);
	return OperatorResultType::HAVE_MORE_OUTPUT;
}

// ---------------------------------------------------------------------------
// Registration
// ---------------------------------------------------------------------------

static void LoadInternal(ExtensionLoader &loader) {
	NgramRegisterScalar(
	    loader, ScalarFunction("ngram_token", {LogicalType::VARCHAR}, LogicalType::VARCHAR, NgramTokenFun), false);
	NgramRegisterScalar(loader, ScalarFunction("ngram_pos", {LogicalType::VARCHAR}, LogicalType::VARCHAR, NgramPosFun),
	                    false);
	NgramRegisterScalar(
	    loader, ScalarFunction("ngram_order", {LogicalType::VARCHAR}, LogicalType::BIGINT, NgramOrderFun), false);
	NgramRegisterScalar(
	    loader, ScalarFunction("ngram_normalize", {LogicalType::VARCHAR}, LogicalType::VARCHAR, NgramNormalizeFun),
	    false);
	NgramRegisterScalar(
	    loader, ScalarFunction("syn_tokens", {LogicalType::VARCHAR}, LogicalType::VARCHAR, SynTokensFun), false);

	TableFunction ngrams_fn("ngrams", {LogicalType::VARCHAR}, NgramScan, NgramBind, NgramInit);
	ngrams_fn.projection_pushdown = true;
	NgramAddNamedParameter(ngrams_fn, "max_records", LogicalType::BIGINT);
	NgramAddNamedParameter(ngrams_fn, "format", LogicalType::VARCHAR);
	NgramRegisterReader(loader, std::move(ngrams_fn), "ngrams", "ngrams");

	TableFunction totals_fn("ngram_totals", {LogicalType::VARCHAR}, TotalScan, TotalBind, TotalInit);
	totals_fn.projection_pushdown = true;
	NgramAddNamedParameter(totals_fn, "max_records", LogicalType::BIGINT);
	NgramRegisterReader(loader, std::move(totals_fn), "ngram_totals", "ngram_totals");

	TableFunction syn_fn("syntactic_ngrams", {LogicalType::VARCHAR}, SyntacticScan, SyntacticBind, SyntacticInit);
	syn_fn.projection_pushdown = true;
	NgramAddNamedParameter(syn_fn, "max_records", LogicalType::BIGINT);
	NgramRegisterReader(loader, std::move(syn_fn), "syntactic_ngrams", "syntactic_ngrams");

	TableFunction gdelt_fn("gdelt_ngrams", {LogicalType::VARCHAR}, GdeltScan, GdeltBind, GdeltInit);
	gdelt_fn.projection_pushdown = true;
	NgramAddNamedParameter(gdelt_fn, "max_records", LogicalType::BIGINT);
	NgramRegisterReader(loader, std::move(gdelt_fn), "gdelt_ngrams", "gdelt_ngrams");

	TableFunction line_fn("ngrams_line", {LogicalType::VARCHAR}, nullptr, NgramLineBind, nullptr, NgramLineInitLocal);
	line_fn.in_out_function = NgramLineInOut;
	loader.RegisterFunction(std::move(line_fn));

	TableFunction syn_line_fn("syntactic_ngrams_line", {LogicalType::VARCHAR}, nullptr, SyntacticLineBind, nullptr,
	                          SyntacticLineInitLocal);
	syn_line_fn.in_out_function = SyntacticLineInOut;
	loader.RegisterFunction(std::move(syn_line_fn));

	TableFunction gdelt_line_fn("gdelt_ngrams_line", {LogicalType::VARCHAR}, nullptr, GdeltLineBind, nullptr,
	                            GdeltLineInitLocal);
	gdelt_line_fn.in_out_function = GdeltLineInOut;
	loader.RegisterFunction(std::move(gdelt_line_fn));
}

void NgramExtension::Load(ExtensionLoader &loader) {
	LoadInternal(loader);
}

std::string NgramExtension::Name() {
	return "ngram";
}

std::string NgramExtension::Version() const {
#ifdef EXT_VERSION_NGRAM
	return EXT_VERSION_NGRAM;
#else
	return "";
#endif
}

} // namespace duckdb

extern "C" {

DUCKDB_CPP_EXTENSION_ENTRY(ngram, loader) {
	duckdb::LoadInternal(loader);
}
}
