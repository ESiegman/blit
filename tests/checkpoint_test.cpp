// Simulations with checkpoints, nothing started: a design told from its
// testbench, what its variables are, whether a change leaves a checkpoint
// good (checkpointdesign.hpp), the files of a run (simcheckpoint.hpp), and
// two dumps joined and compared (vcdsplice.hpp). "blit_checkpoint_test
// write ..." and the others below do one of these on files, for
// checkpoint_runs.py, which runs the simulators.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include "checkpointdesign.hpp"
#include "simcheckpoint.hpp"
#include "vcdsplice.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void check(const char* what, long long got, long long want) { check(what, std::to_string(got), std::to_string(want)); }
static void has(const char* what, const std::string& text, const std::string& part) {
    if (text.find(part) != std::string::npos) return;
    std::printf("FAIL: %s\n    no \"%s\" in\n%s\n", what, part.c_str(), text.c_str());
    ++failed;
}

static bool read_file(const std::string& path, std::string* text) {
    std::ifstream f(path, std::ios::binary);
    if (!f || std::filesystem::is_directory(path)) return false;
    text->assign(std::istreambuf_iterator<char>(f), {});
    return true;
}
static std::string slurp(const std::string& path) {
    std::string s;
    read_file(path, &s);
    return s;
}

// A project's files.f, simulated by a tool: its design.
static SimConfig config(const std::string& tool, const std::string& options = {}) {
    SimConfig c;
    c.name = "tb", c.tool = tool, c.filelists = {"files.f"};
    if (!options.empty()) c.options = {options};
    return c;
}
static FileList list_of(const std::string& root, const SimConfig& c) {
    return sim_config_list(c, root, {read_file, [](const std::string& p, bool dir) { return dir ? std::filesystem::is_directory(p) : std::filesystem::is_regular_file(p); }, [](const std::string&) { return std::string(); }});
}

static std::string said(const CheckpointChange& c) {
    std::string out = c.any ? c.unsafe.empty() ? "safe\n" : "unsafe: " + c.unsafe + "\n" : "the same\n";
    for (const std::string& s : c.changed) out += "changed " + s + "\n";
    for (const std::string& s : c.added) out += "added " + s + "\n";
    return out;
}

// A design as the tests see it: what sleeps, and each module's variables.
static std::string shown(const CheckpointDesign& d) {
    std::string out = "top " + d.top + "\n";
    for (const CheckpointCut& c : d.cuts) {
        out += "cut " + c.in + "." + c.name + " " + c.module;
        for (const CheckpointPort& p : c.ports) out += std::string(p.input ? " <" : " >") + p.name + ":" + (p.is_signed ? "s" : "") + std::to_string(p.width) + (p.cast.empty() ? "" : "=" + p.cast) + (p.cut ? "" : "-");
        out += "\n";
    }
    if (!d.why.empty()) out += "why " + d.why + "\n";
    for (const std::string& s : d.cautions) out += "caution " + s + "\n";
    for (const auto& [name, m] : d.modules) {
        out += name + (m.live ? " live" : "") + (m.asleep ? " asleep" : "") + (m.opaque ? " opaque" : "") + ":";
        if (m.asleep)
            for (const auto& [n, v] : m.vars) out += " " + n + (v.kind == CheckpointVar::kState ? "*" : v.kind == CheckpointVar::kDerived ? "" : v.latch ? "?latch" : "?") + (v.start.empty() ? "" : "=" + v.start);
        out += "\n";
    }
    return out;
}

// write TOOL ROOT DIR WHEN [OPTION]: a run's folder written ("from=state-3.txt" or times), its sources packed in DIR/sources.txt (from a checkpoint: compared with it).
static int write_run(int argc, char** argv) {
    if (argc < 6) return 2;
    const std::string root = argv[3], dir = argv[4], when = argv[5];
    const SimConfig c = config(argv[2], argc > 6 ? argv[6] : "");
    const FileList list = list_of(root, c);
    const CheckpointSources sources = checkpoint_sources(list, root, read_file);
    const CheckpointDesign d = checkpoint_design(sources, "", checkpoint_defines(c, list));
    CheckpointTimes times;
    std::string why, from;
    if (when.starts_with("from=")) from = when.substr(5);
    else if (!checkpoint_times_read(when, &times, &why)) return std::puts(why.c_str()), 1;
    if (!from.empty()) std::fputs(said(checkpoint_change(checkpoint_design(checkpoint_unpack(slurp(dir + "/sources.txt")), "", checkpoint_defines(c, list)), d, root)).c_str(), stdout);
    else std::filesystem::create_directories(dir), std::ofstream(dir + "/sources.txt", std::ios::binary) << checkpoint_pack(sources);
    if (d.cuts.empty()) std::printf("whole: %s\n", d.why.c_str());
    for (const std::string& s : d.cautions) std::printf("caution: %s\n", s.c_str());
    CheckpointRun r;
    if (!checkpoint_run(c, list, d, root, dir, times, from, &r, &why)) return std::puts(why.c_str()), 1;
    for (const auto& [name, text] : r.files) {
        const std::string path = dir + "/" + name;
        std::filesystem::create_directories(std::filesystem::path(path).parent_path());
        if (std::filesystem::exists(path) && slurp(path) == text) continue;
        std::ofstream(path, std::ios::binary) << text;
    }
    return 0;
}

