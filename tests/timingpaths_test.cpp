// Which timing paths have a slack (timingpaths.hpp): reported, or worked out
// for a path between two same edges of one constrained clock, and unknown
// for any other; and what a build's results (fpgaresults.hpp) and a sweep's
// table (fpgapareto.hpp) say where a slack is not known. The reports are made
// up, in the shape nextpnr and Vivado write.
#include <cmath>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

#include "fpgapareto.hpp"
#include "fpgaresults.hpp"
#include "runfeed.hpp"
#include "timingpaths.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

// "clk: 5.000 - 3.000 = +2.000", a figure not known "?".
static std::string said(const TimingPath& p) {
    char b[200];
    std::string out = p.group + ": ?";
    if (p.has_requirement) std::snprintf(b, sizeof b, "%.3f", p.requirement), out = p.group + ": " + b;
    std::snprintf(b, sizeof b, " - %.3f = ", p.delay);
    out += b;
    std::snprintf(b, sizeof b, "%+.3f", p.slack);
    return out + (p.has_slack ? b : "?");
}
static std::string all(const std::string& report) {
    std::string out;
    for (const TimingPath& p : timing_paths(report)) out += (out.empty() ? "" : " | ") + said(p);
    return out;
}

// A path of nextpnr's --report JSON, of two segments; `more`: fields of its own.
static std::string path(const std::string& from, const std::string& to, const std::string& first, const std::string& second, const std::string& more = {}) {
    return R"({"from": ")" + from + R"(", "to": ")" + to + "\", " + more + R"("path": [{"type": "clk-to-q", "delay": )" + first + R"(, "from": {"cell": "a", "port": "O"}, "to": {"cell": "a", "port": "O"}}, {"type": "setup", "delay": )" + second +
           R"(, "from": {"cell": "b", "port": "I"}, "to": {"cell": "b", "port": "I"}}]})";
}
static std::string report(const std::string& paths, const std::string& fmax = R"("clk": {"achieved": 250.0, "constraint": 200.0}, "fast": {"achieved": 450.0, "constraint": 400.0})") {
    return R"({"critical_paths": [)" + paths + R"(], "fmax": {)" + fmax + "}}";
}

// nextpnr's log: a path's report, and a clock's frequency.
static std::string log_path(const std::string& what, const std::string& last = "setup", bool whole = true) {
    return "Info: Critical path report for " + what + ":\nInfo:       type curr  total name\nInfo:   clk-to-q  1.00  1.00 Source a.O\nInfo:    routing  1.00  2.00 Net n (1,1) -> (1,2)\nInfo:                          Sink b.I\n" +
           (last == "setup" ? "Info:      setup  1.00  3.00 Source b.I\n" : last) + (whole ? "Info: 2.00 ns logic, 1.00 ns routing\n\n" : "");
}
static std::string log_clock(const std::string& clock, const std::string& mhz, const std::string& wanted) { return "Info: Max frequency for clock '" + clock + "': " + mhz + " MHz (PASS at " + wanted + " MHz)\n"; }

