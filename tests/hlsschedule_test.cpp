// HLS schedules (hlsschedule.hpp): Vitis HLS's and Bambu's reports read
// into the one model (operations over cycles, their C++ lines, loops), what
// holds each operation and each loop back, lines worked out from a source,
// and the page drawn. The reports are in tests/hls/schedule (its README:
// written by hand, after what each tool writes).
#include <algorithm>
#include <array>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#include "diagram.hpp"
#include "diagrampage.hpp"
#include "diagramtab.hpp"
#include "hlsschedule.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static HlsFile file(const std::string& path) {
    std::ifstream in(path);
    std::stringstream ss;
    ss << in.rdbuf();
    return {path, ss.str()};
}

static const HlsOp* op(const HlsFunction& f, const std::string& name) {
    for (const HlsOp& o : f.ops)
        if (o.name == name) return &o;
    return nullptr;
}

// "x_load 1-2 fir.cpp:8 in MAC: starts with the pass"
static std::string said(const HlsFunction& f, const std::string& name) {
    const HlsOp* const o = op(f, name);
    if (!o) return "no " + name;
    return std::to_string(o->first + 1) + "-" + std::to_string(o->last + 1) + " " + (o->about ? "~" : "") + o->file.substr(o->file.rfind('/') + 1) + ":" + std::to_string(o->line) + (o->loop == kHlsNone ? "" : " in " + f.loops[o->loop].name) + ": " + o->why;
}

static std::string loop_said(const HlsLoop& l) {
    std::string s = l.name + " " + std::to_string(l.first + 1) + "-" + std::to_string(l.last + 1) + (l.pipelined ? " II " + std::to_string(l.ii) + "/" + std::to_string(l.target) : " not pipelined") + " x" + l.trip + " line " + std::to_string(l.line);
    for (const HlsLimit& w : l.limits) s += std::string("\n") + (w.said ? "said: " : "seen: ") + w.text;
    return s;
}


static std::string all_said(const HlsFunction& f) {
    std::string s = f.name + ", " + std::to_string(f.cycles) + " cycles\n";
    for (const HlsOp& o : f.ops) s += o.name + " " + said(f, o.name) + "\n";
    for (const HlsLoop& l : f.loops) s += "loop " + loop_said(l) + (l.parent == kHlsNone ? "" : "\nin " + f.loops[l.parent].name) + "\n";
    return s;
}

static std::string joined(const std::vector<std::string>& v) {
    std::string s;
    for (const std::string& l : v) s += l + "\n";
    return s;
}

static HlsSchedule read(const HlsScheduleTool& t, const std::vector<HlsFile>& files, const std::vector<HlsFile>& sources = {}) {
    HlsSchedule s;
    std::string why;
    if (!t.read(files, sources, &s, &why)) s.notes = {"not read: " + why};
    return s;
}

