"""Zephyr's builds and crashes in the app (buildzephyr.cpp, zephyrproj.cpp,
the "west" flash tool and debug presets, dumpimage.cpp and dumpserver.cpp):
the tasks of a workspace's application, a board chosen from west's list, a
native_sim program run and debugged here, a board flashed with the probe
that fits it and debugged through west's gdb server, and a core dump opened
at its fault from a file and from a terminal it was printed in. west is a
stand-in (tests/zephyr/west.py), as is the board (QEMU); the core dumps and
their ELFs are real, made by Zephyr v4.4 on QEMU's Cortex-M3 and RISC-V
(tests/zephyr). And the board other tools' projects name (boardfind.cpp).
"""

import os
import shutil
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import boards  # noqa: E402
import faults  # noqa: E402
import probes  # noqa: E402

# The fixtures' ELFs name main.c's folder so: a folder of the test's own with
# a name as long is written over it.
WAS = b"/" + b"blitfixture" * 12
HOST = """#include <stdio.h>
#include <stdlib.h>

static int step(int n)
{
	return n * 3;
}

int main(void)
{
	int sum = step(14);

	printf("motor on native_sim: %d\\n", sum);
	exit(0);
}
"""


def setup(t):
    """A west workspace (ws/: .west, zephyr, .venv with the stand-in west)
    and in it the application; its folder."""
    ws = t.path("ws")
    app = ws + "/motor"
    app += "r" * (len(WAS) - len(app))
    if len(app) != len(WAS):
        t.skip("the folder tests run in has a name too long for the fixtures (%d characters)" % len(t.dir))
    os.makedirs(app + "/src")
    os.makedirs(t.path("home"))
    os.makedirs(t.path("elfs"))
    t.write("ws/.west/config", "[manifest]\npath = zephyr\nfile = west.yml\n\n[zephyr]\nbase = zephyr\n")
    t.write("ws/zephyr/VERSION", "VERSION_MAJOR = 4\nVERSION_MINOR = 4\nPATCHLEVEL = 0\n")
    t.write("ws/.venv/bin/west", '#!/bin/sh\nexec "%s" "%s/zephyr/west.py" "$@"\n' % (sys.executable, t.here), 0o755)
    shutil.copy(os.path.join(t.here, "zephyr/main.c"), app + "/src")
    with open(app + "/src/host.c", "w") as f:
        f.write(HOST)
    with open(app + "/CMakeLists.txt", "w") as f:
        f.write("cmake_minimum_required(VERSION 3.20.0)\nfind_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})\nproject(motor)\ntarget_sources(app PRIVATE src/main.c)\n")
    with open(app + "/prj.conf", "w") as f:
        f.write("CONFIG_DEBUG_COREDUMP=y\n")
    for arch in ("cortexm", "riscv"):
        with open(os.path.join(t.here, "zephyr", arch + ".elf"), "rb") as f:
            elf = f.read()
        with open(t.path("elfs", arch + ".elf"), "wb") as f:
            f.write(elf.replace(WAS, app.encode()))
    t.init("blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n")
    os.makedirs(t.path("empty"), exist_ok=True)
    t.env.pop("ZEPHYR_BASE", None)
    t.env.update(HOME=t.path("home"), LOG=t.path("log"), FAKE_WORKSPACE=ws, FAKE_ELFS=t.path("elfs"), FAKE_LOGS=os.path.join(t.here, "zephyr"), BLIT_USB_ROOT=t.path("empty"))
    return app


def west(t, app, *args):
    """west run here, as the user did before blit opened the folder."""
    subprocess.run([t.path("ws/.venv/bin/west"), *args], cwd=app, env=dict(os.environ, **t.env), check=True, stdout=subprocess.DEVNULL)


def session(t, app, env=None):
    """blit in the application's folder, its tasks looked for."""
    if os.path.exists(t.path("log")):
        os.remove(t.path("log"))
    b = t.blit(app + "/src/main.c", size="1600x900", env=env, cwd=app)
    faults.said(b, "workdir:%s;frame;buildsettle" % app)
    return b


def until(b, script, want, seconds=30):
    """The last line `script` prints, once `want` is in it (a worker's answer waited for), else as it is after so long."""
    end = time.monotonic() + seconds
    while True:
        got = b.last("frame;" + script)
        if want in got or time.monotonic() > end:
            return got
        time.sleep(0.05)


