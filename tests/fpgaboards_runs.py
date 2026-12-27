#!/usr/bin/env python3
"""A project for each FPGA board blit knows, with everything the board has, in
SystemVerilog and in Verilog, as New project makes it: its testbench passes in
Icarus, Verilator's lint finds nothing, and Yosys builds it for the board's
FPGA.

  tests/fpgaboards_runs.py PATH/TO/blit_fpgaboards_test [--bit] [WORDS IN A BOARD'S NAME...]

--bit: each built to its bitstream too (make bit), where nextpnr and the
packer of its family are on the PATH; not part of the suite, as it takes
minutes. Vivado's and Quartus's are not built.
"""
import concurrent.futures
import os
import shutil
import subprocess
import sys
import tempfile

import testhome

# The family's Yosys command, nextpnr and packer, by its constraint file's ending.
FAMILIES = {".pcf": ("synth_ice40", "nextpnr-ice40", "icepack"), ".lpf": ("synth_ecp5", "nextpnr-ecp5", "ecppack"), ".cst": ("synth_gowin", "nextpnr-himbaechel", "gowin_pack"),
            ".xdc": ("synth_xilinx -arch xc7", "nextpnr-xilinx", "xc7frames2bit"), ".qsf": ("synth_intel_alm", "", "")}


def sh(cmd, cwd, limit=280):
    try:
        r = subprocess.run(["sh", "-c", cmd], cwd=cwd, capture_output=True, text=True, errors="replace", timeout=limit)
    except subprocess.TimeoutExpired:
        return 1, f"not done in {limit} s"
    return r.returncode, r.stdout + r.stderr


def family(d):
    folder = os.path.join(d, "constraints")
    names = os.listdir(folder) if os.path.isdir(folder) else ["top.qsf"]
    return FAMILIES[os.path.splitext(names[0])[1]]


def checks(d, bit):
    """What is wrong with the project in a folder: (what, the tool's words)."""
    wrong = []
    if shutil.which("iverilog"):
        code, out = sh("make -s test", d)
        if code or "PASS" not in out.splitlines():
            wrong.append(("make test", out))
        elif "warning" in out.lower():
            wrong.append(("Icarus warns", out))
    if shutil.which("verilator"):
        code, out = sh("make -s lint", d)
        if code or "%" in out:
            wrong.append(("make lint", out))
    synth, router, packer = family(d)
    if bit and router and shutil.which(router) and shutil.which(packer):
        if "Vivado" not in open(os.path.join(d, "Makefile")).readline():
            code, out = sh("make bit", d, 1200)
            made = [f for f in ("top.bin", "top.bit", "top.fs") if os.path.exists(os.path.join(d, "build", f))]
            if code or not made or not all(os.path.exists(os.path.join(d, "build", f)) for f in ("timing.json", "routed.json", "nextpnr.log")):
                wrong.append(("make bit", out))
            else:
                print(f"{os.path.basename(d)}: {made[0]}, {os.path.getsize(os.path.join(d, 'build', made[0]))} bytes", flush=True)
    elif shutil.which("yosys") and synth and not d.endswith("-open"):
        top = "top.sv" if d.endswith("-sv") else "top.v"
        code, out = sh(f'yosys -q -p "read_verilog {"-sv " if top.endswith("sv") else ""}src/{top}; {synth} -top top; check -assert"', d)
        if code or "Warning" in out:
            wrong.append(("yosys", out))
    return wrong


def main(argv):
    program, words = os.path.abspath(argv[0]), [w for w in argv[1:] if w != "--bit"]
    bit = "--bit" in argv
    with tempfile.TemporaryDirectory(prefix="fpgaboards.") as tmp:
        subprocess.run([program, "write", tmp], check=True)
        dirs = [os.path.join(tmp, d) for d in sorted(os.listdir(tmp)) if all(w.lower() in d.lower() for w in words)]
        with concurrent.futures.ThreadPoolExecutor(min(4, os.cpu_count() or 1)) as pool:
            found = list(pool.map(lambda d: checks(d, bit), dirs))
    failed = 0
    for d, wrong in zip(dirs, found):
        for what, out in wrong:
            failed += 1
            print(f"FAIL: {os.path.basename(d)}: {what}\n" + "\n".join("    " + line for line in out.splitlines()[-12:]))
    if not dirs:
        print("FAIL: no project was written")
    if not failed and dirs:
        print(f"fpgaboardsruns: {len(dirs)} projects passed")
    return 1 if failed or not dirs else 0


if __name__ == "__main__":
    testhome.ensure(sys.argv)
    sys.exit(main(sys.argv[1:]))