// ---------------------------------------------------------------- the tests

static CheckpointDesign design_of(const std::vector<std::pair<std::string, std::string>>& files, const std::string& top = "tb", std::map<std::string, std::string, std::less<>> defines = {}) {
    CheckpointSources s;
    for (const auto& [name, text] : files) s.push_back({name.ends_with(".vh") ? CheckpointSource::kIncluded : name.ends_with(".hex") ? CheckpointSource::kData : CheckpointSource::kFile, "/p/" + name, text, {}});
    return checkpoint_design(s, top, std::move(defines));
}

static void preprocessor() {
    std::map<std::string, std::string, std::less<>> d = {{"SIM", "1"}};
    std::vector<VerilogInclude> inc;
    const std::string text = "`ifdef SIM\na\n`define W 8 \\\n + 1\n`else\nb \"`endif\"\n`endif\n`ifndef SIM\nc\n`elsif W\nd // `else\n`else\ne\n`endif\n`include \"x.vh\"\n`undef SIM\n`ifdef SIM\nf\n`endif\n`W g";
    const std::string got = verilog_active(text, &d, &inc);
    check("as long as it was", got.size() == text.size() ? 1 : 0, 1);
    std::string words;
    for (const char c : got)
        if (c != ' ' && c != '\n') words += c;
    check("the arms that are read", words, "ad//`else`Wg");
    check("a macro", d.contains("W") ? d["W"] : "", "8 \\\n + 1");
    check("one gone", d.contains("SIM") ? 1 : 0, 0);
    check("an include", inc.size() == 1 ? inc[0].name : "", "x.vh");
    // Cut off anywhere.
    for (size_t n = 0; n <= text.size(); ++n) (void)verilog_active(std::string_view(text).substr(0, n), &d);
}

static void sources() {
    const std::map<std::string, std::string> disk = {{"/p/a.v", "`include \"d.vh\"\nmodule a; b u(); initial $readmemh(\"m.hex\", x); endmodule"}, {"/p/inc/d.vh", "`include \"e.vh\""}, {"/p/inc/e.vh", "//"}, {"/p/m.hex", "00 11"}, {"/p/lib/b.v", "module b; endmodule"}};
    FileList l;
    l.files = {"/p/a.v"}, l.incdirs = {"/p/inc"}, l.libdirs = {"/p/lib"};
    const CheckpointSources s = checkpoint_sources(l, "/p", [&](const std::string& p, std::string* t) {
        const auto it = disk.find(p);
        return it != disk.end() && (*t = it->second, true);
    });
    std::string all;
    for (const CheckpointSource& x : s) all += std::to_string(x.kind) + x.path + " ";
    check("all that is read", all, "0/p/a.v 0/p/lib/b.v 1/p/inc/d.vh 2/p/m.hex 1/p/inc/e.vh ");
    const CheckpointSources back = checkpoint_unpack(checkpoint_pack(s));
    check("packed and unpacked", checkpoint_pack(back), checkpoint_pack(s));
    check("so many", static_cast<long long>(back.size()), 5);
    check("cut off", static_cast<long long>(checkpoint_unpack(checkpoint_pack(s).substr(0, 60)).size()), 0);
}

static const char kTb[] = "module tb;\n  reg clk = 0, rst = 1; reg [3:0] a; wire [7:0] q;\n  always #5 clk = ~clk;\n  dut u(.clk(clk), .rst(rst), .a(a), .q(q));\n  initial begin $dumpfile(\"x.vcd\"); $dumpvars; #100 $finish; end\nendmodule\n";
static const char kDut[] = "module dut(input clk, input rst, input [3:0] a, output reg [7:0] q);\n  reg [3:0] n = 3;\n  always @(posedge clk) if (rst) q <= 1; else q <= q + a + n;\n  always @(posedge clk) n <= n + 1;\nendmodule\n";

