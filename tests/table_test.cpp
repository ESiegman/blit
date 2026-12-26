// A table's rows (src/agentcore/table.hpp): filtered and sorted by numbers a
// double cannot hold, by a plain word, past NaN and the infinities, and a
// column's figures over them, as they cross to blit from its agent.
#include <cstdio>
#include <string>

#include "table.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::shared_ptr<CsvSource> table(const std::string& csv) {
    std::string why;
    return CsvSource::from_bytes(csv, "t.csv", {}, {}, &why);
}

static std::string rows_said(const std::vector<u32>& rows) {
    std::string out;
    for (const u32 r : rows) out += (out.empty() ? "" : " ") + std::to_string(r);
    return out;
}

// The rows of column 0 that pass a filter.
static std::string passing(const std::string& csv, const char* typed) {
    TableFilter f;
    std::string why;
    if (!TableFilter::parse(0, typed, &f, &why)) return "error: " + why;
    return rows_said(table_filter(*table(csv), {f}, {}));
}

static std::string sorted(const std::string& csv, bool up) {
    const auto t = table(csv);
    std::vector<u32> rows;
    for (u32 r = 0; r < t->rows(); ++r) rows.push_back(r);
    table_sort(*t, rows, 0, up, {});
    return rows_said(rows);
}

int main() {
    // 64-bit numbers, one apart: the same double.
    const std::string ids = "id\n9007199254740993\n9007199254740992\n9007199254740994\n-9007199254740993\n-9007199254740992\n";
    // Other encodings read as UTF-8: UTF-16 by its mark, Latin-1 where it is not UTF-8, Windows-1252 with a curly quote.
    {
        const std::shared_ptr<CsvSource> curly = table("n\n\x93" "a\x94\n");
        check("Windows-1252", curly ? curly->cell(0, 0) : "none", "\u201ca\u201d");
        const std::string text = "n,w\n1,caf\u00e9\n2,b\n";
        std::string le("\xFF\xFE", 2), be("\xFE\xFF", 2);
        for (const char c : std::string("n,w\n1,caf\xE9\n2,b\n")) le += c, le += '\0', be += '\0', be += c;
        for (const std::string& bytes : {le, be, std::string("n,w\n1,caf\xE9\n2,b\n"), text}) {
            const std::shared_ptr<CsvSource> t = table(bytes);
            check("an encoding", t ? t->columns()[0].name + " " + std::to_string(t->rows()) + " " + t->cell(0, 1) : "none", "n 2 caf\u00e9");
        }
    }

    check("== a 64-bit number", passing(ids, "== 9007199254740993"), "0");
    check("!= a 64-bit number", passing(ids, "!= 9007199254740993"), "1 2 3 4");
    check("> a 64-bit number", passing(ids, "> 9007199254740992"), "0 2");
    check("<= a negative one", passing(ids, "<= -9007199254740993"), "3");
    check("sorted up", sorted(ids, true), "3 4 1 0 2");
    check("sorted down", sorted(ids, false), "2 0 1 4 3");
    // (Up to 2^64, whose double is the one of 2^64 - 1; a fraction beside them.)
    const std::string big = "h\n18446744073709551615\n18446744073709551614\n9223372036854775808\n1.5\n18446744073709551616\n";
    check("unsigned 64-bit", passing(big, "== 18446744073709551615"), "0");
    check("unsigned, sorted", sorted(big, true), "3 2 1 0 4");
    check("a whole number written as a fraction", passing("x\n3\n3.0\n4\n", "== 3"), "0 1");

    // Plain words after ~: no pattern to run.
    const std::string names = "n\nAda\nadam\nBob\nMadam Ada\n";
    check("~ a plain word", passing(names, "~ ada"), "0 1 3");
    check("~ with a capital: exact", passing(names, "~ Ada"), "0 3");
    check("~ a whole word", passing(names, "~ \\<ada\\>"), "0 3");
    check("~ a pattern", passing(names, "~ ^a"), "0 1");
    check("~ nothing like it", passing(names, "~ zed"), "");
    check("~ past ASCII", passing("n\nna\xC3\xAFve\nnaive\n", "~ na\xC3\xAF"), "0");
    check("~ a whole word past ASCII", passing("n\nun caf\xC3\xA9 noir\ncaf\xC3\xA9s\n", "~ \\<caf\xC3\xA9\\>"), "0");

    // NaN is empty however it is written; an infinity is more than any number.
    const std::string odd = "v\n1\n-nan\nNAN\ninf\n5\n-inf\nnan\n";
    check("== past NaN", passing(odd, "== 1"), "0");
    check("> past NaN", passing(odd, "> 2"), "3 4");
    check("null", passing(odd, "null"), "1 2 6");
    check("== nan", passing(odd, "== nan"), "1 2 6");
    check("!= nan", passing(odd, "!= -nan"), "0 3 4 5");
    check("> nan", passing(odd, "> nan"), "error: nan is neither more nor less than a number");
    check("sorted, NaN last", sorted(odd, true), "5 0 4 3 1 2 6");
    check("words that begin as NaN does", passing("w\nnano\nn\nnan\n", "!null"), "0 1");
    TableStats s, there;
    if (!table_stats_decode(table_stats_encode(table_stats(*table(odd), {}, true, 0, {})), &there)) check("the figures come back", "no", "yes");
    s = there;
    char b[160];
    std::snprintf(b, sizeof b, "%d of %d empty, %d infinite, %g..%g mean %g sd %.3f", static_cast<int>(s.nulls), static_cast<int>(s.count), static_cast<int>(s.infinite), s.min, s.max, s.mean, s.sd);
    check("figures", b, "3 of 7 empty, 2 infinite, 1..5 mean 3 sd 2.828");
    u64 in = 0;
    for (const u64 n : s.bins) in += n;
    check("each number in a bin", std::to_string(in), "2");
    // (From an agent that says nothing of the infinities.)
    const std::string sent = table_stats_encode(s);
    check("an older agent's", table_stats_decode(std::string_view(sent).substr(0, sent.size() - 8), &there) ? std::to_string(there.infinite) : "not read", "0");

    // An engine's CSV, whose separator is known: found from the first line, its headers would be cut at |.
    const std::string piped = "Sales | draft | 2,n\na;b;c,1\n";
    std::string why;
    const auto told = CsvSource::from_bytes(piped, "t.csv", {}, {}, &why, ','), found = CsvSource::from_bytes(piped, "t.csv", {}, {}, &why);
    check("told a comma", std::to_string(told->columns().size()) + " " + told->columns()[0].name + " " + told->cell(0, 0), "2 Sales | draft | 2 a;b;c");
    check("not told: found", std::string(1, found->separator()), "|");

    if (failed) return std::printf("%d failed\n", failed), 1;
    std::printf("table rows: ok\n");
    return 0;
}
