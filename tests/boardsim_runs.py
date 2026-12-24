#!/usr/bin/env python3
"""Board scripts run by `blit --board-sim`: tests/boardsim/faults.simscript,
the same file for the Arm and the RISC-V board, on a stand-in for Renode
(tests/boardsim/renode) and, where they are installed, on QEMU and on
Renode itself with app.c built by the cross compilers there are; the
sensors' script likewise; and what is said when a run cannot be, or fails.
No hardware, and no network but the simulator's own port on this machine.

  tests/boardsim_runs.py PATH/TO/blit
"""
import concurrent.futures
import os
import shutil
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SIM = os.path.join(HERE, "boardsim")
CFLAGS = ["-Os", "-g", "-ffreestanding", "-nostdlib", "-nostartfiles", "-Wall", "-Wextra", "-Werror", "-Wl,--build-id=none"]
ARM = ["arm-none-eabi-gcc", "-mthumb"]
RISCV = ["riscv64-unknown-elf-gcc", "-march=rv32imac_zicsr", "-mabi=ilp32", "-mcmodel=medany"]
# A program: how it is built, and QEMU's name for its processor.
PROGRAMS = {
    "arm": (ARM + ["-mcpu=cortex-m4", "-T", "arm.ld", "app.c"], "qemu-system-arm"),
    "riscv": (RISCV + ["-T", "riscv.ld", "app.c"], "qemu-system-riscv32"),
    "thermo-arm": (ARM + ["-mcpu=cortex-m4", "-DSTM32", "-T", "arm.ld", "thermo.c"], "qemu-system-arm"),
    "lm3s": (ARM + ["-mcpu=cortex-m3", "-T", "lm3s.ld", "thermo.c"], "qemu-system-arm"),
}


def small_elf(path, machine, where):
    """An ELF with no code and one variable, `mode`: enough for the stand-in."""
    names, strings = b"\0.symtab\0.strtab\0.shstrtab\0", b"\0mode\0"
    symbols = bytes(16) + struct.pack("<IIIBBH", 1, where, 4, 0x11, 0, 1)
    at = 52
    sections = [bytes(40)]
    body = b""
    for name, kind, data, link, info, entry in ((1, 2, symbols, 2, 1, 16), (9, 3, strings, 0, 0, 0), (17, 3, names, 0, 0, 0)):
        sections.append(struct.pack("<10I", name, kind, 0, 0, at + len(body), len(data), link, info, 4, entry))
        body += data + bytes(-len(data) % 4)
    head = b"\x7fELF\x01\x01\x01" + bytes(9) + struct.pack("<HHIIIIIHHHHHH", 2, machine, 1, where, 0, at + len(body), 0, 52, 32, 0, 40, len(sections), 3)
    with open(path, "wb") as f:
        f.write(head + body + b"".join(sections))