static void json_paths() {
    check("a constrained 200 MHz rising pair: 5 ns", all(report(path("posedge clk", "posedge clk", "1.0", "2.0"))), "clk: 5.000 - 3.000 = +2.000");
    check("a falling pair: the whole period too", all(report(path("negedge clk", "negedge clk", "1.0", "2.0"))), "clk: 5.000 - 3.000 = +2.000");
    check("one that fails", all(report(path("posedge clk", "posedge clk", "4.0", "2.0"))), "clk: 5.000 - 6.000 = -1.000");
    check("falling to rising: unknown", all(report(path("negedge clk", "posedge clk", "1.0", "2.0"))), "clk (negedge \xE2\x86\x92 posedge): ? - 3.000 = ?");
    check("rising to falling: unknown", all(report(path("posedge clk", "negedge clk", "1.0", "2.0"))), "clk (posedge \xE2\x86\x92 negedge): ? - 3.000 = ?");
    check("from an input at no clock: unknown", all(report(path("<async>", "posedge clk", "1.0", "2.0"))), "<async> \xE2\x86\x92 clk: ? - 3.000 = ?");
    check("to an output at no clock: unknown", all(report(path("posedge clk", "<async>", "1.0", "2.0"))), "clk \xE2\x86\x92 <async>: ? - 3.000 = ?");
    check("at no clock at all: unknown", all(report(path("<async>", "<async>", "1.0", "2.0"))), "<async>: ? - 3.000 = ?");
    check("from one clock to another: unknown", all(report(path("posedge fast", "posedge clk", "1.0", "2.0"))), "fast \xE2\x86\x92 clk: ? - 3.000 = ?");
    const std::string two = R"("clk$a": {"achieved": 250.0, "constraint": 200.0}, "clk$b": {"achieved": 250.0, "constraint": 100.0}, "$abc$1$o1": {"achieved": 250.0, "constraint": 200.0}, "$abc$1$o2": {"achieved": 250.0, "constraint": 100.0})";
    check("two clocks whose names start alike are two", all(report(path("posedge clk$a", "posedge clk$b", "1.0", "2.0"), two)), "clk$a \xE2\x86\x92 clk$b: ? - 3.000 = ?");
    check("and each has its own constraint", all(report(path("posedge clk$a", "posedge clk$a", "1.0", "2.0"), two)), "clk: 5.000 - 3.000 = +2.000");
    check("two that yosys named are two", all(report(path("posedge $abc$1$o1", "posedge $abc$1$o2", "1.0", "2.0"), two)), "$abc$1$o1 \xE2\x86\x92 $abc$1$o2: ? - 3.000 = ?");
    check("one that yosys named", all(report(path("posedge $abc$1$o1", "posedge $abc$1$o1", "1.0", "2.0"), two)), "$abc$1$o1: 5.000 - 3.000 = +2.000");
    for (const char* f : {R"("clk": {"achieved": 250.0})", R"("clk": {"achieved": 250.0, "constraint": 0})", R"("clk": {"achieved": 250.0, "constraint": -200.0})", R"("clk": {"achieved": 250.0, "constraint": "200"})", ""})
        check(std::string("no valid constraint: unknown: ") + f, all(report(path("posedge clk", "posedge clk", "1.0", "2.0"), f)), "clk: ? - 3.000 = ?");
    check("edges not said: unknown", all(report(path("clk", "clk", "1.0", "2.0"))), "clk: ? - 3.000 = ?");
    check("a delay not said: unknown", all(report(path("posedge clk", "posedge clk", "1.0", "null"))), "clk: ? - 1.000 = ?");
    check("a path of nothing is none", all(report(R"({"from": "posedge clk", "to": "posedge clk", "path": []})")), "");

    check("a slack reported is the slack", all(report(path("posedge clk", "posedge clk", "1.0", "2.0", R"("slack": 0.25, )"))), "clk: 5.000 - 3.000 = +0.250");
    check("between clocks too", all(report(path("posedge fast", "posedge clk", "1.0", "2.0", R"("slack": -0.5, )"))), "fast \xE2\x86\x92 clk: ? - 3.000 = -0.500");
    check("one reported as 0", all(report(path("negedge clk", "posedge clk", "1.0", "2.0", R"("slack": 0, )"))), "clk (negedge \xE2\x86\x92 posedge): ? - 3.000 = +0.000");
    check("a budget of its own", all(report(path("<async>", "posedge clk", "1.0", "2.0", R"("budget": 4.0, )"))), "<async> \xE2\x86\x92 clk: 4.000 - 3.000 = +1.000");
    check("a slack that is no number is none", all(report(path("<async>", "posedge clk", "1.0", "2.0", R"("slack": null, )"))), "<async> \xE2\x86\x92 clk: ? - 3.000 = ?");

    check("a known 0 is 0", all(report(path("posedge clk", "posedge clk", "3.0", "2.0"))), "clk: 5.000 - 5.000 = +0.000");
    const std::vector<TimingPath> even = timing_paths(report(path("posedge clk", "posedge clk", "1.1", "2.2"), R"("clk": {"achieved": 303.030303030303, "constraint": 303.030303030303})"));
    check("a rounding error is no failure", even.size() == 1 && even[0].has_slack && !(even[0].slack < 0) ? said(even[0]) : "fails", "clk: 3.300 - 3.300 = +0.000");

    check("sorted: the known first, the worst of them at the top, the unknown after",
          all(report(path("posedge fast", "posedge clk", "1.0", "8.0") + ", " + path("posedge clk", "posedge clk", "1.0", "2.0") + ", " + path("posedge fast", "posedge fast", "1.0", "2.0"))),
          "fast: 2.500 - 3.000 = -0.500 | clk: 5.000 - 3.000 = +2.000 | fast \xE2\x86\x92 clk: ? - 9.000 = ?");
}

