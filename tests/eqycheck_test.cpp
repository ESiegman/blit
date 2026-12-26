// Equivalence checks (eqycheck.hpp): real runs of eqy 0.66 read as it left
// them (tests/eqy: the pwm's and the alu's gate design each with one
// operator changed), what a run says that was stopped or proved nothing,
// the places of nets in RTLIL, the proofs of yosys's sat that prove
// nothing, and what a trace is first shown with. The folder of tests/ is
// the argument.
#include <cstdio>
#include <filesystem>
#include <map>
#include <string>

#include "eqycheck.hpp"
#include "formal.hpp"
#include "fsio.hpp"
#include "wave.hpp"
#include "wavedump.hpp"
#include "waveview.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static std::string said(const SbyOutcome& o) {
    std::string s = o.status + (o.result == TestCase::kPassed ? " passed" : " failed") + " \"" + o.message + "\"";
    for (const SbyProperty& p : o.failed) s += " | " + p.said + " at " + p.file + ":" + std::to_string(p.line) + ":" + std::to_string(p.col);
    for (size_t i = 0; i < o.traces.size(); ++i) s += " | " + o.trace_names[i] + ": " + o.traces[i];
    return s;
}

static std::string from_disk(const std::string& path, u64 most) {
    std::string text;
    fs_read(path, &text, most);
    return text;
}