def main():
    blit = os.path.abspath(sys.argv[1])
    bad, tried = [], []
    real = shutil.which("renode")
    # (The PATH's order: the stand-in first, or none of ours.)
    fake = SIM + os.pathsep + os.environ["PATH"]

    def sim(args, env=None, path=None, cwd=SIM):
        e = {**os.environ, "PATH": path or os.environ["PATH"], **(env or {})}
        r = subprocess.run([blit, "--board-sim", *args], capture_output=True, text=True, timeout=110, env=e, cwd=cwd, check=False)
        return r.returncode, r.stdout + r.stderr

    def check(name, got, code, *parts, no=()):
        why = [] if got[0] == code else ["exit %d, not %d" % (got[0], code)]
        why += ["no %r" % p for p in parts if p not in got[1]] + ["%r is there" % p for p in no if p in got[1]]
        tried.append(name)
        if why:
            bad.append("%s: %s\n%s" % (name, "; ".join(why), got[1][-3000:]))

    with tempfile.TemporaryDirectory(prefix="boardsim-") as tmp:
        def at(*names):
            return os.path.join(tmp, *names)

        def write(name, text):
            with open(at(name), "w") as f:
                f.write(text)
            return at(name)

        small = {"arm": at("small-arm.elf"), "riscv": at("small-riscv.elf")}
        small_elf(small["arm"], 40, 0x20000010)
        small_elf(small["riscv"], 243, 0x80000010)

        def stand_in(board):
            log = at("said-" + board)
            got = sim(["faults.simscript", "--with", "renode", "--board", board + ".dts", "--elf", small[board]], {"FAKE_RENODE_SAID": log}, fake)
            check("the faults on the stand-in, " + board, got, 0, "Renode 1.17.1: ", '"boot, memory lost" came', "modem: a reply dropped, \"OK\\r\\n\", 3 to go",
                  "bit 3 of mode stuck high", '"memory fault" came', "brown-out: the supply is gone for 50ms", "Passed on Renode 1.17.1", no=["error"])
            if not os.path.exists(log):
                return
            with open(log) as f:
                said = f.read()
            port, mode = ("gpioc 13", "0x20000010") if board == "arm" else ("gpio0 18", "0x80000010")
            for part in ("machine LoadPlatformDescription @", "sysbus LoadELF @" + small[board], "blit Level sysbus." + port + " false", "blit Stick sysbus " + mode + " 3 true",
                         "blit Free sysbus " + mode + " 3", "blit Scribble sysbus", "machine Reset"):
                if part not in said:
                    bad.append("%s: the stand-in was not told %r:\n%s" % (board, part, said[:3000]))

        def refused():
            """What this Renode has no model of is left out, and said."""
            arm = ["--with", "renode", "--board", "arm.dts", "--elf", small["arm"]]
            script = write("boot.simscript", 'expect "boot"\n')
            check("a model it lacks", sim([script, *arm], {"FAKE_RENODE_LACKS": "I2C.STM32F7_I2C"}, fake), 0, "i2c1 (I2C.STM32F7_I2C)", "Passed on Renode")
            check("a serial port it lacks", sim([script, *arm], {"FAKE_RENODE_LACKS": "UART.STM32F7_USART"}, fake), 2, "usart1", no=["Passed"])
            check("a Renode that dies", sim([script, *arm], {"FAKE_RENODE_DIES": "emulation RunFor"}, fake), 1,
                  script + ":1:1: error: Renode ended at \"emulation RunFor", "InvalidCastException", "FAILED on Renode")
            check("one that dies at once", sim([script, *arm], {"FAKE_RENODE_DIES": "include"}, fake), 2, "InvalidCastException")

        def told():
            """What is wrong, at its line, and the exit status for a script of CI's."""
            arm = ["--board", "arm.dts", "--elf", small["arm"]]
            script = write("a.simscript", 'wait 10ms\nexpect "never said" within 50ms\n')
            check("a step that fails", sim([script, "--with", "renode", *arm], path=fake), 1, script + ':2:1: error: "never said" did not come within 50ms', "FAILED on Renode")
            script = write("b.simscript", 'expect "boot"\nnever "button"\npress sw0\nwait 100ms\n')
            check("what should never come", sim([script, "--with", "renode", *arm], path=fake), 1, script + ':2:1: error: "button" came, which it never should')
            script = write("c.simscript", "prod sw0\nbochs: wait 1s\n")
            check("a script that says nothing", sim([script, *arm], path=fake), 2, script + ":1:1: error: \"prod\" is not known here", script + ":2:1: error: no simulator is called bochs")
            script = write("d.simscript", "press sw7\n")
            check("a name there is not", sim([script, "--with", "renode", *arm], path=fake), 2, script + ":1:1: error: on Renode: the devicetree has no sw7", no=["Passed"])
            # (A folder for the PATH with no simulator: what the devicetree is read with, and the stand-in's python3.)
            nothing = os.path.join(tmp, "nothing")
            os.makedirs(nothing)
            os.symlink(sys.executable, os.path.join(nothing, "python3"))
            for cc in filter(shutil.which, ("cc", "gcc", "clang", "sh")):
                os.symlink(shutil.which(cc), os.path.join(nothing, cc))
            got = sim(["faults.simscript", *arm], path=nothing)
            check("no simulator here", got, 2, "Renode is not here (renode)", "QEMU is not here (qemu-system-arm)", "no simulator here can run this")
            got = sim(["faults.simscript", "--with", "qemu", "--with", "renode", *arm], path=SIM + os.pathsep + nothing)
            check("the other one still runs", got, 2, "error: QEMU is not here (qemu-system-arm)", "Passed on Renode")
            check("no program", sim(["faults.simscript", "--board", "arm.dts"], path=fake), 2, "which program?")
            check("no board", sim(["faults.simscript", "--elf", small["arm"]], path=fake, cwd=nothing), 2, "error")

        def board():
            """The platform written, with a project's own model in it."""
            os.makedirs(at("project", ".blit"))
            write("project/.blit/simboard.json", '{ "parts": [ { "device": ["st,hts221"], "kind": "sensor", "renode": "Sensors.Mine" } ] }')
            repl = at("project", ".blit", "sim", "arm.repl")
            check("the platform", sim(["--write-board", repl, "--root", at("project"), "--board", os.path.join(SIM, "arm.dts")]), 0, "8 devices and 2 memories of Test board, Arm", no=["no model"])
            with open(repl) as f:
                if "hts221: Sensors.Mine @ i2c1 0x5F" not in f.read():
                    bad.append("the platform has no model of the project's own")
            write("project/.blit/simboard.json", "{")
            check("a file of its own that is no JSON", sim(["--write-board", repl, "--root", at("project"), "--board", os.path.join(SIM, "arm.dts")]), 2, "simboard.json:1:1: error: not JSON")

        # The real ones, with firmware there is a compiler for.
        built = {}
        for name, (cc, _) in PROGRAMS.items():
            if not shutil.which(cc[0]):
                continue
            built[name] = at(name + ".elf")
            r = subprocess.run([*cc, *CFLAGS, "-o", built[name]], capture_output=True, text=True, cwd=SIM, check=False)
            if r.returncode:
                bad.append("%s does not build: %s" % (name, r.stderr[-2000:]))
                del built[name]

        def on(simulator, name, script, *parts):
            got = sim([script, "--with", simulator, "--board", name + ".dts", "--elf", built[name]])
            check("%s on %s, %s" % (script, simulator, name), got, 0, "Passed on", *parts, no=["error"])

        jobs = [lambda: stand_in("arm"), lambda: stand_in("riscv"), refused, told, board]
        for name in built:
            script = "faults.simscript" if name in ("arm", "riscv") else "sensors.simscript"
            if shutil.which(PROGRAMS[name][1]) and name != "thermo-arm":
                jobs.append(lambda name=name, script=script: on("qemu", name, script))
            if real and name != "lm3s":
                jobs.append(lambda name=name, script=script: on("renode", name, script))
        if "thermo-arm" in built and shutil.which("qemu-system-arm"):
            jobs.append(lambda: check("a sensor QEMU has not", sim(["sensors.simscript", "--with", "qemu", "--board", "thermo-arm.dts", "--elf", built["thermo-arm"]]), 2,
                                      "sensors.simscript:4:1: error: on QEMU: QEMU has no tmp108 (ti,tmp108)"))
        with concurrent.futures.ThreadPoolExecutor(3) as pool:
            for done in [pool.submit(j) for j in jobs]:
                done.result()

    print("%d checks%s%s" % (len(tried), "" if any("on qemu" in t for t in tried) else "; no QEMU or cross compiler here", "" if real else "; no Renode here, but a stand-in"))
    for b in bad:
        print("FAIL: " + b)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