static std::string why_not(const std::string& dut, const std::string& tb = kTb) { return design_of({{"dut.sv", dut}, {"tb.sv", tb}}).why; }
static std::string with(std::string s, const std::string& was, const std::string& now) {
    const size_t i = s.find(was);
    if (i == std::string::npos) std::printf("FAIL: no \"%s\"\n", was.c_str()), ++failed;
    else s.replace(i, was.size(), now);
    return s;
}

// What sleeps, what each variable is, and what cannot be saved.
static void designs(const std::string& folder) {
    check("a design and its testbench", shown(design_of({{"dut.sv", kDut}, {"tb.sv", kTb}}, "")), "top tb\ncut tb.u dut <clk:1 <rst:1 <a:4 >q:8\ndut asleep: a clk n*=011 q*=01 rst\ntb live:\n");
    const auto project = [&](const std::string& name) {
        const std::string root = folder + "/" + name;
        const SimConfig c = config("icarus");
        const FileList list = list_of(root, c);
        return shown(checkpoint_design(checkpoint_sources(list, root, read_file), "", checkpoint_defines(c, list)));
    };
    const std::string link = project("link"), mix = project("mix");
    has("ports by their types, signed ones, an enum's", link, "cut link_tb.u_link link <clk:1 <rst_n:1 <valid:1 <beat:9 <bias:s4 >ready:1 >state:2=state_t >total:16 >level:s12 >packet:1\n");
    has("registers, what they start with, a latch", link, "open?latch packet*=0 pop ready rst_n slow*=0 state*=0 sum*=01011010 sums* ticks*=0110 total*=0");
    has("an instance in the testbench's part, by place, in a generate, not connected", mix, "cut pair.first mix <clk:1 <clk2:1 <rst_n:1 <go:1 <addr:3 <wdata:8 >rdata:8 >wide:100 >neg:s5\ncut pair.second mix <clk:1 <clk2:1 <rst_n:1 <go:1 <addr:3 <wdata:8 >rdata:8 >wide:100- >neg:s5-\n");
    has("a module with macros in it", mix, "mix asleep opaque:");
    // What there is no saving of.
    check("a delay", why_not(with(kDut, "q <= q", "q <= #1 q")), "dut.sv:3 has a delay");
    check("a random number", why_not(with(kDut, "+ n", "+ $random")), "dut.sv:3 uses $random");
    check("a wait", why_not(with(kDut, "n <= n + 1;", "begin wait (a); n <= 1; end")), "dut.sv:4 has a wait");
    check("an event", why_not(with(kDut, "reg [3:0] n = 3;", "reg [3:0] n = 3; event e;")), "dut.sv:2 has an event");
    check("a queue", why_not(with(kDut, "reg [3:0] n = 3;", "reg [3:0] n = 3; logic [7:0] m [$];")), "dut.m has no fixed number of bits");
    check("a call of C", why_not(with(kDut, "reg [3:0] n = 3;", "reg [3:0] n = 3; import \"DPI-C\" function int f();")), "dut.sv:2 calls C");
    check("an earlier cycle", why_not(with(kDut, "+ n", "+ $past(a)")), "dut.sv:3 looks at an earlier cycle with $past");
    check("a module that is not there", why_not(with(kDut, "reg [3:0] n = 3;", "reg [3:0] n = 3; ram r(.clk(clk));")), "ram is not among the sources");
    check("an inout", why_not(with(kDut, "input [3:0] a", "inout [3:0] a")), "tb.sv:4: its port a is an inout");
    check("a testbench that looks inside", why_not(kDut, with(kTb, "#100 $finish;", "wait (u.n == 3) $finish;")), "tb.sv:5 looks at u's inside, which is not there until the design wakes");
    check("an array of instances", why_not(kDut, with(kTb, "dut u(", "dut u[0:0](")), "tb.sv:4: an array of instances");
    check("two in a statement", why_not(kDut, with(kTb, ".q(q));", ".q(q)), v(.clk(clk), .rst(rst), .a(a), .q());")), "tb.sv:4: more than one instance in a statement");
    has("no testbench", design_of({{"dut.sv", kDut}}, "").why, "which module is the testbench cannot be told");
    check("a top that is not there", design_of({{"dut.sv", kDut}}).why, "no module tb in the sources");
    // What is said, and no more.
    const CheckpointDesign prints = design_of({{"dut.sv", kDut}, {"tb.sv", with(kTb, "#100 $finish;", "u.n = 2; #100 $display(\"%d\", u.n); $finish;")}});
    check("one that prints what is inside", prints.cautions.empty() ? "" : prints.cautions[0], "tb.sv:5 prints what is inside the design: before the checkpoint that is not what it was");
    check("it can be saved", static_cast<long long>(prints.cuts.size()), 1);
    const CheckpointDesign asserts = design_of({{"dut.sv", with(kDut, "endmodule", "  assert property (@(posedge clk) a |-> ##1 $past(a));\nendmodule")}, {"tb.sv", kTb}});
    check("an assertion on earlier cycles", asserts.cautions.empty() ? asserts.why : asserts.cautions[0], "dut.sv:5 is an assertion on earlier cycles: it sees none from before the checkpoint");
    // Two of them, one of which can be.
    const CheckpointDesign two = design_of({{"dut.sv", kDut}, {"slow.sv", "module slow(input clk, output reg z); always @(posedge clk) z <= #3 ~z; endmodule"}, {"tb.sv", with(kTb, "initial", "wire z; slow s(.clk(clk), .z(z));\n  initial")}});
    check("the other runs with the testbench", two.cuts.size() == 1 && two.modules.at("slow").live && two.why.empty() ? 1 : 0, 1);
}

