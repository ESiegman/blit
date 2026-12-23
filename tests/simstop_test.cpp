// A simulation stopped at a line (simstop.hpp, simbuild.hpp), none started:
// which simulators can and how, what each is built and run with, where a
// step goes on to, the simulators' answers read (GHDL 6.0.0's as it gave
// them; Vivado's as UG835 and UG900 print them), and values as they are shown.
#include "simstop.hpp"

#include <algorithm>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include "simbuild.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
static void has(const std::string& what, const std::string& text, const std::string& part) {
    if (text.contains(part)) return;
    std::printf("FAIL: %s\n    no \"%s\" in\n%s\n", what.c_str(), part.c_str(), text.c_str());
    ++failed;
}

static const std::map<std::string, std::string> kFiles = {
    {"/p/a.sv", "module leaf(input logic clk, rst, input int d, output int q);\n  always_ff @(posedge clk or posedge rst)\n    if (rst) q <= 0;\n    else begin\n      q <= add(d);\n      seen(q);\n    end\n"
                "  function automatic int add(int a);\n    return a + 1;\n  endfunction\n  task automatic seen(int v);\n    $display(\"%d\", v);\n  endtask\nendmodule\n"},
    {"/p/tb.sv", "module tb;\n  logic clk = 0;\n  leaf u(.clk, .rst(1'b0), .d(1), .q());\n  initial begin\n    clk = 1;\n    #5 $finish;\n  end\nendmodule\n"},
    {"/p/dumps.sv", "module tb;\n  initial begin $dumpfile(\"mine.vcd\"); $dumpvars; end\nendmodule\n"},
    {"/p/e.vhd", "entity Tb is end;\narchitecture a of tb is\nbegin\n  process begin\n    wait for 1 ns;\n    wait;\n  end process;\nend;\n"},
};
static FileListIo io() {
    FileListIo o;
    o.read = [](const std::string& p, std::string* out) {
        const auto it = kFiles.find(p);
        return it != kFiles.end() && (*out = it->second, true);
    };
    return o;
}
static SimDebugAsk ask(const std::string& tool, std::vector<std::string> files, const std::string& top = "tb") {
    SimDebugAsk a;
    a.config.name = "unit", a.config.tool = tool, a.config.files = std::move(files), a.config.top = top, a.config.waves = true;
    a.root = "/p", a.dir = "/p/.blit/sim/unit/debug";
    return a;
}
static std::string file(const SimDebugBuild& b, const std::string& end) {
    for (const auto& [p, text] : b.files)
        if (p.ends_with(end)) return text;
    return {};
}

static void which() {
    std::string can, cannot;
    for (const SimStopper& s : sim_stoppers()) (s.way == SimWay::kNone ? cannot : can) += std::string(s.tool) + " ";
    has("free ones can", can, "icarus ");
    has("and a vendor's", can, "questa ");
    has("one that cannot", cannot, "nvc ");
    std::string why;
    SimConfig c = ask("nvc", {}).config;
    check("said of one that cannot", sim_stopper(c, &why) ? "yes" : why, "nvc has no way to stop at a line of the sources: breakpoints and steps need another simulator (GHDL for VHDL)");
    c.tool = "verilator", c.command = "make sim";
    check("a command of the project's own", sim_stopper(c, &why) ? "yes" : why,
          "unit runs a command of the project's own, which blit cannot build to stop at a line: give the configuration its simulator, sources and top instead");
    c.tool = "mysim", c.command.clear();
    has("one blit does not know", sim_stopper(c, &why) ? "yes" : why, "unit names no simulator that blit knows how to stop at a line. These can: ");
}

