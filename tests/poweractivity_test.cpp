// Power from a simulation's activity: a dump written as SAIF (saif.hpp), a
// SAIF file's instances read, the designs the tools take and the scripts
// written for them (poweractivity.hpp), and what the tools report read
// (fpgaresults.hpp; tests/power, whose folder is the argument, says where
// each report came from).
#include <cstdio>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "fpgaresults.hpp"
#include "poweractivity.hpp"
#include "saif.hpp"
#include "wave.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static std::string slurp(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

static void read(const std::string& vcd, Wave* w) {
    VcdReader r(w);
    r.feed(vcd);
    r.finish();
}

// What is written of a dump after its head, or why nothing is.
static std::string saif(const Wave& w, u64 from, u64 to, bool plain = false, SaifText* whole = nullptr) {
    SaifText t;
    std::string why;
    if (!saif_write(w, {from, to, plain}, &t, &why)) return "no: " + why;
    if (whole) *whole = t;
    const size_t unit = t.text.find("(TIMESCALE"), end = t.text.find("(INSTANCE");
    std::string s = t.text.substr(unit, end - unit) + t.text.substr(end);
    for (char& c : s)
        if (c == '\n') c = ' ';
    std::string out;
    for (const char c : s)
        if (c != ' ' || !out.ends_with(' ')) out += c;
    return out;
}

