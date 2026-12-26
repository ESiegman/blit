// MAT-files (matfile.hpp): MATLAB 4's matrices, durations, long text and
// struct arrays; datetimes in a time zone, its rule after the last change the
// zone's file lists.
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "matfile.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected [%s]\n    got      [%s]\n", what, want.c_str(), got.c_str());
    ++failed;
}

namespace {

void le(std::string& to, u32 v) {
    for (int i = 0; i < 4; ++i) to += static_cast<char>(v >> (8 * i));
}
void number(std::string& to, double d) {
    char b[8];
    std::memcpy(b, &d, 8);
    to.append(b, 8);
}

// A MATLAB 4 file's matrix, little-endian: kind 0 numbers, 2 sparse; its values column by column.
std::string v4(u32 kind, u32 rows, u32 cols, const std::vector<double>& values) {
    std::string s;
    le(s, kind), le(s, rows), le(s, cols), le(s, 0), le(s, 2);
    s += std::string("s\0", 2);
    for (const double d : values) number(s, d);
    return s;
}

std::string read(const std::string& bytes, MatFile* f, u64 most = 1ull << 31) {
    std::string why;
    return mat_read(bytes, f, &why, most) ? "read" : why;
}

std::string rows_of(const TableSource& t) {
    std::string s;
    for (u64 r = 0; r < t.rows(); ++r) {
        std::vector<std::string> cells;
        t.row(r, cells);
        for (const std::string& c : cells) s += c + ",";
        s += ";";
    }
    return s;
}

MatValue of_text(const std::string& name, const std::vector<u32>& codes) {
    MatValue v;
    v.name = name, v.cls = 4, v.dims = {1, codes.size()};
    v.re.assign(codes.begin(), codes.end());
    return v;
}

MatValue of_number(const std::string& name, double d) {
    MatValue v;
    v.name = name, v.cls = 6, v.dims = {1, 1}, v.re = {d};
    return v;
}

void values() {
    MatFile f;
    // (values 5 at (2,3) and 7 at (1,1) of a 3 by 4: i, j, value, the size last)
    const std::string sparse = read(v4(2, 3, 3, {2, 1, 3, 3, 1, 4, 5, 7, 0}), &f);
    check("a sparse matrix of MATLAB 4", sparse + " " + (f.vars.empty() ? "" : rows_of(*mat_table(std::make_shared<MatFile>(f))->open_row(0, nullptr))), "read 1,1,7,;2,3,5,;");
    check("a few bytes that say 200 million columns", read(v4(2, 1, 3, {3, 2e8, 0}), &f), "not a MAT-file");
    check("the numbers of all its matrices, counted together", read(v4(0, 10, 10, std::vector<double>(100, 1)) + v4(0, 10, 10, std::vector<double>(100, 1)), &f, 1000), "not a MAT-file");

    check("a duration's digits", mat_duration_text(1.2345678, "hh:mm:ss.SSSSSS"), "00:00:00.001235");
    check("to the nanosecond", mat_duration_text(3723000.5, "hh:mm:ss.SSSSSSSSS"), "01:02:03.000500000");
    check("rounded up into the minute", mat_duration_text(59999.96, "mm:ss.SSSS") + " " + mat_duration_text(59999.96, "mm:ss.S") + " " + mat_duration_text(-59999.96, "mm:ss"), "01:00.0000 01:00.0 -01:00");
    std::string all;  // (a v7.3 file's too: they are read by the same code)
    for (const auto& [ms, format] : std::vector<std::pair<double, const char*>>{{1234.5, "hh:mm:ss.SSSS"}, {1234.5678, "mm:ss.SSSSSS"}, {59999.96, "hh:mm:ss.S"}, {-1500, "hh:mm:ss.SSS"},
                                                                                {5415000, "hh:mm:ss"}, {5415000, "hh:mm"}, {90061000, "dd:hh:mm:ss"}})
        all += mat_duration_text(ms, format) + " ";
    check("in each format", all, "00:00:01.2345 00:01.234568 00:01:00.0 -00:00:01.500 01:30:15 01:30 01:01:01:01 ");
    check("three, and hours alone", mat_duration_text(1234, "hh:mm:ss.SSS") + " " + mat_duration_text(90 * 60000 - 1, "hh:mm"), "00:00:01.234 01:30");

    std::string degrees;
    for (int i = 0; i < 60; ++i) degrees += "\u00B0";
    check("long text cut between characters", mat_glance(of_text("t", std::vector<u32>(70, 0xB0))), "'" + degrees + "\u2026'");

    // A struct array: its elements, and what each opens.
    auto file = std::make_shared<MatFile>();
    MatValue v;
    v.name = "s", v.cls = 2, v.dims = {1, 2}, v.fields = {"a", "b"};
    v.kids = {of_number("a", 1), of_text("b", {'x'}), of_number("a", 2), of_text("b", {'y'})};
    file->vars.push_back(std::move(v));
    std::string where;
    const auto elements = mat_table(file)->open_row(0, &where);
    check("a struct array's elements", where + " " + rows_of(*elements), "s (1),struct,1x1,fields: a, b,;(2),struct,1x1,fields: a, b,;");
    const auto second = elements->open_row(1, &where);
    check("one of them", where + " " + rows_of(*second), "(2) a,double,1x1,2,;b,char,1x1,'y',;");
    check("none past the last", std::to_string(elements->open_row(2, &where) == nullptr), "1");
}

}  // namespace

int main() {
    values();
    const auto at = [](double s, const char* tz) { return mat_datetime_text(s * 1000, "yyyy-MM-dd HH:mm Z", tz); };
    if (at(1720000000, "America/New_York") != "2024-07-03 05:46 -0400") {
        std::printf("no time zones on this machine: those tests skipped\n");
        return failed ? 1 : 0;
    }
    // (A file lists its changes to 2037 at most, or to the last rule's own
    // year: from there on it is the rule at its end that says.)
    check("winter, listed", at(1704100000, "America/New_York"), "2024-01-01 04:06 -0500");
    check("summer, after what is listed", at(2540000000, "America/New_York"), "2050-06-27 23:33 -0400");
    check("winter, after it", at(2525000000, "America/New_York"), "2050-01-05 07:53 -0500");
    check("a zone's, south", at(2525000000, "Australia/Sydney") + " " + at(2540000000, "Australia/Sydney"), "2050-01-05 23:53 +1100 2050-06-28 13:33 +1000");
    check("a zone without summer time", at(2540000000, "Asia/Tokyo"), "2050-06-28 12:33 +0900");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("matfile: all passed\n");
    return failed ? 1 : 0;
}
