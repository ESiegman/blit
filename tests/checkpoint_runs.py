#!/usr/bin/env python3
"""Simulations of tests/checkpoint saved and restarted, in each simulator
there is (Verilator with a main program of blit's, Icarus through VPI):
restarted from every checkpoint of an unchanged design, and of a changed one,
the run says what a full run says from the checkpoint on, and has its waves,
signal for signal. And runs whose checkpoint cannot be used end with 97 and
say why. No window: a run's folder is written by `blit_checkpoint_test write`.

  tests/checkpoint_runs.py PATH/TO/blit_checkpoint_test
"""
import concurrent.futures
import glob
import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = {"verilator": "verilator", "icarus": "iverilog"}
# What each says that is not the design's.
NOISE = re.compile(r"^(- |VCD info|checkpoint: the design goes on)|\$finish called|^$")

# A change that shows only after a while (its first wrong packet, its seventieth `go`), with a register no checkpoint has.
LINK = """logic [4:0] many;
    always_ff @(posedge clk or negedge rst_n)
        if (!rst_n) many <= 5'd17;
        else if (at == 3'd7 && packet && total > 16'h1400) many <= many + 1'b1;"""
MIX = """reg [1:0] seen;
    always @(posedge clk2 or negedge rst_n)
        if (!rst_n) seen <= 2'b10;
        else if (go_count == 7'd80) seen <= seen + 1;"""


# Verilator's own runtime is most of what a build compiles, and the same in
# each: the first build's objects (in LENT, held until they are there) are the
# others' too. Compiled a dozen times it took this test to its time limit on
# a busy machine.
LENT = {}
FIRST = threading.Lock()


def build(folder):
    """build.sh run, with the runtime another build compiled."""
    script, objects = ["sh", os.path.join(folder, "build.sh")], os.path.join(folder, "obj_dir")
    if "verilator" not in folder:
        return subprocess.run(script, capture_output=True, text=True, timeout=300)
    with FIRST:
        if not LENT:
            r = subprocess.run(script, capture_output=True, text=True, timeout=300)
            for path in glob.glob(os.path.join(objects, "verilated*.o")):
                with open(path, "rb") as f:
                    LENT[os.path.basename(path)] = f.read()
            return r
    # (Newer than the makefile this build writes, or make compiles them again; afterwards as old as it.)
    os.makedirs(objects, exist_ok=True)
    lent = [os.path.join(objects, name) for name in LENT]
    for path in lent:
        with open(path, "wb") as f:
            f.write(LENT[os.path.basename(path)])
        os.utime(path, (time.time() + 3600,) * 2)
    r = subprocess.run(script, capture_output=True, text=True, timeout=300)
    if r.returncode == 0:
        made = max(map(os.path.getmtime, glob.glob(os.path.join(objects, "*.mk"))))
        for path in lent:
            os.utime(path, (made, made))
    return r


class Project:
    def __init__(self, program, base, name, design, tool, edits=()):
        self.program, self.tool = program, tool
        self.root = os.path.join(base, f"{name}-{tool}")
        shutil.copytree(os.path.join(HERE, "checkpoint", design), self.root)
        self.folder = os.path.join(self.root, ".blit", "checkpoints", "tb")
        self.said = ""
        self.edit(*edits)

    def edit(self, *edits):
        for file, was, now in edits:
            path = os.path.join(self.root, file)
            with open(path) as f:
                text = f.read()
            assert was in text, f"{file} has no {was}"
            with open(path, "w") as f:
                f.write(text.replace(was, now))

    def run(self, when, folder=None):
        """Written, built and run: (its status, its lines, what `write` said)."""
        folder = folder or self.folder
        w = subprocess.run([self.program, "write", self.tool, self.root, folder, when], capture_output=True, text=True)
        if w.returncode:
            return -1, [w.stdout + w.stderr], w.stdout
        r = build(folder)
        if r.returncode == 0:
            r = subprocess.run(["sh", os.path.join(folder, "run.sh")], capture_output=True, text=True, timeout=300)
        lines = [line for line in (r.stdout + r.stderr).splitlines() if not NOISE.search(line)]
        return r.returncode, lines, w.stdout

    def full(self, when, folder=None):
        folder = folder or self.folder
        code, lines, said = self.run(when, folder)
        assert code == 0, f"the full run: exit {code}\n" + "\n".join(lines[-30:])
        self.join(None, 0, folder, "base.vcd")
        return lines, said

    def join(self, base, fs, folder, out):
        subprocess.run([self.program, "join", base or "-", os.path.join(folder, "run", "raw.vcd"), str(fs), os.path.join(folder, out)], check=True)

    def states(self):
        """Its checkpoints: (femtoseconds, file)."""
        out = []
        for path in glob.glob(os.path.join(self.folder, "run", "state-*.txt")):
            with open(path) as f:
                _, ticks, precision = f.readline().split()
            out.append((int(ticks) * 10 ** (int(precision) + 15), os.path.basename(path)))
        return sorted(out)

    def restart(self, state, like, log):
        """From a checkpoint: "" where its lines and its waves from there on are the full run's."""
        fs, file = state
        code, lines, said = self.run("from=" + file)
        if code:
            return f"from {file}: exit {code}: " + "\n".join(lines[-5:])
        self.join(os.path.join(self.folder, "base.vcd"), fs, self.folder, "waves.vcd")
        r = subprocess.run([self.program, "compare", like, os.path.join(self.folder, "waves.vcd"), str(fs)], capture_output=True, text=True)
        if r.returncode:
            return f"from {file} ({fs} fs): {r.stdout}"
        if lines != log:
            return f"from {file}: it says\n" + "\n".join(lines[-12:]) + "\nand not\n" + "\n".join(log[-12:])
        with open(os.path.join(self.folder, "run", "restored.txt")) as f:
            self.said = said + f.read()
        return ""


