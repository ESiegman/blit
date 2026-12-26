"""The Kernel tab while the board runs (apprtos.cpp's live job; the walk
and the shares have tests of their own, rtos_test.cpp). Against QEMU, two
kernels on two architectures: FreeRTOS's structures on a Cortex-M3
(mps2-an385, tests/boards/rtos.c built with LIVE) and Zephyr's on a
RISC-V (sifive_e, tests/boards/zephyr.c), each firmware switching its
tasks and counting their time as its kernel would, to a pattern whose
shares are known. Skipped, saying why, where QEMU, a toolchain or a gdb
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

SHOW = "command:Show the RTOS's tasks and queues"
END = "key:shift+F5;debugwait:idle"
RUN = "key:F5;debugwait:stopped;key:F5;debugwait:answers"  # (to main, and on)


def setup(t, kernel, *more):
    """The project (fw/): its firmware built, its board QEMU's; the file to open."""
    if kernel == "freertos":
        tl = boards.tools(t)
        cc, gdb, machine, src, ld = [tl["cc"], "-mcpu=cortex-m3", "-mthumb"], tl["gdb"], "mps2-an385", "rtos.c", "boards/cm.ld"
    else:
        cc = next((c for c in ("riscv64-elf-gcc", "riscv64-unknown-elf-gcc", "riscv-none-elf-gcc") if shutil.which(c)), None)
        if not cc:
            t.skip("no RISC-V GCC")
        if not shutil.which("qemu-system-riscv32"):
            t.skip("no qemu-system-riscv32 (QEMU)")
        gdb = faults.dap_gdb("riscv:rv32", "riscv64-elf-gdb", "riscv64-unknown-elf-gdb", "riscv-none-elf-gdb", "gdb-multiarch", "gdb")
        if not gdb:
            t.skip("no gdb built for RISC-V with Python (gdb -i dap needs it)")
        cc, machine, src, ld = [cc, "-march=rv32imac", "-mabi=ilp32", "-mcmodel=medany"], "sifive_e", "zephyr.c", "faults/sifive_e.ld"
    p = faults.setup(t)
    shutil.copy(os.path.join(t.here, "boards", src), p)
    r = subprocess.run(cc + ["-g", "-O0", "-nostdlib", "-Wl,--no-warn-rwx-segments", *more, "-T", os.path.join(t.here, ld), "-o", "fw.elf", src, "-lgcc"], cwd=p)
    if r.returncode:
        raise drive.Failed(src + " did not build")
    faults.board(t, machine, gdb)
    return p + "/" + src


def run(t, file, *steps):
    """What each step printed, a list each; the session ended."""
    p = t.path("fw")
    b = t.blit(file, size="1700x1000", cwd=p)
    try:
        faults.said(b, "workdir:" + p)
        return [[l.replace(t.dir, "@") for l in faults.said(b, s)] for s in steps]
    finally:
        b.close()
        faults.end_left(t)


def tick(text):
    m = re.search(r"tick (\d+)", text)
    return int(m.group(1)) if m else -1


def shares(text):
    """Each task's share of the CPU, by its name."""
    return {m.group(1): float(m.group(2)) for m in re.finditer(r"\|  (\S+) +(\d+\.\d)%", text)}


def near(got, want, by):
    """The shares as wanted when each is, give or take `by`; else as they are."""
    return want if set(got) == set(want) and all(abs(got[k] - want[k]) <= by for k in want) else got


