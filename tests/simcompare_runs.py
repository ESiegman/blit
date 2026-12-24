#!/usr/bin/env python3
"""A simulator and a board compared by `blit --board-compare`: one program
(tests/simcompare/app.c) for an Arm and a RISC-V, on QEMU that blit starts
and on a "board" that is QEMU too, behind a gdb server that plants a register
that differs (tests/simcompare/proxy.py): it is found, and what always
differs can be left out. No
hardware, and no network but the servers' ports on this machine.

  tests/simcompare_runs.py PATH/TO/blit
"""
import concurrent.futures
import json
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
CFLAGS = ["-g", "-O1", "-ffreestanding", "-nostdlib", "-nostartfiles", "-Wall", "-Wextra", "-Werror", "-Wl,--build-id=none", "-Wl,--no-warn-rwx-segments"]
# How it is built, QEMU's name and machine, its SVD, a register that is
# planted (and its bits), what differs from run to run by itself, and what
# its interrupt or trap is taken by.
BOARDS = {
    "arm": {"cc": ["arm-none-eabi-gcc", "-mthumb", "-mcpu=cortex-m3", "-T", "boards/cm.ld"], "qemu": "qemu-system-arm", "machine": "mps2-an385", "svd": "registers/arm.svd",
            "plant": ("UART0.CTRL", 0x40004008, 0x4), "moves": ["TIMER0.VALUE"], "handler": "TIMER0_Handler"},
    "riscv": {"cc": ["riscv64-unknown-elf-gcc", "-march=rv32imac_zicsr", "-mabi=ilp32", "-mcmodel=medany", "-T", "faults/sifive_e.ld"], "qemu": "qemu-system-riscv32", "machine": "sifive_e", "svd": "registers/rv.svd",
              "plant": ("GPIO0.OUTPUT_EN", 0x10012008, 0x40), "moves": [], "handler": "trap"},
}


