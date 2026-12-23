// Assertions across seeds, knowing no window: covers put beside a design's
// assertions to count what triggers them (svtrigger.hpp), each tool's
// results read into one form (svchecks.hpp), the grid they make and a
// folder of results as jobs (svmatrix.hpp). Verilator's, GHDL's, OSVVM's
// and UVVM's samples are what the tools wrote for small designs; Questa's,
// Xcelium's and VCS's are short ones in the layout of published reports.
#include <algorithm>
#include <cstdio>
#include <string>

#include "svchecks.hpp"
#include "svmatrix.hpp"
#include "svtrigger.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void check(const char* what, long long got, long long want) { check(what, std::to_string(got), std::to_string(want)); }

static std::string counted(const std::string& src, u32 want) {
    u32 n = 99;
    const std::string out = sva_with_triggers(src, &n);
    check("covers put in", n, want);
    check("no line added", std::count(out.begin(), out.end(), '\n'), std::count(src.begin(), src.end(), '\n'));
    return out;
}

static void triggers() {
    check("the left side of an implication",
          counted("a_ok: assert property (@(posedge clk) disable iff (!rst_n) req && !busy |-> ##[1:3] ack) else $error(\"late\");\n", 1),
          "blit_t_a_ok: cover property (@(posedge clk) disable iff (!rst_n) req && !busy); a_ok: assert property (@(posedge clk) disable iff (!rst_n) req && !busy |-> ##[1:3] ack) else $error(\"late\");\n");
    check("none: a clock out of reset", counted("a_c: assert property (@(posedge clk) count <= 8);\n", 1), "blit_t_a_c: cover property (@(posedge clk) 1'b1); a_c: assert property (@(posedge clk) count <= 8);\n");
    // (one inside brackets is not the property's own)
    check("an implication in brackets", counted("a_n: assert property (@(posedge clk) (a |-> b) and c);\n", 1), "blit_t_a_n: cover property (@(posedge clk) 1'b1); a_n: assert property (@(posedge clk) (a |-> b) and c);\n");
    // Without a label: the lines its statement goes on, for a failure said at its $error's.
    check("no label, over lines", counted("assert property (@(posedge clk) a |=> b)\n  else\n  $error(\"x\");\n", 1), "blit_tn_1_2: cover property (@(posedge clk) a); assert property (@(posedge clk) a |=> b)\n  else\n  $error(\"x\");\n");
    check("the lines as `line says", counted("assert property (@(posedge clk) a)\n`line 40 \"b.svh\" 1\n  else $error(\"x\");\n", 1), "blit_tn_1_39: cover property (@(posedge clk) 1'b1); assert property (@(posedge clk) a)\n`line 40 \"b.svh\" 1\n  else $error(\"x\");\n");
    check("a named property, given arguments", counted("property p(x, y); @(posedge clk) x |-> y; endproperty\na_p: assert property (p(a, b));\n", 1),
          "property p(x, y); @(posedge clk) x |-> y; endproperty property blit_p_p(x, y); @(posedge clk) x; endproperty\nblit_t_a_p: cover property (blit_p_p(a, b)); a_p: assert property (p(a, b));\n");
    check("an immediate one", counted("always_comb begin a_i: assert (x < 5) else $error(\"x\"); end\n", 1), "always_comb begin a_i: begin blit_t_a_i: cover (1'b1); assert (x < 5) else $error(\"x\"); end end\n");
    check("the else of an if around it", counted("initial if (a) assert (b); else c = 1;\n", 1), "initial if (a) begin blit_tn_1_0: cover (1'b1); assert (b); end else c = 1;\n");
    // Left alone: where no cover may go, or what is not an assertion's text.
    counted("function f(int x); assert (x < 5); return x; endfunction\n", 0);
    counted("class c; task t(); assert (this.randomize()); endtask endclass\n", 0);
    counted("// assert property (a |-> b);\nstring s = \"assert (x);\";\n", 0);
    counted("a_cut: assert property (@(posedge clk) a |-> ", 0);
}

