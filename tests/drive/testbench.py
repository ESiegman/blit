"""Testbenches written by blit (apptestbench.cpp): cocotb's from a module's
ports, listed by the Tests tab and run there; UVM's, with the simulation
configuration that runs it, on a stand-in for the simulator; and a stretch
of the waves replayed, run by the real simulators that are here. (What the
testbenches do in each simulator: tests/tb_runs.py.)
"""

import json
import os
import re
import shutil

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"
RUN = "buildwait;simwait;wavewait;settle;frame;"


def project(t, name="p", listed=True, dump="verilator.vcd"):
    """The design tests/wave's dumps are of, and one of them."""
    t.init(INIT)
    p = t.path(name)
    shutil.rmtree(p, ignore_errors=True)
    os.makedirs(p + "/tb")
    os.makedirs(p + "/rtl")
    shutil.copy(os.path.join(t.here, "wave", "make", "counter.sv"), p + "/rtl/counter.sv")
    shutil.copy(os.path.join(t.here, "wave", dump), p + "/waves.vcd")
    if listed:
        t.write(name + "/files.f", "+define+COUNTED=1\nrtl/counter.sv\n")
    return p


def run(t, p, script, file):
    return " ;; ".join(l for l in t.once("workdir:%s;frame;%s" % (p, script), file, size="1500x900", cwd=p) if l and not l.startswith("["))


def tools(t, *found):
    """A PATH of the system's own programs and the stand-ins named, none of the simulators."""
    d = t.path("bin")
    shutil.rmtree(d, ignore_errors=True)
    for f in found:
        t.write("bin/" + f, '#!/bin/sh\necho "%s $*" >> "%s"\n' % (f, t.path("asked")), 0o755)
    os.makedirs(d, exist_ok=True)
    for f in ("sh", "bash", "env", "cat", "tee", "mkdir", "rm", "sed", "grep", "ls", "python3", "uname", "dirname", "basename"):
        if (at := shutil.which(f)) and f not in found:
            os.symlink(at, d + "/" + f)
    t.env["PATH"] = d


def test_cocotb_written(t):
    # The module the cursor is in is the first offered; its folder has a
    # Makefile that names its source, and the tests; asked for again, what
    # is there is opened and left as it is.
    p = project(t)
    t.write("p/.blit/sim.json", '{"configs": [{"name": "mine", "simulator": "xcelium", "filelists": ["files.f"]}]}')
    got = run(t, p, "command:Write a cocotb testbench for a module…;frame;key:Return;settle;frame;tabsdump;toastdump", p + "/rtl/counter.sv")
    t.check("opened", "test_counter.py" in got, True)
    t.check("what is missing is named", ("Written: cocotb_counter/test_counter.py, for Xcelium. " in got, "Xcelium's xrun is not installed on %s" % t.machine in got, "cocotb is not installed on %s" % t.machine in got),
            (True, True, not any(os.path.exists(d + "/cocotb-config") for d in t.env["PATH"].split(":") + ["/usr/local/bin", "/opt/homebrew/bin"])))
    make = open(p + "/cocotb_counter/Makefile").read()
    for what, part in (("its source", "VERILOG_SOURCES = \\\n    $(CURDIR)/../rtl/counter.sv\n"), ("the list's macros", " -DCOUNTED=1"), ("its top", "COCOTB_TOPLEVEL = counter\nCOCOTB_TEST_MODULES = test_counter\n")):
        t.check("the Makefile: " + what, part in make, True)
    test = p + "/cocotb_counter/test_counter.py"
    text = open(test).read()
    t.check("the tests: its inputs and outputs, its reset", 'INPUTS = ["en"]\nOUTPUTS = ["count", "wrap"]\n' in text and "dut.rst.value = 1\n" in text, True)
    t.write("p/cocotb_counter/test_counter.py", text + "# mine\n")
    got = run(t, p, "command:Write a cocotb testbench for a module…;frame;key:Return;settle;frame;tabsdump;toastdump", p + "/rtl/counter.sv")
    t.check("again: opened, not written over", ("is there already: opened" in got, open(test).read().endswith("# mine\n")), (True, True))
    # A Makefile of somebody's own in that folder is asked about; all is as it was after a no.
    os.remove(test)
    t.write("p/cocotb_counter/Makefile", "# mine\n")
    got = run(t, p, "answer:no;command:Write a cocotb testbench for a module…;frame;key:Return;settle;frame;asked", p + "/rtl/counter.sv")
    t.check("a Makefile there: asked", "Makefile is there already, and blit has no record of writing it. Write over it?" in got, True)
    t.check("a no: nothing written", (os.path.exists(test), open(p + "/cocotb_counter/Makefile").read()), (False, "# mine\n"))
    # Run in the Tests tab, as it was written for the simulator here.
    if not shutil.which("cocotb-config") or not shutil.which("iverilog"):
        return
    p = project(t)
    run(t, p, "command:Write a cocotb testbench for a module…;frame;key:Return;settle", p + "/rtl/counter.sv")
    got = run(t, p, "testdump;command:Run the tests;testdump", test)
    t.check("the Tests tab runs them, and they pass", got.split(" ;; ")[-1], "cocotb in cocotb_counter: +test_counter.comes_out_of_reset +test_counter.random_inputs")