// What the Timing tab has beside a path's bar, and what a page's entry finds.
static void vivado_paths() {
    const auto block = [](const std::string& slack, const std::string& type, const std::string& requirement, const std::string& group) {
        return "Slack" + slack + "\n  Source:                 a_reg/C\n  Destination:            b_reg/D\n  Path Group:             " + group + "\n  Path Type:              " + type + "\n" +
               (requirement.empty() ? "" : "  Requirement:            " + requirement + "  (x)\n") + "  Data Path Delay:        2.500ns  (logic 1.750ns (70.000%)  route 0.750ns (30.000%))\n\n";
    };
    const std::vector<TimingPath> v = timing_paths(block(" (MET) :             7.416ns", "Setup (Max at Slow Process Corner)", "10.000ns", "sys_clk") + block(" (VIOLATED) :        -0.500ns", "Setup (Max at Slow Process Corner)", "2.000ns", "fast") +
                                                   block(" (MET) :             0.280ns", "Hold (Min at Fast Process Corner)", "0.000ns", "sys_clk") + block(":                    inf", "Max at Slow Process Corner", "", "(none)"));
    std::string got;
    for (const TimingPath& p : v) {
        char b[160], needs[32] = "-";
        if (p.has_requirement) std::snprintf(needs, sizeof needs, "%.3f", p.requirement);
        std::snprintf(b, sizeof b, "%s %.3f+%.3f=%.3f of %s | ", p.group.c_str(), p.logic, p.route, p.delay, needs);
        got += b;
    }
    check("each path's logic, routing, delay and requirement: hold's is 0 and known, one with no constraint has none", got,
          "fast 1.750+0.750=2.500 of 2.000 | sys_clk 1.750+0.750=2.500 of 10.000 | sys_clk 1.750+0.750=2.500 of 0.000 | (none) 1.750+0.750=2.500 of - | ");
    const auto worst = [&](bool setup, const char* clock) { return std::to_string(timing_worst_of(v, setup, clock)); };
    check("the design's worst, a clock's, hold's; a clock with none", worst(true, "") + " " + worst(true, "sys_clk") + " " + worst(false, "") + " " + worst(false, "sys_clk") + " " + worst(false, "fast") + " " + worst(true, "(none)"), "0 1 2 2 -1 -1");
    const std::vector<TimingPath> n = timing_paths(report(path("negedge clk", "posedge clk", "1.0", "2.0") + ", " + path("posedge fast", "posedge clk", "1.0", "2.0")));
    check("nextpnr's between a clock's opposite edges is that clock's, one between two clocks neither's", std::to_string(timing_worst_of(n, true, "clk")) + " " + std::to_string(timing_worst_of(n, true, "fast")), "0 -1");
}

