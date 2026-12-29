#include "ngram/parser.hpp"

#include <cassert>
#include <iostream>
#include <string>
#include <vector>

static void TestPosAndNormalize() {
	std::string tok;
	std::string pos;

	ngram::SplitNgramPos("analysis_NOUN", tok, pos);
	assert(tok == "analysis" && pos == "NOUN");

	ngram::SplitNgramPos("in_ADP the_DET dark_NOUN", tok, pos);
	assert(tok == "in the dark" && pos == "ADP DET NOUN");

	ngram::SplitNgramPos("foo_bar", tok, pos);
	assert(tok == "foo_bar" && pos.empty());

	ngram::SplitNgramPos("_NOUN_", tok, pos);
	assert(tok == "_NOUN_" && pos == "NOUN");

	ngram::SplitNgramPos("the dark_NOUN", tok, pos);
	assert(tok == "the dark" && pos == "- NOUN");

	assert(ngram::CountNgramOrder("in_ADP the_DET dark_NOUN") == 3);
	assert(ngram::CountNgramOrder("  ") == 0);
	assert(ngram::NormalizeNgram("Analysis_NOUN") == "analysis");
}

static void TestFormats() {
	std::vector<ngram::NgramRow> rows;
	assert(ngram::ParseNgramLine("analysis_NOUN\t1950,120,45\t1951,150,52", ngram::NgramFormat::Auto, rows) == 2);
	assert(rows[0].token == "analysis" && rows[0].pos_tag == "NOUN" && rows[0].year == 1950 &&
	       rows[0].match_count == 120 && rows[0].volume_count == 45 && !rows[0].has_page_count);
	assert(rows[1].year == 1951 && rows[1].match_count == 150 && rows[1].volume_count == 52);

	rows.clear();
	assert(ngram::ParseNgramLine("analysis_NOUN\t1950\t120\t45", ngram::NgramFormat::Auto, rows) == 1);
	assert(rows[0].year == 1950 && rows[0].match_count == 120 && rows[0].volume_count == 45 && !rows[0].has_page_count);

	rows.clear();
	assert(ngram::ParseNgramLine("analysis\t1950\t120\t90\t45", ngram::NgramFormat::Auto, rows) == 1);
	assert(rows[0].has_page_count && rows[0].page_count == 90 && rows[0].volume_count == 45);

	std::vector<ngram::TotalCountRow> totals;
	assert(ngram::ParseTotalCountsLine("\t1950,10000,5000,500\t1951,15000,7000,600", totals) == 2);
	assert(totals[0].year == 1950 && totals[0].match_count == 10000 && totals[0].page_count == 5000 &&
	       totals[0].volume_count == 500);
	assert(totals[1].year == 1951);

	totals.clear();
	assert(ngram::ParseTotalCountsLine("1950\t10000\t5000\t500", totals) == 1);
	assert(totals[0].year == 1950 && totals[0].match_count == 10000);
}

static void TestCountsSyntacticAndGdelt() {
	// 2-col static frequency counts (auto-detected & explicit)
	std::vector<ngram::NgramRow> rows;
	assert(ngram::ParseNgramLine("of_ADP\t19500000", ngram::NgramFormat::Auto, rows) == 1);
	assert(rows[0].token == "of" && rows[0].pos_tag == "ADP" && !rows[0].has_year && !rows[0].has_volume_count &&
	       !rows[0].has_page_count && rows[0].match_count == 19500000);

	rows.clear();
	assert(ngram::ParseNgramLine("foo_bar\t88", ngram::NgramFormat::Counts, rows) == 1);
	assert(rows[0].token == "foo_bar" && rows[0].pos_tag.empty() && !rows[0].has_year && rows[0].match_count == 88);

	// Syntactic Ngrams: slash inside word must stay intact when splitting from the right
	std::string toks;
	std::string pos;
	std::string dep;
	ngram::SplitSyntacticTokens("in/IN/ROOT/0 a/b/NN/pobj/1", toks, pos, dep);
	assert(toks == "in a/b" && pos == "IN NN" && dep == "ROOT pobj");

	std::vector<ngram::SyntacticNgramRow> syn_rows;
	assert(ngram::ParseSyntacticNgramLine("read\tread/VBD/ROOT/0 book/NN/dobj/1\t15\t1950,6\t1951,9", syn_rows) == 2);
	assert(syn_rows[0].head_word == "read" && syn_rows[0].tokens == "read book" && syn_rows[0].pos_tags == "VBD NN" &&
	       syn_rows[0].dep_labels == "ROOT dobj" && syn_rows[0].total_count == 15 && syn_rows[0].year == 1950 &&
	       syn_rows[0].count == 6);
	assert(syn_rows[1].year == 1951 && syn_rows[1].count == 9);

	// GDELT filename extraction
	std::string station;
	std::string fdate;
	ngram::ParseGdeltFilename("/data/IRINN_20260528_000000.ngrams.en.txt", station, fdate);
	assert(station == "IRINN" && fdate == "20260528_000000");
	ngram::ParseGdeltFilename("plain.txt", station, fdate);
	assert(station.empty() && fdate.empty());

	// GDELT line layouts (comment, 2-col ts, 3-col ts, 4-col summary, 2-col generic count)
	ngram::GdeltNgramRow grow;
	assert(!ngram::ParseGdeltNgramLine("# comment", station, fdate, grow));
	assert(ngram::ParseGdeltNgramLine("120\tthe quick brown", "IRINN", "20260528_000000", grow));
	assert(grow.source == "IRINN" && grow.raw_date == "20260528_000000" && grow.has_offset_sec &&
	       grow.offset_sec == 120 && grow.ngram == "the quick brown" && grow.ngram_order == 3 && grow.count == 1);

	assert(ngram::ParseGdeltNgramLine("240\tpublic health update\t5", "IRINN", "20260528_000000", grow));
	assert(grow.has_offset_sec && grow.offset_sec == 240 && grow.count == 5);

	assert(
	    ngram::ParseGdeltNgramLine("20260528\tBBCNEWS\tclimate policy summit\t14", "IRINN", "20260528_000000", grow));
	assert(!grow.has_offset_sec && grow.source == "BBCNEWS" && grow.raw_date == "20260528" &&
	       grow.ngram == "climate policy summit" && grow.ngram_order == 3 && grow.count == 14);

	assert(ngram::ParseGdeltNgramLine("breaking news tonight\t3", "IRINN", "20260528_000000", grow));
	assert(!grow.has_offset_sec && grow.source == "IRINN" && grow.ngram == "breaking news tonight" && grow.count == 3);
}

int main() {
	TestPosAndNormalize();
	TestFormats();
	TestCountsSyntacticAndGdelt();
	std::cout << "ngram core_test: all assertions passed\n";
	return 0;
}