static void vitis(const std::string& dir, HlsSchedule* out) {
    const HlsScheduleTool& tool = hls_schedule_tools()[0];
    const std::string db = dir + "/vitis/hls/hls/.autopilot/db/";
    const HlsFile log = file(dir + "/vitis/hls/hls/hls.log");
    const std::vector<HlsFile> reports = {file(db + "fir.verbose.sched.rpt"), file(db + "fir_Pipeline_MAC.verbose.sched.rpt")};
    check("its log known", tool.is_more(log) && !tool.is_more({"x.log", "make: done\n"}) ? "yes" : "no", "yes");
    HlsSchedule s = read(tool, {reports[0], reports[1], log});
    check("the tool", s.tool + joined(s.notes), "Vitis HLS 2026.2");
    if (s.functions.size() != 2) return check("functions", std::to_string(s.functions.size()), "2");
    char clock[40];
    std::snprintf(clock, sizeof clock, "%.2f %.2f", s.functions[1].clock, s.functions[1].usable);
    check("the clock, and what of it is for operations", clock, "5.00 3.65");
    check("the function: its loop short of a port, chained operations", all_said(s.functions[0]),
          "fir, 6 cycles\n"
          "fir_Pipeline_MAC 1-2 fir.cpp:6: starts with the function\n"
          "br_ln11 2-2 fir.cpp:11: comes after the call fir_Pipeline_MAC\n"
          "icmp_ln11 3-3 fir.cpp:11 in SMOOTH: starts with the pass\n"
          "add_ln11 3-3 fir.cpp:11 in SMOOTH: starts with the pass\n"
          "add_ln13 3-3 fir.cpp:13 in SMOOTH: starts with the pass\n"
          "h_load 3-4 fir.cpp:13 in SMOOTH: waits for add_ln11, ready 0.61 ns into the cycle\n"
          "h_load_1 4-5 fir.cpp:13 in SMOOTH: h's one port is taken by h_load\n"
          "add_ln13_1 5-5 fir.cpp:13 in SMOOTH: waits for h_load_1, ready 1.24 ns into the cycle\n"
          "store_ln13 5-5 fir.cpp:13 in SMOOTH: waits for add_ln13_1, ready 2.12 ns into the cycle\n"
          "write_ln15 6-6 fir.cpp:15: comes after the loop SMOOTH\n"
          "loop SMOOTH 3-5 II 3/1 x62 line 11\n"
          "said: h has too few ports for the loads of one pass (Vitis HLS)\n");
    check("a pipeline of its own: a value of the pass before", all_said(s.functions[1]),
          "fir_Pipeline_MAC, 9 cycles\n"
          "store_ln4 1-1 fir.cpp:4: starts with the function\n"
          "store_ln6 1-1 fir.cpp:6: starts with the function\n"
          "icmp_ln6 1-1 fir.cpp:6 in MAC: starts with the pass\n"
          "add_ln6 1-1 fir.cpp:6 in MAC: starts with the pass\n"
          "x_load 1-2 fir.cpp:8 in MAC: starts with the pass\n"
          "c_load 1-2 fir.cpp:8 in MAC: starts with the pass\n"
          "store_ln6 1-1 fir.cpp:6: starts with the function\n"
          "mul 3-5 fir.cpp:8 in MAC: starts the cycle after x_load is ready\n"
          "add 6-9 fir.cpp:8 in MAC: mul ends 2.32 ns into its cycle: 2.34 ns more is past the 3.65 ns there is\n"
          "store_ln8 9-9 fir.cpp:8 in MAC: waits for add, ready 2.34 ns into the cycle\n"
          "loop MAC 1-9 II 4/1 x128 line 6\n"
          "said: acc_load must wait for store_ln8 of the pass before, through acc (Vitis HLS)\n"
          "seen: add (cycle 6) needs store_ln8 from the pass before (cycle 9): 4 cycles apart\n");
    const HlsSchedule quiet = read(tool, reports);
    check("without its log: said, and the schedule alone tells why", joined(quiet.notes) + (quiet.functions.size() == 2 ? loop_said(quiet.functions[0].loops[0]) + "\n" + loop_said(quiet.functions[1].loops[0]) : "?"),
          "The run's log was not found: what Vitis HLS said of the loops that missed their interval is not here.\n"
          "SMOOTH 3-5 II 3/1 x62 line 11\n"
          "seen: h is used 3 times a pass through one port\n"
          "MAC 1-9 II 4/1 x128 line 6\n"
          "seen: add (cycle 6) needs store_ln8 from the pass before (cycle 9): 4 cycles apart");
    check("no report", joined(read(tool, {log}).notes), "not read: no schedule in Vitis HLS's reports (.verbose.sched.rpt)\n");
    for (size_t k = 0; k < reports[1].text.size(); k += 97) (void)read(tool, {{reports[1].path, reports[1].text.substr(0, k)}, log});  // (cut anywhere)
    *out = std::move(s);
}