// Rows as "path file:line fails/warns/passes" (passes ?: not said; c: a cover), "every" after them.
static std::string said(const CheckResults& r) {
    std::string out;
    for (const AssertRow& a : r.rows) {
        out += (out.empty() ? "" : " | ") + std::string(a.cover ? "c:" : "") + (a.worded ? a.path + "/" + a.name : a.path.empty() ? a.name : a.path);
        if (!a.file.empty()) out += " " + a.file + ":" + std::to_string(a.line);
        out += " " + std::to_string(a.fails) + "/" + std::to_string(a.warns) + "/" + (a.counted ? std::to_string(a.passes) : "?");
        if (a.at) out += " @" + std::to_string(a.at);
    }
    return out + (r.every ? " every" : "");
}

static std::string cov(const char* file, int line, const char* label, const char* scope, int hits) {
    return std::string("C '\x01" "f\x02") + file + "\x01l\x02" + std::to_string(line) + "\x01n\x02" "16\x01t\x02user\x01page\x02v_user/fifo\x01o\x02" + label + "\x01h\x02" + scope + "." + label + "' " + std::to_string(hits) + "\n";
}

static void readers() {
    // Verilator: a log's failures (at their $error's line, by instance) and
    // coverage.dat's counts (by all the instances together).
    const std::string dat = "# SystemC::Coverage-3\n" + cov("rtl/fifo.sv", 7, "blit_t_a_under", "tb.u*", 10) + cov("rtl/fifo.sv", 10, "blit_tn_1_2", "tb.u*", 62) + cov("rtl/fifo.sv", 13, "c_full", "tb.u*", 0) +
                            cov("tb.sv", 9, "blit_t_a_q", "tb", 0);
    const std::string log = "[55] %Error: fifo.sv:8: Assertion failed in tb.u0.a_under: underflow\n-Info: fifo.sv:8: Verilog $stop, ignored due to +verilator+error+limit\n"
                            "[65] %Error: fifo.sv:12: Assertion failed in tb.u0: 'assert' failed.\n[85] %Error: fifo.sv:8: Assertion failed in tb.u1.a_under: underflow\n";
    check("verilator", said(checks_read({log, dat})), "tb.u*.a_under rtl/fifo.sv:7 2/0/10 @1 | tb.u* rtl/fifo.sv:10 1/0/62 @3 | c:tb.u*.c_full rtl/fifo.sv:13 0/0/0 | tb.a_q tb.sv:9 0/0/0");
    check("verilator's log alone", said(checks_read(log)), "tb.u0.a_under fifo.sv:8 1/0/? @1 | tb.u0 fifo.sv:12 1/0/? @3 | tb.u1.a_under fifo.sv:8 1/0/? @4");

    // Questa: its transcript and `coverage report -assert -directive -details`.
    const std::string transcript = "# ** Error: pushed while full\n#    Time: 345 ns Started: 345 ns  Scope: tb.dut.a_over File: rtl/fifo.sv Line: 26\n";
    const std::string report =
        "Coverage Report by instance with details\n\n=================================================================================\n=== Instance: /tb/dut\n"
        "=================================================================================\n\nAssertion Coverage:\n    Assertions                       2         1         1    50.00%\n"
        "--------------------------------------------------------------------------------------------------------------------------------\n"
        "Name                 File(Line)                   Failure      Pass     Vacuous    Disable    Attempt     Active Peak Active ATV\n"
        "                                                  Count        Count    Count      Count      Count       Count  Count          \n"
        "--------------------------------------------------------------------------------------------------------------------------------\n"
        "/tb/dut/a_over       rtl/fifo.sv(25)                    1          4         56          0         61          0           1 off\n"
        "/tb/dut/g[1]/u_checker_with_a_long_name/a_err_clears\n                     rtl/my checks/fifo.sv(31)\n                                                        0          0         61          0         61          0           1 off\n\n"
        "DIRECTIVE COVERAGE:\n--------------------------------------------------------------------------------------------\n"
        "Name                                     Design Design   Lang File(Line)      Hits Status    \n                                         Unit   UnitType                                    \n"
        "--------------------------------------------------------------------------------------------\n"
        "/tb/dut/c_full                           fifo   Verilog  SVA  rtl/fifo.sv(40)   12 Covered   \n\nTOTAL DIRECTIVE COVERAGE: 100.00%  COVERS: 1\n";
    check("questa", said(checks_read({transcript, report})), "tb.dut.a_over rtl/fifo.sv:25 1/0/4 @1 | tb.dut.g[1].u_checker_with_a_long_name.a_err_clears rtl/my checks/fifo.sv:31 0/0/0 | c:tb.dut.c_full rtl/fifo.sv:40 0/0/12");

    // VCS: -assert summary at the log's end.
    check("vcs", said(checks_read("\"rtl/fifo.sv\", 25: tb.dut.a_over: started at 345ns failed at 345ns\n\tOffending '(!push)'\n\n"
                                  "\"tb.dut.a_over\", 81 attempts, 4 successes, 1 failures, 0 incompletes\n\"tb.dut.a_err\", 81 attempts, 0 successes, 0 failures, 0 incompletes\n"
                                  "Summary: 2 assertions, 2 with attempts, 1 with failures\n")),
          "tb.dut.a_over rtl/fifo.sv:25 1/0/4 @1 | tb.dut.a_err 0/0/0");

    // Xcelium: assertion -summary.
    check("xcelium", said(checks_read("xmsim: *E,ASRTST (./rtl/fifo.sv,25): (time 345 NS) Assertion tb.dut.a_over has failed\nxcelium> assertion -summary\n"
                                      "  Disabled Finish Failed   Assertion Name \n         1      4      1   tb.dut.a_over\n         1      0      0   tb.dut.a_err\n         1      2      0   tb.dut.__cover1\n  Total Assertions = 3,  Failing Assertions = 1,  Unchecked Assertions = 1\n")),
          "tb.dut.a_over ./rtl/fifo.sv:25 1/0/4 @1 | tb.dut.a_err 0/0/0 | c:tb.dut.__cover1 0/0/2");

    // GHDL: --psl-report, whose started-count is not how often one was triggered.
    const std::string psl = R"({ "details" : [
 { "directive": "assertion", "name": ".tb(sim).dut0@dut(rtl).a_ack", "file": "tb.vhd", "line": 6, "finished-count": 0, "started-count": 10, "status": "passed"},
 { "directive": "assertion", "name": ".tb(sim).dut0@dut(rtl).a_fail", "file": "tb.vhd", "line": 8, "finished-count": 1, "started-count": 10, "status": "failed"},
 { "directive": "cover", "name": ".tb(sim).dut0@dut(rtl).c_none", "file": "tb.vhd", "line": 10, "finished-count": 0, "started-count": 10, "status": "not covered"}], "summary" : {} })";
    check("ghdl", said(checks_read({"tb.vhd:8:10:@15ns:(psl assertion error): Assertion violation\n/p/tb.vhd:21:5:@20ns:(assertion error): ack not up yet\n", psl})),
          "tb.dut0.a_fail tb.vhd:8 1/0/? @1 | tb.vhd:21 /p/tb.vhd:21 1/0/? @2 | tb.dut0.a_ack tb.vhd:6 0/0/? | c:tb.dut0.c_none tb.vhd:10 0/0/0");

    // OSVVM: its log's alerts and final report, and the same as WriteAlertYaml has it.
    const std::string osvvm = "%%   20.0 ns    Alert   ERROR     in TB: Big values,   Big 20\n%%   60.0 ns    DONE    FAILED    tbo  Total Error(s) = 1  Failures: 0  Errors: 1  Warnings: 0  Passed: 12  Affirmations Checked: 13\n"
                              "%%    Default       Failures: 0  Errors: 0  Warnings: 0  Passed: 0\n%%    TB            Failures: 0  Errors: 1  Warnings: 0  Passed: 0\n%%      Rx          Failures: 0  Errors: 0  Warnings: 0  Passed: 6\n"
                              "%%      Big values  Failures: 0  Errors: 1  Warnings: 0  Passed: 0\n%%      Parity      Failures: 0  Errors: 0  Warnings: 0  Passed: 0\n";
    const char* zero = "RequirementsPassed: 0, RequirementsGoal: 0, DisabledAlertCount: {Failure: 0, Error: 0, Warning: 0}}";
    auto node = [&](const std::string& in, const char* name, int errors, int passed, const char* children) {
        return in + "- Name: \"" + name + "\"\n" + in + "  Status: \"" + (errors ? "FAILED" : "PASSED") + "\"\n" + in + "  Results: {TotalErrors: " + std::to_string(errors) + ", AlertCount: {Failure: 0, Error: " + std::to_string(errors) +
               ", Warning: 0}, PassedCount: " + std::to_string(passed) + ", AffirmCount: " + std::to_string(passed + errors) + ", " + zero + "\n" + in + "  Children: " + children + "\n";
    };
    const std::string yaml = "Version: \"0.1\"\nName: \"tbo\"\nStatus: \"FAILED\"\nResults: {TotalErrors: 1, AlertCount: {Failure: 0, Error: 1, Warning: 0}, PassedCount: 12, AffirmCount: 13, " + std::string(zero) + "\nChildren: \n" +
                             node("  ", "Default", 0, 0, "[]") + node("  ", "TB", 1, 0, "") + node("      ", "Rx", 0, 6, "[]") + node("      ", "Big values", 1, 0, "[]") + node("      ", "Parity", 0, 0, "[]");
    check("osvvm's log", said(checks_read(osvvm)), "TB.Big values 1/0/0 @1 | TB.Rx 0/0/6 | TB.Parity 0/0/0");
    check("osvvm's log and yaml", said(checks_read({osvvm, yaml})), "TB.Big values 1/0/0 @1 | TB.Rx 0/0/6 | TB.Parity 0/0/0");

    // UVVM: checks that held, and its alerts, by scope and message.
    const std::string uvvm = "UVVM: ID_LOG_HDR                         0.0 ns  TB                             Start\n"
                             "UVVM: =====================================\nUVVM: ***  ERROR #1  ***\nUVVM:            10 ns   RX\nUVVM:                    check_value(bool, true) => Failed. Value was false. Expected true. 'x stays below 19'\nUVVM: =====================================\n"
                             "UVVM: ID_POS_ACK                        10.0 ns  RX                             check_value(int, 20) => OK. Value was 20. 'x read back'\n"
                             "UVVM: ***  WARNING #1  ***\nUVVM:            10 ns   RX\nUVVM:                    check_value(slv, x\"10\") => Failed. Value was x\"14\". Expected x\"10\". 'big is 16'\nUVVM: \n"
                             "UVVM: ID_POS_ACK                        20.0 ns  RX                             check_value(bool, true) => OK. Value was true. 'x stays below 19'\n";
    check("uvvm", said(checks_read(uvvm)), "RX/x stays below 19 1/0/1 @3 | RX/x read back 0/0/1 | RX/big is 16 0/1/? every");

    check("nothing of the kind", said(checks_read("make: Nothing to be done for 'all'.\n{\"active\": \"v\"}\n")), "");
    check("empty", said(checks_read("")), "");
}