// What a change leaves good.
static void changes() {
    const std::string pkg = "package p; localparam W = 4; typedef enum logic [1:0] {A, B, C} st; endpackage\n";
    const std::string dut = with(kDut, "endmodule", "  localparam GO = 1, NO = 0; reg s; always @(posedge clk) case (s) GO: s <= NO; NO: s <= a[0]; endcase\n  reg [7:0] m [0:1]; initial m[0] = 2;\nendmodule\n");
    const auto run = [&](const std::string& now_dut, const std::string& now_tb = kTb, const std::string& now_pkg = "", const std::string& hex = "1") {
        const CheckpointDesign was = design_of({{"p.sv", pkg}, {"dut.sv", dut}, {"tb.sv", kTb}, {"m.hex", "1"}}), now = design_of({{"p.sv", now_pkg.empty() ? pkg : now_pkg}, {"dut.sv", now_dut}, {"tb.sv", now_tb}, {"m.hex", hex}});
        return said(checkpoint_change(was, now, "/p"));
    };
    check("none", run(dut), "the same\n");
    check("a comment, and spaces", run(with(dut, "reg [3:0] n = 3;", "reg  [3:0] n  =  3;  // what it adds")), "the same\n");
    check("logic", run(with(dut, "q + a + n", "q + a - n")), "safe\nchanged dut (dut.sv): q\n");
    check("a condition", run(with(dut, "NO: s <= a[0];", "NO: if (a[1]) s <= a[0];")), "safe\nchanged dut (dut.sv): s\n");
    check("a new register", run(with(dut, "always @(posedge clk) n <= n + 1;", "always @(posedge clk) n <= n + 1; reg [1:0] k; always @(posedge clk) if (rst) k <= 0; else k <= k + 1;")), "safe\nchanged dut (dut.sv): k\nadded dut.k\n");
    check("one with an initial block of its own", run(with(dut, "endmodule", "reg k; initial k = 1; always @(posedge clk) k <= ~k;\nendmodule")), "safe\nchanged dut (dut.sv): k\nadded dut.k\n");
    check("a new module", run(with(dut, "endmodule", "sub i(.clk(clk));\nendmodule\nmodule sub(input clk); reg z; always @(posedge clk) z <= 1; endmodule")), "safe\nchanged dut (dut.sv)\nchanged sub (dut.sv): new\nadded sub.z\n");
    const auto unsafe = [&](const char* what, const std::string& got, const std::string& why) { has(what, got, "unsafe: " + why + "\n"); };
    unsafe("another width", run(with(dut, "reg [3:0] n = 3;", "reg [4:0] n = 3;")), "dut.n is [4:0] now, and was [3:0]");
    unsafe("another reset value", run(with(dut, "if (rst) q <= 1;", "if (rst) q <= 7;")), "dut.q starts with another value now, and what it is at the checkpoint came of the old one");
    unsafe("another declared value", run(with(dut, "n = 3;", "n = 4;")), "dut.n starts with another value now, and what it is at the checkpoint came of the old one");
    unsafe("another initial block", run(with(dut, "m[0] = 2;", "m[0] = 3;")), "an initial block of dut has changed");
    unsafe("one that is gone", run(with(dut, "initial m[0] = 2;", "")), "an initial block of dut is gone");
    unsafe("a state's number", run(with(dut, "GO = 1, NO = 0", "GO = 0, NO = 1")), "the state GO of dut is another number now, so a saved one would mean another state");
    unsafe("an enum's", run(dut, kTb, with(pkg, "{A, B, C}", "{A, C, B}")), "the state B is another number now, so a saved one would mean another state");
    unsafe("the testbench", run(dut, with(kTb, "#100", "#200")), "the testbench has changed: tb (tb.sv)");
    unsafe("the design's ports", run(with(with(dut, "input rst,", "input rst, input extra,"), "q + a + n", "q + a + n + extra")), "the design's ports have changed");
    unsafe("a memory's file", run(dut, kTb, "", "2"), "m.hex, which a memory is filled from, has changed");
    unsafe("a design that can no longer be saved", run(with(dut, "q + a + n", "q + a + n + $random")), "dut.sv:3 uses $random");
    check("a package's constant", run(dut, kTb, with(pkg, "W = 4", "W = 5")), "safe\nchanged W = 5\n");
    // Macros: the testbench's, the design's.
    const auto macro = [&](const std::string& user, const std::string& was, const std::string& now) {
        const std::string d = user == "dut" ? with(kDut, "+ n", "+ `STEP") : kDut, t = user == "tb" ? with(kTb, "#100", "#`STEP") : kTb;
        return said(checkpoint_change(design_of({{"dut.sv", d}, {"tb.sv", t}}, "tb", {{"STEP", was}}), design_of({{"dut.sv", d}, {"tb.sv", t}}, "tb", {{"STEP", now}}), "/p"));
    };
    check("a macro of the design's", macro("dut", "1", "2"), "safe\nchanged `STEP\n");
    unsafe("one the testbench uses", macro("tb", "1", "2"), "the testbench uses `STEP, which has changed");
    // A latch's own logic.
    const std::string latch = with(kDut, "endmodule", "  reg l; always @* if (clk) l = a[0];\nendmodule");
    unsafe("a latch", said(checkpoint_change(design_of({{"dut.sv", latch}, {"tb.sv", kTb}}), design_of({{"dut.sv", with(latch, "l = a[0]", "l = a[1]")}, {"tb.sv", kTb}}), "/p")), "the latch dut.l is made another way now");
}