// What Vitis HLS 2026.2 wrote for a real design (vitis2026).
static void vitis_real(const std::string& dir) {
    const HlsScheduleTool& tool = hls_schedule_tools()[0];
    const std::string run = dir + "/vitis2026/hls/", db = run + "hls/.autopilot/db/";
    const HlsSchedule s = read(tool, {file(db + "dsp.verbose.sched.rpt"), file(db + "dsp_Pipeline_count.verbose.sched.rpt"), file(run + "logs/hls_compile.log")});
    if (s.functions.size() != 2) return check("2026.2: functions", std::to_string(s.functions.size()) + joined(s.notes), "2");
    check("2026.2: each call once, over its cycles, by what it runs", s.functions[0].latency + "\n" + all_said(s.functions[0]),
          "4866\ndsp, 2 cycles\n"
          "dsp_Outline_samples 1-2 :0: starts with the function\n"
          "dsp_Pipeline_count 1-2 :0: starts with the function\n");
    check("2026.2: a loop short of its memory's ports", s.functions[1].latency + "\n" + all_said(s.functions[1]),
          "130\n"
          "dsp_Pipeline_count, 3 cycles\n"
          "store_ln29 1-1 fir.cpp:29: starts with the function\n"
          "store_ln0 1-1 :0: starts with the function\n"
          "store_ln0 1-1 :0: starts with the function\n"
          "icmp_ln29 1-1 fir.cpp:29 in count: starts with the pass\n"
          "add_ln29 1-1 fir.cpp:29 in count: starts with the pass\n"
          "levels_load 1-2 fir.cpp:31 in count: starts with the pass\n"
          "store_ln29 1-1 fir.cpp:29: starts with the function\n"
          "ret_ln0 1-1 :0 in count: starts with the pass\n"
          "bins_r_load 2-3 fir.cpp:31 in count: waits for levels_load, ready 0.00 ns into the cycle\n"
          "addr_cmp 2-2 fir.cpp:31 in count: waits for levels_load, ready 0.00 ns into the cycle\n"
          "sub_ln31_1 2-2 fir.cpp:31 in count: waits for levels_load, ready 0.00 ns into the cycle\n"
          "bins_r_load_1 2-3 fir.cpp:31 in count: waits for sub_ln31_1, ready 2.11 ns into the cycle\n"
          "addr_cmp4 2-2 fir.cpp:31 in count: waits for sub_ln31_1, ready 2.11 ns into the cycle\n"
          "store_ln31 2-2 fir.cpp:31 in count: waits for levels_load, ready 0.00 ns into the cycle\n"
          "reuse_select 3-3 fir.cpp:31 in count: waits for bins_r_load, ready 0.00 ns into the cycle\n"
          "reuse_select5 3-3 fir.cpp:31 in count: waits for bins_r_load_1, ready 0.00 ns into the cycle\n"
          "add_ln31 3-3 fir.cpp:31 in count: waits for reuse_select5, ready 0.79 ns into the cycle\n"
          "store_ln31 2-2 fir.cpp:31 in count: waits for levels_load, ready 0.00 ns into the cycle\n"
          "store_ln31 2-2 fir.cpp:31 in count: waits for levels_load, ready 0.00 ns into the cycle\n"
          "loop count 1-3 II 2/1 x64 line 29\n"
          "said: bins_r is used 3 times in one pass, more than its ports allow (Vitis HLS)\n");
}

// Two loops, one in the other, not pipelined; a memory of two ports read three times.
static void nested() {
    const std::string head = "== Vitis HLS Report for 'sum2'\n* Version:        2026.1 (Build 1)\n    |ap_clk  |  10.00 ns|  6.0 ns|     2.70 ns|\n    * Loop: \n"
                             "        |          | Latency |   |   |   | | |\n        |- ROWS    |   40|   40|  10|  -|  -|  4|  no|\n        | + COLS   |    8|    8|   2|  -|  -|  4|  no|\n"
                             "* FSM state transitions: \n1 --> 2 \n2 --> 3 5 \n3 --> 4 2 \n4 --> 3 \n5 --> \n* FSM state operations: \nState 1\n";
    const auto op = [](int state, int id, const std::string& stage, const std::string& text, int line, const std::string& kind, const std::string& name, const std::string& ns, const std::string& more = "") {
        return "ST_" + std::to_string(state) + " : Operation " + std::to_string(id) + " [" + stage + "] (" + ns + "ns)   --->   \"" + text + "\" [m.cpp:" + std::to_string(line) + "]   --->   Operation " + std::to_string(id) + " '" + kind + "' '" + name + "' <Predicate = true> <Delay = " + ns + ">" + more + "\n";
    };
    const std::string ram = " <CoreInst = \"RAM\">   --->   Core 1 'RAM' <Latency = 1> <Ports = 2>";
    std::string text = head + op(1, 1, "1/1", "%n = add i32 %a, i32 1", 2, "add", "n", "1.00") + op(2, 2, "1/1", "%i = phi i3 0, void %entry, i3 %i_1, void %inc", 3, "phi", "i", "0.00") + op(2, 3, "1/1", "%i_1 = add i3 %i, i3 1", 3, "add", "i_1", "0.60") +
                       op(3, 4, "1/1", "%j = phi i3 0, void %rows, i3 %j_1, void %cols", 4, "phi", "j", "0.00") + op(3, 5, "1/1", "%j_1 = add i3 %j, i3 1", 4, "add", "j_1", "0.60");
    for (int k = 0; k < 3; ++k) {
        const std::string n = std::to_string(k), id = std::to_string(10 + k);
        text += op(3, 20 + k, "1/1", "%m_addr_" + n + " = getelementptr i32 %m, i64 0, i64 " + n, 5, "getelementptr", "m_addr_" + n, "0.00");
        text += op(k < 2 ? 3 : 4, 10 + k, "1/1", "%m_load_" + n + " = load i4 %m_addr_" + n, 5, "load", "m_load_" + n, "1.20", ram);
    }
    text += op(4, 30, "1/1", "%late = xor i32 %n, i32 7", 6, "xor", "late", "0.40") + op(5, 31, "1/1", "%ret_ln9 = ret i32 %n", 9, "ret", "ret_ln9", "0.10");
    const HlsSchedule s = read(hls_schedule_tools()[0], {{"a/sum2.verbose.sched.rpt", text}});
    check("a loop in a loop, a memory's two ports, and nothing that holds an operation", s.functions.empty() ? "none" : all_said(s.functions[0]),
          "sum2, 5 cycles\n"
          "n 1-1 m.cpp:2: starts with the function\n"
          "i_1 2-2 m.cpp:3 in ROWS: starts with the pass\n"
          "j_1 3-3 m.cpp:4 in COLS: starts with the pass\n"
          "m_load_0 3-3 m.cpp:5 in COLS: starts with the pass\n"
          "m_load_1 3-3 m.cpp:5 in COLS: starts with the pass\n"
          "m_load_2 4-4 m.cpp:5 in COLS: m's 2 ports are taken by m_load_0 and m_load_1\n"
          "late 4-4 m.cpp:6 in COLS: nothing in the report holds it here: what it needs is ready from cycle 3\n"
          "ret_ln9 5-5 m.cpp:9: comes after the loop ROWS\n"
          "loop ROWS 2-4 not pipelined x4 line 3\n"
          "seen: not pipelined: a pass starts when the one before it is over, 3 cycles on\n"
          "loop COLS 3-4 not pipelined x4 line 4\n"
          "seen: not pipelined: a pass starts when the one before it is over, 2 cycles on\n"
          "in ROWS\n");
}