def test_uvm_written(t):
    # Its files, its list and a configuration of its own, chosen; the list
    # the project had kept as another; run by the simulator, and from the
    # testbench's own mark too.
    p = project(t)
    path = t.env["PATH"]
    tools(t, "verilator")
    t.env.pop("UVM_HOME", None)
    got = run(t, p, "command:Write a UVM testbench for a module…;frame;key:Return;settle;frame;tabsdump;toastdump", p + "/rtl/counter.sv")
    t.check("opened, and what is missing named", "counter_uvm_pkg.sv" in got and "Verilator comes without UVM: UVM_HOME must name a folder" in got, True)
    t.check("its files", sorted(os.listdir(p + "/tb/counter_uvm")), ["counter_if.sv", "counter_uvm.f", "counter_uvm_pkg.sv", "counter_uvm_tb.sv"])
    lines = [l for l in open(p + "/tb/counter_uvm/counter_uvm.f").read().splitlines() if not l.startswith("#")]
    t.check("its list", lines, ["+incdir+$UVM_HOME/src", "+define+UVM_NO_DPI", "$UVM_HOME/src/uvm_pkg.sv", "+define+COUNTED=1", "rtl/counter.sv"] + ["tb/counter_uvm/" + f for f in ("counter_if.sv", "counter_uvm_pkg.sv", "counter_uvm_tb.sv")])
    sim = json.load(open(p + "/.blit/sim.json"))
    configs = {c["name"]: c for c in sim["configs"]}
    t.check("the configurations", (sim["active"], configs["design"]["filelists"], configs["counter_uvm"]["top"], configs["counter_uvm"]["filelists"]),
            ("counter_uvm", ["files.f"], "counter_uvm_tb", ["tb/counter_uvm/counter_uvm.f"]))
    t.check("the project's list is as it was", open(p + "/files.f").read(), "+define+COUNTED=1\nrtl/counter.sv\n")
    # Run: with the library's folder there, by "Run this testbench" in its top.
    t.write("uvm/src/uvm_pkg.sv", "package uvm_pkg;\nendpackage\n")
    t.env["UVM_HOME"] = t.path("uvm")
    run(t, p, "command:Run this testbench;buildwait;settle", p + "/tb/counter_uvm/counter_uvm_tb.sv")
    asked = open(t.path("asked")).read()
    t.check("run as its configuration says", "--top-module counter_uvm_tb" in asked and "-Wno-SYMRSVDWORD" in asked, True)
    flat = open(p + "/.blit/sim/counter_uvm/" + [f for f in os.listdir(p + "/.blit/sim/counter_uvm") if f.endswith(".f")][0]).read().split("\n")
    t.check("every source it gives the simulator is there", [f for f in flat if f and not f.startswith("+") and not os.path.exists(f)], [])
    # With Questa here and no configuration: Questa's, which has the library.
    p = project(t, "q", listed=False)
    tools(t, "vlog", "vsim", "vlib")
    got = run(t, p, "command:Write a UVM testbench for a module…;frame;key:Return;settle;frame;toastdump", p + "/rtl/counter.sv")
    t.check("for Questa: nothing missing", "chosen now (" in got, True)
    t.check("no library in its list", "UVM_HOME" in open(p + "/tb/counter_uvm/counter_uvm.f").read(), False)
    t.check("its configuration alone", [(c["name"], c["simulator"]) for c in json.load(open(p + "/.blit/sim.json"))["configs"]], [("counter_uvm", "questa")])
    # A configuration file that cannot be read is left, and nothing written.
    p = project(t, "b")
    t.write("b/.blit/sim.json", '{"active": "mine", "configs": [{"name": "mine", "simulator": "xcelium", "filelists": ["files.f"]}]}')
    got = run(t, p, "command:Write a UVM testbench for a module…;frame;key:Return;settle;frame;toastdump", p + "/rtl/counter.sv")
    t.check("the project's own simulator, not here: said", "Xcelium's xrun is not installed on %s" % t.machine in got, True)
    t.check("its configuration kept", [(c["name"], c.get("options")) for c in json.load(open(p + "/.blit/sim.json"))["configs"]], [("mine", None), ("counter_uvm", ["-uvm"])])
    p = project(t, "b")
    t.write("b/.blit/sim.json", "{ not json")
    got = run(t, p, "command:Write a UVM testbench for a module…;frame;key:Return;settle;frame;toastdump", p + "/rtl/counter.sv")
    t.check("a broken sim.json: said, left", ("(left as it is)" in got, os.path.exists(p + "/tb/counter_uvm")), (True, False))
    t.env["PATH"] = path