static void times() {
    CheckpointTimes t;
    std::string why;
    const auto read = [&](const std::string& s) {
        if (!checkpoint_times_read(s, &t, &why)) return "no: " + why;
        std::string out = t.every ? "every " + checkpoint_time_text(t.every) : "";
        for (const u64 x : t.at) out += (out.empty() ? "" : ", ") + checkpoint_time_text(x);
        return out;
    };
    check("every so long", read("every 10us"), "every 10 us");
    check("at times, in their order, each once", read("2.5us, 1 us and 400 1us"), "400 ns, 1 us, 2.5 us");
    check("both", read("Every 1.25 ms, 40us"), "every 1.25 ms, 40 us");
    check("small ones", read("7ps 3fs"), "3 fs, 7 ps");
    check("micro", read("5\xC2\xB5s"), "5 us");
    check("none", read("  "), "no: no time: \"every 10us\", or \"1us 2.5us\"");
    check("not one", read("1us soon"), "no: \"soon\" is not a time: 10us, 2.5 ms, 400 (ns), or \"every\" and a time");
    check("zero", read("0"), "no: \"0\" is not a time: 10us, 2.5 ms, 400 (ns), or \"every\" and a time");
    check("too long", read("99999999999999999999 s").substr(0, 3), "no:");
    check("two", read("every 1us every 2us"), "no: one \"every\" at most");
    check("every what", read("every"), "no: every how long? \"every 10us\"");
    u64 fs = 0;
    check("a checkpoint's", checkpoint_saved_read("time 2800000 -12\na.b 1 1 0\n", &fs) ? checkpoint_time_text(fs) : "", "2.8 us");
    check("not one's", checkpoint_saved_read("a.b 1 1 0\n", &fs) ? 1 : 0, 0);
    const std::vector<CheckpointSaved> all = {{"state-2.txt", 200}, {"state-1.txt", 100}, {"state-3.txt", 300}};
    const auto before = [&](u64 at) { return checkpoint_before(all, at) ? checkpoint_before(all, at)->file : "none"; };
    check("the last before a time", before(250) + " " + before(300) + " " + before(100) + " " + before(1000), "state-2.txt state-2.txt none state-3.txt");
}