static void bambu(const std::string& dir, HlsSchedule* out) {
    const HlsScheduleTool& tool = hls_schedule_tools()[1];
    const std::string dot = dir + "/bambu/HLS_output/dot/dot/";
    const HlsFile graph = file(dot + "HLS_scheduling.dot"), fsm = file(dot + "fsm.dot"), log = file(dir + "/bambu/bambu.log"), code = file(dir + "/bambu/dot.c");
    check("its output known", tool.is_more(log) && !tool.is_more({"x.log", "make: done\n"}) ? "yes" : "no", "yes");
    HlsSchedule s = read(tool, {graph, fsm, log}, {code});
    check("lines it was not told are said so", s.tool + "\n" + joined(s.notes),
          "Bambu\n"
          "Bambu's graphs name no line of the source: the lines here (~) were worked out from it, and may be a line beside the right one.\n");
    check("Bambu's schedule in the same form", s.functions.empty() ? "none" : all_said(s.functions[0]),
          "dot, 6 cycles\n"
          "gt _33601 1-1 ~dot.c:3: starts with the function\n"
          "load _33613 2-3 ~dot.c:4 in at line 3: starts with the pass\n"
          "load _33615 3-4 ~dot.c:4 in at line 3: shares its unit (MEMORY_CTRL_1-1) with load _33613\n"
          "mul _33616 4-4 ~dot.c:4 in at line 3: waits for load _33615, ready 2.30 ns into the cycle\n"
          "sum_33617 5-5 ~dot.c:4 in at line 3: mul _33616 ends 8.60 ns into its cycle: 1.90 ns more is past the 10.00 ns there is\n"
          "i_33618 2-2 ~dot.c:3 in at line 3: starts with the pass\n"
          "ne _33619 2-2 ~dot.c:3 in at line 3: waits for i_33618, ready 1.90 ns into the cycle\n"
          "loop at line 3 2-5 II 2/1 x line 3\n"
          "said: MEMORY_CTRL_1-1 is needed 2 times a pass, and there is one\n");
    // A debug build's dump: the lines as Bambu has them.
    std::string raw;
    for (const auto& [n, bb, line] : {std::array<int, 3>{33601, 2, 3}, {33613, 3, 4}, {33615, 3, 4}, {33616, 3, 4}, {33617, 3, 4}, {33618, 3, 3}, {33619, 3, 3}, {33631, 4, 6}})
        raw += "@" + std::to_string(n) + " assign_stmt bb_index: " + std::to_string(bb) + " loc_info: \"dot.c\":" + std::to_string(line) + ":7\n";
    const HlsFile dump{dir + "/after.raw", raw};
    const HlsSchedule exact = read(tool, {graph, fsm, log, dump}, {code});
    check("a debug build's lines", (exact.functions.empty() ? "none" : said(exact.functions[0], "mul _33616") + "\n" + loop_said(exact.functions[0].loops[0]) + "\n") + joined(exact.notes),
          "4-4 dot.c:4 in at line 3: waits for load _33615, ready 2.30 ns into the cycle\n"
          "at line 3 2-5 II 2/1 x line 3\n"
          "said: MEMORY_CTRL_1-1 is needed 2 times a pass, and there is one\n");
    raw.replace(raw.find("bb_index: 3"), 11, "bb_index: 9");
    const HlsSchedule other = read(tool, {graph, fsm, log, {dump.path, raw}}, {code});
    check("another build's dump is not taken", other.functions.empty() ? "none" : said(other.functions[0], "mul _33616").substr(0, 12), "4-4 ~dot.c:4");
    const HlsSchedule bare = read(tool, {graph, fsm});
    check("no log, no source: all that is missing said", joined(bare.notes) + (bare.functions.empty() ? "none" : said(bare.functions[0], "load _33615") + "\n" + loop_said(bare.functions[0].loops[0])),
          "What the run printed was not found (a .log file with bambu -v4's output): what it said of each loop's interval is not here.\n"
          "Bambu's graphs name no line of the source: the lines here (~) were worked out from it, and may be a line beside the right one.\n"
          "The source of some functions was not found in the project.\n"
          "3-4 :0 in of BB3: nothing in the report holds it here: what it needs is ready from cycle 2\n"
          "of BB3 2-5 II 2/1 x line 0\n"
          "seen: the report does not say what keeps its passes 2 cycles apart");
    check("no state machine", joined(read(tool, {graph}).notes), "not read: no schedule in Bambu's graphs (HLS_scheduling.dot and its state machine's): run it with --print-dot\n");
    for (size_t k = 0; k < graph.text.size(); k += 97) (void)read(tool, {{graph.path, graph.text.substr(0, k)}, fsm, log}, {code});
    for (size_t k = 0; k < fsm.text.size(); k += 97) (void)read(tool, {graph, {fsm.path, fsm.text.substr(0, k)}, log}, {code});
    *out = std::move(s);
}

