// The timing checks simulators report, read from their logs, and where each
// is in a dump (timinglog.cpp). The logs are in tests/timinglog.
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

#include "timinglog.hpp"
#include "wave.hpp"

using namespace blit;

static int failed = 0;
static std::string folder;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL %s\n--- got\n%s\n--- want\n%s\n", what, got.c_str(), want.c_str());
    ++failed;
}

static std::string read(const std::string& name) {
    std::ifstream f(folder + "/" + name, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

// A line each: the kind, the cell, the two events, the limit, when, the model's place.
static std::string said(const std::string& log) {
    std::string s;
    const auto time = [](const LogTime& t) { return t.given ? "@" + t.text() : std::string(); };
    for (const TimingViolation& v : timing_violations(log)) {
        s += std::string(timing_kind_name(v.kind)) + " " + v.scope + " " + v.data + time(v.data_at);
        if (!v.clock.empty() || v.clock_at.given) s += " " + v.clock + time(v.clock_at);
        if (v.limit.given) s += " needs " + v.limit.text();
        if (v.at.given) s += " at " + v.at.text();
        if (!v.file.empty()) s += " (" + v.file + ":" + std::to_string(v.line) + ")";
        s += "\n";
    }
    return s;
}

static std::string marked(const std::string& vcd, const std::string& log) {
    Wave w;
    VcdReader r(&w);
    r.feed(vcd);
    r.finish();
    if (!w.error.empty()) return w.error;
    size_t missed = 0;
    const std::vector<TimingMark> marks = timing_marks(w, timing_violations(log), &missed);
    std::string s;
    for (const TimingMark& m : marks) {
        s += std::to_string(m.from) + "-" + std::to_string(m.to) + " " + m.text + " on";
        for (const TimingMark::On& on : m.on) s += " " + w.path(on.var) + (on.bit < 0 ? "" : "#" + std::to_string(on.bit));
        s += "\n";
    }
    for (const auto& [t, text] : timing_row(marks)) s += std::to_string(t) + "=" + text + "\n";
    if (missed) s += "missed " + std::to_string(missed) + "\n";
    return s;
}

int main(int argc, char** argv) {
    folder = argc > 1 ? argv[1] : "tests/timinglog";

    // Recorded from the simulator itself.
    const std::string cvc = said(read("cvc.log"));
    check("CVC: a period", cvc.substr(0, cvc.find('\n')), "period test.i3 clk@19000 @20000 needs 1200 at 20000 (nc_fdsp.v:106)");
    const auto has = [&](const std::string& all, const std::string& line) { check(line.c_str(), all.find(line + "\n") == std::string::npos ? "not among\n" + all : "", ""); };
    has(cvc, "hold test.i3 d@31220 clk@31190 needs 50 at 31220 (nc_fdsp.v:102)");
    has(cvc, "setup test.i3 d@31280 clk@31310 needs 70 at 31310 (nc_fdsp.v:102)");
    has(cvc, "recovery test.i3 d@31280 clk@31310 needs 200 at 31310 (nc_fdsp.v:108)");
    has(cvc, "pulse width test.i3 clk@31130 @31190 needs 500 at 31190 (nc_fdsp.v:105)");
    has(cvc, "skew test.i3 clk@33510 clk1@31510 needs 50 at 33510 (nc_fdsp.v:107)");

    check("VCS", said(read("vcs.log")),
          "hold counter5b_tb.u_counter5b.out_reg_4_ RB@120000 CK@120000 needs 1000 (../lib/u300lscsp33gdr_sdf21.v:5579)\n"
          "setup counter5b_tb.u_counter5b.out_reg_0_ D@139950 CK@140000 needs 100 (../lib/u300lscsp33gdr_sdf21.v:5577)\n");
    check("Questa", said(read("questa.log")),
          "hold tb.dut.count[3].ff sloaddata@22157 ps clk@22125 ps needs 200 ps at 22157 ps (/tools/altera/simlib/stratixii_atoms.v:1658)\n"
          "setup tb.dut.q_reg[2] D@12345 ps CK@12400 ps needs 100 ps at 12400 ps (cells.v:41)\n"
          "pulse width tb.dut.q_reg[2] CK@20 ns @20500 ps needs 1 ns at 20500 ps (cells.v:44)\n");
    check("VITAL", said(read("modelsim_vital.log")),
          "hold schematic_tb.uut.count[2] DATAIN CLK needs 0.246 ns at 7740.295 ns\n"
          "setup TB.DUT.Q_REG[1].FDRE D CLK needs 0.1 ns at 12.4 ns\n");
    check("Xcelium", said(read("xcelium.log")),
          "setup tb.dut.q_reg D@99 ns CK@100 ns needs 1500 ps at 100 ns (./cell.v:456)\n"
          "removal tb.dut.q_reg RN@200500 ps CK@200 ns needs 1 ns at 200500 ps (./cell.v:460)\n");
    check("the Vivado simulator", said(read("xsim.log")), "setup or hold tb.dut.q_reg[3] D C at 12400 ps (/wrk/ci/data/verilog/src/unisims/FDRE.v:150)\n");

    // A cell library's own text, and a testbench's prints, are no violations.
    check("not a log", said("module FDRE;\n  specify\n    $setuphold (posedge C, posedge D, 0:0:0, 0:0:0, notifier);\n    $width (posedge C, 100, 0, notifier);\n  endspecify\n$display(\"hold (it)\");\nsetup time: 5 ns\n"), "");
    check("no end", said("$setup( posedge D:12, posedge"), "");

    // Where they are: a register's port, and the bus's bit the register is.
    const std::string vcd =
        "$timescale 1ps $end\n$scope module tb $end\n$scope module dut $end\n$var wire 4 q q [3:0] $end\n"
        "$scope module q_reg[2] $end\n$var wire 1 d D $end\n$var wire 1 c CK $end\n$upscope $end\n"
        "$upscope $end\n$upscope $end\n$enddefinitions $end\n"
        "#0\nb0 q\n0d\n0c\n#12345\n1d\n#12400\n1c\nbx100 q\n#20000\n0c\n#20500\n1c\n#30000\n0c\n";
    check("marks", marked(vcd, read("questa.log")),
          "12345-12400 setup tb.dut.q_reg[2].D: 55 ps before CK, needs 100 ps on tb.dut.q_reg[2].D tb.dut.q#2\n"
          "20000-20500 pulse width tb.dut.q_reg[2].CK: a pulse of 500 ps, needs 1 ns on tb.dut.q_reg[2].CK tb.dut.q#2\n"
          "22125-22157 hold tb.dut.count[3].ff.sloaddata: 32 ps after clk, needs 200 ps on\n"
          "12345=setup tb.dut.q_reg[2].D: 55 ps before CK, needs 100 ps\n12400=\n"
          "20000=pulse width tb.dut.q_reg[2].CK: a pulse of 500 ps, needs 1 ns\n20500=\n"
          "22125=hold tb.dut.count[3].ff.sloaddata: 32 ps after clk, needs 200 ps\n22157=\n");
    check("no times but one", marked(vcd, read("xsim.log")), "12400-12400 setup or hold tb.dut.q_reg[3].D by C on tb.dut.q#3\n12400=setup or hold tb.dut.q_reg[3].D by C\n12401=\n");
    check("VITAL's names in another case", marked(vcd, read("modelsim_vital.log")).substr(0, 61), "12300-12400 setup TB.DUT.Q_REG[1].FDRE.D by CLK, needs 0.1 ns");

    std::printf(failed ? "%d failed\n" : "timing logs: ok\n", failed);
    return failed != 0;
}
