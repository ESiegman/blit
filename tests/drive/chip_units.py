"""A chip's interrupt priorities, memory protection and DMA rings read from
a running target (appchip.cpp; what the registers mean, and the tabs' text
to the letter, is tests/chip_test.cpp's, on recordings). Against QEMU, on
two architectures by one set of descriptions: a Cortex-M3 with its NVIC and
MPU, and an E31 with its PLIC and PMP, each running firmware that sets them
up (tests/chip/). Skipped, saying why, where QEMU, a toolchain or a gdb
that speaks DAP is not installed.
"""

import os
import re
import shutil
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import drive  # noqa: E402
import boards  # noqa: E402
import faults  # noqa: E402
import registers  # noqa: E402

IRQS = "command:Show the interrupt priorities"
PROTECTION = "command:Show the memory protection map"
RINGS = "command:Show the DMA rings"
END = registers.END
NO_BOARD = "No board is being debugged: F5 starts a session on one, \"Attach to the running board\" joins it as it runs"


def setup(t, arch, more=""):
    """The project (fw/): its firmware built, its board QEMU's of that architecture; the file to open."""
    f = registers.setup(t, arch, more=more)  # (the toolchain, gdb and run.json; its firmware then ours)
    p = t.path("fw")
    for ext in (".c", ".svd"):
        shutil.copy(os.path.join(t.here, "chip", arch + ext), p)
    if arch == "arm":
        cc, ld = [boards.tools(t)["cc"], "-mcpu=cortex-m3", "-mthumb"], "boards/cm.ld"
    else:
        cc = [next(c for c in ("riscv64-elf-gcc", "riscv64-unknown-elf-gcc", "riscv-none-elf-gcc") if shutil.which(c)), "-march=rv32imac_zicsr", "-mabi=ilp32", "-mcmodel=medany"]
        ld = "faults/sifive_e.ld"
    r = subprocess.run(cc + ["-g", "-O0", "-nostdlib", "-Wl,--no-warn-rwx-segments", "-T", os.path.join(t.here, ld), "-o", "fw.elf", arch + ".c"], cwd=p)
    if r.returncode:
        raise drive.Failed("chip/" + arch + ".c did not build")
    return f


def line_of(path, text):
    with open(path) as f:
        return next(n for n, l in enumerate(f, 1) if text in l)


def recorded(t, name, how="read at this stop"):
    """The tab as chip_test has it, but for where it was read from."""
    with open(os.path.join(t.here, "chip", name)) as f:
        return "emb: " + f.read().rstrip("\n").replace("\nrecorded\n", "\n" + how + "\n").replace("\n", "|")


def shut(text):
    """The matrix with no interrupt's lists shown under it."""
    return re.sub(r"\|         (interrupts|is interrupted by|of its level)[^|]*", "", text)


def units(t, arch):
    """Both architectures' test: each tab at a stop, then live, then with the session over."""
    f = setup(t, arch)
    line = "break:%d;" % line_of(f, "wait(400000)")
    got = registers.run(t, f, IRQS + ";embdump:irqs",
                        # (At the second wait, as the recording was; its breakpoint then taken away.)
                        "key:F5;debugwait:stopped;" + line + "key:F5;debugwait:stopped;key:F5;debugwait:stopped;" + line + IRQS + ";embwait:irqs=main code;embdump:irqs",
                        PROTECTION + ";embwait:protection=decided by;embdump:protection",
                        RINGS + ";embwait:rings=whose;embdump:rings",
                        "key:F5;debugwait:answers;embwait:rings=read live;embwait:rings=%s;embwait:rings=%s;embdump:rings" % TURNS[arch],
                        ";".join(["embdump:rings;wait:50"] * TIMES),  # (as its words change, it never falls back to the last stop's)
                        IRQS + ";embwait:irqs=read live;embdump:irqs;" + PROTECTION + ";embdump:protection",
                        END + ";embdump:irqs;embdump:protection;embdump:rings").split(" ;; ")
    end = "||a names a ring by its first descriptor"
    t.check(arch + ": no board yet", got[0], "emb: Interrupts|" + NO_BOARD)
    t.check(arch + ": interrupts", got[1].rstrip("|"), shut(recorded(t, arch + ".irqs.txt")))
    t.check(arch + ": protection", got[2].rstrip("|"), recorded(t, arch + ".protection.txt"))
    t.check(arch + ": rings", got[3].rstrip("|"), recorded(t, arch + ".rings.txt") + REST[arch] + end)
    t.check(arch + ": rings live", got[4].split("|")[1], "read live through QEMU's QMP")
    t.check(arch + ": rings live, each time", {r.split("|")[1] for r in got[5:5 + TIMES]}, {"read live through QEMU's QMP"})
    del got[5:5 + TIMES]
    t.check(arch + ": interrupts live", got[5].split("|")[1], "read live through QEMU's QMP; the core's own registers as at the last stop")
    t.check(arch + ": interrupts live, the same", got[5].split("|")[3:], ("emb: " + shut(recorded(t, arch + ".irqs.txt"))).split("|")[3:])
    t.check(arch + ": protection, as it was", got[6].split("|")[:2], [recorded(t, arch + ".protection.txt").split("|")[0], "as it was at the last stop"])
    t.check(arch + ": the session over", got[7:], ["emb: Interrupts|" + NO_BOARD, "emb: Memory protection|" + NO_BOARD, "emb: DMA rings|" + NO_BOARD])


TIMES = 20
# What the live ring says at two of its turns, and the engines with no ring, listed below it.
TURNS = {"arm": ("\u2192    3 the", "\u2192    5 the"), "rv": ("2 the DMA's", "1 the DMA's")}
REST = {"arm": "||Ethernet transmit, DesignWare MAC (STM32F1 to F7, CH32, ESP32): no ring is set up", "rv": ""}


def test_arm(t):
    units(t, "arm")


def test_riscv(t):
    units(t, "rv")


def test_opened_late(t):
    """A tab opened when the session has begun without the live connection says how to have it."""
    f = setup(t, "arm")
    got = registers.run(t, f, "key:F5;debugwait:stopped;" + RINGS + ";embwait:rings=first descriptor;key:F5;debugwait:answers;embwait:rings=last stop;embdump:rings", END).split("|")
    t.check("why it is not live", got[1:4], ["as it was at the last stop", "the connection that reads the board while it runs opens with the next session", ""])