def test_freertos(t):
    # Shown at main's stop: read there, then live as it runs
    # on, its state "running" to the debugger all along; uart seen both
    # ready to run and waiting, its message in the queue and taken. Paused,
    # it is read at the stop again; the session over, it stays.
    f = setup(t, "freertos", "-DLIVE")
    got = run(t, f, "key:F5;debugwait:stopped;" + SHOW, "key:F5;debugwait:answers",
              "rtoswait:live, through QEMU's QMP;rtoswait:counted by the kernel;rtosdump;debugdump",
              "rtoswait:rx      queue, 1 of 4;rtoswait:rx      queue, 0 of 4;wait:2500;rtosdump;debugdump",
              "key:F6;debugwait:stopped;rtoswait:at the last stop;rtosdump", END + ";rtosdump")
    a, b = got[2], got[3]
    t.check("live", re.sub(r"tick \d+", "tick N", a[0].split("|")[0]).split(" \u00b7 CPU")[0], "FreeRTOS live, through QEMU's QMP \u00b7 tick N \u00b7 4 tasks \u00b7 2 queues")
    t.check("it runs on", [a[1].split(";")[0], b[1].split(";")[0]], ["running", "running"])
    # (Far fewer ticks than the wait is long: on a loaded machine QEMU's clock falls behind.)
    t.check("read again and again", "yes" if tick(b[0]) > tick(a[0]) + 100 else "ticks %d, then %d" % (tick(a[0]), tick(b[0])), "yes")
    t.check("the shares of the CPU", near(shares(b[0]), {"blink": 60.0, "uart": 30.0, "logger": 0.0, "IDLE": 10.0}, 3), {"blink": 60.0, "uart": 30.0, "logger": 0.0, "IDLE": 10.0})
    busy = re.search(r"CPU (\d+)% busy", b[0])
    t.check("the CPU's", "about 90" if busy and 87 <= int(busy.group(1)) <= 93 else b[0].split("|")[0], "about 90")
    # (Which task runs as it is read differs; only the least its stack ever had left is known of that one.)
    t.check("stacks", [re.search(r"blink .* least 176 B (free )?of 256 B", b[0]) is not None, [r for r in b[0].split("|") if " running," in r and " B free, least" in r]], [True, []])
    t.check("what they wait on", [p in b[0] for p in ("logger", "lock    mutex, held by blink", "heap_4: 632 B free of 1024 B")], [True] * 3)
    t.check("paused: read at the stop", got[4][0].split(" \u00b7 ")[0], "FreeRTOS at the last stop")
    t.check("the session over: as it was", got[5][0].split(" \u00b7 ")[0], "FreeRTOS at the last stop")


def test_zephyr(t):
    # Opened once the board runs: the layout was asked for at main's stop.
    f = setup(t, "zephyr")
    got = run(t, f, RUN, SHOW + ";rtoswait:live, through QEMU's QMP;rtoswait:counted by the kernel;rtosdump;debugdump",
              "rtoswait:waiting for receiving from samples;rtoswait:samples   queue, 1 of 4;rtoswait:samples   queue, 0 of 4;wait:2500;rtosdump;debugdump")
    a, b = got[1], got[2]
    t.check("live", re.sub(r"tick \d+", "tick N", a[0].split("|")[0]).split(" \u00b7 CPU")[0], "Zephyr live, through QEMU's QMP \u00b7 tick N \u00b7 3 threads \u00b7 2 queues")
    t.check("it runs on", [a[1].split(";")[0], b[1].split(";")[0]], ["running", "running"])
    t.check("read again and again", "yes" if tick(b[0]) > tick(a[0]) + 100 else "ticks %d, then %d" % (tick(a[0]), tick(b[0])), "yes")
    t.check("the shares of the CPU", near(shares(b[0]), {"main": 50.0, "sensor": 30.0, "idle": 20.0}, 3), {"main": 50.0, "sensor": 30.0, "idle": 20.0})
    t.check("its mutex", "bus_lock  mutex, held by main" in b[0], True)


def test_sampled(t):
    # A kernel that counts no run time: which task runs is looked at.
    f = setup(t, "freertos", "-DLIVE", "-DUNCOUNTED")
    got = run(t, f, RUN, SHOW, "rtoswait:live, through QEMU's QMP;rtoswait:sampled;wait:5000;rtosdump")
    s = shares(got[2][0])
    t.check("sampled", re.sub(r"sampled \d+ times", "sampled N times", got[2][0].split("|")[2]), "%: each one's share of the CPU, sampled N times")
    # (Some 150 looks: 60, 30 and 10 percent, give or take what so few can say.)
    t.check("about the same shares", near(s, {"blink": 60.0, "uart": 30.0, "logger": 0.0, "IDLE": 10.0}, 20), {"blink": 60.0, "uart": 30.0, "logger": 0.0, "IDLE": 10.0})
