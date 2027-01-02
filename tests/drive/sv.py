"""SystemVerilog verification (src/app/appsv.cpp; the parsers' own tests are
tests/sv_test.cpp): the simulation configurations of .blit/sim.json (the
active one's file lists, put together, the project's list; choosing
another; a run of it with a test and a seed, its command line as the
simulator takes them), regressions (jobs on workers, the dashboard, the
failures grouped by their first error, a job's log, the failed ones run
again, two kept runs compared), a simulation's log (coloured, filtered by
severity and UVM component, a file(line) gone to, two logs compared with
their times and seeds masked), assertions (listed, and their failures over
the waves; across a regression's seeds, or a folder of results', as a grid
whose cells run again), functional coverage (a report read, or a simulator's
database through a stand-in of its tool; several runs merged, with who
reached each bin; a coverpoint's coverage after its line, a cross as a
matrix), UVM's classes, factory and
config_db, a class's constraints (and their preview), register maps, and
an X in the waves traced back to where it starts, why a signal has its
value (the assignment, its conditions, what it read), valid/ready
throughput, a pipeline diagram (and Kanata's log), and a failed
assertion explained by the values whose flip makes it pass.

The simulators are stand-ins (tests/fake-sim.sh): `verilator` writes the
program a real one would build, and that program writes the output the
test chose for its arguments (a test's name and a seed each their own).
"""

import json
import os
import re
import shutil
import struct

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"


def J(lines):
    return " ;; ".join(lines)


def setup(t):
    """The stand-ins in bin/ (the configurations name the folder), a project in p/."""
    t.env["FAKE_SIM"] = t.path("fake")
    os.makedirs(t.path("fake"), exist_ok=True)
    for name in ("verilator", "Vtb"):
        t.write("bin/" + name, '#!/bin/sh\nexec sh "%s" %s "$@"\n' % (os.path.join(t.here, "fake-sim.sh"), name), 0o755)
    t.init(INIT)
    return t.path("p")


def run(t, script, *files):
    p = t.path("p")
    out = t.once("workdir:%s;frame;%s" % (p, script), *files, size="1600x900", cwd=p)
    return [l.replace(t.dir, "~") for l in out if not l.startswith("[")]


def sample(t, name, text):
    """A stand-in's output (replay.sh's form: a line each, `@exit N` its status)."""
    t.write("samples/%s.txt" % name, text)
    return t.path("samples", name + ".txt")


def configs(t, active, extra=""):
    t.write(
        "p/.blit/sim.json",
        """{ "active": "%s", %s
  "configs": [
    { "name": "v", "simulator": "verilator", "filelists": ["rtl.f", "tb/tb.f"], "top": "tb", "bin": "%s", "plusargs": ["+V=1"] },
    { "name": "rtl", "simulator": "icarus", "filelists": ["rtl.f"], "top": "dut" } ] }
"""
        % (active, extra, t.path("bin")),
    )


def design(t):
    t.write("p/rtl.f", "rtl/dut.sv\n")
    t.write("p/tb/tb.f", "tb/tb.sv\n")
    t.write("p/rtl/dut.sv", "module dut(input logic clk, output logic q);\n  assign q = clk;\nendmodule\n")
    t.write("p/tb/tb.sv", "module tb;\n  logic clk, q;\n  dut u_dut(.clk(clk), .q(q));\nendmodule\n")


def builds(t):
    """The fake verilator's build: the program it makes, in the configuration's build folder."""
    t.write("fake/verilator.files", "%s .blit/sim/v/obj_dir/Vtb\n" % t.path("bin", "Vtb"))


def test_configuration_is_the_list(t):
    # The active configuration's two lists, put together, are the project's
    # list: the hierarchy has the testbench's top over the design's module.
    setup(t)
    design(t)
    configs(t, "v")
    got = run(t, "command:Show the design hierarchy;frame;finddump", t.path("p/rtl/dut.sv"))
    t.check("both lists: tb over dut", got[-1], "pick [] 2 : >▾ tb     u_dut : dut")
    t.check("written flat for the tools", open(t.path("p/.blit/sim/v/files.f")).read(), "%s\n%s\n" % (t.path("p/rtl/dut.sv"), t.path("p/tb/tb.sv")))
    # Another chosen: its list alone (rtl.f); the file is the project's, and
    # stays byte for byte as it was. The choice is there at the next start.
    committed = open(t.path("p/.blit/sim.json"), "rb").read()
    stamp = os.stat(t.path("p/.blit/sim.json")).st_mtime_ns
    got = run(t, "command:Choose the simulation configuration…;frame;finddump;key:down;key:return;frame;command:Show the design hierarchy;frame;finddump", t.path("p/rtl/dut.sv"))
    t.check("the chooser", [l for l in got if l.startswith("pick")][0],
            "pick [] 4 : >● v    · Verilator  rtl.f, tb/tb.f   rtl  · Icarus     rtl.f   New…   Edit .blit/sim.json")
    t.check("the other: its list alone", got[-1], "pick [] 1 : >  dut")
    t.check("the file as it was", (open(t.path("p/.blit/sim.json"), "rb").read() == committed, os.stat(t.path("p/.blit/sim.json")).st_mtime_ns == stamp), (True, True))
    got = run(t, "command:Show the design hierarchy;frame;finddump", t.path("p/rtl/dut.sv"))
    t.check("still chosen at the next start", got[-1], "pick [] 1 : >  dut")
    # Back to what the file says for everyone.
    got = run(t, "command:Choose the simulation configuration…;frame;finddump;text:default;key:return;frame;command:Show the design hierarchy;frame;finddump", t.path("p/rtl/dut.sv"))
    t.check("its default is a row of its own", "  Use the file's default, v" in [l for l in got if l.startswith("pick")][0], True)
    t.check("the file's default again", got[-1], "pick [] 2 : >▾ tb     u_dut : dut")
    t.check("the file never written", open(t.path("p/.blit/sim.json"), "rb").read() == committed, True)


def test_new_configuration(t):
    # "New simulation configuration…": its simulator, name and top asked; put
    # in the file after the others, with what is there kept, and in use.
    setup(t)
    design(t)
    t.write("p/.blit/sim.json", """{
  // Ours: run on every push.
  "active": "v",
  "configs": [
    { "name": "v", "simulator": "verilator", "filelists": ["rtl.f"], "top": "tb", "owner": "us" },
  ]
}
""")
    got = run(t, "command:New simulation configuration…;frame;text:icarus;key:return;frame;text:/x;key:return;frame;asked;key:ctrl+U;text:mine;key:return;frame;key:return;settle;command:Choose the simulation configuration…;frame;finddump", t.path("p/rtl/dut.sv"))
    t.check("added, the rest as it was", open(t.path("p/.blit/sim.json")).read(), """{
  // Ours: run on every push.
  "active": "v",
  "configs": [
    { "name": "v", "simulator": "verilator", "filelists": ["rtl.f"], "top": "tb", "owner": "us" },
    { "name": "mine", "simulator": "icarus", "top": "tb",
      "filelists": ["rtl.f"] }
  ]
}
""")
    t.check("and in use", [l for l in got if l.startswith("pick")][-1],
            "pick [] 5 : >  v     · Verilator  rtl.f ● mine  · Icarus     rtl.f   Use the file's default, v   New…   Edit .blit/sim.json")
    # None yet: said, with a button that makes one.
    os.remove(t.path("p/.blit/sim.json"))
    got = run(t, "command:Choose the simulation configuration…;settle;toastdump", t.path("p/rtl/dut.sv"))
    t.check("none yet", any("No .blit/sim.json yet" in l for l in got), True)


def test_run_with_a_test_and_a_seed(t):
    # "Run the simulation…" builds with the configuration's simulator (its
    # bin ahead of the PATH) and runs it with the test and the seed as
    # Verilator takes them; its log kept, and the assertions it says failed.
    setup(t)
    design(t)
    configs(t, "v")
    builds(t)
    ok = sample(t, "asserts", "[50] %Error: tb.sv:3: Assertion failed in TOP.tb.a_q: q stuck\n[90] %Error: tb.sv:3: Assertion failed in TOP.tb.a_q: q stuck\n- tb.sv:9: Verilog $finish\n@exit 1\n")
    t.write("fake/Vtb.case", "*+verilator+seed+7*+V=1*+UVM_TESTNAME=smoke* %s\n" % ok)
    got = run(t, "command:Run the simulation…;frame;text:smoke 7;key:return;buildwait;frame;command:Show the assertions;frame;svdump")
    t.check("its log kept", "Assertion failed in TOP.tb.a_q" in open(t.path("p/.blit/sim/v/last.log")).read(), True)
    t.check("the assertions", got[-1], "Assertions | Assertions in v smoke seed 7 · 1 named, 1 failed | Enter its source · t its first failure in the waves |  tb.a_q 2 failed first at 50 tb.sv:3 q stuck")



VHDL_COUNTER = """library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity counter is
  port (clk : in std_logic; q : out unsigned(3 downto 0));
end entity;

architecture rtl of counter is
  signal n : unsigned(3 downto 0) := (others => '0');
begin
  n <= n + 1 when rising_edge(clk);
  q <= n;
end architecture;
"""

VHDL_TB = """library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity tb is
end entity;

architecture sim of tb is
  signal clk : std_logic := '0';
  signal q : unsigned(3 downto 0);
begin
  u_counter : entity work.counter port map (clk => clk, q => q);
  clk <= not clk after 5 ns when now < 200 ns;
  process begin
    wait for 200 ns;
    report "count " & integer'image(to_integer(q));
    wait;
  end process;
end architecture;
"""


def test_vhdl_with_ghdl(t):
    # A VHDL design simulated by its configuration's simulator, GHDL: its
    # list's files analysed (VHDL-2008) into blit's work library, the top
    # elaborated and run, its waves written as an FST and opened as it ends.
    if not shutil.which("ghdl"):
        t.skip("no GHDL")
    setup(t)
    t.write("p/vhdl.f", "rtl/counter.vhd\ntb/tb.vhd\n")
    t.write("p/rtl/counter.vhd", VHDL_COUNTER)
    t.write("p/tb/tb.vhd", VHDL_TB)
    t.write("p/.blit/sim.json", '{ "active": "g", "configs": [ { "name": "g", "simulator": "ghdl", "filelists": ["vhdl.f"], "top": "tb" } ] }\n')
    got = run(t, "command:Run the simulation…;frame;key:return;buildwait;simwait;wavewait;frame;wavedump")
    log = open(t.path("p/.blit/sim/g/last.log")).read()
    t.check("GHDL ran it: the testbench's report", bool(re.search(r"tb\.vhd:[0-9]+:[0-9]+:@200ns:\(report note\): count 4", log)), True)
    # (wavedump's first line, then a line for each of the tree's rows.)
    at = next((i for i, l in enumerate(got) if l.startswith("waves.fst")), None)
    dump = J(got[at:]) if at is not None else J(got[-3:])
    t.check("its waves, an FST, opened: the testbench's signals and the counter's inside it, to 200 ns",
            [w for w in ("view 0 fs to 200 ns", "tb.clk", "tb.q[3:0]", "tb.u_counter.n[3:0]") if w in dump], ["view 0 fs to 200 ns", "tb.clk", "tb.q[3:0]", "tb.u_counter.n[3:0]"])


REGRESS = """name: nightly
workers: 2
seeds: [1, 2]
tests:
  - smoke
  - name: stress
    plusargs: [+BURST=4]
"""


