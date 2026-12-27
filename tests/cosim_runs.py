#!/usr/bin/env python3
"""The firmware of tests/cosim run against tests/cosim/timer.sv: the driver
unchanged over AXI, Wishbone and APB, in each simulator there is (Verilator
through DPI, Icarus through VPI), by each compiler there is (GCC, clang), an
interrupt delivered each time; a stop condition, a bus error, a bus that
never answers and a design that does not start. No window: blit's part, the
folder of a run, is written by `blit_cosim_test write`.

  tests/cosim_runs.py PATH/TO/blit_cosim_test
"""
import concurrent.futures
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
TIMER = os.path.join(HERE, "cosim", "timer.sv")
WANT = """scratch 00abcd00 byte ab
polled until done
interrupts 1, value 0, ctrl 2
"""
TOOLS = {"verilator": "verilator", "xsim": "xvlog", "icarus": "iverilog"}


def compilers():
    """The names to build the firmware with: GCC's and clang's, one each."""
    found = {}
    for cc in ("cc", "gcc", "clang", "gcc-16", "gcc-15", "clang-22"):
        if not shutil.which(cc):
            continue
        said = subprocess.run([cc, "--version"], capture_output=True, text=True).stdout
        found.setdefault("clang" if "clang" in said else "gcc", cc)
    return found


def firmware(root, main=None, driver=None):
    os.makedirs(root)
    for f in ("timer.c", "timer.h", "main.c"):
        shutil.copy(os.path.join(HERE, "cosim", f), root)
    if main:
        with open(os.path.join(root, "main.c"), "w") as f:
            f.write(main)
    if driver:
        with open(os.path.join(root, "timer.c")) as f:
            text = f.read()
        with open(os.path.join(root, "timer.c"), "w") as f:
            f.write(driver(text))
    return root


def run(program, base, name, module, tool, cc, main=None, driver=None, stop="", source=TIMER, env=None):
    """A co-simulation written, built and run: (its exit code, what it said)."""
    root = firmware(os.path.join(base, name), main, driver)
    folder = os.path.join(root, "run")
    os.makedirs(folder)
    subprocess.run([program, "write", source, module, tool, cc, root, folder, *([stop] if stop else [])], check=True)
    out = ""
    for script in ("build.sh", "run.sh"):
        r = subprocess.run(["sh", os.path.join(folder, script)], capture_output=True, text=True, timeout=100, env={**os.environ, **(env or {})})
        out += r.stdout + r.stderr
        if r.returncode:
            break
    return r.returncode, out, folder


def main():
    program = os.path.abspath(sys.argv[1])
    tools = [t for t, exe in TOOLS.items() if shutil.which(exe)]
    ccs = compilers()
    if not tools or not ccs:
        print("SKIP: no simulator (iverilog, verilator) or no compiler here")
        return 0
    # (What Verilator writes compiles in half the time so, and runs for a moment only.)
    os.environ["MAKEFLAGS"] = "OPT_FAST=-O0 OPT_GLOBAL=-O0"
    bad = []

    def same(base, module, tool, kind):
        code, out, folder = run(program, base, f"{module}-{tool}-{kind}", module, tool, ccs[kind])
        why = []
        if code or WANT not in out:
            why.append(f"exit {code}")
        # (Vivado's own ld with a newer libc: "error in /lib/crt1.o(.sframe); no .sframe will be created", the link done.)
        heard = "\n".join(l for l in out.split("\n") if not l.endswith(" will be created"))
        if "unknown" in heard or "error" in heard.lower():
            why.append("said what it should not")
        waves = os.path.join(folder, "waves.vcd")
        if not os.path.exists(waves) or "$enddefinitions" not in open(waves, errors="replace").read():
            why.append("no waves")
        if [f for f in ("ask", "told") if os.path.exists(os.path.join(folder, f))]:
            why.append("its pipes are still there")
        return f"{module} in {tool}, firmware by {kind}", ", ".join(why), out

    def says(base, name, want, code, **how):
        """A run that goes wrong, or stops: what it must say, and its code."""
        got, out, _ = run(program, base, name, how.pop("module", "timer_axi"), tools[-1], next(iter(ccs.values())), **how)
        why = "" if got == code and all(w in out for w in want) else f"exit {got}, wanted {code} and {want}"
        return name, why, out

    with tempfile.TemporaryDirectory() as base, concurrent.futures.ThreadPoolExecutor(3) as pool:
        head = '#include <stdio.h>\n#include "timer.h"\n'
        silent = os.path.join(base, "silent.sv")
        with open(TIMER) as f, open(silent, "w") as g:
            g.write(f.read().replace("if (wr) begin s_axi_bvalid <= 1;", "if (0) begin s_axi_bvalid <= 1;"))
        jobs = [pool.submit(same, base, m, t, k) for t in tools for m in ("timer_axi", "timer_wb", "timer_apb") for k in ccs if m != "timer_apb" or k == next(iter(ccs))]
        jobs += [
            pool.submit(says, base, "stop", ["cosim: the design's stop condition came, at ", "interrupts 1"], 0, stop="dut.core.value == 3"),
            pool.submit(says, base, "bus-error", ["cosim: write to 0x40000024, at ", "the bus answered with an error", "went on"], 0, module="timer_wb",
                        main=head + "int main(void) { *(volatile uint32_t*)(TIMER_BASE + 0x24) = 1; puts(\"went on\"); return 0; }\n"),
            pool.submit(says, base, "hang", ["cosim: write to 0x40000012, at ", "the bus never answered"], 4, source=silent),
            pool.submit(says, base, "exit-code", ["done"], 7, main=head + 'int main(void) { timer_start(5, 0); puts("done"); return 7; }\n'),
            pool.submit(says, base, "never-asked", [], 0, main="int main(void) { return 0; }\n"),
            pool.submit(says, base, "stays-high", ["interrupt 0 is still high after timer_isr has run 1000 times in a row"], 0,
                        main=head + "int main(void) { timer_start(5, 1); while (timer_fired < 1100) {} return 0; }\n",
                        driver=lambda c: c.replace("void timer_isr(void) {\n    TIMER->STATUS = TIMER_STATUS_DONE;", "void timer_isr(void) {\n    (void)TIMER->STATUS;")),
        ]
        for j in jobs:
            what, why, out = j.result()
            print(("FAIL: " if why else "ok: ") + what + (f": {why}\n{out}" if why else ""))
            if why:
                bad.append(what)
    print(f"{len(bad)} failed" if bad else "all passed")
    return bool(bad)


if __name__ == "__main__":
    sys.exit(main())