static void builds() {
    SimDebugBuild b;
    std::string why;
    for (const auto& [tool, want] : std::vector<std::pair<std::string, std::string>>{{"icarus", "iverilog"}, {"verilator", "verilator"}, {"questa", "vlog"}, {"xcelium", "xrun"}, {"vcs", "vcs"}}) {
        check(tool + " built", sim_debug_build(ask(tool, {"a.sv", "tb.sv"}), io(), &b, &why) ? "yes" : why, "yes");
        has(tool + "'s compiler", b.compile, want);
        has(tool + ", its sources with stops", file(b, "a.sv"), tool == "icarus" ? "$blit_at(" : "blit_at(");
        has(tool + ", and the calls' other side", b.compile, "blit_simdbg");
        check(tool + ", its waves", b.waves, "/p/.blit/sim/unit/debug/waves.vcd");
        check(tool + ", the design alone too", b.plain.contains(want) && !b.plain.contains("blit_simdbg.c") ? "yes" : b.plain, "yes");
        check(tool + ", nothing in the project's own", std::to_string(std::ranges::count_if(b.files, [](const auto& f) { return !f.first.starts_with("/p/.blit/"); })), "0");
    }
    // The bench's own dump, where it makes one.
    check("a bench that dumps", sim_debug_build(ask("icarus", {"dumps.sv"}), io(), &b, &why) ? b.waves : why, "/p/mine.vcd");
    // A source its simulator would not have.
    SimDebugAsk less = ask("icarus", {"a.sv", "tb.sv"});
    less.less["/p/a.sv"] = 2;
    check("a source left as it is", sim_debug_build(less, io(), &b, &why) && b.left.size() == 1 ? b.left[0].first : why, "/p/a.sv");
    check("no stop in it", b.design.at("/p/a.sv", 3, &why) < 0 ? "none" : "one", "none");
    check("the other's are there", b.design.at("/p/tb.sv", 5, &why) < 0 ? why : "one", "one");
    check("GHDL", sim_debug_build(ask("ghdl", {"e.vhd"}, "Tb"), io(), &b, &why) ? b.top : why, "tb");
    has("in its debugger", b.run, "--interp -g -i tb");
    has("its waves by another run", b.rerun, "--vcd={file} --stop-time={time}");
    check("GHDL with no VHDL", sim_debug_build(ask("ghdl", {"a.sv"}), io(), &b, &why) ? "yes" : why, "unit has no VHDL source, all that GHDL reads");
    SimDebugAsk x = ask("xsim", {"a.sv", "tb.sv"});
    x.run.test = "smoke";
    check("Vivado's", sim_debug_build(x, io(), &b, &why) ? "yes" : why, "yes");
    has("its console", b.run, "exec xsim blit_snapshot");
    has("its test", b.run, "UVM_TESTNAME=smoke");
    has("its lines kept", b.compile, "-debug typical");
    check("no source written", file(b, "a.sv"), "");
    check("no sources", sim_debug_build(ask("icarus", {}), io(), &b, &why) ? "yes" : why, "unit has no sources");
    // The messages' sources.
    const std::vector<std::string> s = {"/p/a.sv", "/p/tb.sv"};
    const auto blamed = [&](const char* log) {
        std::string o;
        for (const std::string& p : sim_blamed(log, s)) o += p + " ";
        return o;
    };
    check("an error's source", blamed("%Warning-X: /p/tb.sv:3:1: y\n%Error: /p/a.sv:4:7: syntax error\n"), "/p/a.sv ");
    check("none named", blamed("Killed\n"), "");
    check("what of a build is no news", std::string(sim_build_chatter("make: Entering directory 'x'\n") ? "yes" : "no") + (sim_build_chatter("ccache g++ -Os -c -o a.o a.cpp\n") ? "yes" : "no") + (sim_build_chatter("%Warning-X: /p/tb.sv:3:1: y\n") ? "yes" : "no"), "yesyesno");
    check("the C side is there", sim_debug_source().contains("blit_at") ? "yes" : "no", "yes");
}