def test_waves_replayed(t):
    # The whole dump, then a stretch chosen with v: each a testbench of its
    # own and its steps beside it, in the file list; run by each simulator
    # here, they pass on the design, and fail on it with a bug.
    p = project(t)
    dump = p + "/waves.vcd"
    ask = "command:Write a testbench that replays the waves…;frame;key:Return;settle;settle;frame;"
    got = run(t, p, "wavewait;" + ask + "tabsdump;toastdump", dump)
    t.check("said", re.search(r"Written: tb/counter_replay_tb\.sv: (\d+) steps, its outputs checked from 0 ps to 2\.772 us", got) is not None, True)
    tb = p + "/tb/counter_replay_tb.sv"
    text = open(tb).read()
    t.check("of the instance, once: no input changes with the clock", "// tb.u_cnt (counter) replayed from waves.vcd" in text and "inputs_first (" not in text, True)
    t.check("its steps", re.match(r"\d+ [0-7] 0 [0-9a-f]+ [0-9a-f]+\n", open(tb + ".vec").read()) is not None, True)
    t.check("in the list", open(p + "/files.f").read(), "+define+COUNTED=1\nrtl/counter.sv\ntb/counter_replay_tb.sv\n")
    chosen = "wavewait;key:j;key:j;key:j;key:j;key:n;key:n;key:n;key:v;" + "key:n;" * 12
    got = run(t, p, chosen + ask + "toastdump", dump)
    second = p + "/tb/counter_replay2_tb.sv"
    t.check("another, of a stretch", re.search(r"Written: tb/counter_replay2_tb\.sv: \d+ steps, its outputs checked from [1-9]\d* ns to [1-9]\d* ns", got) is not None, True)
    source = open(p + "/rtl/counter.sv").read()
    for tool, exe in (("icarus", "iverilog"), ("verilator", "verilator")):
        if not shutil.which(exe):
            continue
        t.init(INIT + 'blit.opt.hdl.simulator = "%s"\n' % tool)
        for what, f in (("all of it", tb), ("a stretch", second)):
            got = run(t, p, "command:Run this testbench;" + RUN + "builddump:text", f)
            t.check("%s, %s: as the dump has it" % (tool, what), "PASS: the outputs are as the dump has them" in got, True)
        t.write("p/rtl/counter.sv", source.replace("count + 1'b1", "count + 2'd2"))
        got = run(t, p, "command:Run this testbench;buildwait;settle;frame;builddump:text", tb)
        t.check(tool + ", the counter broken: said", re.search(r"ERROR: at \d+ ps: count is \w+, and was \w+", got) is not None and "PASS" not in got, True)
        t.write("p/rtl/counter.sv", source)


def test_a_testbench_not_in_the_list(t):
    # The design's list without the testbench: the instance found by its
    # ports, and not the testbench, which has signals of those names too.
    p = project(t, "n")
    design, bench = open(p + "/rtl/counter.sv").read().split("module tb;")
    t.write("n/rtl/counter.sv", design)
    t.write("n/tb/tb.sv", "module tb;" + bench)
    got = run(t, p, "wavewait;command:Write a testbench that replays the waves…;frame;key:Return;settle;settle;frame;toastdump", p + "/waves.vcd")
    t.check("replayed", "Written: tb/counter_replay_tb.sv: 558 steps" in got, True)
    t.check("of the instance in it", open(p + "/tb/counter_replay_tb.sv").read().startswith("// tb.u_cnt (counter) replayed"), True)


def test_what_cannot_be_replayed(t):
    # Each said: no waves, a dump off in the middle, one of another design.
    p = project(t, "o", dump="icarus.vcd")
    ask = "command:Write a testbench that replays the waves…;frame;"
    t.check("no waves", "No wave tab open" in run(t, p, ask + "toastdump", p + "/rtl/counter.sv"), True)
    got = run(t, p, "wavewait;" + ask + "key:Return;settle;settle;frame;toastdump", p + "/waves.vcd")
    t.check("the dump off for a while", "No replay of tb.u_cnt: the dump is off ($dumpoff) from 72 ns" in got, True)
    t.check("nothing written", os.listdir(p + "/tb"), [])
    t.write("o/rtl/counter.sv", "module other (input logic a, output logic b);\n    assign b = a;\nendmodule\n")
    got = run(t, p, "wavewait;" + ask + "toastdump", p + "/waves.vcd")
    t.check("no instance of this design", "No instance in waves.vcd to replay" in got, True)
