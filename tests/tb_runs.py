#!/usr/bin/env python3
"""The testbenches blit writes, run unedited in the simulators there are
(Icarus, Verilator, GHDL): a stretch of each design's dump (tests/tb)
replayed passes on the design it came from, in the simulator that made it
and in the other, and fails on the design with a bug put in it; cocotb's
tests pass; UVM's do in Verilator, where $UVM_HOME has the library. No
window: blit's part is written by `blit_tb_test write`.

  tests/tb_runs.py PATH/TO/blit_tb_test [CASES WITH THIS IN THEIR NAME]
"""
import concurrent.futures
import os
import re
import shutil
import subprocess
import sys
import tempfile

TB = os.path.join(os.path.dirname(os.path.abspath(__file__)), "tb")
FIFO = ["ops_pkg.sv", "fifo.sv", "fifo_use.sv"]
MIXER = ["mixer.v", "mixer_use.v"]
METER = ["meter_pkg.vhd", "meter.vhd", "meter_use.vhd"]


def sh(cmd, cwd, env=None):
    r = subprocess.run(["sh", "-c", cmd], cwd=cwd, capture_output=True, text=True, errors="replace", timeout=280, env={**os.environ, **(env or {})})
    return r.returncode, r.stdout + r.stderr


def simulate(tool, cwd, top, files, args="", dump=""):
    """A top built and run as "Run this testbench" does it: (its exit code, what it said)."""
    os.makedirs(os.path.join(cwd, "build"), exist_ok=True)
    srcs = " ".join(files)
    if tool == "icarus":
        return sh(f"iverilog -g2012 -s {top} -o build/{top}.{tool} {srcs} && vvp -n build/{top}.{tool} {args}", cwd)
    if tool == "verilator":
        return sh(f"verilator --binary --trace -j 2 -Wno-fatal -Wno-MULTITOP --top-module {top} --Mdir build/{top}.obj -o {top} {srcs} && build/{top}.obj/{top} {args}", cwd)
    waves = f" --vcd={dump}" if dump else ""
    work = f"build/{top}.{tool}"
    return sh(f"mkdir -p {work} && ghdl -i --std=08 --workdir={work} {srcs} && ghdl -m --std=08 --workdir={work} {top} && ghdl -r --std=08 --workdir={work} {top}{waves} {args}", cwd)


def folder(base, name, files):
    d = os.path.join(base, name)
    os.makedirs(d)
    for f in files:
        shutil.copy(os.path.join(TB, f), d)
    return d


class Runs:
    def __init__(self, program, base):
        self.program, self.base = program, base

    def write(self, *args, cwd):
        r = subprocess.run([self.program, "write", *args], cwd=cwd, capture_output=True, text=True)
        return r.stderr if r.returncode else ""

    def replay(self, name, module, files, tool, also, start, end, bug, args=""):
        """A design simulated by `tool`, [start, end] of its dump replayed on it (in `also` too), then on it with a bug."""
        d = folder(self.base, name, files)
        top = files[-1].rsplit(".", 1)[0]
        dump = top.replace("_use", ".vcd")
        code, out = simulate(tool, d, top, files, args, dump)
        if code or not os.path.exists(os.path.join(d, dump)):
            return "the simulation did not run", out
        bench = module + "_replay_tb"
        if why := self.write("replay", ".", module, dump, str(start), str(end), bench, *files, cwd=d):
            return "not written", why
        ext = ".vhd" if files[0].endswith(".vhd") else ".sv"
        for t in [tool, *also]:
            code, out = simulate(t, d, bench, files[:-1] + [bench + ext])
            if code or "PASS" not in out or "ERROR" in out:
                return f"replayed in {t}: exit {code}", out
        source, right, wrong = bug
        with open(os.path.join(d, source)) as f:
            text = f.read()
        assert right in text
        with open(os.path.join(d, source), "w") as f:
            f.write(text.replace(right, wrong))
        code, out = simulate(tool, d, bench, files[:-1] + [bench + ext])
        if code == 0 or not re.search(r"FAIL: \d+ mismatches", out):
            return f"with a bug: exit {code}", out
        return "", out

    def cocotb(self, name, module, files, sim):
        d = folder(self.base, name, files)
        os.makedirs(os.path.join(d, "tests"))
        if why := self.write("cocotb", ".", module, sim, *["../" + f for f in files], cwd=os.path.join(d, "tests")):
            return "not written", why
        code, out = sh("make", os.path.join(d, "tests"))
        with open(os.path.join(d, "tests", "results.xml")) as f:
            results = f.read()
        return "" if code == 0 and "<failure" not in results and results.count("<testcase") == 2 else f"exit {code}", out + results

    def uvm(self, name, module, files):
        d = folder(self.base, name, files)
        if why := self.write("uvm", ".", module, "-", *files, cwd=d):
            return "not written", why
        home = os.environ["UVM_HOME"]
        code, out = sh(f"verilator --binary --trace -j 4 -Wno-fatal -Wno-lint -Wno-style -Wno-SYMRSVDWORD --top-module {module}_uvm_tb --Mdir obj -o sim -CFLAGS -O0 +incdir+{home}/src +define+UVM_NO_DPI "
                       f"{home}/src/uvm_pkg.sv {' '.join(files)} {module}_if.sv {module}_uvm_pkg.sv {module}_uvm_tb.sv && obj/sim", d)
        good = re.search(r"UVM_ERROR\s*:\s*0", out) and re.search(r"UVM_FATAL\s*:\s*0", out) and re.search(r"\d+ clock cycles seen", out)
        return "" if code == 0 and good else f"exit {code}", out