static void steps() {
    SimDebugBuild b;
    std::string why;
    if (!sim_debug_build(ask("icarus", {"a.sv", "tb.sv"}), io(), &b, &why)) return check("built", why, "");
    const ProbeDesign& d = b.design;
    const auto at = [&](u32 line, const char* scope, u64 time, std::vector<SimPlace> from = {}) {
        SimStop s;
        std::string no;
        s.at = {static_cast<u32>(d.at(line > 100 ? "/p/tb.sv" : "/p/a.sv", line % 100, &no)), scope}, s.time = time, s.from = std::move(from);
        return s;
    };
    int clk = 1;
    const auto level = [&](const std::string&, const std::string& s) { return s == "clk" ? clk : -1; };
    const auto goes = [&](SimGo go, const SimStop& from, const SimStop& to) {
        const SimStep s = sim_step(d, go, from);
        if (!s.why.empty()) return s.why;
        if (!s.every && std::ranges::find(s.sites, to.at.site) == s.sites.end()) return std::string("no stop");
        return std::string(sim_arrived(d, s, to, level) ? "there" : "on");
    };
    const SimStop q = at(5, "tb.u", 5);
    const std::vector<SimPlace> called = {q.at};
    check("over: the next statement", goes(SimGo::kNext, q, at(6, "tb.u", 5)), "there");
    check("over: not into what it calls", goes(SimGo::kNext, q, at(9, "tb.u", 5, called)), "no stop");
    check("over: not another instance's", goes(SimGo::kNext, q, at(6, "tb.v", 5)), "on");
    check("into", goes(SimGo::kIn, q, at(9, "tb.u", 5, called)), "there");
    check("out: to its caller", goes(SimGo::kOut, at(9, "tb.u", 5, called), at(6, "tb.u", 5)), "there");
    check("out: not to another's", goes(SimGo::kOut, at(9, "tb.u", 5, called), at(6, "tb.v", 5)), "on");
    check("over a function's last statement: its caller", goes(SimGo::kNext, at(9, "tb.u", 5, called), at(6, "tb.u", 5)), "there");
    check("out of a process: another's", goes(SimGo::kOut, q, at(105, "tb", 10)), "there");
    check("a clock: its first statement, later", goes(SimGo::kClock, q, at(3, "tb.u", 15)), "there");
    check("not at the same time", goes(SimGo::kClock, q, at(3, "tb.u", 5)), "on");
    check("not another instance's", goes(SimGo::kClock, q, at(3, "tb.v", 15)), "on");
    clk = 0;
    check("nor as the reset wakes it", goes(SimGo::kClock, q, at(3, "tb.u", 15)), "on");
    clk = 1;
    check("a clock from the testbench: any process's there", goes(SimGo::kClock, at(105, "tb", 5), at(3, "tb.u", 15)), "there");
    ProbeOwner o;
    o.edges = {{"rst_ni", false}, {"clk_i", true}};
    check("the clock of a process that names its reset first", sim_clock(o) ? sim_clock(o)->signal : "", "clk_i");
    check("the sites' file", simdbg_sites(d).substr(0, simdbg_sites(d).find('\n')), std::to_string(d.owners.size()) + " " + std::to_string(d.sites.size()) + " 2");
}

static void values() {
    const auto shown = [](const char* v, bool is_signed = false, const char* named = "") { return sim_value_text(v, is_signed, named); };
    check("a bit", shown("b1"), "1");
    check("x", shown("bx"), "x");
    check("a few bits", shown("b0101"), "4'b0101 (5)");
    check("a vector", shown("b00101010"), "8'h2a (42)");
    check("one all x", shown("bxxxxxxxx"), "8'bx");
    check("one in part", shown("b0000xx01"), "8'b0000xx01");
    check("a long one in part", shown(("b" + std::string(32, '0') + "xxxx01x1").c_str()), "40'h00000000xX");
    check("a signed one", shown("b11111101", true), "-3");
    check("64 bits, signed", shown(("b" + std::string(64, '1')).c_str(), true), "-1");
    check("an enumeration's", shown("b01", false, "RUN"), "RUN (1)");
    check("text", shown("shi"), "\"hi\"");
    check("a real", shown("r1.5"), "1.5");
    u64 n = 0;
    check("a number of over 64 bits", sim_value_number("b1" + std::string(64, '0'), &n) ? "yes" : "no", "no");
    check("one with zeros before it", sim_value_number("b" + std::string(80, '0') + "11", &n) && n == 3 ? "yes" : "no", "yes");
    // Times.
    check("ns", sim_time_text(12500, -12), "12.5 ns");
    check("us", sim_time_text(1000, -9), "1 us");
    check("fs", sim_time_text(3, -15), "3 fs");
    check("of a coarse unit", sim_time_text(3, -8), "30 ns");
    check("none", sim_time_text(0, -12), "0 ns");
    check("ps", std::to_string(sim_time_ps(15, -9)) + " " + std::to_string(sim_time_ps(15000000, -15)), "15000 15000");
}