static void paths() {
    check("any of a name", path_matches("tb.u*.a_ok", "tb.u12.a_ok") && !path_matches("tb.u*.a_ok", "tb.u1.x.a_ok") && !path_matches("tb.u*.a_ok", "tb.v1.a_ok"), 1);
    check("any index", path_matches("tb.g[*].u.a", "tb.g[3].u.a") && !path_matches("tb.g[*].u.a", "tb.g.u.a"), 1);
}

static std::string cells(const CheckRow& r) {
    static const char* const kSaid[] = {" ", ".", "+", "o", "!", "x"};
    std::string out = r.what.worded ? r.what.name : r.what.path.empty() ? r.what.name : r.what.path;
    for (const CheckCell& c : r.cells) out += std::string(" ") + kSaid[c.state] + cell_count(c.count);
    return out;
}

static void grid() {
    auto log = [](const std::string& failures, int over, int err) {
        return checks_read({failures, "# SystemC::Coverage-3\n" + cov("f.sv", 2, "blit_t_a_ok", "tb", 1500) + cov("f.sv", 5, "blit_t_a_over", "tb", over) + cov("f.sv", 9, "blit_t_a_err", "tb", err)});
    };
    const CheckResults one = log("", 0, 0), two = log("[10] %Error: f.sv:6: Assertion failed in tb.a_over: full\n[20] %Error: f.sv:6: Assertion failed in tb.a_over: full\n", 5, 0), three = log("", 3, 0);
    const CheckMatrix m = check_matrix({&one, &two, nullptr, &three});
    std::string got;
    for (const CheckRow& r : m.rows) got += cells(r) + " | ";
    // Those that failed first, then the never triggered; a job without results has blank cells.
    check("the grid", got, "tb.a_over o x2   +3 | tb.a_err o o   o | tb.a_ok +1.5k +1.5k   +1.5k | ");
    check("its counts", std::to_string(m.failed) + " " + std::to_string(m.untriggered), "1 1");
    check("a cell's failure", m.rows[0].cells[1].time + " " + m.rows[0].cells[1].message + " @" + std::to_string(m.rows[0].cells[1].at), "10 full @1");
    // A log with only failures: the other jobs say nothing of it.
    const CheckResults f = checks_read("[10] %Error: f.sv:6: Assertion failed in tb.a_over: full\n"), none = checks_read("done\n");
    const CheckMatrix only = check_matrix({&f, &none});
    check("not said", only.rows.size() == 1 ? cells(only.rows[0]) : "", "tb.a_over x1 .");
    // A check of UVVM's not named by a run that names all it made: not reached there.
    const char* ack = "UVVM: ID_POS_ACK                        10.0 ns  RX                             check_value(int, 20) => OK. Value was 20. ";
    const CheckResults u1 = checks_read(std::string(ack) + "'read back'\n" + ack + "'parity'\n"), u2 = checks_read(std::string(ack) + "'read back'\n");
    const CheckMatrix u = check_matrix({&u1, &u2});
    got.clear();
    for (const CheckRow& r : u.rows) got += cells(r) + " | ";
    check("not reached", got, "parity +1 o | read back +1 +1 | ");
    // Messages with a number of their own each, more than a few of them, are one row.
    std::string many;
    for (int i = 0; i < 20; ++i) many += std::string(ack) + "'byte " + std::to_string(i) + "'\n";
    const CheckResults bytes = checks_read(many);
    const CheckMatrix b = check_matrix({&bytes});
    check("numbered messages", b.rows.size() == 1 ? cells(b.rows[0]) : std::to_string(b.rows.size()) + " rows", "byte <n> +20");
    check("counts", cell_count(0) + "," + cell_count(999) + "," + cell_count(1200) + "," + cell_count(35000) + "," + cell_count(4000000), ",999,1.2k,35k,4M");
}