def cocotb_runs(sim):
    """Whether the cocotb here drives this simulator (cocotb 2 wants Verilator 5.036)."""
    if not shutil.which("cocotb-config") or not subprocess.run(["cocotb-config", "--version"], capture_output=True, text=True).stdout.startswith("2"):
        return False
    if sim == "verilator":
        said = re.search(r"Verilator (\d+)\.(\d+)", subprocess.run(["verilator", "--version"], capture_output=True, text=True).stdout)
        return bool(said) and (int(said[1]), int(said[2])) >= (5, 36)
    return True


def main():
    program = os.path.abspath(sys.argv[1])
    only = sys.argv[2] if len(sys.argv) > 2 else ""
    here = [t for t, exe in (("icarus", "iverilog"), ("verilator", "verilator"), ("ghdl", "ghdl")) if shutil.which(exe)]
    if not here:
        print("SKIP: no simulator here (iverilog, verilator, ghdl)")
        return 0
    bad = 0
    with tempfile.TemporaryDirectory() as base, concurrent.futures.ThreadPoolExecutor(4) as pool:
        r = Runs(program, base)
        jobs = {}

        def add(what, f, *args):
            if only in what:
                jobs[what] = pool.submit(f, what.replace(" ", "-").replace(",", ""), *args)

        fifo_bug = ("fifo.sv", "INVERT:  word = ~din;", "INVERT:  word = din;")
        for tool in [t for t in ("icarus", "verilator") if t in here]:
            other = [t for t in here if t not in (tool, "ghdl")]
            add(f"replay, all of it, {tool}", r.replay, "fifo", FIFO, tool, other if tool == "icarus" else [], 0, 0, fifo_bug)
            add(f"replay, a stretch, {tool}", r.replay, "fifo", FIFO, tool, [], 1100000, 1500000, fifo_bug)
            add(f"replay, inputs set before the edge, {tool}", r.replay, "fifo", FIFO, tool, [], 500000, 1500000, fifo_bug, "+early")
            add(f"replay, no clock and a delay, {tool}", r.replay, "mixer", MIXER, tool, other, 0, 0, ("mixer.v", "in - value", "in ^ value"))
            if cocotb_runs(tool):
                add(f"cocotb, {tool}", r.cocotb, "fifo", FIFO, tool)
                add(f"cocotb, no clock, {tool}", r.cocotb, "mixer", MIXER, tool)
        if "ghdl" in here:
            add("replay, VHDL, ghdl", r.replay, "meter", METER, "ghdl", [], 0, 0, ("meter.vhd", "shift_left(size, 1)", "size"))
            add("replay, a stretch of VHDL, ghdl", r.replay, "meter", METER, "ghdl", [], 300000000, 500000000, ("meter.vhd", "size > top", "size >= 0"))
            if cocotb_runs("ghdl"):
                add("cocotb, VHDL, ghdl", r.cocotb, "meter", METER, "ghdl")
        if "verilator" in here and os.environ.get("UVM_HOME"):
            add("UVM, verilator", r.uvm, "fifo", FIFO)
            add("UVM, no clock, verilator", r.uvm, "mixer", MIXER)
        if only and not jobs:
            print(f"no case here is named {only}")
            return 1
        for what, j in jobs.items():
            why, out = j.result()
            print(("FAIL: " if why else "ok: ") + what + (f": {why}\n{out[-6000:]}" if why else ""))
            bad += bool(why)
    print(f"{bad} failed" if bad else "all passed")
    return bool(bad)


if __name__ == "__main__":
    sys.exit(main())