def main():
    blit = os.path.abspath(sys.argv[1])
    bad, tried = [], []

    with tempfile.TemporaryDirectory(prefix="simcompare-") as tmp:

        def project(name):
            """A folder with the program built in it (None: no compiler, or no QEMU, for it here)."""
            b = BOARDS[name]
            root = os.path.join(tmp, name)
            if not shutil.which(b["cc"][0]) or not shutil.which(b["qemu"]):
                return None
            os.makedirs(os.path.join(root, ".blit"))
            shutil.copy(os.path.join(HERE, "simcompare", "app.c"), root)
            shutil.copy(os.path.join(HERE, b["svd"]), os.path.join(root, "chip.svd"))
            cc = [os.path.join(HERE, a) if a.endswith(".ld") else a for a in b["cc"]]
            for out, more in (("app.elf", []), ("other.elf", ["-Os"])):
                r = subprocess.run([*cc, *CFLAGS, *more, "-o", out, "app.c"], cwd=root, capture_output=True, text=True, check=False)
                if r.returncode:
                    raise SystemExit("app.c does not build for %s: %s" % (name, r.stderr[-2000:]))
            return root

        def compare(root, config, *args, plant=None, on="app.elf", keep_board=False, env=None):
            """What is said, and the exit status; the board: QEMU behind the proxy, but where config names another."""
            b = BOARDS[os.path.basename(root)]
            config = {"simulator": "qemu:" + b["machine"], "program": "app.elf", "svd": "chip.svd", "points": ["main"], **config}
            proxy = None
            if not keep_board:
                plants = [] if not plant else ["--plant", "%#x=%#x" % plant]
                proxy = subprocess.Popen([sys.executable, os.path.join(HERE, "simcompare", "proxy.py"), *plants, "--", b["qemu"], "-M", b["machine"], "-display", "none", "-serial", "null", "-monitor", "null", "-kernel", on],
                                         cwd=root, stdout=subprocess.PIPE, text=True)
                config["board"] = "gdb:127.0.0.1:" + proxy.stdout.readline().strip()
            with open(os.path.join(root, ".blit", "simcompare.json"), "w") as f:
                json.dump(config, f)
            r = subprocess.run([blit, "--board-compare", *args], cwd=root, capture_output=True, text=True, timeout=110, check=False, env={**os.environ, **(env or {})})
            if proxy:
                proxy.terminate()
                proxy.wait(20)
                proxy.stdout.close()
            return r.returncode, r.stdout + r.stderr

        def check(name, got, code, *parts, no=()):
            why = [] if got[0] == code else ["exit %d, not %d" % (got[0], code)]
            why += ["no %r" % p for p in parts if p not in got[1]] + ["%r is there" % p for p in no if p in got[1]]
            tried.append(name)
            if why:
                bad.append("%s: %s\n%s" % (name, "; ".join(why), got[1][-4000:]))

        def line_of(text):
            with open(os.path.join(HERE, "simcompare", "app.c")) as f:
                return 1 + next(i for i, l in enumerate(f) if text in l)

        def board(name):
            root = project(name)
            if not root:
                return
            b = BOARDS[name]
            reg, at, bits = b["plant"]
            moves = {"leave_out": b["moves"]} if b["moves"] else {}
            step, handler = "step x2", b["handler"]

            # Two that are the same: but for a timer, whose count is another each time.
            check(name + ", nothing planted", compare(root, {"points": ["main", step, handler], **moves}), 0, "The same at all 4 points", "not reset, but run on from where it was", no=["differ"])
            # The register planted: found at each point, and said again only once.
            planted = compare(root, {"points": ["main", step, handler], **moves}, plant=(at, bits))
            check(name + ", a register planted", planted, 1, "They differ at 4 of 4 points", reg, "1 as at the point before", "main  app.c:%d" % line_of("int main(void) {"))
            check(name + ", what it sets", compare(root, {"points": [step], **moves}, plant=(at, bits)), 1, "step (arrival 2)")
            # Left out: for good, and at one point alone.
            check(name + ", left out", compare(root, {"points": ["main", step, handler], "leave_out": [reg, *b["moves"]]}, plant=(at, bits)), 0, "The same at all 4 points", "left out")
            check(name + ", left out from the command line", compare(root, {"points": ["main"], **moves}, "--leave-out", reg, plant=(at, bits)), 0, "The same at the one point")
            check(name + ", left out at a point", compare(root, {"points": ["main", "step"], "leave_out": [reg + " at main", *b["moves"]]}, plant=(at, bits)), 1, "They differ at 1 of 2 points", "main  app.c", "the same")
            # An interrupt whose priority differs, and that alone left out.
            if name == "arm":
                priority = (0xE000E408, 0x80)
                check(name + ", an interrupt's priority", compare(root, {"points": [handler], **moves}, plant=priority), 1, "interrupt.IRQ8  on, priority 3, active  on, priority 7, active")
                check(name + ", left out", compare(root, {"points": [handler], "leave_out": ["interrupt.*.priority", *b["moves"]]}, plant=priority), 0, "The same at the one point")
            # Only some registers looked at.
            check(name + ", some registers", compare(root, {"points": ["step"], "registers": ["core.pc", "core.sp"]}, plant=(at, bits)), 0, "2 values compared")
            check(name + ", a register of no SVD", compare(root, {"points": ["step"], "registers": ["MODE@%#x" % at]}, plant=(at, bits)), 1, "own.MODE")
            # Points: a line, one with no code (the next that has), one neither comes to.
            line = line_of("count += n;")
            check(name + ", a line", compare(root, {"points": ["app.c:%d" % line], **moves}), 0, "app.c:%d" % line, "The same at the one point")
            check(name + ", a line with no code", compare(root, {"points": ["app.c:%d" % (line_of("volatile u32 count") + 1)], **moves}), 0, "The same at the one point")
            check(name + ", never reached", compare(root, {"points": ["main", "never"], "within_ms": 700, **moves}), 1, "The same at the one point", "Neither came to 1 other point", "never  neither came here", "not in 0.7 s; it was in ")
            check(name + ", no such point", compare(root, {"points": ["nowhere"]}), 2, "error: the program has no function nowhere")
            # Another program on the board.
            check(name + ", another program", compare(root, {}, on="other.elf"), 2, "The board holds another program than app.elf", "flash it first")
            # The board's record in its place, with no board; the simulator's as well.
            kept = os.path.join(root, "kept.record")
            compare(root, {"points": ["main", step], **moves}, "--keep", kept, plant=(at, bits))
            check(name + ", the board as it was", compare(root, {"board": "kept.record", "points": ["main", step], **moves}, keep_board=True), 1, reg, ", as it was on 20")
            check(name + ", two records", compare(root, {"simulator": ".blit/compare/simulator.record", "board": "kept.record", "points": ["main", step], **moves}, keep_board=True), 1, reg)
            with open(os.path.join(root, ".blit", "compare", ".gitignore")) as f:
                if f.read() != "*\n":
                    bad.append(name + ": the records are not kept out of git")
            # What cannot be.
            check(name + ", no such machine", compare(root, {"simulator": "qemu:nonesuch"}), 2, "error: ")
            check(name + ", no such record", compare(root, {"board": "gone.record"}, keep_board=True), 2, "gone.record cannot be read")
            check(name + ", no server", compare(root, {"board": "gdb:nowhere"}, keep_board=True), 2, 'is not gdb:HOST:PORT')
            check(name + ", no point", compare(root, {"points": []}), 2, "no point to compare them at")
            # The run configuration's probe: its server started and ended, the program reset.
            with open(os.path.join(root, ".blit", "run.json"), "w") as f:
                json.dump({"configurations": [{"name": "fw", "program": "app.elf", "board": {"chip": "test", "svd": "chip.svd", "flash": {"interface": "stlink", "target": "test"}, "debug": {"preset": "openocd"}}}]}, f)
            env = {"PATH": os.path.join(HERE, "simcompare", "bin") + os.pathsep + os.environ["PATH"], "COMPARE_QEMU": "%s -M %s -display none -serial null -monitor null -kernel app.elf" % (b["qemu"], b["machine"])}
            probed = {"board": "probe", "program": "", "svd": "", "points": ["main", handler], **moves}
            check(name + ", by the probe", compare(root, probed, keep_board=True, env=env), 0, "the board (test, openocd)", "The same at all 2 points", no=["not reset"])
            env["COMPARE_QEMU"] = env["COMPARE_QEMU"].replace("app.elf", "other.elf")
            check(name + ", another program behind it", compare(root, probed, keep_board=True, env=env), 2, "flash it first")
            env["COMPARE_QEMU"] = "false"
            check(name + ", a probe that is not there", compare(root, probed, keep_board=True, env=env), 2, "the board (test, openocd) ended")

        with concurrent.futures.ThreadPoolExecutor(2) as pool:
            for done in [pool.submit(board, name) for name in BOARDS]:
                done.result()

        for text, want in (("{", ".blit/simcompare.json:1:1: error: not JSON"), ('{ "point": 1 }', '"point" is not known')):
            os.makedirs(os.path.join(tmp, "p", ".blit"), exist_ok=True)
            with open(os.path.join(tmp, "p", ".blit", "simcompare.json"), "w") as f:
                f.write(text)
            r = subprocess.run([blit, "--board-compare", "--root", os.path.join(tmp, "p")], capture_output=True, text=True, timeout=60, check=False)
            check("a configuration that is wrong: " + text, (r.returncode, r.stdout + r.stderr), 2, want)

    print("%d checks%s" % (len(tried), "" if len(tried) > 2 else "; no QEMU or cross compiler here"))
    for b in bad:
        print("FAIL: " + b)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
