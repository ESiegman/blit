#!/usr/bin/env python3
"""A stand-in for Zephyr's west (v1.5 with Zephyr v4.4), for
tests/drive/zephyr.py: `west build` writes the files a build folder is known
by, as Zephyr's CMake writes them, and a program (native_sim's compiled by
this machine's cc; a board's copied from FAKE_ELFS/ARCH.elf); `west boards`
lists some; `west flash`, `west debugserver` and `west simulate` say what
they were asked, the gdb server being QEMU. Each command goes into $LOG.
"""

import os
import shutil
import subprocess
import sys

# Board: architecture, its runners, the default to flash and to debug with,
# arguments of the runners, a simulator.
BOARDS = {
    "nrf52840dk/nrf52840": ("cortexm", ["nrfutil", "nrfjprog", "jlink", "pyocd", "openocd"], "nrfutil", "jlink", {"jlink": ["--device=nRF52840_xxAA"], "pyocd": ["--target=nrf52840"]}, None),
    "hifive1": ("riscv", ["hifive1", "openocd", "renode"], "hifive1", "openocd", {}, "renode"),
    "mps2/an385": ("cortexm", [], None, None, {}, None),
    "qemu_riscv32": ("riscv", [], None, None, {}, None),
    "native_sim": ("host", ["native"], "native", "native", {}, None),
}
QEMU = {"mps2/an385", "qemu_riscv32"}

args = sys.argv[1:]
with open(os.environ["LOG"], "a") as f:
    f.write("west " + " ".join(args) + "\n")


def option(name, usual=None):
    return args[args.index(name) + 1] if name in args else usual


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)


def build(dir, board, app):
    arch, runners, flash, debug, arguments, sim = BOARDS[board]
    zephyr = os.environ.get("ZEPHYR_BASE") or os.path.join(os.environ["FAKE_WORKSPACE"], "zephyr")
    write(
        dir + "/CMakeCache.txt",
        "# This is the CMakeCache file.\n//Selected board\nCACHED_BOARD:STRING=%s\nBOARD:STRING=%s\nZEPHYR_BASE:PATH=%s\nAPPLICATION_SOURCE_DIR:PATH=%s\nCMAKE_HOME_DIRECTORY:INTERNAL=%s\n%s"
        % (board, board, zephyr, app, app, "QEMU_BIN_DIR:PATH=/usr/bin\nQEMU:FILEPATH=/usr/bin/qemu-system-arm\n" if board in QEMU else ""),
    )
    text = "# Available runners configured by board.cmake.\nrunners:\n" + "".join("- %s\n" % r for r in runners)
    if flash:
        text += "\n# Default flash runner if --runner is not given.\nflash-runner: %s\n\ndebug-runner: %s\n" % (flash, debug)
    if sim:
        text += "\nsim-runner: %s\n" % sim
    text += "\nconfig:\n  # Build outputs:\n  elf_file: zephyr.elf\n" + ("  exe_file: zephyr.exe\n" if arch == "host" else "")
    text += "\nargs:\n" + "".join("  %s:\n%s" % (r, "".join("    - %s\n" % a for a in arguments.get(r, [])) or "    []\n") for r in runners)
    write(dir + "/zephyr/runners.yaml", text)
    if arch == "host":
        r = subprocess.run([os.environ.get("CC", "cc"), "-g", "-O0", "-o", dir + "/zephyr/zephyr.exe", app + "/src/host.c"]).returncode
        if r:
            sys.exit(r)
        shutil.copy(dir + "/zephyr/zephyr.exe", dir + "/zephyr/zephyr.elf")
    else:
        shutil.copy(os.path.join(os.environ["FAKE_ELFS"], arch + ".elf"), dir + "/zephyr/zephyr.elf")
    print("-- Board: %s\n[1/1] Linking C executable zephyr/zephyr.elf" % board, flush=True)


def cached(dir, name):
    with open(dir + "/CMakeCache.txt") as f:
        return next(l.split("=", 1)[1].strip() for l in f if l.startswith(name + ":"))


verb = args[0] if args else ""
dir = option("-d", "build")
if verb == "boards":
    print("ERROR: a board that cannot be read: skipped", file=sys.stderr)
    print("\n".join(sorted(BOARDS) + ["reel_board@2/nrf52840"]))
elif verb == "build":
    target = option("-t")
    board = option("-b") or cached(dir, "BOARD")
    skip = {args.index(o) + 1 for o in ("-b", "-d", "-t", "-p") if o in args}
    named = [a for i, a in enumerate(args) if i and i not in skip and not a.startswith("-")]
    app = os.path.abspath(named[0]) if named else os.getcwd() if option("-b") else cached(dir, "APPLICATION_SOURCE_DIR")
    if target == "run":  # (QEMU's console: what the program printed on a real one)
        with open(os.path.join(os.environ["FAKE_LOGS"], BOARDS[board][0] + ".log")) as f:
            print(f.read(), end="", flush=True)
    elif target == "debugserver_qemu":
        os.execvp("qemu-system-arm", ["qemu-system-arm", "-M", "mps2-an385", "-nographic", "-monitor", "none", "-serial", "none", "-kernel", dir + "/zephyr/zephyr.elf", "-S", "-gdb", "tcp::1234"])
    elif target:
        print("ran " + target)
    else:
        build(dir, board, app)
elif verb == "flash":
    print("-- west flash: using runner " + option("-r", "?"))
    if option("-r") == "openocd":  # (no probe there: as OpenOCD says it)
        print("Error: unable to find a matching CMSIS-DAP device\nFATAL ERROR: command exited with status 1: openocd", file=sys.stderr)
        sys.exit(1)
elif verb == "debugserver":
    # (As west does: the server is a program it starts.)
    sys.exit(subprocess.run(["qemu-system-arm", "-M", "mps2-an385", "-nographic", "-monitor", "none", "-serial", "none", "-kernel", dir + "/zephyr/zephyr.elf", "-S", "-gdb", "tcp::" + option("--gdb-port")]).returncode)
elif verb == "simulate":
    print("simulated")
else:
    print("west: unknown command " + verb, file=sys.stderr)
    sys.exit(2)