def asked(t, app, want="", seconds=30):
    """What the stand-in west was asked, once `want` is in it."""
    end = time.monotonic() + seconds
    while True:
        log = ""
        if os.path.exists(t.path("log")):
            with open(t.path("log")) as f:
                log = f.read().replace(app, "APP")
        if want in log or time.monotonic() > end:
            return log.splitlines()
        time.sleep(0.05)


def end(t, b):
    b.close()
    faults.end_left(t)


def tasks(b):
    return b.last("builddump").replace("Zephyr: ", "")


def test_the_tasks(t):
    # A folder with no build yet; then with one for each of an Arm board, a
    # RISC-V one with a simulator, one of QEMU's and native_sim.
    app = setup(t)
    b = session(t, app)
    try:
        t.check("nothing built yet: a board to choose", tasks(b), ">Build for a board")
    finally:
        end(t, b)
    for board in ("nrf52840dk/nrf52840", "hifive1", "native_sim", "mps2/an385"):
        west(t, app, "build", "-b", board, "-d", "build/" + board.split("/")[0])
    b = session(t, app)
    try:
        got = tasks(b)
        rest = " Menuconfig (%s) Clean (%s) Build from scratch (%s)"
        for board, own in (("hifive1", "Build (%s) Flash (%s) Monitor (%s) Simulate (%s)"), ("mps2/an385", "Build (%s) Run in QEMU (%s)"), ("native_sim", "Build (%s) Run (%s)"), ("nrf52840dk/nrf52840", "Build (%s) Flash (%s) Monitor (%s)")):
            want = (own + rest).replace("%s", board)
            t.check(board + "'s tasks", want if want in got else got, want)
        t.check("and another board's", got.endswith("Build for another board"), True)
    finally:
        end(t, b)


def test_west_not_there(t):
    app = setup(t)
    shutil.rmtree(t.path("ws/.venv"))
    if shutil.which("west"):
        t.skip("this machine has a west of its own")
    b = session(t, app)
    try:
        b("buildrun")
        t.check("said, with where it was looked for", "west is not installed on " in until(b, "toastdump", "west is not"), True)
    finally:
        end(t, b)


def test_built_for_a_board_chosen(t):
    # Every board west lists, but not what else it says; the one chosen
    # built in a folder of its name.
    app = setup(t)
    b = session(t, app)
    try:
        b("buildrun")
        got = until(b, "finddump", "pick")
        t.check("the boards west lists", [n in got for n in ("hifive1", "reel_board@2/nrf52840", "ERROR")], [True, True, False])
        b("text:nrf52840dk;key:Return")
        t.check("built", asked(t, app, "west build")[-1:], ["west build -b nrf52840dk/nrf52840 -d build/nrf52840dk_nrf52840"])
        b("buildwait;buildsettle")
        t.check("its tasks there after", "Flash Monitor" in until(b, "builddump", "Flash"), True)
    finally:
        end(t, b)


def test_native_sim(t):
    # A program of this machine's: built, then run; and debugged by F5.
    app = setup(t)
    west(t, app, "build", "-b", "native_sim", "-d", "build")
    b = session(t, app)
    try:
        b("buildrun;buildwait")
        t.check("run", "motor on native_sim: 42" in b.last("builddump:text"), True)
        t.check("built first", asked(t, app), ["west build -d build"])
        if not (shutil.which("lldb-dap") or shutil.which("gdb")):
            t.skip("no lldb-dap nor gdb here")
        b("open:%s/src/host.c;break:11;key:F5;debugwait:stopped" % app)
        # (What called main, the C library's, is named by one debugger and not by another.)
        t.check("debugged", " ".join(b.last("debugdump").split("; vars")[0].split(" ")[:4]), "stopped (breakpoint); stack: main@11")
        b("key:shift+F5;debugwait:idle")
    finally:
        end(t, b)