def firmware(t, v="", prepare="sh fw/build.sh"):
    """Both configurations built with a firmware's file: its "build" (each noted in fw/built) copies the ELF of what fw/words says."""
    configs(t, "v")
    p = t.path("p/.blit/sim.json")
    with open(p) as f:
        c = json.load(f)
    for one in c["configs"]:
        one.update(prepare=prepare, images=[{"elf": "fw/fw.elf", "to": "sim/fw.hex", "words": 4}])
    c["configs"][1].update(simulator="verilator", filelists=["rtl.f", "tb/tb.f"], top="tb", bin=t.path("bin"))
    t.write("p/.blit/sim.json", json.dumps(c))
    t.write("p/fw/build.sh", "echo built >>fw/built\necho 'fw: compiling'\ncp fw/new.elf fw/fw.elf\n")
    t.write("fake/verilator.files", "%s .blit/sim/v/obj_dir/Vtb\n%s .blit/sim/rtl/obj_dir/Vtb\nsim/fw.hex seen.hex\n" % ((t.path("bin", "Vtb"),) * 2))
    elf(t, [0x00A00513, 0x00000073])


def elf(t, words):
    code = b"".join(struct.pack("<I", w) for w in words)
    with open(t.path("p/fw/new.elf"), "wb") as f:  # (a small RISC-V program's, loaded at 0x80000000)
        f.write(struct.pack("<4sBBB9xHHIIIIIHHHHHH", b"\x7fELF", 1, 1, 1, 2, 243, 1, 0x80000000, 52, 0, 0, 52, 32, 1, 40, 0, 0) + struct.pack("<8I", 1, 84, 0x80000000, 0x80000000, len(code), len(code), 5, 4) + code)


def text_of(t, path):
    try:
        with open(t.path(path)) as f:
            return f.read()
    except OSError:
        return None


def test_firmware_made_before_a_run(t):
    # sim.json's "prepare" and "images": the firmware built and made into the
    # file $readmemh reads, before the design is compiled (the stand-in
    # compiler keeps the file as it found it, in seen.hex).
    setup(t)
    design(t)
    firmware(t)
    t.write("fake/Vtb.out", sample(t, "ok", "- tb.sv:9: Verilog $finish\n") + "\n")
    go = "command:Run the simulation…;frame;key:return;buildwait;frame"
    run(t, go)
    t.check("made, and there for the compile", text_of(t, "p/seen.hex"), "00a00513\n00000073\n00000000\n00000000\n")
    log = text_of(t, "p/.blit/sim/v/last.log")
    t.check("in the run's log, in order", re.findall(r"fw: compiling|sim/fw.hex: 4 words of 32 bits, from 0x80000000|finish", log), ["fw: compiling", "sim/fw.hex: 4 words of 32 bits, from 0x80000000", "finish"])
    elf(t, [0x00100513])
    run(t, go)
    t.check("changed: made again", text_of(t, "p/seen.hex"), "00100513\n00000000\n00000000\n00000000\n")
    t.write("p/fw/build.sh", "echo 'fw/main.c:3:1: error: expected ;'\nexit 2\n")
    os.remove(t.path("p/seen.hex"))
    run(t, go)
    t.check("a build that fails: nothing compiled or run", (text_of(t, "p/seen.hex"), text_of(t, "p/.blit/sim/v/last.log"), text_of(t, "p/.blit/sim/v/last.status")), (None, "fw/main.c:3:1: error: expected ;\n", "2\n"))


def test_firmware_made_once_for_a_regression(t):
    setup(t)
    design(t)
    firmware(t)
    regress_samples(t)
    t.write("p/regress.yaml", "tests: [smoke]\nseeds: [5, 6]\nconfigs: [v, rtl]\n")
    go = "command:Run a regression…;frame;key:return;svwait;frame;svdump"
    got = run(t, go)
    t.check("all passed", "4 jobs: 4 passed, 0 failed" in got[-1] or got[-1], True)
    t.check("built once, for both configurations", (text_of(t, "p/fw/built"), text_of(t, "p/seen.hex")), ("built\n", "00a00513\n00000073\n00000000\n00000000\n"))
    os.remove(t.path("p/seen.hex"))
    t.write("p/fw/build.sh", "echo built >>fw/built\necho 'Error: no compiler for the firmware'\nexit 2\n")
    got = run(t, go)
    t.check("one that fails: every job says why", (got[-1].count("what comes before the compile failed: Error: no compiler for the firmware"), "0 passed, 4 failed" in got[-1]), (4, True))
    t.check("tried once, nothing compiled", (text_of(t, "p/fw/built"), text_of(t, "p/seen.hex")), ("built\nbuilt\n", None))


def regress_samples(t):
    passed = sample(t, "pass", "UVM_INFO tb.sv(10) @ 0: reporter [RNTST] Running test\n--- UVM Report Summary ---\nUVM_ERROR :    0\nUVM_FATAL :    0\n")
    bad1 = sample(t, "bad1", "UVM_ERROR tb/scb.sv(40) @ 1250: uvm_test_top.env.scb [MISMATCH] exp 0x1f got 0x2e\nUVM_ERROR :    1\nUVM_FATAL :    0\n")
    bad2 = sample(t, "bad2", "UVM_ERROR tb/scb.sv(40) @ 990: uvm_test_top.env.scb [MISMATCH] exp 0x03 got 0x07\nUVM_ERROR :    1\nUVM_FATAL :    0\n")
    t.write("fake/Vtb.case", "*seed+1*BURST=4* %s\n*seed+2*BURST=4* %s\n* %s\n" % (bad1, bad2, passed))


def test_regression(t):
    # Two tests by two seeds on two workers, compiled once; the failures
    # grouped by their first error, numbers masked; a job's log; the failed
    # ones again, exactly; the two kept runs compared.
    setup(t)
    design(t)
    configs(t, "v")
    builds(t)
    regress_samples(t)
    t.write("p/regress.yaml", REGRESS)
    got = run(t, "command:Run a regression…;frame;key:return;svwait;frame;svdump")
    dash = got[-1]
    t.check("its counts", "4 jobs: 2 passed, 2 failed" in dash, True)
    t.check("one cause for both", "| Failures by first error (1) |  2 UVM_ERROR [MISMATCH] exp <h> got <h> stress.1.v, stress.2.v |" in dash, True)
    t.check("each job", re.findall(r"(passed|failed) (\S+)", dash.split("| Jobs |")[1]), [("passed", "smoke.1.v"), ("passed", "smoke.2.v"), ("failed", "stress.1.v"), ("failed", "stress.2.v")])
    logs = sorted(os.listdir(t.path("p/.blit/regress")))
    t.check("kept: the run and its logs", len([l for l in logs if l.endswith(".json")]), 1)
    # Enter on a job: its log; R: the failed ones again.
    got = run(t, "command:Show a kept regression run…;frame;key:return;frame;vim:11G;key:return;frame;svdump")
    t.check("a job's log", got[-1].startswith("Log: stress.1.v |") and "[MISMATCH] exp 0x1f got 0x2e" in got[-1], True)
    got = run(t, "command:Show a kept regression run…;frame;key:return;frame;key:shift+r;svwait;frame;svdump")
    t.check("the failed ones again", "Regression nightly (failed again)" in got[-1] and "2 jobs: 0 passed, 2 failed" in got[-1], True)
    # Both are among the recent runs; the first, with its four jobs, again from there.
    runs = lambda out: [l for l in out if l.startswith("runs: ")][-1][6:].split(" | ")
    got = run(t, "command:Show the recent runs;runswait;frame;runsdump;key:Down;key:shift+r;svwait;frame;svdump;runsended;runsdump")
    t.check("kept, with how many passed", runs([l for l in got if l.startswith("runs: ")][:1]), ["sim Regression nightly (failed again) 0 passed, 2 failed", "sim Regression nightly 2 passed, 2 failed"])
    t.check("the same jobs again", ("4 jobs: 2 passed, 2 failed" in "".join(got), runs(got)[0]), (True, "sim Regression nightly 2 passed, 2 failed"))
    # Fixed now: compared with the first run.
    t.write("fake/Vtb.case", "* %s\n" % t.path("samples", "pass.txt"))
    got = run(t, "command:Run a regression…;frame;key:return;svwait;frame;key:c;frame;text:nightly;key:return;frame;svdump")
    t.check("compared", "Passing now, failed then (2) |  stress.1.v |  stress.2.v" in got[-1], True)


def test_a_kept_run_in_a_tab_of_its_own(t):
    # A kept run opens beside the last one's dashboard, which stays; a file
    # that cannot be read is left out of the list, the others in their places;
    # c compares the run in the tab in front.
    setup(t)
    design(t)
    configs(t, "v")
    builds(t)
    regress_samples(t)
    t.write("p/regress.yaml", REGRESS)
    run(t, "command:Run a regression…;frame;key:return;svwait;frame")
    t.write("p/.blit/regress/99999999-000000.json", "{ cut short")
    t.write("fake/Vtb.case", "* %s\n" % t.path("samples", "pass.txt"))
    got = run(t, "command:Run a regression…;frame;key:return;svwait;frame;command:Show a kept regression run…;frame;key:down;key:return;frame;svdump;tabsdump;"
                 "key:c;frame;key:down;key:return;frame;svdump")
    dumps = [l for l in got if l.startswith("Regression: nightly (")]
    t.check("the older of the two, as chosen", bool(dumps) and "4 jobs: 2 passed, 2 failed" in dumps[0], True)
    t.check("both tabs there", len(re.findall(r"Regression: nightly", [l for l in got if not l.startswith("Regression") and "Regression: nightly (" in l][0])), 2)
    t.check("compared: the kept one in front with the newer", "Failing now, passed then (2) |  stress.1.v " in got[-1], True)


def test_a_run_while_a_regression_goes_on(t):
    # "Run the simulation…" builds in its configuration's folder, which a
    # regression's jobs run from: refused till that has ended, and said.
    setup(t)
    design(t)
    configs(t, "v")
    t.write("bin/Vslow", "#!/bin/sh\nsleep 2\n", 0o755)
    t.write("fake/verilator.files", "%s .blit/sim/v/obj_dir/Vtb\n" % t.path("bin", "Vslow"))
    t.write("p/regress.yaml", "tests: [smoke]\nseeds: [5]\n")
    ask = "command:Run the simulation…;frame;text:smoke 7;key:return;frame;toastdump;"
    got = run(t, "command:Run a regression…;frame;key:return;frame;%ssvwait;frame;svdump;%sbuildwait" % (ask, ask))
    t.check("said while it runs", "A regression is running with v's build" in "".join(got), True)
    t.check("the regression's job as it was", "1 jobs: 1 passed, 0 failed" in "".join(got), True)
    t.check("run once it has ended", os.path.exists(t.path("p/.blit/sim/v/last.log")), True)


