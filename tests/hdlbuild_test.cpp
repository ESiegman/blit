// Veryl, SpinalHDL and Amaranth in the Build tab: the tasks of a project of
// each (hdlbuild.hpp), from the counters in tests/hdlgen, and what their
// tools print read for problems and tests (buildhdlgen.cpp). The outputs in
// tests/hdlgen/output are the tools' own (Veryl 0.23.0, SpinalHDL 1.15.1,
// Amaranth 0.5.10), their scratch folders renamed /work; sbt's and mill's
// lines, further down, are written to their documented shape.
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "buildscan.hpp"
#include "fsio.hpp"
#include "hdlbuild.hpp"

using namespace blit;

static int failed = 0;
static std::string dir;

static void is(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string text_of(const std::string& path) {
    std::string text;
    if (!fs_read(path, &text, 1u << 20)) std::printf("FAIL: cannot read %s\n", path.c_str()), ++failed;
    return text;
}

// ---------------------------------------------------------------- the outputs

struct Seen {
    std::string problems, tests, summary;
};
static Seen seen(const std::string& output, const std::string& root = "/work") {
    BuildScan scan(root);
    scan.feed(output);
    scan.finish();
    Seen s;
    for (const BuildProblem& p : scan.found()) {
        s.problems += std::string(p.severity == 1 ? "E " : "W ") + p.path + ":" + std::to_string(p.line) + ":" + std::to_string(p.col) + (p.code.empty() ? "" : " [" + p.code + "]") + " " + p.message + "\n";
        for (const BuildNote& n : p.notes) s.problems += "  " + (n.path.empty() ? std::string() : n.path + ":" + std::to_string(n.line) + ":" + std::to_string(n.col) + " ") + n.message + "\n";
    }
    for (const BuildScan::TestResult& r : scan.test_results()) s.tests += r.framework + " " + r.name + " " + std::to_string(r.result) + " " + r.message + "\n";
    s.summary = scan.summary();
    return s;
}

static void outputs() {
    const std::string out = dir + "/output/";
    is("Veryl: a syntax error", seen(text_of(out + "veryl-build.txt")).problems, "E /work/src/counter.veryl:14:13 [ParserError::SyntaxError] Unexpected token: 'identifier'\n");
    is("Veryl: warnings and an error with three labels", seen(text_of(out + "veryl-check.txt")).problems,
       "W /work/src/c.veryl:7:9 [unassign_variable] \"unused\" is unassigned\n"
       "W /work/src/c.veryl:7:9 [unused_variable] \"unused\" is unused\n"
       "  help: add prefix `_` to unused variable name\n"
       "E /work/src/c.veryl:10:13 [multiple_assignment] \"a\" is assigned in multiple procedural blocks or assignment statements\n"
       "  /work/src/c.veryl:12:0 Assigned\n"
       "  /work/src/c.veryl:15:0 Assigned\n"
       "  help: add `#[allow(multiple_assign)]` to the declaration of \"a\" if it is intentional\n");
    const Seen test = seen(text_of(out + "veryl-test.txt"));
    is("Veryl: a test that failed", test.tests, "Veryl test_native 2 led is wrong again\n");
    is("Veryl: its problem, whose place is not said", test.problems, "E /work/veryl:1:0 [test] test_native: led is wrong again\n");
    is("Veryl: how many", test.summary, "0 passed, 1 failed");
    is("SpinalHDL: at the design's line, not its library's", seen(text_of(out + "spinal.txt")).problems,
       "E /work/Bad.scala:9:0 NO DRIVER ON (toplevel/io_r : out Bool) (combinatorial signal with no logic connection)\n"
       "E /work/Bad.scala:11:0 LATCH DETECTED for the combinatorial signal (toplevel/x :  UInt[4 bits]) (no bits assigned)\n");
    const std::string width = "E /work/Bad.scala:23:0 WIDTH MISMATCH (4 bits <- 8 bits) on (toplevel/io_q : out UInt[4 bits]) := (toplevel/io_a : in UInt[8 bits])\n";
    is("SpinalHDL: widths", seen(text_of(out + "spinal-width.txt")).problems, width);
    is("SpinalHDL: a simulation's assert()", seen(text_of(out + "spinal-sim.txt")).problems, "E /work/TopSim.scala:10:0 java.lang.AssertionError: assertion failed: led is wrong\n");
    is("Amaranth: at the design's line, not its library's", seen(text_of(out + "amaranth.txt")).problems,
       "E /work/bad.py:8:0 NameError: name 'b' is not defined\n"
       "E /work/bad.py:17:0 amaranth.hdl._ast.SyntaxError: Driver-driver conflict: trying to drive (sig a) bit 0 from d.sync, but it is already driven from d.comb\n");
    is("Amaranth: raised in its library, called from the design", seen(text_of(out + "amaranth-library.txt")).problems,
       "E /work/bad3.py:11:0 amaranth.lib.wiring.ConnectionError: Member 'x' is present in 0, but not in 1\n");
    is("sbt: scalac's", seen("[info] compiling 1 Scala source to /work/target/scala-2.13/classes ...\n"
                             "[error] /work/hw/spinal/counter/Counter.scala:24:14: value zz is not a member of spinal.core.Bundle\n"
                             "[error]   io.count := zz\n"
                             "[error]              ^\n"
                             "[error] one error found\n"
                             "[error] (Compile / compileIncremental) Compilation failed\n")
                             .problems,
       "E /work/hw/spinal/counter/Counter.scala:24:14 value zz is not a member of spinal.core.Bundle\n");
    std::string through;  // (SpinalHDL's own as sbt passes it on)
    const std::string s = text_of(out + "spinal-width.txt");
    for (size_t at = 0;;) {
        const size_t nl = s.find('\n', at);
        if (nl == std::string::npos) break;
        through += (s.compare(at, 13, "Exception in ") == 0 ? "[error] " : "[info] ") + s.substr(at, nl - at) + "\n";
        at = nl + 1;
    }
    is("SpinalHDL's, through sbt", seen(through).problems, width);
}

// ---------------------------------------------------------------- the tasks

static std::string tasks(const std::string& root, bool (*find)(const std::string&, const std::vector<FsEntry>&, std::vector<BuildTask>&)) {
    std::vector<BuildTask> out;
    if (!find(root, fs_list(root), out)) return "no";
    std::string s;
    for (const BuildTask& t : out) {
        std::string cmd = t.cmd;
        if (const size_t at = cmd.find(" -c '"); at != std::string::npos) cmd = cmd.substr(0, at + 4) + "..." + cmd.substr(cmd.rfind("Wrote") == std::string::npos ? at : cmd.find("' ", cmd.rfind("Wrote")) + 1);
        s += std::string(t.def ? "*" : "") + t.name + (t.kind.empty() ? "" : " <" + t.kind + ">") + ": " + cmd + "\n";
    }
    return s;
}

static void projects() {
    is("a Veryl project", tasks(dir + "/veryl", find_veryl),
       "*Build: veryl build\n"
       "Check: veryl check\n"
       "Test: veryl test\n"
       "Test test_counter, with waves <simulation>: veryl test --wave --test test_counter\n"
       "Test test_native, with waves <simulation>: veryl test --wave --test test_native\n"
       "Format: veryl fmt\n"
       "Documentation: veryl doc\n"
       "Clean: veryl clean\n");
    is("a SpinalHDL project", tasks(dir + "/spinal", find_spinal),
       "*Write the Verilog: TopVerilog: sbt 'runMain counter.TopVerilog'\n"
       "Simulate TopSim <simulation>: sbt 'runMain counter.TopSim'\n"
       "Compile: sbt compile\n"
       "Test: sbt test\n"
       "Clean: sbt clean\n");
    is("an Amaranth project", tasks(dir + "/amaranth", find_amaranth),
       "*Write the Verilog: counter.py: python3 counter.py\n"
       "Write Top as Verilog: python3 -c ... counter.py Top build/Top.v\n"
       "Simulate sim_counter.py <simulation>: python3 sim_counter.py\n");
    is("none of one another's", tasks(dir + "/veryl", find_spinal) + tasks(dir + "/spinal", find_amaranth) + tasks(dir + "/amaranth", find_veryl), "nonono");

    // mill's, by its own script, a simulation and a main() of its own.
    std::string scratch = std::string(std::getenv("TMPDIR") ? std::getenv("TMPDIR") : "/tmp") + "/hdlbuildXXXXXX";
    if (!mkdtemp(scratch.data())) return is("a scratch folder", "", "one");
    auto write = [&](const std::string& name, const std::string& text) { is("written", fs_write(scratch + "/" + name, text, nullptr) ? "yes" : "no", "yes"); };
    write("build.mill", "package build\nimport mill._, scalalib._\nval spinalVersion = \"1.15.1\"\nobject hdl extends SbtModule {\n  def ivyDeps = Agg(ivy\"com.github.spinalhdl::spinalhdl-core:$spinalVersion\")\n}\n");
    write("mill", "#!/bin/sh\n");
    write("Sim.scala",
          "package chip.sim\nimport spinal.core._\nimport spinal.core.sim._\nobject TopSim extends App {\n  SimConfig.withWave.compile(Top()).doSim { dut => }\n}\n"
          "object Write {\n  def main(args: Array[String]): Unit = {\n    SpinalVhdl(Top())\n  }\n}\nobject Tools {\n  def two = 2\n}\n");
    is("mill's", tasks(scratch, find_spinal),
       "*Write the Verilog: Write: ./mill hdl.runMain chip.sim.Write\n"
       "Simulate TopSim <simulation>: ./mill hdl.runMain chip.sim.TopSim\n"
       "Compile: ./mill hdl.compile\n"
       "Test: ./mill hdl.test\n"
       "Clean: ./mill clean\n");
    for (const char* f : {"build.mill", "mill", "Sim.scala"}) unlink((scratch + "/" + f).c_str());
    rmdir(scratch.c_str());

    const AmaranthSource s = amaranth_source("from amaranth.hdl import *\nclass Part(Elaboratable):\n    def __init__(self, width=4):\n        self.q = Signal(width)\n    def elaborate(self, platform):\n        return Module()\n"
                                             "class Whole(Elaboratable):\n    def __init__(self):\n        self.q = Signal()\n    def elaborate(self, platform):\n        m = Module()\n        m.submodules.p = Part()\n        return m\n");
    std::string all;
    for (const std::string& c : s.components) all += c + " ";
    all += "/ ";
    for (const std::string& c : s.uses) all += c + " ";
    is("Amaranth's components, and those another has one of", all, "Whole / Signal Module Signal Module Part ");
}

int main(int argc, char** argv) {
    dir = argc > 1 ? argv[1] : "tests/hdlgen";
    outputs();
    projects();
    if (!failed) std::printf("hdlbuild: all passed\n");
    return failed ? 1 : 0;
}