def test_flashed_with_the_probe_that_fits(t):
    # An ST-LINK and a J-Link plugged in: the J-Link, the one the board's
    # runners drive, is used, and said. Then two J-Links: asked which.
    app = setup(t)
    usb = t.path("usb")
    probes.dev(t, usb, "1-1", "0483", "374e", "00", "STMicroelectronics", "STLINK-V3", "004D00283133510F37363734")
    probes.dev(t, usb, "1-3", "1366", "1015", "00", "SEGGER", "J-Link", "000801234567")
    west(t, app, "build", "-b", "nrf52840dk/nrf52840", "-d", "build")
    b = session(t, app, env={"BLIT_USB_ROOT": usb})
    try:
        b("command:Flash the board")
        t.check("said", until(b, "toastdump", "Using").split(" | ")[0], "Using the J-Link 000801234567 for nRF52840_xxAA")
        t.check("built, then flashed through it", asked(t, app, "west flash"), ["west build -d build", "west flash -d build --skip-rebuild -r nrfutil --dev-id 000801234567"])
    finally:
        end(t, b)
    probes.dev(t, usb, "1-4", "1366", "1015", "00", "SEGGER", "J-Link", "000801234568")
    b = session(t, app, env={"BLIT_USB_ROOT": usb})
    try:
        b("command:Flash the board")
        got = until(b, "finddump", "pick")
        t.check("two that fit: asked", [n in got for n in ("000801234567", "000801234568", "004D")], [True, True, False])
        b("text:568;key:Return")
        t.check("flashed through the one chosen", asked(t, app, "west flash")[-1:], ["west flash -d build --skip-rebuild -r nrfutil --dev-id 000801234568"])
    finally:
        end(t, b)


def test_debugged_through_west(t):
    # F5: built, flashed, and west's gdb server (QEMU here) on a port of the
    # session's own; a QEMU board's through the build's own target.
    tl = boards.tools(t)
    app = setup(t)
    subprocess.run([tl["cc"], "-mcpu=cortex-m3", "-mthumb", "-g", "-O0", "-nostdlib", "-T", os.path.join(t.here, "boards/cm.ld"), "-o", t.path("elfs/cortexm.elf"), os.path.join(t.here, "boards/cm.c")], check=True)
    for board, want in (
        ("nrf52840dk/nrf52840", ["west build -d build", "west flash -d build --skip-rebuild -r nrfutil", "west debugserver -d build --skip-rebuild -r jlink --gdb-port N"]),
        ("mps2/an385", ["west build -d build -t debugserver_qemu"]),
    ):
        west(t, app, "build", "-b", board, "-d", "build")
        b = session(t, app)
        try:
            b("key:F5;debugwait:stopped")
            t.check(board + ": at main", b.last("debugdump").split("; vars")[0], "stopped (breakpoint); stack: main@17")
            t.check(board + ": by west", [l.rsplit(" ", 1)[0] + " N" if "--gdb-port" in l else l for l in asked(t, app)], want)
            b("key:shift+F5;debugwait:idle")
        finally:
            end(t, b)


def needs_gdb(t):
    """A gdb that speaks DAP for Arm and for RISC-V (gdb-multiarch is one for both), else the test skipped."""
    if not faults.dap_gdb("arm", "arm-none-eabi-gdb", "gdb-multiarch", "gdb"):
        t.skip("no gdb built for Arm with Python (gdb -i dap needs it)")
    return bool(faults.dap_gdb("riscv:rv32", "riscv64-elf-gdb", "riscv64-unknown-elf-gdb", "riscv-none-elf-gdb", "gdb-multiarch", "gdb"))


REAL = {
    # The report's first line; the source line its stack is at; the threads.
    "cortexm": "BUS FAULT: Precise data bus error in motor_step (main.c:16), in the thread control_id.",
    "riscv": "Store/AMO access fault in motor_step (main.c:16), in the thread control_id.",
}


def at_its_fault(t, b, arch):
    """The session a dump opened: stopped at the fault, its report, its threads, its variables, let go of."""
    b("debugwait:stopped;debugwait:answers")
    report = until(b, "debugfault:report", REAL[arch])
    t.check(arch + ": the report", report.split(" | ")[0], REAL[arch])
    for name in ("control_id  running", "telemetry_id  sleeping", "idle  ready"):
        t.check(arch + ": the thread " + name, name in report, True)
    t.check(arch + ": stopped there", b.last("debugdump"), "stopped (crash); threads: 4, #1 shown; stack: motor_step@16 motor_run@28; vars: duty=30 m=%s <left> where=0xfffffff1" % ("0x20000000" if arch == "cortexm" else "0x80009000"))
    b("key:shift+F5;debugwait:idle")