def test_a_project_on_another_machine(t):
    # Its .blit/sim.json is there: not said to be missing, but that simulations run on this machine alone.
    setup(t)
    design(t)
    configs(t, "v")
    t.write("home/.keep", "")
    p = "ssh://box" + t.path("p")
    got = t.once("workdir:%s;remotewait;frame;command:Run the simulation…;frame;toastdump" % p, size="1600x900", env={"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.path("home")})
    t.check("said", ("run on this machine" in got[-1], "No .blit/sim.json" in "".join(got)), (True, False))


def test_the_error_at_a_long_logs_end(t):
    # A job that prints more than 64 MB before its error: failed, by that error.
    setup(t)
    design(t)
    configs(t, "v")
    t.write("bin/Vlong", "#!/bin/sh\nhead -c 70000000 /dev/zero | tr '\\0' 'x' | fold -w 1000\necho\necho '%Error: tb.sv:12: Assertion failed in TOP.tb.a_ok'\n", 0o755)
    t.write("fake/verilator.files", "%s .blit/sim/v/obj_dir/Vtb\n" % t.path("bin", "Vlong"))
    t.write("p/regress.yaml", "tests: [smoke]\nseeds: [5]\n")
    got = run(t, "command:Run a regression…;frame;key:return;svwait;frame;svdump")
    t.check("failed, by its last line", "failed smoke.5.v" in got[-1] and "%Error: tb.sv:12: Assertion failed in TOP.tb.a_ok" in got[-1], True)


FAKE_VSIM = r"""#!/bin/sh
# Questa's tools, as a stand-in: vsim's arguments kept, and the VCD its script names written.
[ "$(basename "$0")" = vsim ] || exit 0
echo "$*" >> "$VSIM_LOG"
to=$(echo "$*" | sed -n 's/.*vcd file {\([^}]*\)}.*/\1/p')
n=$(wc -l < "$VSIM_LOG")
printf '$timescale 1ns $end\n$scope module tb $end\n$var wire 8 ! q $end\n$upscope $end\n$enddefinitions $end\n#0\nb%d !\n#10\nb0 !\n' "$(echo "$n" | sed s,2,101,)" > "$to"
"""


def test_rerun_on_save_runs_the_configuration_again(t):
    # "Rerun the simulation on each save" after "Run the simulation…" in a
    # configuration whose waves blit has written (Questa's): that run again, with
    # its test and its seed, its waves compared with the run before.
    setup(t)
    design(t)
    for tool in ("vlib", "vmap", "vlog", "vopt", "vsim"):
        t.write("bin/" + tool, FAKE_VSIM, 0o755)
    t.env["VSIM_LOG"] = t.path("vsim.log")
    t.write("p/.blit/sim.json", '{ "active": "q", "configs": [ { "name": "q", "simulator": "questa", "filelists": ["rtl.f", "tb/tb.f"], "top": "tb", "bin": "%s" } ] }\n' % t.path("bin"))
    ended = "buildwait;simwait;wavewait;frame"
    got = run(t, "command:Run the simulation…;frame;text:smoke 7;key:return;%s;command:Rerun the simulation on each save (on or off);open:%s;frame;text:// a;key:return;key:cmd+s;frame;%s;"
                 "open:%s;frame;wavedump" % (ended, t.path("p/rtl/dut.sv"), ended, t.path("p/.blit/sim/q/waves.vcd")))
    ran = open(t.path("vsim.log")).read().splitlines()
    t.check("run twice, the same", (len(ran), len(set(ran)), "-sv_seed 7" in ran[0] and "+UVM_TESTNAME=smoke" in ran[0]), (2, 1, True))
    t.check("its waves compared with the run before", got[-1].strip(), ">tb.q = 05 hex (kept 01) differs")


def test_regression_compile_fails(t):
    # A configuration that does not compile: its jobs fail with the compile's first error, and run not.
    setup(t)
    design(t)
    configs(t, "v")
    t.write("fake/verilator.out", sample(t, "nobuild", "%Error: rtl/dut.sv:2:3: syntax error, unexpected assign\n@exit 1\n") + "\n")
    t.write("p/regress.yaml", "tests: [smoke]\nseeds: [5]\n")
    got = run(t, "command:Run a regression…;frame;key:return;svwait;frame;svdump")
    t.check("the compile's error", "failed smoke.5.v" in got[-1] and "the compile failed: %Error: rtl/dut.sv:2:3: syntax error" in got[-1], True)


LOG = """UVM_INFO tb/top.sv(12) @ 0: reporter [RNTST] Running test base_test...
UVM_INFO tb/env.sv(30) @ 100: uvm_test_top.env.agent [CFG] agent ready, seed=4242
UVM_WARNING tb/env.sv(44) @ 200: uvm_test_top.env.scb [SLOW] queue at 12
UVM_ERROR tb/scb.sv(40) @ 1250: uvm_test_top.env.scb [MISMATCH] exp 0x1f got 0x2e
plain text from $display
--- UVM Report Summary ---
UVM_ERROR :    1
"""


def test_log(t):
    # A log: severities, filtered, a component; Enter on a line goes to its source.
    setup(t)
    t.write("p/tb/scb.sv", "\n" * 39 + "    `uvm_error(\"MISMATCH\", ...)\n")
    t.write("p/sim.log", LOG)
    got = run(t, "command:Open a simulation log…;frame;key:return;frame;svdump;key:v;key:v;frame;svdump;key:shift+f;key:c;frame;text:agent;key:return;frame;svdump")
    t.check("whole", got[-3].count(" | "), 9)
    t.check("warnings and worse", got[-2].split(" | ")[3:], ["UVM_WARNING tb/env.sv(44) @ 200: uvm_test_top.env.scb [SLOW] queue at 12", "UVM_ERROR tb/scb.sv(40) @ 1250: uvm_test_top.env.scb [MISMATCH] exp 0x1f got 0x2e", "UVM_ERROR : 1"])
    t.check("one component", got[-1].split(" | ")[3:], ["UVM_INFO tb/env.sv(30) @ 100: uvm_test_top.env.agent [CFG] agent ready, seed=4242"])
    got = run(t, "command:Open a simulation log…;frame;key:return;frame;vim:6G;key:return;frame;tabsdump;vimdump")
    t.check("Enter: its file(line)", "scb.sv" in got[-2] and "uvm_error" in got[-1], True)


def test_a_log_longer_than_is_read(t):
    # A log of more lines than its tab takes: said at its top, by its count.
    setup(t)
    t.write("p/sim.log", "x\n" * 999_999 + "UVM_ERROR tb.sv(1) @ 5: a [A] in\nUVM_ERROR tb.sv(1) @ 9: a [A] out\n")
    show = "command:Open a simulation log…;frame;key:return;frame;key:v;key:v;key:v;frame;svdump"
    got = run(t, show)[-1].split(" | ")
    t.check("said", got[2], "Only its first 1000000 lines are read: the log is longer, and what comes after them is not counted here")
    t.check("those read", got[4:], ["UVM_ERROR tb.sv(1) @ 5: a [A] in"])
    t.write("p/sim.log", "x\n" * 999_999 + "UVM_ERROR tb.sv(1) @ 5: a [A] in\n")
    t.check("one that is read whole: nothing said", "Only its first" in run(t, show)[-1], False)


def test_a_source_by_its_name_alone(t):
    # A log's line names its source with no folder: found among files whose names end the same.
    setup(t)
    for name in ("a/my_scb.sv", "b/an_scb.sv", "c/the_scb.sv"):
        t.write("p/tb/" + name, "// not it\n")
    t.write("p/tb/d/scb.sv", "\n" * 39 + "    `uvm_error(\"MISMATCH\", ...)\n")
    t.write("p/sim.log", LOG.replace("tb/scb.sv", "scb.sv"))
    got = run(t, "command:Open a simulation log…;frame;key:return;frame;vim:6G;key:return;frame;tabsdump")
    t.check("Enter: the source of that name", (" scb.sv" in got[-1], "_scb.sv" in got[-1]), (True, False))


def test_log_compared(t):
    # Two runs' logs compared with their times and seeds masked: only what differs otherwise.
    setup(t)
    t.write("p/a.log", "UVM_INFO @ 100: x [A] seed=1 started\nUVM_INFO @ 200: x [B] sent 4\n")
    t.write("p/b.log", "UVM_INFO @ 150: x [A] seed=99 started\nUVM_INFO @ 260: x [B] sent 5\n")
    got = run(t, "command:Open a simulation log…;frame;text:a.log;key:return;frame;key:d;frame;text:b.log;key:return;hexdiffwait;frame;hexdiffdump")
    t.check("one line differs (the count sent), not the first (its time and seed)", got[-1].split(" | ")[0], "1 change")


VCD = """$timescale 1ns $end
$scope module tb $end
$var wire 1 ! clk $end
$upscope $end
$enddefinitions $end
#0
0!
#50
1!
#100
0!
#150
1!
"""


def test_assertions_over_the_waves(t):
    setup(t)
    t.write("p/w.vcd", VCD)
    t.write("p/run.log", "[50] %Error: tb.sv:3: Assertion failed in TOP.tb.a_q: q stuck\n[100] %Error: tb.sv:3: Assertion failed in TOP.tb.a_q: q stuck\n")
    got = run(t, "wavewait;command:Open a simulation log…;frame;text:run.log;key:return;frame;key:a;frame;svdump;key:t;frame;wavewait;wavedump", t.path("p/w.vcd"))
    t.check("listed", "tb.a_q 2 failed first at 50" in got[-3], True)
    t.check("t: its first failure", got[-2].split(",")[1], " cursor 50 ns")
    got = run(t, "wavewait;command:Open a simulation log…;frame;text:run.log;key:return;frame;key:a;frame;key:cmd+1;frame;wavedump", t.path("p/w.vcd"))
    t.check("over the waves", "assertions failed a_q@50 ns a_q@100 ns" in J(got), True)
    # Their row under the ruler: a mark each, a click going to the nearest, ]a and [a.
    shown = "wavewait;command:Open a simulation log…;frame;text:run.log;key:return;frame;key:a;frame;key:cmd+1;frame;wavewait"
    got = run(t, shown + ";wavedump:fails", t.path("p/w.vcd"))
    row = next(l for l in got if l.startswith("fails:"))
    t.check("a row of their own, a mark for each", re.sub(r" x \d+", " x X", re.sub(r"y \d+", "y Y", row)), "fails: row at y Y | a_q@50 ns x X | a_q@100 ns x X")
    y = int(re.search(r"y (\d+)", row).group(1))
    x = int(row.rsplit(" x ", 1)[1])
    got = run(t, shown + ";click:%d,%d;release;frame;wavedump" % (x // 2 + 3, y // 2), t.path("p/w.vcd"))
    t.check("a click on the row: the cursor to the failure nearest it, named", [l for l in got if "Assertion failed: a_q" in l] + [next(l for l in got if l.startswith("w.vcd:")).split(",")[1]], ["blit: Assertion failed: a_q at 100 ns", " cursor 100 ns"])
    x0 = int(row.split(" x ")[1].split(" ")[0])
    got = run(t, shown + ";click:%d,%d;release;frame;key:];key:a;frame;key:];key:a;frame;key:[;key:a;frame;key:[;key:a;frame;wavedump" % (x0 // 2, y // 2), t.path("p/w.vcd"))
    t.check("]a and [a (from the first failure): the next and the previous", [l for l in got if "ssertion" in l and l.startswith("blit:")] + [next(l for l in got if l.startswith("w.vcd:")).split(",")[1]],
            ["blit: Assertion failed: a_q at 50 ns", "blit: Assertion failed: a_q at 100 ns", "blit: No failed assertion after the cursor", "blit: Assertion failed: a_q at 50 ns", "blit: No failed assertion before the cursor", " cursor 50 ns"])


COV_SV = """class cov_c;
  covergroup cg_alu;
    op: coverpoint op_q { bins add = {0}; bins sub = {1}; }
    size: coverpoint size_q;
    op_x_size: cross op, size;
  endgroup
endclass
"""

COV_TXT = """Covergroup type: cg_alu
  Coverpoint op
    bin add 4 1
    bin sub 0 1
  Coverpoint size
    bin small 3 1
    bin big 2 1
  Cross op_x_size
    bin <add,small> 3 1
    bin <add,big> 0 1
    bin <sub,small> 1 1
"""


def covers(rows):
    """coverage.dat as Verilator writes it for the covers put beside the assertions: (line, label, scope, hits)."""
    return "# SystemC::Coverage-3\n" + "".join("C '\x01f\x02rtl/fifo.sv\x01l\x02%d\x01n\x0216\x01t\x02user\x01page\x02v_user/fifo\x01o\x02%s\x01h\x02%s.%s' %d\n" % (l, o, h, o, n) for l, o, h, n in rows)


FIFO = """module fifo(input logic clk, rst_n, push, full, err);
  a_over: assert property (@(posedge clk) disable iff (!rst_n) full |-> !push)
    else $error("pushed while full");
  a_err: assert property (@(posedge clk) err |=> !err);
  a_ok: assert property (@(posedge clk) !(push && err));
endmodule
"""

QUESTA_REPORT = """Assertion Coverage:
    Assertions                       3         1         2    33.33%%
--------------------------------------------------------------------------------------------------------------------------------
Name                 File(Line)                   Failure      Pass     Vacuous    Disable    Attempt     Active Peak Active ATV
                                                  Count        Count    Count      Count      Count       Count  Count          
--------------------------------------------------------------------------------------------------------------------------------
/tb/dut/a_over       rtl/fifo.sv(2)                      %d          %d         56          0         61          0           1 off
/tb/dut/a_err        rtl/fifo.sv(4)                      0          0         61          0         61          0           1 off
/tb/dut/a_ok         rtl/fifo.sv(5)                      0         61          0          0         61          0           1 off

TOTAL ASSERTION COVERAGE: 33.33%%  ASSERTIONS: 3
"""


def grid_setup(t):
    """Two simulators' stand-ins: Verilator's (its preprocessor, its build, the
    program it makes, which writes the coverage.dat of the seed it is given)
    and Questa's (its assertion report where its -do says). Each run's
    command line is kept in fake/ran."""
    setup(t)
    t.write("p/rtl.f", "rtl/fifo.sv\n")
    t.write("p/rtl/fifo.sv", FIFO)
    t.write("p/.blit/sim.json", """{ "active": "v", "configs": [
    { "name": "v", "simulator": "verilator", "filelists": ["rtl.f"], "top": "tb", "bin": "%s" },
    { "name": "q", "simulator": "questa", "filelists": ["rtl.f"], "top": "tb", "bin": "%s" } ] }
""" % (t.path("bin"), t.path("bin")))
    t.write("p/regress.yaml", "name: nightly\nworkers: 2\nseeds: [1, 2]\ntests:\n  - name: smoke\n    configs: [v]\n  - name: stress\n    configs: [q]\n")
    fake = t.path("fake")
    t.write("bin/verilator", """#!/bin/sh
for a in "$@"; do case "$a" in
    -E) echo '`line 1 "rtl/fifo.sv" 0'; cat rtl/fifo.sv; exit 0 ;;
    --coverage-user) grep -q 'blit_t_a_over: cover property' .blit/sim/v/counted.sv || exit 1; echo counted >> "%s/ran" ;;
esac; done
mkdir -p .blit/sim/v/obj_dir && cp "%s" .blit/sim/v/obj_dir/Vtb
""" % (fake, t.path("bin/Vtb")), 0o755)
    t.write("bin/Vtb", """#!/bin/sh
echo "Vtb $*" >> "%s/ran"
for a in "$@"; do case "$a" in
    +verilator+seed+*) seed=${a##*+} ;;
    +verilator+coverage+file+*) out=${a#+verilator+coverage+file+} ;;
esac; done
cat "%s/log.$seed"
[ -n "$out" ] && cp "%s/cov.$seed" "$out"
exit 0
""" % (fake, fake, fake), 0o755)
    for name in ("vlib", "vlog"):
        t.write("bin/" + name, "#!/bin/sh\nexit 0\n", 0o755)
    t.write("bin/vsim", """#!/bin/sh
echo "vsim $*" >> "%s/ran"
out=$(echo "$*" | sed -n 's/.*-output {\\([^}]*\\)}.*/\\1/p')
seed=$(echo "$*" | sed -n 's/.*-sv_seed \\([0-9]*\\).*/\\1/p')
[ "$seed" = 2 ] && echo '# ** Error: pushed while full' && echo '#    Time: 345 ns Started: 345 ns  Scope: tb.dut.a_over File: rtl/fifo.sv Line: 3'
cp "%s/q.$seed" "$out"
""" % (fake, fake), 0o755)
    t.write("fake/q.1", QUESTA_REPORT % (0, 4))
    t.write("fake/q.2", QUESTA_REPORT % (1, 3))
    fails(t, "2")
    t.write("fake/log.1", "- tb.sv:30: Verilog $finish\n")
    t.write("fake/cov.1", covers([(2, "blit_t_a_over", "tb.dut", 0), (4, "blit_t_a_err", "tb.dut", 0), (5, "blit_t_a_ok", "tb.dut", 1500)]))
    t.write("fake/cov.2", covers([(2, "blit_t_a_over", "tb.dut", 5), (4, "blit_t_a_err", "tb.dut", 0), (5, "blit_t_a_ok", "tb.dut", 1500)]))


def fails(t, seed):
    t.write("fake/log." + seed, "started\n[415] %Error: fifo.sv:3: Assertion failed in tb.dut.a_over: pushed while full\n[425] %Error: fifo.sv:3: Assertion failed in tb.dut.a_over: pushed while full\n")


def grid_rows(dump):
    """The grid's lines from its headings on, and what is said of the cell at the cursor."""
    parts = [p.strip() for p in dump.split(" | ")]
    at = next(i for i, p in enumerate(parts) if p.startswith("seed"))
    return [p for p in parts[at - 1 : -1] if p], parts[-1]


def test_assertions_across_seeds(t):
    # A regression in two simulators, one that counts what triggers an
    # assertion itself (Questa) and one whose sources are given covers for it
    # (Verilator): one grid, what failed first, then what no seed triggered.
    grid_setup(t)
    got = run(t, "command:Run a regression…;frame;key:return;svwait;frame;key:a;svwait;frame;svdump;key:f;frame;svdump;key:f;frame;key:c;frame;svdump")
    rows, said = grid_rows(got[-3])
    t.check("the grid", rows, ["smoke · v stress · q", "seed 1 2 1 2", "the run ✓ ✗ ✓ ✗", "Failed (1)", "tb.dut.a_over ○ ✗2 ✓4 ✗1", "Never triggered, in any run (1)", "tb.dut.a_err ○ ○ ○ ○", "The rest (1)", "tb.dut.a_ok ✓1.5k ✓1.5k ✓61 ✓61"])
    t.check("on the first failure", said, "at the cursor: tb.dut.a_over, smoke seed 2 (v): failed 2 times, first at 415: pushed while full")
    t.check("its counts first", "Assertions across seeds · 1 failed, 1 never triggered, of 3 · 4 jobs · nightly" in got[-3], True)
    t.check("the failed and the never triggered alone", grid_rows(got[-2])[0][-2:], ["Never triggered, in any run (1)", "tb.dut.a_err ○ ○ ○ ○"])
    t.check("the marks alone", grid_rows(got[-1])[0][4], "tb.dut.a_over ○ ✗ ✓ ✗")
    ran = open(t.path("fake/ran")).read()
    t.check("compiled with the covers once, both asked for the counts", (ran.count("counted\n"), len(re.findall(r"Vtb .*\+verilator\+coverage\+file\+\S+/smoke\.\d\.v/coverage\.dat", ran)), len(re.findall(r"vsim .*-output \{\S+/stress\.\d\.q/assertions\.txt\}", ran))), (1, 2, 2))
    # From a cell: its log at the failure; from a name: its source; another cell, and the names.
    grid = "command:Show the assertions across seeds;frame;svwait;frame;"
    got = run(t, grid + "key:return;frame;svdump;" + grid + "vim:0;frame;svdump;key:return;frame;settle;tabsdump")
    t.check("the cell's log", got[0].startswith("Log: smoke.2.v |"), True)
    t.check("what a name is", got[1].split(" | ")[-1], "at the cursor: fifo.sv:2  failed in 2, held in 1, never triggered in 1 of 4 jobs")
    t.check("its source", "fifo.sv" in got[-1], True)


def test_cell_runs_again(t):
    # r on a cell: that test with that seed again, in its simulator, counted
    # as before; the design fixed meanwhile, its column is what came of it.
    grid_setup(t)
    run(t, "command:Run a regression…;frame;key:return;svwait")
    t.write("fake/log.2", "- tb.sv:30: Verilog $finish\n")
    t.write("fake/ran", "")
    got = run(t, "command:Show the assertions across seeds;frame;svwait;frame;key:r;frame;svwait;buildwait;frame;svwait;frame;command:Show the assertions across seeds;frame;svdump")
    rows, said = grid_rows(got[-1])
    ran = open(t.path("fake/ran")).read().splitlines()
    t.check("run with its test and its seed", len(ran) == 2 and ran[0] == "counted" and "+verilator+seed+2" in ran[1] and "+UVM_TESTNAME=smoke" in ran[1], True)
    t.check("its column", rows[2:5], ["the run ✓ ✓ ✓ ✗", "Failed (1)", "tb.dut.a_over ○ ✓5 ✓4 ✗1"])
    t.check("said at the top", "1 run again, shown as that came out" in got[-1], True)
    t.check("the cursor stays on its cell", said, "at the cursor: tb.dut.a_over, smoke seed 2 (v): triggered 5 times, held")
    t.check("the kept run is as it was", '"failed"' in open([os.path.join(t.path("p/.blit/regress"), f) for f in os.listdir(t.path("p/.blit/regress")) if f.endswith(".json")][0]).read(), True)
    # The commercial one's: the last cell of the row.
    t.write("fake/ran", "")
    run(t, "command:Show the assertions across seeds;frame;svwait;frame;key:end;key:left;key:r;frame;svwait;buildwait;frame;svwait")
    ran = open(t.path("fake/ran")).read().splitlines()
    t.check("in Questa", len(ran) == 1 and ran[0].startswith("vsim ") and "-sv_seed 2" in ran[0] and "+UVM_TESTNAME=stress" in ran[0], True)


def test_triggers_that_cannot_be_counted(t):
    # Verilator without the options that count (an old one): the plain build
    # runs, and the grid says that it knows only which failed.
    grid_setup(t)
    t.write("bin/verilator", open(t.path("bin/verilator")).read().replace("-E) ", "-E) exit 1; "), 0o755)
    t.write("fake/cov.1", "# SystemC::Coverage-3\n")
    t.write("fake/cov.2", "# SystemC::Coverage-3\n")
    t.write("p/regress.yaml", "tests: [smoke]\nseeds: [1, 2]\n")
    got = run(t, "command:Run a regression…;frame;key:return;svwait;frame;key:a;svwait;frame;svdump")
    t.check("run all the same", grid_rows(got[-1])[0][1:], ["seed 1 2", "the run ✓ ✗", "Failed (1)", "tb.dut.a_over · ✗2"])
    t.check("and said", "These results do not say how often an assertion was triggered, only which failed" in got[-1], True)


OSVVM_LOG = """%%%%   20.0 ns    Alert   ERROR     in TB: Rx,   Received %d
%%%%   60.0 ns    DONE    FAILED    tbo  Total Error(s) = 1  Failures: 0  Errors: 1  Warnings: 0  Passed: 6  Affirmations Checked: 7
%%%%    TB            Failures: 0  Errors: 1  Warnings: 0  Passed: 0
%%%%      Rx          Failures: 0  Errors: 1  Warnings: 0  Passed: 6
%%%%      Parity      Failures: 0  Errors: 0  Warnings: 0  Passed: 0
"""

UVVM_LOG = """UVVM: ID_POS_ACK                        10.0 ns  RX                             check_value(int, 20) => OK. Value was 20. 'x read back'
UVVM: >> Simulation SUCCESS: No mismatch between counted and expected serious alerts
"""

XCELIUM_LOG = """xmsim: *E,ASRTST (./rtl/fifo.sv,3): (time 345 NS) Assertion tb.dut.a_over has failed
xcelium> assertion -summary
  Disabled Finish Failed   Assertion Name 
         1      4      1   tb.dut.a_over
         1      0      0   tb.dut.a_err
"""


def test_folder_of_assertion_results(t):
    # Results of runs that blit did not make: a folder a run (its seed in the
    # folder's name), or a log a run; OSVVM's, UVVM's and Xcelium's in one grid.
    grid_setup(t)
    t.write("p/results/osv/seed_3/run.log", OSVVM_LOG % 20)
    t.write("p/results/uv_4.log", UVVM_LOG)
    t.write("p/results/uv_5.log", UVVM_LOG)
    t.write("p/results/fifo/seed_9/xrun.log", XCELIUM_LOG)
    t.write("p/results/fifo/seed_9/build.txt", "nothing of note\n")
    t.write("fake/log.9", "- tb.sv:30: Verilog $finish\n")
    t.write("fake/cov.9", covers([(2, "blit_t_a_over", "tb.dut", 4)]))
    got = run(t, "command:Open a folder of assertion results…;frame;text:results/;key:return;frame;svwait;frame;svdump;key:r;frame;svwait;buildwait;frame;svwait;frame;command:Show the assertions across seeds;frame")
    rows, said = grid_rows(got[-1])
    t.check("the grid", rows, ["uv fifo osv", "seed 4 5 9 3", "the run ✓ ✓ ✗ ✗", "Failed (2)", "TB.Rx · · · ✗1", "tb.dut.a_over · · ✗1 ·", "Never triggered, in any run (2)", "TB.Parity · · · ○", "tb.dut.a_err · · ○ ·", "The rest (1)", "RX: x read back ✓1 ✓1 · ·"])
    t.check("the cell", said, "at the cursor: TB.Rx, osv seed 3: failed once, first at 20.0 ns: Received 20")
    ran = open(t.path("fake/ran")).read()
    t.check("run again in the active configuration", "+verilator+seed+3" in ran and "+UVM_TESTNAME=osv" in ran, True)


def test_coverage(t):
    setup(t)
    t.write("p/tb/cov.sv", COV_SV)
    t.write("p/tb/files.f", "")
    t.write("p/cov_report.txt", COV_TXT)
    got = run(t, "command:Load functional coverage…;frame;key:return;svwait;frame;svdump")
    t.check("read", got[-1].split(" | ")[:5], ["Coverage: cov_report.txt", "Functional coverage 71.4% · 5 of 7 bins · cov_report.txt", "Enter the coverpoint in the source · x a cross as a matrix", "", " 71.4% cg_alu 5/7"])
    got = run(t, "command:Load functional coverage…;frame;key:return;svwait;frame;vim:G;key:x;frame;svdump")
    t.check("a cross", got[-1].split(" | ")[4:], [" small big", "add 3 0", "sub 1 ·"])
    got = run(t, "command:Load functional coverage…;frame;key:return;svwait;frame;key:cmd+1;frame;frame;svdump", t.path("p/tb/cov.sv"))
    t.check("after the lines", got[-1], "notes | 3: 50% 1/2 · sub 0 | 4: 100% 2/2 | 5: 67% 2/3 · <add,big> 0")


LOAD = "command:Load functional coverage…;frame;"
VCOVER = """#!/bin/sh
# vcover's stand-in: a database BASE.ucdb is what FAKE/BASE.* say of it.
cmd=$1; shift
while [ $# -gt 0 ]; do case "$1" in
    -output) out=$2; shift ;;
    -testextract) test=.$2; shift ;;
    -code) shift ;;
    -xml) xml=1 ;;
    -*) ;;
    *) db=$1 ;;
esac; shift; done
b=$FAKE_SIM/$(basename "$db" .ucdb)
[ -f "$b.txt" ] || { echo "** Error: (vcover-6821) Unable to checkout a license."; exit 1; }
case "$cmd" in
    testnames) echo "QuestaSim-64 vcover 2024.1 Coverage Utility"; cat "$b.tests" ;;
    report) if [ -n "$xml" ]; then cp "$b.xml" "$out"; else cp "$b$test.txt" "$out"; fi ;;
esac
"""
NVC = """#!/bin/sh
# nvc's stand-in.
for a in "$@"; do case "$a" in --format=*) f=${a#--format=} ;; -*) ;; *) out=$db; db=$a ;; esac; done
cp "$FAKE_SIM/$(basename "$db" .ncdb).$f" "$out"
"""


def questa_text(bins):
    """vcover's report of cg_alu: each bin's hits ("hit": of one test, which does not say how often)."""
    out = "COVERGROUP COVERAGE:\n----\n TYPE /cov_pkg/cov_c/cg_alu   50.00%  100  -  Uncovered\n"
    for point, names in (("Coverpoint op", ("add", "sub")), ("Coverpoint size", ("small", "big")), ("Cross op_x_size", ("<add,small>", "<add,big>", "<sub,small>"))):
        out += "    %s   50.00%%  100  -  Uncovered\n" % point
        for n in names:
            h = bins.get(n, 0)
            out += "        bin %s   %s   1   -   %s\n" % (n, h, "Covered" if h else "ZERO")
    return out + "\nTOTAL COVERGROUP COVERAGE: 50.00%  COVERGROUP TYPES: 1\n"


ALU = {"add": 4, "small": 3, "big": 2, "<add,small>": 3, "<sub,small>": 1}


def databases(t):
    setup(t)
    configs(t, "v")
    t.write("p/rtl.f", "")
    t.write("p/tb/tb.f", "tb/cov.sv\n")
    t.write("p/tb/cov.sv", COV_SV)
    t.write("bin/vcover", VCOVER, 0o755)
    t.write("bin/nvc", NVC, 0o755)


def bins(dump):
    """The bins of a coverage tab: name and hits, with who reached each."""
    return [l.strip() for l in dump.split(" | ") if re.match(r" *(<?\w+(,\w+>)?) \d+( |$)", l) and "%" not in l and " bin" not in l]


def test_a_ucdb_has_its_reports_bins(t):
    # The database, read through the vendor's export, shows the bins its text
    # report does, with the tests in it that reached each, and its lines.
    databases(t)
    t.write("fake/alu.txt", questa_text(ALU))
    t.write("fake/alu.tests", "smoke_1\nrandom_2\n")
    t.write("fake/alu.smoke_1.txt", questa_text({"add": "hit", "small": "hit", "<add,small>": "hit"}))
    t.write("fake/alu.random_2.txt", questa_text({"add": "hit", "big": "hit", "<sub,small>": "hit"}))
    t.write("fake/alu.xml", '<coverage_report><sourceTable files="1"><fileMap fn="0" path="/farm/work/tb/cov.sv"/></sourceTable><instanceData path="/top"><stmt fn="0" ln="3" st="1" hits="4"/><stmt fn="0" ln="4" st="1" hits="0"/></instanceData></coverage_report>')
    t.write("p/alu.ucdb", "a database")
    t.write("text/alu_cov.txt", questa_text(ALU))
    got = run(t, LOAD + "key:return;svwait;frame;svdump;vim:gg;vim:/add <CR>;key:t;frame;key:down;key:return;frame;svdump")
    said = got[0]
    t.check("its total", said.split(" | ")[1], "Functional coverage 71.4% · 5 of 7 bins · alu.ucdb · 2 runs merged")
    t.check("its lines", "Lines run 50.0% · 1 of 2 · in the gutter of 1 file" in said, True)
    t.check("its tests", said.split(" | Runs | ")[1].split(" | ")[:2], [" smoke_1 3 bins, 2 by it alone", " random_2 3 bins, 2 by it alone"])
    t.check("who reached each", bins(said), ["add 4 smoke_1, random_2", "sub 0", "small 3 smoke_1", "big 2 random_2", "<add,small> 3 smoke_1", "<add,big> 0", "<sub,small> 1 random_2"])
    one = got[-1]
    t.check("one test alone", (one.split(" | ")[1].split(" · ")[-1], bins(one)), ("only random_2", ["add 1", "sub 0", "small 0", "big 1", "<add,small> 0", "<add,big> 0", "<sub,small> 1"]))
    t.check("nothing of the tool's left", [f for d, _, fs in os.walk(t.dir) for f in fs if f in ("bins.txt", "lines.xml")], [])
    # The same database's text report.
    shutil.move(t.path("text/alu_cov.txt"), t.path("p/alu_cov.txt"))
    os.remove(t.path("p/alu.ucdb"))
    got = run(t, LOAD + "key:return;svwait;frame;svdump")
    t.check("the text report's are the same", bins(got[-1]), [" ".join(b.split()[:2]) for b in bins(said)])


def test_another_simulators_database(t):
    # nvc's (what a real one exported of a small design), beside its report.
    databases(t)
    t.write("p/tb/tb.vhd", "\n" * 60)
    xml = '<?xml version="1.0"?>\n<scope name="WORK"><scope name="TB" block_name="TB-SIM" file="tb.vhd" line="35"><scope name="C_FULL" line="52"><functional hier="WORK.TB.C_FULL" data="0"/></scope><scope name="C_UP3" line="54"><functional hier="WORK.TB.C_UP3" data="2"/></scope></scope></scope>\n'
    t.write("fake/cnt.xml", xml)
    t.write("fake/cnt.cobertura", '<?xml version="1.0"?>\n<coverage version="nvc 1.24"><sources><source>.</source></sources><packages><package name="WORK"><classes><class name="TB" filename="tb.vhd"><lines><line number="40" hits="1"/><line number="41" hits="0"/></lines></class></classes></package></packages></coverage>\n')
    t.write("p/cnt.ncdb", "a database")
    got = run(t, LOAD + "key:return;svwait;frame;svdump;key:return;frame;tabsdump")
    want = ["100.0% WORK.TB 1/2", "0.0% C_FULL 0% 0/1", "hit 0", "100.0% C_UP3 100% 1/1", "hit 2"]
    want[0] = "50.0% WORK.TB 1/2"
    shown = lambda d: [l.strip().split(" · ")[0] for l in d.split(" | ") if re.match(r" *([\d.]+% |hit )", l)]
    t.check("its covers", shown(got[0]), want)
    t.check("its lines", "Lines run 50.0% · 1 of 2 · in the gutter of 1 file" in got[0], True)
    os.remove(t.path("p/cnt.ncdb"))
    t.write("p/cnt_cov.xml", xml)
    got = run(t, LOAD + "key:return;svwait;frame;svdump")
    t.check("its report's are the same", shown(got[-1]), want)


def test_runs_merged(t):
    # A folder of runs, a database each and one whose tool is not there: that
    # is named, once, and the rest is merged, each bin with the run that reached it.
    databases(t)
    t.write("fake/a.txt", questa_text({"add": 2, "small": 1}))
    t.write("fake/b.txt", questa_text({"add": 1, "sub": 5, "big": 3}))
    for n in ("a", "b"):
        t.write("fake/%s.tests" % n, "test\n")
    t.write("p/runs/a.ucdb", "")
    t.write("p/runs/b.ucdb", "")
    t.write("p/runs/broken.ucdb", "")
    got = run(t, LOAD + "text:3 runs merged;key:return;svwait;frame;svdump;vim:gg;vim:/ a  <CR>;key:return;frame;svdump")
    t.check("what is merged", got[0].split(" | ")[1], "Functional coverage 57.1% · 4 of 7 bins · runs/ · 2 runs merged")
    t.check("each run's part", got[0].split(" | Runs | ")[1].split(" | ")[:2], [" a 2 bins, 1 by it alone", " b 3 bins, 2 by it alone"])
    t.check("who reached each", bins(got[0])[:4], ["add 3 a (2), b (1)", "sub 5 b", "small 1 a", "big 3 b"])
    t.check("what a tool said", "Not read: broken.ucdb: ** Error: (vcover-6821) Unable to checkout a license." in got[0], True)
    t.check("a run's line shows it alone", (got[-1].split(" | ")[1].split(" · ")[-1], bins(got[-1])[:4]), ("only a", ["add 2", "sub 0", "small 1", "big 0"]))
    os.makedirs(t.path("p/simv.vdb/snps"))
    os.makedirs(t.path("p/sim2.vdb/snps"))
    got = run(t, LOAD + "text:2 runs merged (.vdb;key:return;svwait;frame;svdump")
    t.check("a missing tool named", re.search(r"Not read: sim2?v?.vdb and 1 other: (urg is not installed on this \w+)\. \|  ?It reads VCS's VDB; without it, load a text or XML report", got[-1]) is not None, True)


def test_a_regressions_coverage(t):
    # v in a regression's tab: its jobs' coverage merged, by test and seed.
    grid_setup(t)
    for seed, hits in (("1", 0), ("2", 5)):
        t.write("fake/cov." + seed, covers([(2, "blit_t_a_over", "tb.dut", 1), (4, "c_err", "tb.dut", hits), (5, "c_ok", "tb.dut", 3)]))
    got = run(t, "command:Run a regression…;frame;key:return;svwait;frame;key:v;svwait;frame;svdump")
    t.check("its runs", got[-1].split(" | Runs | ")[1].split(" | ")[:2], [" smoke seed 1 1 bin", " smoke seed 2 2 bins, 1 by it alone"])
    t.check("who reached a cover", "hit 5 smoke seed 2" in got[-1] and "hit 6 smoke seed 1 (3), smoke seed 2 (3)" in got[-1] and "blit_t" not in got[-1], True)


UVM_TB = """package env_pkg;
class item extends uvm_sequence_item;
  rand bit [7:0] addr;
  rand int len;
  constraint c_lo { addr < 16; }
  constraint c_hi { addr >= 32; }
  constraint c_len { len inside {[1:8]}; }
endclass
class drv extends uvm_driver #(item);
  virtual bus_if vif;
  function void build_phase(uvm_phase phase);
    void'(uvm_config_db#(virtual bus_if)::get(this, "", "vif", vif));
  endfunction
endclass
class fast_drv extends drv;
endclass
class agent extends uvm_agent;
  drv d;
  function void build_phase(uvm_phase phase);
    d = drv::type_id::create("d", this);
  endfunction
endclass
class test extends uvm_test;
  agent a;
  function void build_phase(uvm_phase phase);
    drv::type_id::set_type_override(fast_drv::get_type());
    uvm_config_db#(virtual bus_if)::set(this, "a.d", "vif", top.bus);
    a = agent::type_id::create("a", this);
  endfunction
endclass
endpackage
"""


def test_uvm(t):
    setup(t)
    t.write("p/tb/env.sv", UVM_TB)
    got = run(t, "command:Show the UVM class hierarchy;frame;svdump;command:Show the UVM factory overrides;frame;svdump;command:Trace uvm_config_db's sets and gets;frame;svdump")
    t.check("classes", got[-3].split(" | ")[2:6], [" uvm_agent", " agent env.sv:17", " uvm_driver", " drv env.sv:9"])
    t.check("the factory", " type drv → fast_drv in test, env.sv:26" in got[-2] and "a agent in test" in got[-2] and "d drv (made as fast_drv) in agent" in got[-2], True)
    t.check("config_db", 'get "vif" #(virtual bus_if) in drv env.sv:12 | set by test "a.d" this, top.bus env.sv:27' in re.sub(r"\s+", " ", got[-1]), True)


def test_constraints(t):
    # The class at the cursor: its variables, its blocks, the bounds that
    # cannot both hold; a preview by the simulator (the stand-in prints the
    # samples a real one would).
    setup(t)
    t.write("p/tb/env.sv", UVM_TB)
    configs(t, "v")
    t.write("p/rtl.f", "")
    t.write("p/tb/tb.f", "tb/env.sv\n")
    t.write("fake/verilator.files", "%s .blit/sim/rand-v/obj_dir/Vblit_rand_preview\n" % t.path("bin", "Vtb"))
    t.write("fake/Vtb.out", sample(t, "rand", "BLIT_RAND 0 addr=3 len=4\nBLIT_RAND 1 addr=9 len=1\nBLIT_RAND_FAIL 2\n") + "\n")
    got = run(t, "vim:4G;command:Show the constraints of the class at the cursor;frame;svdump;key:p;svwait;frame;svdump", t.path("p/tb/env.sv"))
    got = [re.sub(r"\s+", " ", l) for l in got]
    t.check("its blocks", "c_lo addr < 16; on addr" in got[-2] and "These cannot all hold | addr: c_lo says <= 15, c_hi says >= 32" in got[-2], True)
    t.check("samples", got[-1].endswith("Samples (2, 1 randomize() calls failed) | addr len | 3 4 | 9 1"), True)
    test = open(t.path("p/.blit/sim/rand-v/blit_rand_preview.sv")).read()
    t.check("the test made", "import env_pkg::*;" in test and "obj.addr, obj.len" in test, True)


def test_a_preview_for_the_class_it_was_asked_for(t):
    # Another class's constraints opened while a preview is made: its samples
    # are not shown under that one, whose own preview shows its own.
    setup(t)
    t.write("p/tb/env.sv", UVM_TB.replace("class fast_drv extends drv;", "class pkt extends uvm_sequence_item;\n  rand int size;\nendclass\nclass fast_drv extends drv;"))
    configs(t, "v")
    t.write("p/rtl.f", "")
    t.write("p/tb/tb.f", "tb/env.sv\n")
    t.write("bin/Vslow", "#!/bin/sh\nsleep 1\nexec \"%s\" \"$@\"\n" % t.path("bin", "Vtb"), 0o755)
    t.write("fake/verilator.files", "%s .blit/sim/rand-v/obj_dir/Vblit_rand_preview\n" % t.path("bin", "Vslow"))
    t.write("fake/Vtb.out", sample(t, "rand", "BLIT_RAND 0 addr=3 len=4\nBLIT_RAND 1 addr=9 len=1\n") + "\n")
    env = t.path("p/tb/env.sv")
    got = run(t, "vim:4G;command:Show the constraints of the class at the cursor;frame;key:p;frame;open:%s;frame;vim:16G;command:Show the constraints of the class at the cursor;frame;svwait;settle;frame;svdump" % env, env)
    t.check("the other class, no samples of the first's", (got[-1].startswith("Constraints: pkt"), "Samples" in got[-1]), (True, False))


RDL = """addrmap uart {
  reg { field { sw = rw; } en[0:0] = 1; field { sw = r; } busy[1:1]; } ctrl @ 0x0;
  reg { field { onwrite = woclr; } irq[7:0] = 0; } status @ 0x4;
};
"""


def test_registers(t):
    setup(t)
    t.write("p/uart.rdl", RDL)
    # (s writes the package and opens it; the header from the command search)
    got = run(t, "command:Open a register map…;frame;key:return;frame;svdump;key:s;frame;command:Write the register map as a C header;frame")
    dump = re.sub(r"\s+", " ", [l for l in got if l.startswith("Registers")][0])
    t.check("its registers", " 0x00000000 ctrl RW reset 0x00000001 | [0] en RW reset 0x1 | [1] busy RO no reset | 0x00000004 status W1C reset 0x00000000 | [7:0] irq W1C reset 0x00" in dump, True)
    t.check("a package", "class uart_status_reg extends uvm_reg;" in open(t.path("p/uart_ral_pkg.sv")).read(), True)
    t.check("a header", "#define UART_STATUS_IRQ_MASK" in open(t.path("p/uart_regs.h")).read(), True)


IPXACT = """<?xml version="1.0"?>
<spirit:component xmlns:spirit="http://www.spiritconsortium.org/XMLSchema/SPIRIT/1.5">
<spirit:name>../up/uart</spirit:name>
<spirit:memoryMaps><spirit:memoryMap><spirit:name>m</spirit:name><spirit:addressBlock><spirit:name>b</spirit:name><spirit:baseAddress>0</spirit:baseAddress><spirit:range>16</spirit:range><spirit:width>32</spirit:width>
<spirit:register><spirit:name>ctrl</spirit:name><spirit:addressOffset>0</spirit:addressOffset><spirit:size>32</spirit:size></spirit:register>
</spirit:addressBlock></spirit:memoryMap></spirit:memoryMaps>
</spirit:component>
"""


def test_a_register_maps_header_is_beside_it(t):
    # What is written goes beside the map, whatever the map is named.
    setup(t)
    t.write("p/regs/uart.xml", IPXACT)
    os.makedirs(t.path("p/up"))
    run(t, "command:Open a register map…;frame;key:return;frame;command:Write the register map as a C header;frame")
    t.check("its header", (os.listdir(t.path("p/up")), sorted(os.listdir(t.path("p/regs")))), ([], ["_._up_uart_regs.h", "uart.xml"]))


X_VCD = """$timescale 1ns $end
$scope module tb $end
$var wire 4 ! y [3:0] $end
$var wire 4 " a [3:0] $end
$scope module u $end
$var wire 4 # y [3:0] $end
$var wire 4 $ q [3:0] $end
$var wire 4 % a [3:0] $end
$var wire 4 & s [3:0] $end
$upscope $end
$upscope $end
$enddefinitions $end
#0
bxxxx !
b0011 "
bxxxx #
bxxxx $
b0011 %
bxx00 &
#10
b0011 &
"""

X_TB = "module tb;\n  logic [3:0] a;\n  logic [3:0] y;\n  dut u(.a(a), .y(y));\nendmodule\n"
X_DUT = "module dut(input logic [3:0] a, output logic [3:0] y);\n  logic [3:0] q;\n  logic [3:0] s;\n  always_comb q = a + s;\n  assign y = q;\nendmodule\n"


def test_x_traced_back(t):
    setup(t)
    t.write("p/files.f", "tb.sv\ndut.sv\n")
    t.write("p/tb.sv", X_TB)
    t.write("p/dut.sv", X_DUT)
    t.write("p/x.vcd", X_VCD)
    got = run(t, "wavewait;key:j;frame;command:Trace the X at the waves' cursor back;frame;svdump", t.path("p/x.vcd"))
    t.check("the chain to s, which nothing assigns",
            re.sub(r"\s+", " ", got[-1]),
            "Where the X comes from | From tb.y · at the waves' cursor, each step the signal its driver reads that is X or Z too | | tb.y xxxx tb.sv:4 dut u(.a(a), .y(y)); | tb.u.y xxxx dut.sv:5 assign y = q; | tb.u.q xxxx dut.sv:4 always_comb q = a + s; | ▶ tb.u.s xx00 dut.sv:3 logic [3:0] s; | nothing in the sources assigns it")


# ---------------------------------------------------------------- why a value

WHY_CTR = """module ctr(input logic clk, input logic rst, input logic en, output logic [3:0] q);
  localparam STEP = 1;
  always_ff @(posedge clk) begin
    if (rst) q <= 0;
    else if (en) q <= q + STEP;
  end
endmodule
"""

WHY_FSM = """module fsm(input logic clk, input logic go, output logic busy);
  localparam IDLE = 2'd0;
  localparam RUN = 2'd1;
  logic [1:0] state, next;
  always_comb begin
    next = state;
    case (state)
      IDLE: if (go) next = RUN;
      RUN: next = IDLE;
      default: next = IDLE;
    endcase
  end
  always_ff @(posedge clk) state <= next;
  assign busy = state == RUN;
endmodule
"""

WHY_TB = """module tb;
  logic clk, rst, en, go, busy;
  logic [3:0] q;
  ctr u(.clk(clk), .rst(rst), .en(en), .q(q));
  fsm f(.clk(clk), .go(go), .busy(busy));
endmodule
"""


def why_vcd():
    """clk a period of 10 (rising at 5, 15, 25, 35); rst until 12; en from 12 to 22; go at 13 to 17."""
    sigs = [("tb", [("clk", 1, "!"), ("rst", 1, '"'), ("en", 1, "#"), ("go", 1, "$"), ("busy", 1, "%"), ("q", 4, "&")]),
            ("u", [("clk", 1, "!"), ("rst", 1, '"'), ("en", 1, "#"), ("q", 4, "&")]),
            ("f", [("clk", 1, "!"), ("go", 1, "$"), ("busy", 1, "%"), ("state", 2, "'"), ("next", 2, "(")])]
    out = ["$timescale 1ns $end", "$scope module tb $end"]
    for scope, vs in sigs:
        if scope != "tb":
            out.append("$scope module %s $end" % scope)
        for name, w, code in vs:
            out.append("$var wire %d %s %s%s $end" % (w, code, name, "" if w == 1 else " [%d:0]" % (w - 1)))
        if scope != "tb":
            out.append("$upscope $end")
    out += ["$upscope $end", "$enddefinitions $end"]
    changes = {
        0: ["0!", '1"', "0#", "0$", "0%", "bxxxx &", "b00 '", "b00 ("],
        5: ["1!", "b0000 &"],
        10: ["0!"],
        12: ['0"', "1#"],
        13: ["0$", "1$", "b01 ("],
        15: ["1!", "b0001 &", "b01 '", "b00 (", "1%"],
        17: ["0$"],
        20: ["0!"],
        22: ["0#"],
        25: ["1!", "b00 '", "0%"],
        30: ["0!"],
        35: ["1!"],
        40: ["0!"],
    }
    for at in sorted(changes):
        out.append("#%d" % at)
        out += [c for c in changes[at] if not (at == 13 and c == "0$")]
    return "\n".join(out) + "\n"


def why_setup(t):
    setup(t)
    t.write("p/files.f", "tb.sv\nctr.sv\nfsm.sv\n")
    t.write("p/tb.sv", WHY_TB)
    t.write("p/ctr.sv", WHY_CTR)
    t.write("p/fsm.sv", WHY_FSM)
    t.write("p/why.vcd", why_vcd())


def test_why_a_signal_has_its_value(t):
    why_setup(t)
    got = run(t, "wavewait;why:tb.u.q@18;frame;svdump", t.path("p/why.vcd"))
    t.check("a register: the edge that set it, its if and else, its right side worked out, and what it read just before the edge",
            re.sub(r"\s+", " ", got[-1]),
            "Why q | Why tb.u.q is 1 (0001) · at 18 | it took this value at 15, at an edge of tb.u.clk: its inputs as they were just before it"
            " | Enter: the line, or why of the signal on it · t: go to its time · b: back | |"
            " ✓ else of if (rst) did not hold, so the else | ✓ if (en) held | ▶ ctr.sv:5 else if (en) q <= q + STEP; = 1"
            " | | What it read (at 14) | rst 0 | en 1")
    got = run(t, "wavewait;why:tb.u.q@30;frame;svdump", t.path("p/why.vcd"))
    t.check("kept since: the clock's last edge set nothing, and the condition that failed is named",
            "kept since 15: at the clock's last edge, 25, no assignment's conditions held (if (en) did not hold)" in got[-1], True)
    got = run(t, "wavewait;why:tb.u.q@8;frame;svdump", t.path("p/why.vcd"))
    t.check("the reset's branch", re.sub(r"\s+", " ", got[-1]).split(" | | ")[1].split(" | | ")[0],
            "✓ if (rst) held | ▶ ctr.sv:4 if (rst) q <= 0; = 0")


def test_why_through_a_case_and_back(t):
    why_setup(t)
    got = run(t, "wavewait;why:tb.f.next@14;frame;svdump", t.path("p/why.vcd"))
    flat = re.sub(r"\s+", " ", got[-1])
    t.check("combinational: a case's item named by a localparam, an if in it, the right side as the enum's value",
            flat.split(" | | ")[1],
            "✓ case (state) IDLE: held | ✓ if (go) held | ▶ fsm.sv:8 IDLE: if (go) next = RUN; = 1")
    t.check("what it read, as it is now", flat.split(" | | ")[2], "What it read | state 0 (00) | go 1")
    # (Enter on state: why of it at that time; b: back)
    got = run(t, "wavewait;why:tb.f.next@14;frame;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Return;frame;svdump;key:b;frame;svdump", t.path("p/why.vcd"))
    t.check("Enter on what it read: why of that one", "Why tb.f.state is 0 (00) · at 14" in got[-2], True)
    t.check("b: back", "Why tb.f.next is 1 (01) · at 14" in got[-1], True)
    got = run(t, "wavewait;why:tb.u.en@14;frame;svdump", t.path("p/why.vcd"))
    t.check("an input: where the instance above connects it, and that signal to ask of next",
            re.sub(r"\s+", " ", got[-1]).split(" | | ", 1)[1],
            "▶ tb.sv:4 ctr u(.clk(clk), .rst(rst), .en(en), .q(q)); | an input: the instance above gives it en | | Ask why of | ↳ tb.en 1")


def test_why_of_an_element(t):
    # An array's element, chosen in the wave tab: its own value, not the
    # first element's; and a bit of a signal the dump has whole.
    setup(t)
    t.write("p/files.f", "tb.sv\n")
    t.write("p/tb.sv", "module tb;\n  logic clk;\n  logic [2:0] at;\n  logic [7:0] d;\n  logic [7:0] mem [0:7];\n  always_ff @(posedge clk) mem[at] <= d;\nendmodule\n")
    names = [("clk", 1, "!", ""), ("at", 3, '"', " [2:0]"), ("d", 8, "#", " [7:0]"), ("mem[4]", 8, "$", " [7:0]"), ("mem[5]", 8, "%", " [7:0]")]
    t.write("p/mem.vcd", "$timescale 1ns $end\n$scope module tb $end\n" + "".join("$var wire %d %s %s%s $end\n" % (w, c, n, r) for n, w, c, r in names) +
            '$upscope $end\n$enddefinitions $end\n#0\n0!\nb101 "\nb11111 #\nb1 $\nb10 %\n#5\n1!\nb11111 %\n#10\n0!\n')
    for path, want in (("tb.mem[5]", "Why tb.mem[5] is 31 (00011111) · at 8 | it took this value at 5"), ("tb.mem[4]", "Why tb.mem[4] is 1 (00000001) · at 8 | it took this value at 0"),
                       ("tb.d[3]", "Why tb.d is 31 (00011111) · at 8")):
        got = run(t, "wavewait;why:%s@8;frame;svdump" % path, t.path("p/mem.vcd"))
        t.check("why " + path, want in re.sub(r"\s+", " ", got[-1]), True)


def test_why_from_the_wave_tab(t):
    why_setup(t)
    got = run(t, "wavewait;key:j;key:j;frame;key:w;frame;svdump", t.path("p/why.vcd"))
    t.check("w in the wave tab: why of the row chosen, at the cursor", got[-1].startswith("Why rst"), True)


# ---------------------------------------------------------------- cycles: valid/ready, a pipeline, a counterexample

def cycles_vcd(scope, sigs, rows):
    """A dump of `scope` (dotted) clocked by its clk (rising at 5, 15, …): sigs
    [(name, width)], rows a cycle each, a value for each signal (set at the
    falling edge before the cycle's rising one), then one cycle of nothing."""
    codes = [chr(34 + i) for i in range(len(sigs) + 1)]
    parts = scope.split(".")
    out = ["$timescale 1ns $end"] + ["$scope module %s $end" % p for p in parts]
    out.append("$var wire 1 ! clk $end")
    for (name, w), c in zip(sigs, codes[1:]):
        out.append("$var wire %d %s %s%s $end" % (w, c, name, "" if w == 1 else " [%d:0]" % (w - 1)))
    out += ["$upscope $end"] * len(parts) + ["$enddefinitions $end"]
    def val(w, v, c):
        return ("%d%s" % (v, c)) if w == 1 else ("b{0:b} {1}".format(v, c))
    rows = rows + [[0] * len(sigs)]
    for k, row in enumerate(rows):
        out.append("#%d" % (10 * k))
        out.append("0!")
        out += [val(w, v, c) for (name, w), v, c in zip(sigs, row, codes[1:])]
        out.append("#%d" % (10 * k + 5))
        out.append("1!")
    return "\n".join(out) + "\n"


def test_valid_ready_throughput(t):
    setup(t)
    # (in: valid always, ready the first 4 cycles; out: valid the first 2, ready always)
    rows = [[1, 1 if k < 4 else 0, 1 if k < 2 else 0, 1] for k in range(10)]
    t.write("p/flow.vcd", cycles_vcd("tb.u", [("in_valid", 1), ("in_ready", 1), ("out_valid", 1), ("out_ready", 1)], rows))
    got = run(t, "wavewait;command:Show the valid/ready throughput of the handshakes in the waves;frame;svdump", t.path("p/flow.vcd"))
    flat = re.sub(r"\s+", " ", got[-1])
    t.check("each handshake's transfers, stalls and starved cycles; the longest stall; the stage that limits",
            flat.split(" | | ", 1)[1],
            "handshake cycles transfers stalled starved idle longest stall | tb.u.in 11 36% 55% 0% 9% 6 cycles at 45 ns | tb.u.out 11 18% 0% 73% 9% none"
            " | | ▶ tb.u limits the flow: tb.u.in is held back 55% of cycles while tb.u.out starves 73%")


PIPE = [  # (a cycle each: F's valid and pc, D's, E's)
    [1, 0x0, 0, 0, 0, 0],
    [1, 0x4, 1, 0x0, 0, 0],
    [1, 0x8, 1, 0x4, 1, 0x0],
    [1, 0x8, 1, 0x4, 0, 0],
    [1, 0xC, 1, 0x8, 1, 0x4],
    [1, 0x10, 1, 0xC, 1, 0x8],
    [1, 0x20, 0, 0, 1, 0xC],
    [1, 0x24, 1, 0x20, 0, 0],
]


def test_pipeline_diagram(t):
    setup(t)
    t.write("p/pipe.vcd", cycles_vcd("tb.cpu", [("f_valid", 1), ("f_pc", 8), ("d_valid", 1), ("d_pc", 8), ("e_valid", 1), ("e_pc", 8)], PIPE))
    got = run(t, "wavewait;command:Show the pipeline diagram from the waves;frame;statusdump", t.path("p/pipe.vcd"))
    t.check("no .blit/pipeline.txt: one guessed from the dump, to edit",
            open(t.path("p/.blit/pipeline.txt")).read().split("\n")[3:7],
            ["stage f tb.cpu.f_valid tb.cpu.f_pc", "stage d tb.cpu.d_valid tb.cpu.d_pc", "stage e tb.cpu.e_valid tb.cpu.e_pc", "clock tb.cpu.clk"])
    t.write("p/.blit/pipeline.txt", "clock tb.cpu.clk\nstage F f_valid f_pc\nstage D d_valid d_pc\nstage E e_valid e_pc\n")
    got = run(t, "wavewait;command:Show the pipeline diagram from the waves;frame;svdump;key:Down;key:Down;key:Down;key:End;key:k;frame;statusdump", t.path("p/pipe.vcd"))
    lines = [l.strip() for l in got[-3].split(" | ")]
    t.check("an instruction a row, a cycle a column: a stall in lower case, a flush said",
            lines[5:12],
            ["0x0 F D E", "0x4 F D d E", "0x8 F f D E", "0xc F D E", "0x10 F flushed", "0x20 F D flushed", "0x24 F flushed"])
    t.check("k: written, said", got[-2], "blit: Wrote pipe.kanata.log: open it in Konata")
    kanata = open(t.path("p/pipe.kanata.log")).read().split("\n")
    t.check("k: written as Kanata's log", kanata[:6], ["Kanata\t0004", "C=\t0", "I\t0\t0\t0", "L\t0\t0\t0", "S\t0\t0\tF", "C\t1"])
    t.check("its stages and retirements", "R\t0\t0\t0" in kanata and "R\t4\t0\t1" in kanata, True)
    # Ids of 64 bits, wider than the column was: every row starts where the ruler does.
    far = 0xFFFFFFFF80000000
    rows = [[v + far if k % 2 and row[k - 1] else v for k, v in enumerate(row)] for row in PIPE]
    t.write("p/far.vcd", cycles_vcd("tb.cpu", [("f_valid", 1), ("f_pc", 64), ("d_valid", 1), ("d_pc", 64), ("e_valid", 1), ("e_pc", 64)], rows))
    got = t.once("workdir:%s;frame;wavewait;command:Show the pipeline diagram from the waves;frame;vim:ggVG;frame;seldump" % t.path("p"), t.path("p/far.vcd"), size="1600x900", cwd=t.path("p"))
    rows = got[-1].strip("[]").split(" / ")
    ruler = next(l for l in rows if re.match(r" *0 +5", l))
    first = next(l for l in rows if "0xffffffff80000000" in l)
    t.check("a row of a wide id under the ruler", first[ruler.index("0"):].split()[0], "F")


HS = """module hs(input logic clk, input logic req, input logic gnt, output logic ack);
  always_ff @(posedge clk) ack <= req && gnt;
  p_ack: assert property (@(posedge clk) req |-> ##2 ack);
  always @(posedge clk) if ($past(req)) assert (gnt);
endmodule
"""


def test_counterexample_explained(t):
    setup(t)
    t.write("p/files.f", "hs.sv\n")
    t.write("p/hs.sv", HS)
    # (req in cycle 1 only; gnt never; ack never)
    rows = [[1 if k == 1 else 0, 0, 0] for k in range(5)]
    t.write("p/cex.vcd", cycles_vcd("hs", [("req", 1), ("gnt", 1), ("ack", 1)], rows))
    got = run(t, "wavewait;explain:%s:3;frame;svdump;key:w;frame;svdump" % t.path("p/hs.sv"), t.path("p/cex.vcd"))
    flat = re.sub(r"\s+", " ", got[-2])
    t.check("a concurrent assertion: its failed attempt, and the two values whose flip makes it pass",
            flat,
            "Why the assertion failed | Why it failed · hs.sv:3, its attempt from cycle 1 (15 ns) to cycle 3 (35 ns) | req |-> ##2 ack"
            " | each value marked is one whose flip alone would make it pass · Enter: the wave cursor there · w: why that signal had that value | |"
            " ● req was 1 at cycle 1 (15 ns) | ● ack was 0 at cycle 3 (35 ns)")
    t.check("w on one: why that signal had that value, as the edge read it", "Why hs.req is 1 · at 14" in got[-1], True)
    got = run(t, "wavewait;explain:%s:4;frame;svdump" % t.path("p/hs.sv"), t.path("p/cex.vcd"))
    flat = re.sub(r"\s+", " ", got[-1])
    t.check("an immediate assertion in a clocked block, with $past: the block's clock",
            flat.split(" | | ")[1], "● req was 1 at cycle 1 (15 ns) | ● gnt was 0 at cycle 2 (25 ns)")
    got = run(t, "wavewait;explain:req |=> ##1 gnt;frame;svdump", t.path("p/cex.vcd"))
    t.check("a property typed: the dump's clock", "● gnt was 0 at cycle 3 (35 ns)" in got[-1], True)


def test_a_folder_not_trusted(t):
    # What a project's simulation configurations run waits for the folder's
    # trust, however it is started: asked, what would run shown; not
    # trusted, nothing is run.
    real = {"BLIT_TRUST_PROJECTS": None}  # (not every folder trusted, as the other tests have it)
    setup(t)
    design(t)
    p, ran = t.path("p"), t.path("p/ran.txt")
    t.write("p/tb/cls.sv", "class pkt;\n  rand bit [3:0] a;\n  constraint c { a < 5; }\nendclass\n")
    t.write("p/regress.yaml", "tests: [smoke]\nseeds: [1]\n")
    own = {"name": "own", "simulator": "verilator", "filelists": ["rtl.f", "tb/tb.f"], "top": "tb", "bin": t.path("bin")}
    for name in ("verilator", "vcover"):
        t.write("bin/" + name, "#!/bin/sh\necho %s >> %s\nexit 1\n" % (name, ran), 0o755)
    ask = {
        "a run": ({"command": "echo command >> ran.txt"}, "command:Run the simulation…;frame;key:return;settle;buildwait;settle", "p/rtl/dut.sv"),
        "what comes before one": ({"prepare": "echo prepare >> ran.txt"}, "command:Run the simulation…;frame;key:return;settle;buildwait;settle", "p/rtl/dut.sv"),
        "a profile": ({"prepare": "echo prepare >> ran.txt"}, "command:Profile the simulation (Verilator);settle;buildwait;settle", "p/rtl/dut.sv"),
        "a regression": ({"command": "echo command >> ran.txt"}, "command:Run a regression…;frame;key:return;svwait;settle", "p/rtl/dut.sv"),
        "a preview of constraints": ({}, "vim:2G;command:Show the constraints of the class at the cursor;settle;frame;key:p;svwait;settle", "p/tb/cls.sv"),
        "a simulation with checkpoints": ({"prepare": "echo prepare >> ran.txt"}, "command:Run the simulation with checkpoints…;settle;frame;key:return;settle;buildwait;settle", "p/rtl/dut.sv"),
        "one debugged": ({"prepare": "echo prepare >> ran.txt"}, "command:Debug the simulation line by line…;frame;key:return;settle;wait:1500;settle", "p/rtl/dut.sv"),
        "one debugged by F5": ({"prepare": "echo prepare >> ran.txt"}, "key:F5;settle;wait:1500;settle", "p/rtl/dut.sv"),
    }
    for what, (more, script, f) in ask.items():
        shutil.rmtree(p + "/.blit", ignore_errors=True)
        t.write("p/.blit/sim.json", json.dumps({"configs": [{**own, **more}]}))
        if os.path.exists(ran):
            os.remove(ran)
        out = "\n".join(t.once("workdir:%s;frame;settle;answer:no;%s;asked" % (p, script), t.path(f), size="1600x900", cwd=p, env=real))
        t.check(what + ": nothing run", open(ran).read() if os.path.exists(ran) else "", "")
        t.check(what + ": asked first", "Trust %s?" % p in out, True)
    # A kept regression's job, run again from its row: that file came with the folder too.
    shutil.rmtree(p + "/.blit")
    t.write("p/.blit/sim.json", json.dumps({"submit": "echo farm >> ran.txt; {cmd}", "configs": [{**own, "command": "echo command >> ran.txt"}]}))
    regress = "command:Run a regression…;frame;key:return;svwait;settle"
    go = lambda script, answer="no": "\n".join(t.once("workdir:%s;frame;settle;answer:%s;%s;asked" % (p, answer, script), t.path("p/rtl/dut.sv"), size="1600x900", cwd=p, env=real))
    out = go(regress, "yes")
    t.check("what it runs is shown", [w in out for w in ("Regression ", "echo command >> ran.txt", "each job handed to: echo farm >> ran.txt; {cmd}")], [True] * 3)
    t.check("Trust and run: run", sorted(set(open(ran).read().split())), ["command", "farm"])
    os.remove(ran)
    t.check("trusted: not asked again", ("Trust " in go("command:Run the simulation…;frame;key:return;settle;buildwait;settle"), open(ran).read()), (False, "command\n"))
    os.remove(ran)
    out = go("command:Stop trusting this folder;settle;command:Show a kept regression run…;frame;key:return;frame;vim:7G;key:r;settle;buildwait;settle")
    t.check("a kept run's job again: asked, nothing run", ("Trust %s?" % p in out, os.path.exists(ran)), (True, False))
    out = go("command:Show a kept regression run…;frame;key:return;frame;key:shift+r;svwait;settle;vim:7G;key:r;settle")
    t.check("the failed ones again: nothing run", os.path.exists(ran), False)
    # More than a box can show is not trusted from it.
    t.write("p/.blit/sim.json", json.dumps({"configs": [{**own, "command": "true\n" * 60 + "echo command >> ran.txt"}]}))
    out = go("command:Run the simulation…;frame;key:return;settle;buildwait;settle", "yes")
    t.check("too long for a box: not run", ("more than a box can show" in out, "Trust %s?" % p in out, os.path.exists(ran)), (True, False, False))
    # A testbench run by itself is given the configuration's options.
    t.write("p/.blit/sim.json", json.dumps({"configs": [{**own, "options": ["-CFLAGS", "-DX"]}]}))
    t.write("p/tb/bench.sv", "module bench;\n  initial $finish;\nendmodule\n")
    out = "\n".join(t.once("workdir:%s;frame;settle;answer:no;command:Run this testbench;settle;buildwait;settle;asked" % p, t.path("p/tb/bench.sv"), size="1600x900", cwd=p, env=real))
    t.check("a testbench given its options: asked first", ("Trust %s?" % p in out, "-CFLAGS -DX" in out, os.path.exists(p + "/build")), (True, True, False))
    # A coverage database is read by a tool: the PATH's, not the one in the folder the configuration names.
    t.write("p/.blit/sim.json", json.dumps({"configs": [own]}))
    t.write("p/alu.ucdb", "a database")
    go("command:Load functional coverage…;frame;key:return;svwait;frame")
    t.check("coverage: the configuration's tools not run", os.path.exists(ran), False)
    go("command:Trust this folder;settle;command:Load functional coverage…;frame;key:return;svwait;frame", "yes")
    t.check("trusted: run", open(ran).read().split()[:1] if os.path.exists(ran) else [], ["vcover"])