static void folders() {
    auto job = [](const char* path, const char* text = "") {
        const RegressJob j = results_job(path, text);
        return j.test + "/" + j.seed;
    };
    check("a seed's folder", job("uart/seed_7/run.log"), "uart/7");
    check("in the file's name", job("logs/uart_smoke_7.log"), "uart_smoke/7");
    check("and said", job("uart_smoke_seed42.txt"), "uart_smoke/42");
    check("said by the log", job("seed_1/run.log", "xrun +UVM_TESTNAME=dma_test -svseed 99 top.sv\n"), "dma_test/99");
    check("none", job("run.log"), "/");
    auto jobs = [](const std::vector<std::string>& paths) {
        std::string out;
        for (const ResultsJob& r : results_jobs(paths, std::vector<std::string>(paths.size()))) {
            out += r.job.test + "/" + r.job.seed + ":";
            for (const size_t i : r.files) out += " " + std::to_string(i);
            out += " | ";
        }
        return out;
    };
    check("one run's files, its log first", jobs({"uart/seed_7/assertions.txt", "uart/seed_7/run.log", "uart/seed_7/uart_alerts.yml"}), "uart/7: 1 0 2 | ");
    check("a log each", jobs({"uart_1.log", "uart_2.dat", "uart_2.log"}), "uart/1: 0 | uart/2: 2 1 | ");
    check("tests without a seed", jobs({"smoke.log", "stress.log"}), "smoke/: 0 | stress/: 1 | ");
}

int main() {
    triggers();
    readers();
    paths();
    grid();
    folders();
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("svchecks: all passed\n");
    return failed ? 1 : 0;
}
