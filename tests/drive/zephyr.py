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
import re
import shutil
import sys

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
    import subprocess

    subprocess.run([t.path("ws/.venv/bin/west"), *args], cwd=app, env=dict(os.environ, **t.env), check=True, stdout=subprocess.DEVNULL)


def run(t, app, script, env=None, size="1600x900"):
    """The lines the script printed, the application's folder APP; what the stand-in was asked, after."""
    if os.path.exists(t.path("log")):
        os.remove(t.path("log"))
    try:
        out = t.once("workdir:%s;frame;%s" % (app, script), app + "/src/main.c", size=size, env=env, cwd=app)
    finally:
        faults.end_left(t)
    out = [l.replace(app, "APP").replace(t.dir, "~") for l in out]
    log = open(t.path("log")).read().replace(app, "APP").replace(t.dir, "~").splitlines() if os.path.exists(t.path("log")) else []
    return out, [l for l in log if l != "west boards -a"]


def test_the_tasks(t):
    app = setup(t)
    out, _ = run(t, app, "buildsettle;builddump")
    print("A", out)
    west(t, app, "build", "-b", "nrf52840dk/nrf52840", "-d", "build/nrf")
    west(t, app, "build", "-b", "hifive1", "-d", "build/hifive1")
    west(t, app, "build", "-b", "native_sim", "-d", "build/native_sim")
    west(t, app, "build", "-b", "mps2/an385", "-d", "build/mps2")
    out, _ = run(t, app, "buildsettle;builddump")
    print("B", out)


def test_built_for_a_board_chosen(t):
    app = setup(t)
    out, log = run(t, app, "buildsettle;buildrun:Build for a board;buildwait;finddump;text:nrf528;finddump;key:Return;buildwait;buildsettle;builddump")
    print("C", out, log)


def test_native_sim(t):
    app = setup(t)
    west(t, app, "build", "-b", "native_sim", "-d", "build")
    out, log = run(t, app, "buildsettle;buildrun;buildwait;builddump:text")
    print("D", out, log)
    if not (shutil.which("lldb-dap") or shutil.which("gdb")):
        t.skip("no lldb-dap nor gdb here")
    out, log = run(t, app, "buildsettle;open:%s/src/host.c;break:11;key:F5;debugwait:stopped;debugdump;key:shift+F5;debugwait:idle" % app)
    print("E", out, log)


def test_flashed_with_the_probe_that_fits(t):
    app = setup(t)
    probes_home = t.path("usb")
    probes.dev(t, probes_home, "1-1", "0483", "374e", "00", "STMicroelectronics", "STLINK-V3", "004D00283133510F37363734")
    probes.dev(t, probes_home, "1-3", "1366", "1015", "00", "SEGGER", "J-Link", "000801234567")
    west(t, app, "build", "-b", "nrf52840dk/nrf52840", "-d", "build")
    out, log = run(t, app, "buildsettle;command:Flash the board;buildwait;toastdump;command:Flash the board;buildwait;toastdump", env={"BLIT_USB_ROOT": probes_home})
    print("F", out, log)
    probes.dev(t, probes_home, "1-4", "1366", "1015", "00", "SEGGER", "J-Link", "000801234568")
    out, log = run(t, app, "buildsettle;command:Flash the board;probewait;finddump;text:568;key:Return;buildwait", env={"BLIT_USB_ROOT": probes_home})
    print("G", out, log)


def test_debugged_through_west(t):
    tl = boards.tools(t)
    app = setup(t)
    import subprocess

    subprocess.run([tl["cc"], "-mcpu=cortex-m3", "-mthumb", "-g", "-O0", "-nostdlib", "-T", os.path.join(t.here, "boards/cm.ld"), "-o", t.path("elfs/cortexm.elf"), os.path.join(t.here, "boards/cm.c")], check=True)
    west(t, app, "build", "-b", "nrf52840dk/nrf52840", "-d", "build")
    out, log = run(t, app, "buildsettle;key:F5;debugwait:stopped;debugdump;key:shift+F5;debugwait:idle")
    print("H", out, log)
    west(t, app, "build", "-b", "mps2/an385", "-d", "build")
    out, log = run(t, app, "buildsettle;key:F5;debugwait:stopped;debugdump;key:shift+F5;debugwait:idle")
    print("I", out, log)


def needs_gdb(t):
    """A gdb that speaks DAP for Arm and for RISC-V (gdb-multiarch is one for both), else the test skipped."""
    if not faults.dap_gdb("arm", "arm-none-eabi-gdb", "gdb-multiarch", "gdb"):
        t.skip("no gdb built for Arm with Python (gdb -i dap needs it)")
    return bool(faults.dap_gdb("riscv:rv32", "riscv64-elf-gdb", "riscv64-unknown-elf-gdb", "riscv-none-elf-gdb", "gdb-multiarch", "gdb"))


CORE = "debugwait:stopped;debugwait:answers;debugfault;debugfault:report;debugdump"


def test_a_core_dump_from_a_file(t):
    riscv = needs_gdb(t)
    app = setup(t)
    west(t, app, "build", "-b", "hifive1", "-d", "build/hifive1")
    west(t, app, "build", "-b", "nrf52840dk/nrf52840", "-d", "build/nrf")
    for arch in ("cortexm", "riscv"):
        if arch == "riscv" and not riscv:
            continue
        out, _ = run(t, app, "buildsettle;debugcore::%s/zephyr/%s.log;%s;key:shift+F5;debugwait:idle" % (t.here, arch, CORE))
        print("J", arch, "\n".join(out))
    out, _ = run(t, app, "buildsettle;debugcore::%s/src/main.c;findwait;frame;toastdump" % app)
    print("K", out)


def test_a_core_dump_printed_in_a_run(t):
    needs_gdb(t)
    app = setup(t)
    west(t, app, "build", "-b", "mps2/an385", "-d", "build")
    out, log = run(t, app, "buildsettle;builddump;buildrun;buildwait;builddump:text;frame;scandump;toastdump;toastclick;%s;key:shift+F5;debugwait:idle" % CORE)
    print("L", "\n".join(out), log)


def test_boards_of_other_projects(t):
    app = setup(t)
    print("M", app and "")