static std::string scopes(const std::vector<SaifScope>& all) {
    std::string s;
    for (const SaifScope& x : all) {
        s += (s.empty() ? "" : "; ") + x.path + ":";
        for (const std::string& n : x.nets) s += " " + n;
    }
    return s;
}

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    const std::string dir = std::string(argv[1]) + "/";

    // A clock, a bus with an unknown start, one of its bits by itself, a net in z; a real and a task, which are no nets.
    const std::string head = "$timescale 10ps $end\n$scope module tb $end\n$var wire 1 c clk $end\n$var real 64 r volts $end\n"
                             "$scope task wait_for $end\n$var reg 8 q n [7:0] $end\n$upscope $end\n"
                             "$scope module dut $end\n$var wire 1 c clk $end\n$var wire 2 b q [1:0] $end\n$var wire 2 b rev [0:1] $end\n$var wire 1 z pad $end\n"
                             "$var wire 1 k \\a/b $end\n$var wire 1 k T0 $end\n$var wire 1 k \\s.v[3] $end\n$upscope $end\n$upscope $end\n$enddefinitions $end\n";
    const std::string body = "#0\n0c\nbxx b\nzz\n1k\n#10\n1c\nb01 b\n#20\n0c\nb0x b\n1z\n#30\n1c\nb00 b\nzz\n#40\n0c\n";
    Wave w;
    read(head + body, &w);
    SaifText t;
    check("each net's time in each state, and its changes",
          saif(w, 0, 40, false, &t),
          "(TIMESCALE 10 ps) (DURATION 40) (INSTANCE tb (NET (clk (T0 20) (T1 20) (TX 0) (TC 3) (IG 0)) ) "
          "(INSTANCE dut (NET (clk (T0 20) (T1 20) (TX 0) (TC 3) (IG 0)) "
          "(q\\[0\\] (T0 10) (T1 10) (TX 20) (TC 1) (IG 0)) (q\\[1\\] (T0 30) (T1 0) (TX 10) (TC 0) (IG 0)) "
          "(rev\\[1\\] (T0 10) (T1 10) (TX 20) (TC 1) (IG 0)) (rev\\[0\\] (T0 30) (T1 0) (TX 10) (TC 0) (IG 0)) "
          "(pad (T0 0) (T1 10) (TX 0) (TZ 30) (TC 0) (IG 0)) "
          "(a\\/b (T0 0) (T1 40) (TX 0) (TC 0) (IG 0)) (T\\0 (T0 0) (T1 40) (TX 0) (TC 0) (IG 0)) (s\\.v\\[3\\] (T0 0) (T1 40) (TX 0) (TC 0) (IG 0)) ) ) ) ) ");
    check("what is in it, as it is written and as it is read", scopes(t.scopes), "tb: clk; tb/dut: clk q rev pad a\\/b T\\0 s\\.v");
    check("the same read", scopes(saif_scopes(t.text)), "tb: clk; tb/dut: clk q rev pad a\\/b T\\0 s\\.v");
    check("a stretch of it: from what each net is as it starts", saif(w, 15, 25).substr(0, 170),
          "(TIMESCALE 10 ps) (DURATION 10) (INSTANCE tb (NET (clk (T0 5) (T1 5) (TX 0) (TC 1) (IG 0)) ) (INSTANCE dut (NET (clk (T0 5) (T1 5) (TX 0) (TC 1) (IG 0)) (q\\[0\\] (T0 0) (T");
    (void)saif(w, 0, 40, true, &t);
    check("a reader of plain names: the others left out", std::to_string(t.left_out) + " " + std::to_string(t.text.find("a\\/b") == std::string::npos), "1 1");
    check("no time in it", saif(w, 20, 20), "no: no time passes in it");
    Wave ms;
    read("$timescale 1ms $end\n$scope module m $end\n$var wire 1 a x $end\n$upscope $end\n$enddefinitions $end\n#0\n0a\n#2\n1a\n#5\n0a\n", &ms);
    check("a unit SAIF has no name for", saif(ms, 0, 5), "(TIMESCALE 100 us) (DURATION 50) (INSTANCE m (NET (x (T0 20) (T1 30) (TX 0) (TC 1) (IG 0)) ) ) ) ");
    check("another program's SAIF: ports, a module's name in quotes, brackets as they are",
          scopes(saif_scopes("(SAIFILE (VENDOR \"a (b\") (INSTANCE \"top\" tb (PORT (clk (T0 1))) (NET (a[0] (T0 1) (T1 2)) (a[1] (T0 1))) (INSTANCE u (INSTANCE v (NET (x (TC 1)))))) )")),
          "tb: clk a; tb/u:; tb/u/v: x");

    // The designs.
    const PowerTool &vivado = power_tools()[0], &sta = power_tools()[1];
    auto designs = [](const PowerTool& tool, std::vector<PowerDesign> found) {
        std::string s;
        for (const PowerDesign& d : power_designs(tool, std::move(found))) s += (s.empty() ? "" : " ") + d.path;
        return s;
    };
    check("checkpoints: a folder's last stage, a build's before a core's",
          designs(vivado, {{"build/post_synth.dcp", 9}, {"build/post_route.dcp", 8}, {"build/post_place.dcp", 7}, {"ip/fifo/fifo.dcp", 10}, {"p.runs/impl_1/top_routed.dcp", 5}}), "build/post_route.dcp p.runs/impl_1/top_routed.dcp");
    check("one that says no stage", designs(vivado, {{"a.dcp", 1}, {"b.dcp", 2}}), "b.dcp");
    check("scripts: each", designs(sta, {{"old.tcl", 1}, {"new.tcl", 2}}), "new.tcl old.tcl");
    const std::string script = "read_liberty lib/cells.lib\nread_verilog gate.v\nlink_design top\n";
    check("which scripts are OpenSTA's", std::string(sta.is(script) ? "yes" : "no") + (sta.is("link_design -part xc7\nread_xdc a.xdc") ? " yes" : " no") + (sta.is("read_lef a.lef\n" + script) ? " yes" : " no") + (sta.is("# read_liberty, link_design\n") ? " yes" : " no"),
          "yes no no no");
    auto folder = [&](const std::set<std::string>& there) { return power_script_folder(script, "/p/syn/sta.tcl", "/p", [&](const std::string& f) { return there.contains(f); }); };
    check("the folder a script runs in", folder({"/p/lib/cells.lib"}) + " " + folder({"/p/syn/gate.v"}) + " " + folder({}), "/p /p/syn /p/syn");

    // What they are run with.
    const PowerAsk ask{"/p/build/a b.dcp", "/p", "/p/.blit/power/activity.saif", "tb.vcd, 0 s to 400 ps", t.scopes};
    const std::string v = vivado.script(ask), s = sta.script(ask);
    auto has = [](const std::string& text, std::initializer_list<const char*> parts) {
        size_t at = 0;
        for (const char* p : parts) {
            at = text.find(p, at);
            if (at == std::string::npos) return std::string("no ") + p;
        }
        return std::string("yes");
    };
    check("Vivado's script", has(v, {"{tb {clk}}", "{tb/dut {clk q rev pad}}", "open_checkpoint \"/p/build/a b.dcp\"", "blit_scope", "set_msg_config -id {Power 33-395} -suppress\nset_msg_config -id {Power 33-330} -suppress\nread_saif -strip_path $blit_in \"/p/.blit/power/activity.saif\"", "report_power"}), "yes");
    check("OpenSTA's", has(s, {"cd \"/p\"", "source \"/p/build/a b.dcp\"", "puts \"blit: activity of $blit_in in tb.vcd, 0 s to 400 ps\"", "read_saif -scope $blit_in", "report_activity_annotation", "report_power"}), "yes");
    check("and their commands", vivado.command("e.tcl") + "; " + sta.command("e.tcl"), "vivado -mode batch -nojournal -nolog -source e.tcl; sta -no_splash -exit e.tcl");
    check("each known as an FPGA tool's", std::string(fpga_tool(vivado.command("e.tcl"))) + " " + std::string(fpga_tool(sta.command("e.tcl"))), "Vivado OpenSTA");

    // What they report.
    FpgaResults a, b, kept;
    check("OpenSTA's report taken", fpga_results_take({}, slurp(dir + "opensta.log"), &a) ? a.tool : "no", "OpenSTA");
    check("in words", fpga_results_words(a, nullptr), "0.735 mW");
    check("its activity", a.activity + " | " + a.annotated, "gcd_tb/gcd1 in gcd.vcd, 0 ps to 125 ns | 100% (937/937) of the pins");
    const std::string page = fpga_results_markdown(a, nullptr, "Results");
    check("its page", has(page, {"With the activity of `gcd_tb/gcd1` in `gcd.vcd`, 0 ps to 125 ns, which had 100% (937/937) of the pins.", "| Total ", "0.735 mW", "0.735 mW", "0.991 nW", "Sequential", "0.334 mW", "45%", "Clock", "`clkbuf_2_3__f_clk`", "35.400 \xC2\xB5W"}), "yes");
    check("no part with none, no junction", (page.find("Macro") == std::string::npos && page.find("Junction") == std::string::npos) ? "yes" : "no", "yes");
    check("Vivado's", fpga_results_take({}, "blit: activity of tb/dut in tb.vcd, 0 s to 1 us\n" + slurp(dir + "vivado.rpt"), &b) ? fpga_results_words(b, nullptr) : "no", "0.093 W");
    check("its page", has(fpga_results_markdown(b, nullptr, "Results"), {"With the activity of `tb/dut` in `tb.vcd`, 0 s to 1 us, which had 97% (34/35) of the nets.", "On-chip (W)", "Junction (C)", "0.093", "25.5", "Clocks", "2.000 mW", "Static Power", "u0", "u1", "<1.000 mW", "confidence in it: High."}), "yes");
    check("a kind's own kinds are not twice there", std::to_string(b.power_kinds.size()) + " " + std::to_string(b.power_instances.size()), "5 2");
    check("kept, and read back", fpga_results_parse(fpga_results_json(b), &kept) ? fpga_results_markdown(kept, nullptr, "") : "no", fpga_results_markdown(b, nullptr, ""));
    kept.watts = 0.05;
    kept.power_instances[0].watts = 0.001;
    check("set against the run before", fpga_results_words(b, &kept) + " " + has(fpga_results_markdown(b, &kept, ""), {"Change", "+0.043", "u0", "+0.001"}), "0.093 W (+0.043) yes");
    FpgaResults plain;
    fpga_results_take("power.rpt", slurp(dir + "../reports/power.rpt"), &plain);
    check("a report with no activity: how to give it one", plain.activity + has(fpga_results_markdown(plain, nullptr, ""), {"\"Estimate power from activity\" gives it a simulation's"}), "yes");

    if (failed) return 1;
    std::puts("poweractivity: ok");
    return 0;
}