static void log_paths() {
    const std::string clock = log_clock("clk$SB_IO_IN_$glb_clk", "250.00", "200.00");
    check("a log's: a rising pair", all(log_path("clock 'clk$SB_IO_IN_$glb_clk' (posedge -> posedge)") + clock), "clk: 5.000 - 3.000 = +2.000");
    check("opposite edges", all(log_path("clock 'clk$SB_IO_IN_$glb_clk' (negedge -> posedge)") + clock), "clk (negedge \xE2\x86\x92 posedge): ? - 3.000 = ?");
    check("from no clock", all(log_path("cross-domain path '<async>' -> 'posedge clk$SB_IO_IN_$glb_clk'") + clock), "<async> \xE2\x86\x92 clk: ? - 3.000 = ?");
    check("to none", all(log_path("cross-domain path 'posedge clk$SB_IO_IN_$glb_clk' -> '<async>'") + clock), "clk \xE2\x86\x92 <async>: ? - 3.000 = ?");
    check("between clocks", all(log_path("cross-domain path 'posedge other' -> 'posedge clk$SB_IO_IN_$glb_clk'") + clock + log_clock("other", "90.00", "50.00")), "other \xE2\x86\x92 clk: ? - 3.000 = ?");
    check("a clock with no constraint said", all(log_path("clock 'clk' (posedge -> posedge)") + "Info: Max frequency for clock 'clk': 250.00 MHz\n"), "clk: ? - 3.000 = ?");
    check("a name set to the right, beside a longer one",
          all(log_path("clock 'clk' (posedge -> posedge)") + "Info: Max frequency for clock       'clk': 250.00 MHz (PASS at 200.00 MHz)\n" + log_clock("pixel_clk", "90.00", "50.00")), "clk: 5.000 - 3.000 = +2.000");
    check("its last constraint", all(log_clock("clk", "90.00", "50.00") + log_path("clock 'clk' (posedge -> posedge)") + log_clock("clk", "250.00", "200.00")), "clk: 5.000 - 3.000 = +2.000");
    check("a log cut off in the path", all(log_clock("clk", "250.00", "200.00") + log_path("clock 'clk' (posedge -> posedge)", "", false)), "clk: ? - 2.000 = ?");
    check("a round's edges, then the next's", all(log_path("clock 'clk' (posedge -> posedge)") + log_clock("clk", "250.00", "200.00") + log_path("clock 'clk' (negedge -> posedge)") + log_clock("clk", "250.00", "200.00")),
          "clk (negedge \xE2\x86\x92 posedge): ? - 3.000 = ?");
    const std::string old = "Info: Critical path report for clock 'clk' (posedge -> posedge):\nInfo: curr total\nInfo:  1.0  1.0  Source a.O\nInfo:  1.0  2.0    Net n budget 3.000000 ns (1,1) -> (1,2)\nInfo:                Sink b.I\nInfo:  1.0  3.0  Setup b.I\nInfo: 2.0 ns logic, 1.0 ns routing\n";
    check("an old nextpnr's, its setup time counted", all(old + clock + log_clock("clk", "250.00", "200.00")), "clk: 5.000 - 3.000 = +2.000");
}

static FpgaResults read(const std::string& text, const std::string& name = {}) {
    FpgaResults r;
    (void)fpga_results_take(name, text, &r);
    return r;
}
static std::string line_of(const std::string& md, const std::string& start) {
    const size_t at = md.find("\n" + start);
    return at == std::string::npos ? "none" : md.substr(at + 1, md.find('\n', at + 1) - at - 1);
}