def test_a_core_dump_from_a_file(t):
    # A saved log, with builds for two processors there: the ELF it is of is found.
    riscv = needs_gdb(t)
    app = setup(t)
    west(t, app, "build", "-b", "hifive1", "-d", "build/hifive1")
    west(t, app, "build", "-b", "nrf52840dk/nrf52840", "-d", "build/nrf")
    b = session(t, app)
    try:
        for arch in ("cortexm", "riscv"):
            if arch == "riscv" and not riscv:
                continue
            b("debugcore::%s/zephyr/%s.log" % (t.here, arch))
            at_its_fault(t, b, arch)
        b("debugcore::%s/prj.conf" % app)
        t.check("no dump: said, with those that are read", until(b, "toastdump", "no core dump").split(",")[:2], ["prj.conf: no core dump blit knows (an ELF core", " or one of: Zephyr"])
    finally:
        end(t, b)
    # None of the project's: said why, and the ELF asked for.
    shutil.rmtree(app + "/build/nrf")
    b = session(t, app)
    try:
        b("debugcore::%s/zephyr/cortexm.log" % t.here)
        t.check("another processor's ELF: said", "the dump is of a program for Cortex-M, and the ELF is one for RISC-V" in until(b, "toastdump", "No ELF"), True)
    finally:
        end(t, b)


def test_a_core_dump_printed_in_a_run(t):
    # A board's console: the fault's addresses decoded under their lines, a
    # problem at the line that crashed, and the dump offered to the debugger.
    needs_gdb(t)
    app = setup(t)
    west(t, app, "build", "-b", "mps2/an385", "-d", "build")
    b = session(t, app)
    try:
        b("buildrun")
        t.check("offered", until(b, "toastdump", "core dump"), "The board crashed and wrote a core dump, kept [Debug the core]")
        t.check("run by west", asked(t, app), ["west build -d build -t run"])
        t.check("decoded in place", "pc 0x000003b8: motor_step at %s/src/main.c:16" % app in b.last("builddump:text"), True)
        t.check("a problem", b.do("scandump")[:2], ["problems: 1", "E src/main.c:16:9 [BUS FAULT] Crash at main.c:16 in motor_step (BUS FAULT)"])
        b("toastclick")
        at_its_fault(t, b, "cortexm")
    finally:
        end(t, b)


def test_boards_of_other_projects(t):
    # A board that a file of another tool's names: Flash there with no
    # run.json, and of the two probes plugged in the one that goes with it.
    app = setup(t)
    usb = t.path("usb")
    probes.dev(t, usb, "1-1", "0483", "374e", "00", "STMicroelectronics", "STLINK-V3", "004D00283133510F37363734")
    probes.dev(t, usb, "1-3", "1366", "1015", "00", "SEGGER", "J-Link", "000801234567")
    for name, file, text, want in (
        ("cubemx", "motor.ioc", "#MicroXplorer Configuration settings\nMcu.Name=STM32F407V(E-G)Tx\nMcu.UserName=STM32F407VGTx\n", "Using the ST-LINK V3E 004D00283133510F37363734 for STM32F407VGTx"),
        ("ses", "motor.emProject", '<configuration arm_target_device_name="nRF52840_xxAA" />\n', "Using the J-Link 000801234567 for nRF52840_xxAA"),
    ):
        t.write("%s/%s" % (name, file), text)
        t.write("%s/build/motor.elf" % name, "")
        shutil.copy(t.path("elfs/cortexm.elf"), t.path(name, "build/motor.elf"))
        p = t.path(name)
        b = t.blit(p + "/" + file, size="1600x900", env={"BLIT_USB_ROOT": usb}, cwd=p)
        try:
            b("workdir:%s;frame;buildsettle" % p)
            t.check(file + ": flashed by its board", "Board: " in b.last("builddump") and "Flash" in b.last("builddump"), True)
            b("command:Flash the board")
            t.check(file + ": by the probe that goes with it", until(b, "toastdump", "Using").split(" | ")[0], want)
        finally:
            end(t, b)