static void answers() {
    // blit's own.
    SimStop s;
    check("a stop's lines", simdbg_stop("time\t15000\t-12", &s) || simdbg_stop("local\tt\tb0011", &s) || simdbg_stop("from\t4\ttb.u", &s) || !simdbg_stop("stop\t7\ttb.u", &s) ? "?" : "all", "all");
    check("a stop", std::to_string(s.time) + " " + std::to_string(s.at.site) + " " + s.at.scope + " " + std::to_string(s.process().site) + " " + (s.locals.empty() ? "" : s.locals[0].value), "15000 7 tb.u 4 b0011");
    SimObject o;
    check("a signal", simdbg_object("S\tq\treg\t8\t7\t0\tb00000011", &o) ? o.name + " " + std::to_string(o.left) + " " + o.value : "?", "q 7 b00000011");
    check("damaged", simdbg_object("S\tq", &o) || simdbg_stop("stop\tx\ty", &s) ? "read" : "not", "not");
    // GHDL's.
    std::string said = "q=1\nstopped at: /p/counter.vhd:26:9: \n        seen := seen + 1;\ndebug> ", out, path;
    u32 line = 0, col = 0;
    check("its prompt", ghdl_prompt(&said) && !said.contains("debug>") ? "yes" : "no", "yes");
    check("where it stopped", ghdl_stopped(said, &out, &path, &line, &col) ? path + " " + std::to_string(line) + " " + std::to_string(col) + " " + out : "?", "/p/counter.vhd 26 9 q=1\n");
    check("where it did not", ghdl_stopped("simulation finished\n", &out, &path, &line, &col) ? "?" : out, "simulation finished\n");
    const auto sig = ghdl_signals("1: /tb/clk [sig] = '1'\n9: /tb/dut/q [out] = \"00000010\"\n");
    check("its signals", sig.size() == 2 ? sig[1].scope + " " + sig[1].name + " " + sig[1].way + " " + sig[1].value + " " + std::to_string(sig[1].index) : "?", "tb.dut q out \"00000010\" 9");
    const auto ps = ghdl_processes("1: /tb  (/p/tb.vhd:15:3)\n2: /tb/dut/count  (/p/counter.vhd:19:3)\n");
    check("its processes", ps.size() == 2 ? ps[1].path + " " + ps[1].file + " " + std::to_string(ps[1].line) : "?", "tb.dut.count /p/counter.vhd 19");
    u64 t = 0;
    check("its time", ghdl_time("now: 15ns\ndelta: 0\nnext time: 20ns\n", &t) ? std::to_string(t) : "?", "15000000");
    std::string v, why;
    check("a value", ghdl_value("r\n\"00000010\"\n", &v, &why) ? v : why, "\"00000010\"");
    const auto locals = ghdl_locals("variable \"seen\": discrete = 0\n");
    check("its locals", locals.size() == 1 ? locals[0].name : "?", "seen");
    // Vivado's.
    check("Vivado's stop", xsim_stopped("q=1\nStopped at time : 15 ns : File \"/p/a b/cnt.sv\" Line 12\n", &path, &line) ? path + " " + std::to_string(line) : "?", "/p/a b/cnt.sv 12");
    check("its end", xsim_stopped("$finish called at time : 90 ns : File \"/p/tb.sv\" Line 31\n", &path, &line) ? "?" : "no stop", "no stop");
    check("its time", xsim_time("12500 ps\n", &t) ? std::to_string(t) : "?", "12500");
    check("its values", xsim_value("0XZ1\n") + " " + xsim_value("RUN\n"), "b0xz1 tRUN");
    check("a process's scope, and an instance's", std::string(xsim_process("Always19_1") ? "yes" : "no") + (xsim_process("u_core2_1") ? "yes" : "no") + (xsim_process("dut") ? "yes" : "no"), "yesnono");
}

int main() {
    which();
    builds();
    steps();
    values();
    answers();
    std::printf(failed ? "%d failed\n" : "all passed\n", failed);
    return failed != 0;
}