static void results() {
    const std::string one = R"("clk": {"achieved": 250.0, "constraint": 200.0})";
    const FpgaResults good = read(report(path("posedge clk", "posedge clk", "2.0", "2.0"), one)), half = read(report(path("negedge clk", "posedge clk", "1.0", "1.0"), one)), zero = read(report(path("posedge clk", "posedge clk", "3.0", "2.0"), R"("clk": {"achieved": 200.0, "constraint": 200.0})"));
    check("a clock's slack, on the row", fpga_results_words(good, nullptr), "clk 250.0 MHz, slack +1.00 ns");
    check("its worst path between opposite edges: unknown", fpga_results_words(half, nullptr), "clk 250.0 MHz, 200.0 asked, slack unknown");
    check("a known 0", fpga_results_words(zero, nullptr), "clk 200.0 MHz, slack +0.00 ns");
    std::vector<ReportTable> tables;
    (void)fpga_results_markdown(half, nullptr, "R", &tables);
    check("on the page: left empty", tables.size() == 1 && tables[0].rows.size() == 1 && tables[0].rows[0].size() > 3 ? tables[0].rows[0][1] + "," + tables[0].rows[0][2] + "," + tables[0].rows[0][3] : "none", "250.00,200.000,");
    const std::string log = log_path("clock 'clk' (negedge -> posedge)") + log_clock("clk", "250.00", "200.00");
    check("a log's", fpga_results_words(read(log), nullptr), "clk 250.0 MHz, 200.0 asked, slack unknown");
    check("several clocks, the shorter names set to the right",
          fpga_results_words(read("Info: Max frequency for clock       'clk': 250.00 MHz (PASS at 200.00 MHz)\n" + log_clock("pixel_clk", "90.00", "50.00")), nullptr).contains("clk 250.0 MHz") ? "read" : "left out", "read");
    check("a later round's between same edges", fpga_results_words(read(log + log_path("clock 'clk' (posedge -> posedge)") + log_clock("clk", "250.00", "200.00")), nullptr), "clk 250.0 MHz, slack +1.00 ns");
    FpgaResults back;
    check("kept between sessions", fpga_results_parse(fpga_results_json(half), &back) ? fpga_results_words(back, nullptr) : "not read", "clk 250.0 MHz, 200.0 asked, slack unknown");
    check("what an older blit kept is read", fpga_results_parse(R"({"timing": true, "wns": 0, "tns": 0, "whs": 0.1, "ths": 0, "clocks": []})", &back) ? fpga_results_words(back, nullptr) : "not read", "WNS +0.000 ns, TNS +0.000 ns, WHS +0.100 ns");

    // Vivado's, of a design with no hold path; and one that no constraint covers.
    const auto summary = [](const std::string& figures) {
        return "| Design Timing Summary\n\n    WNS(ns)      TNS(ns)  TNS Failing Endpoints  TNS Total Endpoints      WHS(ns)      THS(ns)  THS Failing Endpoints  THS Total Endpoints\n"
               "    -------      -------  ---------------------  -------------------      -------      -------  ---------------------  -------------------\n" + figures + "\n\n";
    };
    const FpgaResults setup = read(summary("      0.000        0.000                      0                   28           NA           NA                     NA                   NA"), "timing.rpt");
    check("a known 0 beside an unknown", fpga_results_words(setup, nullptr), "WNS +0.000 ns, TNS +0.000 ns");
    check("its page", line_of(fpga_results_markdown(setup, nullptr, "R"), "| Design"), "| Design | +0.000   | +0.000   |          |          | 0                 |");
    check("kept, and read again", fpga_results_parse(fpga_results_json(setup), &back) ? fpga_results_words(back, &setup) : "not read", "WNS +0.000 ns, TNS +0.000 ns");
    std::string metrics;
    for (const FeedMetric& m : fpga_results_metrics(setup, "synth")) metrics += m.name + " ";
    check("its numbers at the commit: the known alone", metrics, "synth: WNS ");
    check("infinite is no slack", fpga_results_words(read(summary("        inf        0.000                      0                   28          inf        0.000                      0                   28"), "timing.rpt"), nullptr), "");

    // A sweep: a point whose setup slack is not known is not the best of them.
    std::vector<ParetoPoint> pts(2);
    for (ParetoPoint& p : pts) p.built = true, p.fpga.timing = true, p.fpga.use.push_back({"LUT", "LUT", 10, 100});
    pts[0].fpga.wns = -0.5, pts[1].fpga.wns = std::nan("");
    const ParetoTable t = fpga_pareto(pts);
    check("a sweep's front", std::string(t.front[0] ? "the known" : "") + (t.front[1] ? " the unknown" : ""), "the known");
}

int main() {
    json_paths();
    vivado_paths();
    log_paths();
    results();
    if (!failed) std::puts("timingpaths_test: ok");
    return failed ? 1 : 0;
}