static void files() {
    FileList list;
    list.files = {"/p/dut.sv", "/p/tb.sv"};
    CheckpointRun r;
    std::string why;
    SimConfig c = config("verilator");
    c.options = {"--binary", "--trace-fst", "-o", "x", "--threads", "2", "-Wall"};
    const CheckpointDesign d = design_of({{"dut.sv", kDut}, {"tb.sv", kTb}});
    const auto file = [&](const std::string& name) {
        for (const auto& [n, t] : r.files)
            if (n == name) return t;
        return "no file " + name;
    };
    check("Verilator's", checkpoint_run(c, list, d, "/p", "/p/.blit/checkpoints/tb", {{5'000'000}, 1'000'000}, "", &r, &why) ? "" : why, "");
    has("its build", file("build.sh"), "verilator --cc --exe --build --timing -Wno-fatal --top-module tb --Mdir /p/.blit/checkpoints/tb/obj_dir --threads 2 -Wall --trace /p/.blit/checkpoints/tb/blit.vlt /p/.blit/checkpoints/tb/blit_checkpoint_main.cpp -f /p/.blit/checkpoints/tb/files.f\n");
    has("the threads its options say", file("blit_model.h"), "blit_threads = 2;");
    has("the registers shown", file("blit.vlt"), "public_flat_rw -module \"dut\" -var \"n\"\npublic_flat_rw -module \"dut\" -var \"q\"\n");
    check("what the run is told", file("run/plan.txt") + file("run/kinds.txt") + file("run/starts.txt") + file("run/instances.txt"),
          "at 5000000\nevery 1000000\ndut.a derived\ndut.clk derived\ndut.n state\ndut.q state\ndut.rst derived\ndut.n 011\ndut.q 01\ntb.u dut\n");
    check("its sources", file("files.f"), "+incdir+/p\n/p/dut.sv\n/p/.blit/checkpoints/tb/src/tb.sv\n/p/.blit/checkpoints/tb/blit_checkpoint.sv\n");
    has("the run", file("run.sh"), "/p/.blit/checkpoints/tb/obj_dir/Vtb +blit_checkpoints=/p/.blit/checkpoints/tb/run +blit_records\n");
    const std::string tb = file("src/tb.sv");
    has("its waves", tb, "$dumpfile(\"/p/.blit/checkpoints/tb/run/raw.vcd\"); $dumpvars; #100");
    has("an input", tb, "wire [3:0] blit_c2_u = a; wire [3:0] blit_h2_u; wire [3:0] blit_i2_u = blit_z_u ? blit_h2_u : blit_c2_u;");
    has("the instance, and the cut beside it", tb, "dut u(.clk(blit_i0_u), .rst(blit_i1_u), .a(blit_i2_u), .q(blit_o3_u)); blit_checkpoint_cut #(.NI(6), .NO(8)) blit_checkpoint_cut_u (");
    has("an output", tb, "assign q = (blit_z_u ? blit_p3_u : blit_o3_u);");
    check("on the same lines", static_cast<long long>(std::count(tb.begin(), tb.end(), '\n')), 1 + static_cast<long long>(std::count(std::begin(kTb), std::end(kTb), '\n')));
    const std::string before = r.config;
    c = config("icarus");
    check("Icarus's, from a checkpoint", checkpoint_run(c, list, d, "/p", "/p/.blit/checkpoints/tb", {}, "state-3.txt", &r, &why) ? "" : why, "");
    check("which", file("run/plan.txt"), "from state-3.txt\n");
    has("the VPI module built", file("build.sh"), "/p/.blit/checkpoints/tb/blit_checkpoint_vpi.c -o /p/.blit/checkpoints/tb/blit_checkpoint.vpi\niverilog -g2012 -s tb -o /p/.blit/checkpoints/tb/sim.vvp -m /p/.blit/checkpoints/tb/blit_checkpoint.vpi");
    has("asleep", file("run.sh"), "+blit_asleep\n");
    check("another configuration", r.config == before ? 1 : 0, 0);
    // What it is not done for.
    const auto refused = [&](const SimConfig& x, const FileList& l, const std::string& dir = "/p/x") { return checkpoint_run(x, l, d, "/p", dir, {}, "", &r, &why) ? std::string("run") : why; };
    check("another simulator", refused(config("questa"), list), "a simulation with checkpoints runs in Verilator or Icarus, and tb is Questa's");
    c.command = "make sim";
    check("a command of its own", refused(c, list), "tb runs a command of its own: checkpoints need blit's build of the simulation");
    check("a space", refused(config("icarus"), list, "/my p/x"), "a simulator's file list cannot name a folder with a space in it: /my p/x");
    list.files.push_back("/p/x.vhd");
    check("VHDL", refused(config("icarus"), list), "it has VHDL in it, and blit tells a design's state from Verilog alone");
    // A testbench with other waves than $dumpfile's.
    const auto source = [&](const std::string& t) {
        const CheckpointDesign x = design_of({{"dut.sv", kDut}, {"tb.sv", t}});
        return checkpoint_source(x, x.sources[1], "/raw.vcd");
    };
    has("$dumpvars alone", source(with(kTb, "$dumpfile(\"x.vcd\"); ", "if (1) ")), "if (1) begin $dumpfile(\"/raw.vcd\"); $dumpvars; end");
    has("none", source(with(kTb, "$dumpfile(\"x.vcd\"); $dumpvars; ", "")), "initial begin $dumpfile(\"/raw.vcd\"); $dumpvars(0, tb); end endmodule");
    has("one after a generate's if", source(with(kTb, "  dut u(", "  if (1) dut u(")), "if (1) begin wire blit_z_u;");
    const CheckpointDesign e = design_of({{"dut.sv", "module dut(input clk, output p::st s, output signed [2:0] v); reg c; always @(posedge clk) c <= 1; endmodule"},
                                          {"tb.sv", "package p; typedef enum logic [1:0] {A, B} st; endpackage\nmodule tb; reg clk; p::st s; wire [7:0] v; dut u(clk, s, v); initial #5 $finish; endmodule"}});
    has("an enum's output, a signed one", checkpoint_source(e, e.sources[1], "/raw.vcd"), "assign s = p::st'(blit_z_u ? blit_p1_u : blit_o1_u); assign v = $signed(blit_z_u ? blit_p2_u : blit_o2_u);");
}

