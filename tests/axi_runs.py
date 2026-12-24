#!/usr/bin/env python3
"""The systems blit makes of blocks (tests/axi), as they are written: each
simulated in Verilator and in Icarus with masters that ask at random and at
once (every answer checked), read by Verilator's lint and built by Yosys for
two FPGA families with nothing left undriven; its C header compiled and its
addresses the file's; and one whose addresses overlap refused, with nothing
written.

  tests/axi_runs.py PATH/TO/blit_axicompose_test [CASES WITH THIS IN THEIR NAME]
"""
import concurrent.futures
import os
import re
import shutil
import subprocess
import sys
import tempfile

AXI = os.path.join(os.path.dirname(os.path.abspath(__file__)), "axi")
SOURCES = {"node": ["regs_lite.v", "rom_lite.v"], "video": ["regs_lite.v", "axi_ram.v", "stream.v"]}


def sh(cmd, cwd):
    r = subprocess.run(["sh", "-c", cmd], cwd=cwd, capture_output=True, text=True, errors="replace", timeout=280)
    return r.returncode, r.stdout + r.stderr


def write(program, d, system, change=None):
    """A system's sources in a folder of its own, and what blit makes of it there."""
    os.makedirs(d)
    for f in [system + ".blocks", "timer.rdl", "master.sv", f"tb_{system}.sv", *SOURCES[system]]:
        shutil.copy(os.path.join(AXI, f), d)
    if change:
        with open(os.path.join(d, system + ".blocks")) as f:
            text = f.read()
        assert change[0] in text
        with open(os.path.join(d, system + ".blocks"), "w") as f:
            f.write(text.replace(*change))
    r = subprocess.run([program, "write", d, os.path.join(d, system + ".blocks"), *[os.path.join(d, f) for f in SOURCES[system]]], capture_output=True, text=True)
    return r.returncode, r.stdout


def simulated(tool, system):
    def run(program, d):
        code, out = write(program, d, system)
        if code:
            return out
        files = " ".join([f"{system}.v", f"{system}_axi.v", *SOURCES[system], "master.sv", f"tb_{system}.sv"])
        if tool == "icarus":
            code, out = sh(f"iverilog -g2012 -s tb_{system} -o sim {files} && vvp -n sim", d)
        else:
            code, out = sh(f"verilator --binary --timing -j 2 -Wno-fatal --top-module tb_{system} --Mdir obj -o sim {files} && obj/sim", d)
        return "" if code == 0 and f"PASS {system}" in out and "FAIL" not in out else out
    return run


def linted(system):
    def run(program, d):
        code, out = write(program, d, system)
        if code:
            return out
        # (The systems' own files: every warning. The blocks' are theirs.)
        code, out = sh(f"verilator --lint-only -Wall -Wno-fatal --top-module {system} {system}.v {system}_axi.v {' '.join(SOURCES[system])}", d)
        said = [l for l in out.splitlines() if re.match(r"%(Warning|Error).*\b" + system + r"(_axi)?\.v:", l)]
        return "\n".join(said) or (out if code else "")
    return run


def built(system):
    def run(program, d):
        code, out = write(program, d, system)
        if code:
            return out
        # (-assert: no net without a driver, or with two.)
        jobs = {t: f"read_verilog {system}.v {system}_axi.v {' '.join(SOURCES[system])}; synth_{t} -top {system}; check -assert" for t in ("xilinx", "ice40")}
        with concurrent.futures.ThreadPoolExecutor(len(jobs)) as pool:
            for name, (code, out) in zip(jobs, pool.map(lambda j: sh(f'yosys -q -p "{j}"', d), jobs.values())):
                if code:
                    return name + ": " + out
        return ""
    return run


def header(program, d):
    code, out = write(program, d, "node")
    if code:
        return out
    with open(os.path.join(d, "use.c"), "w") as f:
        f.write('#include "node.h"\n#include "node.h"\n#include <stdio.h>\n'
                'int main(void) { printf("%x %x %x %x %x\\n", TIMER_BASE + TIMER_LOAD_OFFSET, TIMER_CTRL_MODE_MASK, TIMER_CTRL_RESET, LEDS_BASE, BOOT_SIZE); return 0; }\n')
    code, out = sh("${CC:-cc} -Wall -Werror -o use use.c && ./use", d)
    return "" if code == 0 and out == "40000004 30 10 40001000 10000\n" else out


def refused(program, d):
    code, out = write(program, d, "node", ("0x4000_1000 4K", "0x4000_0000 64K"))
    want = "25: leds.s_axi, 0x4000_0000 to 0x4000_ffff, overlaps timer.s_axi (line 19), 0x4000_0000 to 0x4000_0fff\n"
    left = [f for f in os.listdir(d) if f.startswith("node") and f != "node.blocks"]
    return "" if code == 1 and out == want and not left else f"{code} {out}{left}"


def main(argv):
    program = os.path.abspath(argv[1])
    only = argv[2] if len(argv) > 2 else ""
    cases = {"header": ("cc", header), "refused": ("", refused)}
    for s in SOURCES:
        cases[f"{s} icarus"] = ("iverilog", simulated("icarus", s))
        cases[f"{s} verilator"] = ("verilator", simulated("verilator", s))
        cases[f"{s} lint"] = ("verilator", linted(s))
        cases[f"{s} yosys"] = ("yosys", built(s))
    cases = {n: c for n, c in cases.items() if only in n}
    failed = 0
    with tempfile.TemporaryDirectory() as base, concurrent.futures.ThreadPoolExecutor(2) as pool:
        jobs = {}
        for name, (tool, run) in cases.items():
            if tool and not shutil.which(tool):
                print(f"skip  {name}: no {tool}")
            else:
                jobs[name] = pool.submit(run, program, os.path.join(base, name.replace(" ", "_")))
        for name, job in jobs.items():
            try:
                out = job.result()
            except subprocess.TimeoutExpired as e:
                out = f"it did not end: {e.cmd}"
            print(f"{'FAIL' if out else 'ok'}  {name}" + ("\n" + out[-3000:] if out else ""), flush=True)
            failed += bool(out)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