// Lines from a source: loops matched by how they are nested, comments and strings not read.
static void guess() {
    HlsFunction f;
    f.name = "blur";
    const auto op = [&](const char* name, const char* kind, u32 block) {
        HlsOp o;
        o.name = name, o.kind = kind, o.block = block;
        f.ops.push_back(o);
    };
    op("a", "mult", 0), op("b", "load", 2), op("c", "mult", 2), op("d", "store", 3), op("e", "load", 4);
    f.ways = {{0, 1}, {1, 2}, {2, 2}, {2, 3}, {3, 1}, {3, 4}, {4, 4}};
    for (const std::vector<u32>& b : hls_block_loops(f.ways)) f.loops.push_back({}), f.loops.back().blocks = b;
    const HlsFile code{"blur.cpp", "// for (x) blur(int *p) { p * 2 }\nvoid blur(int* p, int n) {\n    int k = n * 3;\n    for (int i = 0; i < n; ++i) {\n        int s = 0;\n        for (int j = 0; j < 3; ++j)\n            s += p[i + j] * k;  /* for */\n        p[i] = s;\n    }\n    do {\n        k += p[k];\n    } while (k < n);\n}\n"};
    std::string got = hls_guess_lines(&f, {{"a.cpp", "int main() { blur(q, 3); for (;;) {} }\n"}, code}) ? "" : "not found\n";
    for (const HlsOp& o : f.ops) got += o.name + " " + (o.about ? "~" : "") + o.file + ":" + std::to_string(o.line) + "\n";
    for (const HlsLoop& l : f.loops) got += l.name + " " + std::to_string(l.line) + "\n";
    check("lines worked out", got,
          "a ~blur.cpp:3\n"
          "b ~blur.cpp:7\n"
          "c ~blur.cpp:7\n"
          "d ~blur.cpp:8\n"
          "e ~blur.cpp:11\n"
          "at line 4 4\n"
          "at line 6 6\n"
          "at line 10 10\n");
    HlsFunction none;
    none.name = "other";
    check("a function in no source", hls_guess_lines(&none, {code}) ? "found" : "not found", "not found");
}

