// FPGA tools' reports read as their tables (src/editor/report.hpp), from
// tests/reports. (The Report view itself: tests/drive/hdl.py.)
#include "report.hpp"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string row(const std::vector<std::string>& cells) {
    std::string out;
    for (const std::string& c : cells) out += (out.empty() ? "" : ",") + (c.empty() ? "-" : c);
    return out;
}

// The table one of whose rows starts with `first`: its titles, that row, and how many it has.
static std::string table_with(const Report& r, const std::string& first) {
    for (const ReportTable& t : r.tables)
        for (const std::vector<std::string>& c : t.rows)
            if (!c.empty() && c[0] == first) return row(t.header) + " | " + row(c) + " | " + std::to_string(t.rows.size());
    return "none";
}

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "tests/reports";
    const auto read = [&](const char* name) {
        std::ifstream f(dir + "/" + name);
        return report_read(std::string(std::istreambuf_iterator<char>(f), {}));
    };
    const Report power = read("power.rpt");
    check("a table with no titles: its first row is one of its rows", table_with(power, "Total On-Chip Power (W)"), "name,value | Total On-Chip Power (W),0.098 | 12");
    check("one with titles", table_with(power, "Clocks"), "On-Chip,Power (W),Used,Available,Utilization (%) | Clocks,<0.001,3,---,--- | 10");
    check("three columns and no titles", table_with(report_read("+---+---+---+\n| a | 1 | 2 |\n| b | 3 | 4 |\n+---+---+---+\n"), "a"), "-,-,- | a,1,2 | 2");
    std::string lines;
    for (const char* name : {"util.rpt", "timing.rpt", "nextpnr.summary", "yosys.rpt", "blink.mrp", "power.rpt"})
        for (const Report r = read(name); const ReportTable& t : r.tables)
            if (t.lines.size() != t.rows.size() || (!t.lines.empty() && (t.lines.front() < t.first || t.lines.back() > t.last))) lines += std::string(name) + " " + t.name + "\n";
    check("each row's line in the report", lines, "");
    check("titles and no rows", std::to_string(report_read("+---+---+\n| a | b |\n+---+---+\n").tables.size()), "1");
    check("used of available", table_with(read("nextpnr.summary"), "SB_IO"), "name,used,available,% | SB_IO,2,256,0 | 4");
    check("a formula with a slash is a value", table_with(read("timing.rpt"), "Path Group").substr(0, 33), "name,value | Path Group,sys_clk |");
    check("a rate and a date too", table_with(report_read("Speed: 10 Gb/s\nDate: 12/25/2026\nLUTs: many\n"), "Date"), "name,value | Date,12/25/2026 | 3");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("report: all passed\n");
    return failed ? 1 : 0;
}