static void waves() {
    const auto dump = [](const std::string& vars, const std::string& changes) { return "$timescale 1ns $end\n$scope module tb $end\n" + vars + "$upscope $end\n$enddefinitions $end\n" + changes; };
    const std::string base = dump("$var wire 1 ! clk $end\n$var reg 4 # n [3:0] $end\n$var reg 1 % old $end\n", "#0\n$dumpvars\n0!\nb0 #\n1%\n$end\n#5\n1!\nb1 #\n#10\n0!\n#15\n1!\nb10 #\n#20\n0!\n");
    const std::string again = dump("$var wire 1 A clk $end\n$var reg 4 B n [3:0] $end\n$var reg 2 C fresh [1:0] $end\n$var wire 1 D blit_z_u $end\n$scope module blit_checkpoint_cut_u $end\n$var reg 1 E asleep $end\n$upscope $end\n",
                                   "#0\n$dumpoff\nxA\nbx B\nbx C\n$end\n#10\n$dumpon\n0A\nb0001 B\nb11 C\n0D\n0E\n$end\n#15\n1A\nb11 B\n1D\n#20\n0A\n");
    std::string out, why;
    const std::string_view b = base;
    check("joined", vcd_join(&b, again, 10'000'000, &out, &why) ? "" : why, "");
    check("what it is", out, dump("$var wire 1 A clk $end\n$var reg 4 B n [3:0] $end\n$var reg 2 C fresh [1:0] $end\n", "#0\n0A\nb0 B\n#5\n1A\nb1 B\n#10\n0A\nb11 C\n#15\n1A\nb11 B\n#20\n0A\n"));
    const auto compared = [&](const std::string& x, const std::string& y, u64 fs) {
        const VcdCompared c = vcd_compare(x, y, fs);
        if (!c.ok) return c.why;
        if (!c.first) return std::to_string(c.signals) + " the same to " + checkpoint_time_text(c.end);
        return checkpoint_time_text(c.first->fs) + " " + c.first->path + " " + c.first->was + " " + c.first->is + " +" + std::to_string(c.first->others);
    };
    check("where it differs", compared(base, out, 10'000'000), "15 ns tb.n[3:0] 10 11 +0");
    check("from a later time", compared(base, out, 5'000'000), "15 ns tb.n[3:0] 10 11 +0");
    check("with itself", compared(out, out, 0), "3 the same to 20 ns");
    check("one that ends sooner", compared(base, with(base, "#20\n0!\n", ""), 0), "15 ns the end of the run 20 15 +0");
    check("not waves", compared("", out, 0), "there are no waves to compare");
    check("without blit's own", vcd_join(nullptr, again, 0, &out, &why) && out.find("blit_") == std::string::npos && out.find("$dump") == std::string::npos ? 1 : 0, 1);
    check("no waves", vcd_join(&b, "", 0, &out, &why) ? "" : why, "the run wrote no waves blit can read");
    for (size_t n = 0; n < again.size(); ++n) (void)vcd_join(&b, std::string_view(again).substr(0, n), 10'000'000, &out, &why);  // (cut off anywhere)
}