// The page: its diagrams' text, what is chosen, a call gone into, and all of it drawn.
static void page(const HlsSchedule& vitis, const HlsSchedule& bambu, const std::string& fir) {
    const DiagramPage p = hls_schedule_page(vitis, fir, 13);
    std::string got = p.title + "\n" + p.heading + "\n";
    for (const DiagramPart& d : p.diagrams) got += "== " + d.name + " (up " + std::to_string(d.up) + "): " + d.about + "\n" + d.source;
    check("a diagram a function", got,
          "HLS schedule: fir\n"
          "fir  ·  Vitis HLS 2026.2\n"
          "== fir (up -1): 6 cycles · clock 5.00 ns, 3.65 ns of it for operations · 12 operations that take no time are left out\n"
          "hlsschedule\n"
          "cycles\t0\t6\n"
          "op\to0\t0\t0\t1\t0.00\t1.00\tc\t0\tfir_Pipeline_MAC\tfir.cpp:6\tstarts with the function\t\n"
          "op\to1\t0\t1\t1\t0.00\t0.08\to\t0\tbr_ln11\tfir.cpp:11\tcomes after the call fir_Pipeline_MAC\t\n"
          "loop\tl0\t0\t2\t4\t3\t1\tSMOOTH\tfir.cpp:11\tII 3 (1 wanted) · 3 cycles a pass · 62 passes · 186 cycles in all\n"
          "limit\t0\t1\th has too few ports for the loads of one pass (Vitis HLS)\n"
          "op\to2\t1\t2\t2\t0.00\t0.12\to\t0\ticmp_ln11\tfir.cpp:11\tstarts with the pass\to3~\n"
          "op\to3\t1\t2\t2\t0.00\t0.12\to\t0\tadd_ln11\tfir.cpp:11\tstarts with the pass\to3~\n"
          "op\to4\t1\t2\t2\t0.00\t0.12\to\t0\tadd_ln13\tfir.cpp:13\tstarts with the pass\to3~\n"
          "op\to5\t1\t2\t3\t0.12\t0.25\tr\t0\th_load\tfir.cpp:13\twaits for add_ln11, ready 0.61 ns into the cycle\to3\n"
          "op\to6\t1\t3\t4\t0.00\t0.25\tr\t1\th_load_1\tfir.cpp:13\th's one port is taken by h_load\to4\n"
          "op\to7\t1\t4\t4\t0.25\t0.42\to\t0\tadd_ln13_1\tfir.cpp:13\twaits for h_load_1, ready 1.24 ns into the cycle\to6,o5\n"
          "op\to8\t1\t4\t4\t0.42\t0.67\tw\t0\tstore_ln13\tfir.cpp:13\twaits for add_ln13_1, ready 2.12 ns into the cycle\to7,o3~\n"
          "op\to9\t0\t5\t5\t0.00\t0.20\tw\t0\twrite_ln15\tfir.cpp:15\tcomes after the loop SMOOTH\t\n"
          "== fir_Pipeline_MAC (up 0): 9 cycles · clock 5.00 ns, 3.65 ns of it for operations · 14 operations that take no time are left out\n"
          "hlsschedule\n"
          "cycles\t0\t9\n"
          "op\to0\t0\t0\t0\t0.00\t0.08\tw\t0\tstore_ln4\tfir.cpp:4\tstarts with the function\t\n"
          "op\to1\t0\t0\t0\t0.00\t0.08\tw\t0\tstore_ln6\tfir.cpp:6\tstarts with the function\t\n"
          "loop\tl0\t0\t0\t8\t4\t1\tMAC\tfir.cpp:6\tII 4 (1 wanted) · 9 cycles a pass · 128 passes · 516 cycles in all\n"
          "limit\t0\t1\tacc_load must wait for store_ln8 of the pass before, through acc (Vitis HLS)\n"
          "limit\t0\t1\tadd (cycle 6) needs store_ln8 from the pass before (cycle 9): 4 cycles apart\n"
          "op\to2\t1\t0\t0\t0.00\t0.12\to\t0\ticmp_ln6\tfir.cpp:6\tstarts with the pass\to6~\n"
          "op\to3\t1\t0\t0\t0.00\t0.14\to\t0\tadd_ln6\tfir.cpp:6\tstarts with the pass\to6~\n"
          "op\to4\t1\t0\t1\t0.00\t0.25\tr\t0\tx_load\tfir.cpp:8\tstarts with the pass\to6~\n"
          "op\to5\t1\t0\t1\t0.00\t0.25\tr\t0\tc_load\tfir.cpp:8\tstarts with the pass\to6~\n"
          "op\to6\t1\t0\t0\t0.14\t0.22\tw\t0\tstore_ln6\tfir.cpp:6\twaits for add_ln6, ready 0.70 ns into the cycle\to3\n"
          "op\to7\t1\t2\t4\t0.00\t0.46\to\t0\tmul\tfir.cpp:8\tstarts the cycle after x_load is ready\to4,o5\n"
          "op\to8\t1\t5\t8\t0.00\t0.47\to\t1\tadd\tfir.cpp:8\tmul ends 2.32 ns into its cycle: 2.34 ns more is past the 3.65 ns there is\to9~,o7\n"
          "op\to9\t1\t8\t8\t0.47\t0.54\tw\t0\tstore_ln8\tfir.cpp:8\twaits for add, ready 2.34 ns into the cycle\to8\n");
    check("the line it was opened from", p.chosen < 0 ? "none" : p.nodes[static_cast<size_t>(p.chosen)].about,
          "add_ln13 (add) · cycle 3 · starts with the pass · %add_ln13 = add i6 %i_2, i6 2");
    const auto call = std::ranges::find_if(p.nodes, [](const DiagramNode& n) { return n.about.starts_with("fir_Pipeline_MAC (call)"); });
    check("a call goes into what it calls", call == p.nodes.end() ? "none" : std::to_string(call->into) + " " + call->file.substr(call->file.rfind('/') + 1) + ":" + std::to_string(call->line), "1 fir.cpp:6");
    check("its table", p.details.substr(0, p.details.find("| Operation")),
          "## fir\n"
          "\n"
          "| Loop | Cycles of a pass | II | Wanted | Passes | What keeps them apart |\n"
          "|---|---|---|---|---|---|\n"
          "| [SMOOTH](src/fir.cpp#L11) | 3 | 3 | 1 | 62 | h has too few ports for the loads of one pass (Vitis HLS) |\n"
          "\n");
    check("no line, nothing chosen", std::to_string(hls_schedule_page(vitis, "", 0).chosen), "-1");
    const DiagramPage of_loop = hls_schedule_page(vitis, fir, 7);
    check("a line with no operation, nothing chosen", std::to_string(of_loop.chosen), "-1");

    DiagramFont font;  // (none opened: measured as a monospace font)
    DiagramStyle st;
    st.font = &font;
    const DiagramPage q = hls_schedule_page(bambu, "", 0);
    for (const DiagramPage* one : {&p, &q})
        for (size_t part = 0; part < one->diagrams.size(); ++part) {
            size_t nodes = 0;
            for (size_t k = 0; k < one->nodes.size(); ++k) nodes += one->nodes[k].diagram == part;
            for (int chosen = -1; chosen < static_cast<int>(one->nodes.size()); ++chosen) {
                Drawing d;
                std::vector<DiagramPlaced> placed;
                std::string err;
                const bool ok = diagram_tab_draw(*one, part, chosen, st, &d, &placed, &err);
                bool in = true;
                for (const DiagramPlaced& n : placed) in = in && n.w > 0 && n.h > 0 && n.x >= 0 && n.x + n.w <= d.w && n.y + n.h <= d.h + 1;
                if (!ok || !in || placed.size() != nodes) check("drawn, every row placed", one->title + " " + std::to_string(part) + " " + std::to_string(chosen) + ": " + std::to_string(placed.size()) + " " + err, std::to_string(nodes));
            }
        }

    // A long function: its loops in diagrams of their own, and a sheet no longer than can be read.
    HlsSchedule big;
    HlsFunction f;
    f.name = "long";
    f.states = true;
    for (u32 k = 0; k < 200; ++k) {
        HlsOp o;
        o.name = "op" + std::to_string(k), o.kind = "add", o.first = o.last = o.block = k, o.delay = 1, o.line = k + 1, o.file = "long.cpp";
        if (k) o.needs.push_back({k - 1, HlsNeed::kData, false}), f.ways.push_back({k - 1, k});
        f.ops.push_back(o);
    }
    HlsLoop l;
    l.name = "BODY", l.file = "long.cpp", l.line = 100;
    for (u32 k = 100; k < 200; ++k) l.blocks.push_back(k);
    f.loops.push_back(l);
    hls_schedule_finish(&f);
    big.functions.push_back(f);
    const DiagramPage many = hls_schedule_page(big, "long.cpp", 190);
    got.clear();
    for (const DiagramPart& d : many.diagrams) got += d.name + ": up " + std::to_string(d.up) + ", " + std::to_string(std::ranges::count(d.source, '\n')) + " lines\n";
    if (many.chosen >= 0) got += many.nodes[static_cast<size_t>(many.chosen)].id + " in " + std::to_string(many.nodes[static_cast<size_t>(many.chosen)].diagram) + "\n";
    for (const DiagramNode& n : many.nodes)
        if (n.into >= 0) got += n.id + " into " + std::to_string(n.into) + "\n";
    check("a long function in parts", got,
          "long, sheet 1: up -1, 82 lines\n"
          "long, sheet 2: up -1, 24 lines\n"
          "long, loop BODY, sheet 1: up 0, 82 lines\n"
          "long, loop BODY, sheet 2: up 0, 22 lines\n"
          "o189 in 3\n"
          "l0 into 2\n");
}