def same(program, base, design, tool, when, count):
    """The design unchanged, from each checkpoint."""
    p = Project(program, base, f"{design}-same", design, tool)
    log, _ = p.full(when)
    states = p.states()
    if len(states) != count:
        return f"{len(states)} checkpoints, not {count}"
    for s in states:
        if why := p.restart(s, os.path.join(p.folder, "base.vcd"), log):
            return why
        if "the same" not in p.said or "new " in p.said or "gone " in p.said:
            return "it says " + p.said
    return ""


def changed(program, base, design, tool, when, edits, want):
    """The design changed, from each checkpoint before the change shows: like a full run of it as it is now."""
    p = Project(program, base, f"{design}-changed", design, tool)
    old, _ = p.full(when)
    p.edit(*edits)
    other = os.path.join(p.root, "full")
    log, _ = p.full(when, other)
    after = os.path.join(other, "base.vcd")
    r = subprocess.run([program, "compare", os.path.join(p.folder, "base.vcd"), after, "0"], capture_output=True, text=True)
    if log == old and "the same" in r.stdout:
        return "the change changes nothing"
    states = p.states()[:3]
    for s in states:
        if why := p.restart(s, after, log):
            return why
    return ", ".join(f"no {w!r} in {p.said}" for w in want if w not in p.said)


def refused(program, base, name, tool, before, after, want, design="link"):
    """A run whose testbench does not do as it did, or whose design's outputs came by themselves: 97, and why."""
    p = Project(program, base, name, design, tool, before)
    p.full("1us 2us")
    p.edit(*after)
    code, lines, _ = p.run("from=state-2.txt")
    with open(os.path.join(p.folder, "run", "unusable.txt")) as f:
        why = f.read()
    return "" if code == 97 and want in why and any("checkpoint: " + want in line for line in lines) else f"exit {code}: {why}"


def main():
    program = os.path.abspath(sys.argv[1])
    tools = [t for t, exe in TOOLS.items() if shutil.which(exe)]
    if not tools:
        print("SKIP: no simulator here (iverilog, verilator)")
        return 0
    # (What Verilator writes compiles in half the time so, and runs for a moment only.)
    os.environ["MAKEFLAGS"] = "OPT_FAST=-O0 OPT_GLOBAL=-O0"
    link = [("link.sv", "// CHANGE", LINK), ("link.sv", "total <= total + {8'd0, sum ^ sums[at - 3'd1]};", "total <= total + {8'd0, sum ^ sums[at - 3'd1]} + 16'(many - 5'd17);")]
    mix = [("mix.v", "always @* rdata", MIX + "\n    always @* rdata"), ("mix.v", "{across, never}", "{across ^ {seen, seen} ^ 4'b1010, never}")]
    # (The testbench reads a file blit cannot know of; it writes into the design.)
    reads = [("link_tb.sv", "beat = 0;", 'beat = 0; seed_file = $fopen("SEED", "r"); void\'($fscanf(seed_file, "%d", extra));'), ("link_tb.sv", "int sent = 0,", "int seed_file, extra, sent = 0,"),
             ("link_tb.sv", "8'(random())", "8'(random() + extra)")]
    pokes = [("mix_tb.v", "#23 rst_n = 1;", "#23 rst_n = 1; #600.5 both.first.never = 3'd7;")]
    bad = []
    with tempfile.TemporaryDirectory() as base, concurrent.futures.ThreadPoolExecutor(os.cpu_count() or 2) as pool:
        jobs = []
        for t in tools:
            jobs += [
                (f"link, the same, in {t}", pool.submit(same, program, base, "link", t, "every 900ns 1234ns", 7)),
                (f"mix, the same, in {t}", pool.submit(same, program, base, "mix", t, "3 250.3ns 1us 2us 3.9us", 5)),
                (f"link, changed, in {t}", pool.submit(changed, program, base, "link", t, "every 900ns", link,
                                                       ["safe", "changed link (link.sv): many, total", "added link.many", "new link_tb.u_link.many 5 1 starts 11"])),
                (f"mix, changed, in {t}", pool.submit(changed, program, base, "mix", t, "every 150ns", mix, ["safe", "added mix.seen", "new mix_tb.both.first.seen 2 1 starts 2", "new mix_tb.both.genblk1.second.seen"])),
                (f"another testbench's course, in {t}", pool.submit(refused, program, base, "reads", t, reads, [("SEED", "1", "2")], "the testbench did not do as it did")),
                (f"a design changed from outside, in {t}", pool.submit(refused, program, base, "pokes", t, pokes, [], "the design's outputs changed by themselves", "mix")),
            ]
        for what, j in jobs:
            try:
                why = j.result()
            except (AssertionError, OSError, subprocess.SubprocessError) as e:
                why = f"{type(e).__name__}: {e}"
            print(("FAIL: " if why else "ok: ") + what + (f": {why}" if why else ""))
            if why:
                bad.append(what)
    print(f"{len(bad)} failed" if bad else "all passed")
    return bool(bad)


if __name__ == "__main__":
    sys.exit(main())