static std::string first(const std::string& path) {
    std::string why;
    const std::shared_ptr<const Wave> w = wave_dump_read(path, {}, &why);
    if (!w) return "not read: " + why;
    const WaveFirst f = eqy_difference(*w);
    std::string s = std::to_string(f.at) + ":";
    for (const u32 v : f.vars) s += " " + w->path(v);
    return s;
}

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    const std::string eqy = std::string(argv[1]) + "/eqy/";

    check("the run's folder", eqy_workdir("proof/pwm.eqy") + " " + eqy_workdir("alu-check.eqy") + " " + eqy_workdir("a.b_2.eqy"), "pwm alucheck ab_2");
    check("a tool by its file", std::string(formal_tool("a.eqy")->program) + " " + std::string(formal_tool("a.sby")->program) + (formal_tool("a.v") ? " ?" : ""), "eqy sby");

    // The planted differences, found, each at its place in the changed design.
    const std::string pwm = eqy + "pwm/runs/pwm", alu = eqy + "alu/runs/alucheck", sat = eqy + "pwm/runs/pwmsat";
    check("a register's difference, found by sby", said(eqy_outcome(pwm, from_disk)),
          "FAIL failed \"Not equal: pwm.out\" | Not equal: pwm.out, gold's at rtl/pwm_gold.v:5 at rtl/pwm.v:5:16 | pwm.out: " + pwm + "/strategies/pwm.out/sby/pwm.out/engine_0/trace.vcd");
    check("logic's, found by sat", said(eqy_outcome(alu, from_disk)),
          "FAIL failed \"Not equal: alu.y\" | Not equal: alu.y, gold's at rtl/alu_gold.v:1 at rtl/alu.v:1:63 | alu.y: " + alu + "/strategies/alu.y/sat/trace.vcd");
    // The same pwm "proved" by a yosys whose sat proves anything of it.
    check("a proof that proves nothing", said(eqy_outcome(sat, from_disk)),
          "UNKNOWN failed \"Not proved: yosys 0.66's sat finds any two designs equal where a register has no initial value (0.72 mends it): use the sby strategy\"");

    // Runs said by their files.
    std::map<std::string, std::string> files;
    const FormalRead read = [&](const std::string& path, u64) { return files.contains(path) ? files[path] : std::string(); };
    check("nothing written", said(eqy_outcome("w", read)), " failed \"\"");
    files["w/logfile.txt"] = "EQY 12:51:11 [w] read_gold: starting process \"yosys -ql w/gold.log w/gold.ys\"\nEQY 12:51:11 [w] read_gold: ERROR: File `rtl/nothere.v' not found or is a directory\nEQY 12:51:11 [w] read_gold: job failed. ERROR.\n";
    check("a source that is not there", said(eqy_outcome("w", read)), "ERROR failed \"File `rtl/nothere.v' not found or is a directory\"");
    const std::string ran = "EQY 1:00:00 [w] run: Running strategy 'one' on 'm.a'..\nEQY 1:00:00 [w] run: Could not prove equivalence of partition 'm.a' using strategy 'one': equivalence unknown\n"
                            "EQY 1:00:00 [w] run: Running strategy 'two' on 'm.a'..\nEQY 1:00:00 [w] run: Could not prove equivalence of partition 'm.a' using strategy 'two': timeout\n"
                            "EQY 1:00:00 [w] run: Running strategy 'one' on 'm.b'..\nEQY 1:00:00 [w] run: Proved equivalence of partition 'm.b' using strategy 'one'\n";
    const std::string lost = "EQY 1:00:00 [w] Failed to prove equivalence of partition m.a\n";
    files["w/logfile.txt"] = ran + lost + "EQY 1:00:00 [w] DONE (FAIL, rc=2)\n";
    files["w/strategies/m.a/one/status"] = "UNKNOWN\n";
    files["w/strategies/m.a/two/status"] = "TIMEOUT\n";
    files["w/strategies/m.b/one/m.b.sby"] = "[options]\n";
    check("neither proved nor disproved", said(eqy_outcome("w", read)), "FAIL failed \"Neither proved equal nor found to differ: m.a\"");
    files["w/strategies/m.a/two/status"] = "FAIL (cached)\n";
    check("the second strategy found it (its design not there: no place)", said(eqy_outcome("w", read)), "FAIL failed \"Not equal: m.a\" | m.a: w/strategies/m.a/two/trace.vcd");
    files["w/logfile.txt"] = ran + lost + "EQY 1:00:00 [w] Failed to prove equivalence of partition m.c\nEQY 1:00:00 [w] Failed to prove equivalence of partition m.d\nEQY 1:00:00 [w] DONE (FAIL, rc=2)\n";
    check("one found, others not known", said(eqy_outcome("w", read)), "FAIL failed \"Not equal: m.a; neither proved nor disproved: m.c (and 1 more)\" | m.a: w/strategies/m.a/two/trace.vcd");
    files["w/logfile.txt"] = ran + "EQY 1:00:00 [w] Successfully proved designs equivalent\nEQY 1:00:00 [w] DONE (PASS, rc=0)\n";
    check("proved", said(eqy_outcome("w", read)), "PASS passed \"\"");

    // Nets' places.
    const std::string il = from_disk(pwm + "/gate.il", 1u << 20);
    check("a net's place, a bit's, and one that is not there: its module's",
          rtlil_net_place(il, "pwm", "count") + " " + rtlil_net_place(il, "pwm", "count[3:0]") + " " + rtlil_net_place(il, "pwm", "gone") + " " + rtlil_net_place(il, "other", "count"),
          "rtl/pwm.v:7.15-7.20 rtl/pwm.v:7.15-7.20 rtl/pwm.v:1.1-14.10 ");

    // Which proofs of sat's cannot be trusted.
    auto gold = [](const std::string& version, const std::string& wire, const std::string& more = "") {
        return "# Generated by Yosys " + version + "\nmodule \\m\n" + wire + "  wire width 2 \\q\n  wire width 2 $1\n  cell $dff $2\n    connect \\Q \\q\n    connect \\D \\d\n  end\n" + more + "end\n";
    };
    const std::string init = "  attribute \\init 2'00\n  attribute \\src \"m.v:1.1\"\n";
    check("sat: an old yosys, a new one, an initial value, half of one, by a wire joined to it, no registers",
          eqy_sat_unsound(gold("0.66+12 (git sha1 1)", "")) + "/" + eqy_sat_unsound(gold("0.72 (git sha1 1)", "")) + "/" + eqy_sat_unsound(gold("0.9", init)) + "/" + eqy_sat_unsound(gold("0.9", "  attribute \\init 2'0x\n")) + "/" +
              eqy_sat_unsound(gold("0.9", init + "  wire width 2 \\r\n", "  connect \\q \\r\n")) + "/" + eqy_sat_unsound(from_disk(alu + "/gold.il", 1u << 20)),
          "0.66///0.9//");

    // sby's own lines: the file with spaces in its path, by each engine's way of saying it.
    {
        std::string places;
        for (const SbyProperty& p : sby_outcome("FAIL 2 1", "SBY 12:00:00 [c_bmc] engine_0: ##   0:00:00  Assert failed in top: my rtl/top.sv:20.5-20.27 (a_count)\n"
                                                            "SBY 12:00:01 [c_bmc] summary: failed assertion top.$assert$my rtl/b.sv:7$3 at my rtl/b.sv:7.9-7.20 in step 4\n"
                                                            "SBY 12:00:02 [c_cover] engine_0: ##   0:00:00  Reached cover statement in step 2 at rtl (old)/c.sv:9.1-9.8\n"
                                                            "SBY 12:00:03 [c_bmc] engine_0: ##   0:00:00  Assert failed in top: counter.sv:3.5-3.9 (a_plain)\n").failed)
            places += p.file + ":" + std::to_string(p.line) + " " + p.name + "|";
        check("sby's places", places, "my rtl/top.sv:20 a_count|my rtl/b.sv:7 top.$assert$my rtl/b.sv:7$3|rtl (old)/c.sv:9 |counter.sv:3 a_plain|");
    }

    // A trace as it is first shown: the first step that differs, each design's output, then the inputs.
    check("sby's trace", first(pwm + "/strategies/pwm.out/sby/pwm.out/engine_0/trace.vcd"),
          "10: miter.gold.out miter.gate.out miter.__pi_clk miter.__pi_count miter.__pi_duty miter.__pi_rst");
    check("sat's", first(alu + "/strategies/alu.y/sat/trace.vcd"), "1: \\miter.\\gold.y \\miter.\\gate.y \\miter.\\__pi_a \\miter.\\__pi_b \\miter.\\__pi_op");
    check("another dump: nothing found, its end", first(std::string(argv[1]) + "/wave/yosys.vcd"), "242:");

    if (failed) return 1;
    std::puts("eqycheck: ok");
    return 0;
}