// Where in the source what a report names is, and Bambu's loops as a table.
static void places(const std::string& dir, const HlsSchedule& of_bambu) {
    const std::vector<HlsFile> src{file(dir + "/vitis2026/fir.cpp")};
    const auto at = [&](const std::string& name, const std::string& in, bool loop, const std::vector<HlsFile>& of, const HlsSchedule* s = nullptr) {
        const HlsPlace p = hls_source_place(s, of, name, in, loop);
        return p.file.substr(p.file.rfind('/') + 1) + ":" + std::to_string(p.line);
    };
    check("a loop by its label, in a function made part of another", at("taps", "dsp_Pipeline_taps", true, src), "fir.cpp:15");
    check("a module: its function", at("dsp", "", false, src) + " " + at("histogram", "dsp", false, src), "fir.cpp:35 fir.cpp:25");
    check("a module made of a loop", at("dsp_Pipeline_count", "dsp", false, src) + " " + at("dsp_Outline_samples", "dsp", false, src), "fir.cpp:28 fir.cpp:9");
    check("one not there", at("nowhere", "dsp", true, src), ":0");
    const std::vector<HlsFile> two{{"a.cpp", "void a(int *x) {\n  L: for (;;) {}\n}\n"}, {"b.cpp", "// b(int)\nvoid b(int *x) {\n  ROWS: for (;;)\n    COLS: for (;;) {}\n  L: while (1) {}\n  for (;;) {}\n}\n"}};
    check("a label two functions have: the module's own", at("L", "b", true, two) + " " + at("L", "a_Pipeline_L", true, two), "b.cpp:5 a.cpp:2");
    check("two loops made one: the outer", at("ROWS_COLS", "b", true, two), "b.cpp:3");
    check("a loop with no label: the line it is named after, in its function's file", at("VITIS_LOOP_6_1", "b_Pipeline_VITIS_LOOP_6_1", true, two), "b.cpp:6");
    HlsSchedule said;
    said.functions.resize(1);
    said.functions[0].name = "b";
    said.functions[0].loops.resize(1);
    said.functions[0].loops[0].name = "L", said.functions[0].loops[0].file = "b.cpp", said.functions[0].loops[0].line = 50;
    check("the schedule's own line first", at("L", "b", true, two, &said), "b.cpp:50");

    ReportTable rows;
    std::vector<HlsPlace> where;
    const std::string md = hls_loops_page(of_bambu, &rows, &where);
    std::string got = rows.name + "\n";
    for (size_t k = 0; k < rows.rows.size(); ++k) {
        for (const std::string& c : rows.rows[k]) got += c + "|";
        got += " " + where[k].file.substr(where[k].file.rfind('/') + 1) + ":" + std::to_string(where[k].line) + "\n";
    }
    check("Bambu's loops", got.substr(0, got.find("at line 3") + 9) + (got.ends_with(" dot.c:3\n") ? " ... dot.c:3" : got), "Loops\nat line 3 ... dot.c:3");
    check("its page has them", md.find("| at line 3 |") != std::string::npos ? "yes" : md, "yes");
}

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "tests/hls/schedule";
    HlsSchedule a, b;
    vitis(dir, &a);
    vitis_real(dir);
    nested();
    bambu(dir, &b);
    guess();
    places(dir, b);
    page(a, b, a.functions.empty() || a.functions[0].ops.empty() ? "" : a.functions[0].ops[0].file);
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("all passed\n");
    return failed ? 1 : 0;
}