static void page() {
    CheckpointPage p;
    CheckpointRestored r;
    check("a restart's", checkpoint_restored_read("time 2800 -9\ngone tb.u.old\nnew tb.u.many 5 1 starts 11\nnew tb.u.m 8 4 holds ff/ff\nback 17\n", &r) ? 1 : 0, 1);
    p.name = "tb", p.simulator = "Icarus Verilog", p.restored = r, p.saved = {{"state-1.txt", 2'800'000'000}, {"state-2.txt", 3'000'000'000}};
    p.change.changed = {"dut (dut.sv): many"};
    p.cautions = {"mind"};
    p.check = "the same";
    const std::string t = checkpoint_markdown(p);
    has("what it did", t, "Run in Icarus Verilog again from the checkpoint at **2.8 us**: 17 registers put back, 2 new, 1 gone.");
    has("the check", t, "**Checked against a full run:** the same\n");
    has("new state", t, "| `tb.u.many` | 5 | 0x11 | its reset or declared value |\n| `tb.u.m` | 8 x 4 | not known (x) | as the simulation started |\n");
    has("gone", t, "## State that is gone\n\n- `tb.u.old`\n");
    has("changed", t, "- dut (dut.sv): many\n");
    has("the checkpoints", t, "| 1 | 2.8 us (this run's) |\n| 2 | 3 us |\n");
    p.restored.reset(), p.whole = "the testbench has changed";
    has("a whole run", checkpoint_markdown(p), "Run in Icarus Verilog from the start: the testbench has changed.\n");
    check("not a restart's", checkpoint_restored_read("", &r) ? 1 : 0, 0);
}

int main(int argc, char** argv) {
    const std::string how = argc > 1 ? argv[1] : "";
    if (how == "write") return write_run(argc, argv);
    if (how == "design") {  // design TOOL ROOT: what is told from what, and why
        const SimConfig c = config(argv[2]);
        const FileList list = list_of(argv[3], c);
        std::fputs(shown(checkpoint_design(checkpoint_sources(list, argv[3], read_file), "", checkpoint_defines(c, list))).c_str(), stdout);
        return 0;
    }
    if (how == "join") {  // join BASE|- AGAIN FS OUT
        const std::string base = slurp(argv[2]), again = slurp(argv[3]);
        const std::string_view b = base;
        std::string out, why;
        if (!vcd_join(std::strcmp(argv[2], "-") == 0 ? nullptr : &b, again, std::strtoull(argv[4], nullptr, 10), &out, &why)) return std::puts(why.c_str()), 1;
        std::ofstream(argv[5], std::ios::binary) << out;
        return 0;
    }
    if (how == "compare") {  // compare A B FS
        const VcdCompared c = vcd_compare(slurp(argv[2]), slurp(argv[3]), std::strtoull(argv[4], nullptr, 10));
        if (!c.ok) return std::puts(c.why.c_str()), 2;
        if (!c.first) return std::printf("the same: %zu signals to %s\n", c.signals, checkpoint_time_text(c.end).c_str()), 0;
        std::printf("at %s %s is %s, was %s (and %zu more)\n", checkpoint_time_text(c.first->fs).c_str(), c.first->path.c_str(), c.first->is.c_str(), c.first->was.c_str(), c.first->others);
        return 1;
    }
    preprocessor();
    sources();
    designs(how.empty() ? "tests/checkpoint" : how);
    changes();
    times();
    files();
    waves();
    page();
    std::printf(failed ? "%d failed\n" : "all passed\n", failed);
    return failed != 0;
}
