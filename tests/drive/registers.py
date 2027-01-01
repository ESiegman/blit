"""A board's registers in its source, why it last reset, and its memory
compared (appregs.cpp; the parts that know no board have tests of their
own: regsource_test.cpp, resetcause_test.cpp, memsnap_test.cpp). Against
QEMU, on two architectures: a Cortex-M3 (mps2-an385) whose header has its
registers in CMSIS's structs, and a RISC-V (sifive_e) whose header has
them as offsets from a base, each with an SVD of the registers its
firmware uses (tests/registers/). Skipped, saying why, where QEMU, a
toolchain or a gdb that speaks DAP is not installed.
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

SHOW = "command:Show registers in the source (or hide them)"
WHY = "command:Show why the chip last reset"
TAKE = "command:Take a memory snapshot\u2026"
COMPARE = "command:Compare two memory snapshots\u2026"
END = "key:shift+F5;debugwait:idle"


def setup(t, arch, svd=True, more=""):
    """The project (fw/): its firmware built, its board QEMU's of that architecture; the file to open."""
    if arch == "arm":
        tl = boards.tools(t)
        cc, gdb, machine = [tl["cc"], "-mcpu=cortex-m3", "-mthumb"], tl["gdb"], "mps2-an385"
        ld = "boards/cm.ld"
    else:
        cc = next((c for c in ("riscv64-elf-gcc", "riscv64-unknown-elf-gcc", "riscv-none-elf-gcc") if shutil.which(c)), None)
        if not cc:
            t.skip("no RISC-V GCC")
        if not shutil.which("qemu-system-riscv32"):
            t.skip("no qemu-system-riscv32 (QEMU)")
        gdb = faults.dap_gdb("riscv:rv32", "riscv64-elf-gdb", "riscv64-unknown-elf-gdb", "riscv-none-elf-gdb", "gdb-multiarch", "gdb")
        if not gdb:
            t.skip("no gdb built for RISC-V with Python (gdb -i dap needs it)")
        cc, machine = [cc, "-march=rv32imac", "-mabi=ilp32", "-mcmodel=medany"], "sifive_e"
        ld = "faults/sifive_e.ld"
    p = faults.setup(t)
    os.makedirs(p + "/include", exist_ok=True)
    shutil.copy(os.path.join(t.here, "registers", arch + ".c"), p)
    shutil.copy(os.path.join(t.here, "registers", arch + ".svd"), p)
    shutil.copy(os.path.join(t.here, "registers", arch + ".h"), p + "/include")
    r = subprocess.run(cc + ["-g", "-O0", "-nostdlib", "-Iinclude", "-Wl,--no-warn-rwx-segments", "-T", os.path.join(t.here, ld), "-o", "fw.elf", arch + ".c"], cwd=p)
    if r.returncode:
        raise drive.Failed(arch + ".c did not build")
    t.write("fw/.blit/run.json", '{ "configurations": [ { "name": "fw", "program": "fw.elf", "board": { "chip": "%s", %s"debug": { "preset": "qemu", "gdb": "%s" } } } ] }\n'
            % (machine, ('"svd": "%s.svd", ' % arch) if svd else "", gdb))
    return p + "/" + arch + ".c"


def run(t, file, *steps):
    """The lines the steps printed, joined by " ;; "; the session ended."""
    p = t.path("fw")
    b = t.blit(file, size="1700x1000", cwd=p)
    try:
        out = list(b.started) + faults.said(b, "workdir:" + p)
        for s in steps:
            out += faults.said(b, s)
    finally:
        b.close()
        faults.end_left(t)
    return " ;; ".join(l.replace(t.dir, "@") for l in out)


def words(s):
    """A run's lines, what a run decides masked: the time a snapshot was taken, the running timer's count."""
    s = re.sub(r"\d{4}-\d\d-\d\d \d\d:\d\d:\d\d", "WHEN", s)
    return re.sub(r"VALUE = 0x[0-9a-f]{8}(?=\*| \|)", lambda m: m.group(0) if m.group(0).endswith("00000000") else "VALUE = #", s)


HINT = "||Starting to debug resets the board too, which leaves a cause of its own beside the first:|\"Attach to the running board\" joins it as it is."
WATCHDOG = "The independent watchdog ran out (IWDGRSTF)|STM32, GD32 and CH32, %s||RCC.CSR  0x20100074  = 0x24000000||\u25cf IWDGRSTF = 1  the independent watchdog ran out|\u25cb SFTRSTF = 0  software asked for it, or a debugger did|\u25cb PORRSTF = 0  power came on, or fell too low|\u25cf PINRSTF = 1  the NRST pin was pulled low (set along with IWDGRSTF)||The flags add up from reset to reset until a 1 is written to RMVF (RSTFC on a GD32)." + HINT
SOFTWARE = "Software asked for it, or a debugger did (SWRSTF)|STM32, GD32 and CH32, read at this stop||RCU.RSTSCK  0x80002024  = 0x10000000||\u25cb FWDGTRSTF = 0  the independent watchdog ran out|\u25cf SWRSTF = 1  software asked for it, or a debugger did|\u25cb PORRSTF = 0  power came on, or fell too low|\u25cb EPRSTF = 0  the NRST pin was pulled low||The flags add up from reset to reset until a 1 is written to RMVF (RSTFC on a GD32)." + HINT


def test_arm(t):
    # CMSIS's structs, and a register by its address through a header's
    # macros: after each line that names them (not in the comment on line
    # 21), at a stop and live; "*" is what changed since the stop before.
    # The UART's DATA, whose read takes a byte, is never read.
    f = setup(t, "arm")
    uart = " | 26: \u25cf UART0.STATE = 0x00000000   UART0.DATA: not read: reading it changes it"
    same = "19: \u25cf CSR = 0x24000000  IWDGRSTF=1  PINRSTF=1 | 20: \u25cf RELOAD = 0xffffff00 | 21: \u25cf CTRL = 0x00000001  EN=1 | "
    got = words(run(t, f, SHOW, "key:F5;debugwait:stopped;embwait:regs=UART0.STATE = 0x;embdump:regs",
                    "break:24;key:F5;debugwait:stopped;embwait:regs=LED0=1;embwait:regs=STATE = 0x;embdump:regs;key:F5;debugwait:stopped;embwait:regs=LED1=1;embwait:regs=STATE = 0x;embdump:regs",
                    # (On, its breakpoint taken away: read while it runs, the LEDs seen to count.)
                    "break:24;key:F5;debugwait:answers;embwait:regs=LED0 = 0x00000003;embwait:regs=LED0 = 0x00000000;embdump:regs",
                    WHY + ";embwait:reset=live;embdump:reset;key:F6;debugwait:stopped;embwait:reset=this stop;embdump:reset",
                    SHOW + ";frame;embdump:regs", END + ";embdump:reset")).split(" ;; ")
    t.check("asked for with no session", got[0], "blit: Registers will be shown after the lines that name them once a board is being debugged (F5)")
    t.check("at main, before it has written any", got[1],
            "emb: 19: \u25cf CSR = 0x00000000  IWDGRSTF=0  PINRSTF=0 | 20: \u25cf RELOAD = 0x00000000 | 21: \u25cf CTRL = 0x00000000  EN=0 | 23: \u25cf LED0 = 0x00000000 | 25: \u25cf VALUE = 0x00000000" + uart)
    t.check("at the next stop, what changed marked", got[2],
            "emb: 19: \u25cf CSR = 0x24000000*  IWDGRSTF=1*  PINRSTF=1* | 20: \u25cf RELOAD = 0xffffff00* | 21: \u25cf CTRL = 0x00000001*  EN=1* | 23: \u25cf LED0 = 0x00000001*  LED0=1* | 25: \u25cf VALUE = #*" + uart)
    t.check("and the one after", got[3], "emb: " + same + "23: \u25cf LED0 = 0x00000002*  LED1=1*  LED0=0* | 25: \u25cf VALUE = #*" + uart)
    t.check("live while it runs", got[4], "emb: " + same + "23: \u25cf LED0 = 0x00000000*  LED1=0* | 25: \u25cf VALUE = #*" + uart)
    t.check("why it last reset, live", got[5], "emb: " + WATCHDOG % "read live through QEMU's QMP")
    t.check("why it last reset, at a stop", got[6], "emb: " + WATCHDOG % "read at this stop")
    t.check("hidden", got[7:9], ["blit: Registers are no longer shown in the source", "emb: no registers shown"])
    t.check("the session over", got[9:], ["emb: Why the chip last reset|No board is being debugged: F5 starts a session on one, \"Attach to the running board\" joins it as it runs"])


def test_riscv(t):
    # SiFive's offsets from a base and GigaDevice's names, through macros
    # that take one. Shown once the session has started: the connection that
    # reads them live was not opened, and the last stop's values say so.
    f = setup(t, "rv")
    zero = "15: \u25cf RSTSCK = 0x00000000  SWRSTF=0%s | 16: \u25cf OUTPUT_EN = 0x00000000  PIN5=0%s | 18: \u25cf OUTPUT_VAL = 0x00000000  PIN5=0%s"
    got = run(t, f, "key:F5;debugwait:stopped;" + SHOW, "embwait:regs=OUTPUT_VAL = 0x;embwait:regs=RSTSCK = 0x;embdump:regs", "key:F5;debugwait:answers;frame;embdump:regs;" + WHY,
              "key:F6;debugwait:stopped;embwait:reset=this stop;embdump:reset", END).split(" ;; ")
    t.check("RISC-V: shown in a session that runs already", got[0], "blit: Registers are read at each stop, not live: the connection that reads the board while it runs opens with the next session")
    t.check("RISC-V: at main", got[1], "emb: " + zero % ("", "", ""))
    t.check("RISC-V: running, with nothing to read it", got[2], "emb: " + zero % ((" (at the last stop)",) * 3))
    t.check("RISC-V: why it last reset", got[3:], ["emb: " + SOFTWARE])
    # Live, from the setting; and the hover on GPIO_OUTPUT_VAL, a name the SVD has not.
    t.init(faults.INIT + "blit.opt.debug.registers = true\n")
    got = run(t, f, "key:F5;debugwait:stopped;embwait:regs=RSTSCK = 0x;key:F5;embwait:regs=OUTPUT_VAL = 0x00000020;embwait:regs=OUTPUT_VAL = 0x00000000;embdump:regs",
              "key:F6;debugwait:stopped;debugwait:answers;break:18;break:18;" + "key:Right;" * 20 + "key:cmd+I;debugwait:answers;frame;hoverdump:text", END).split(" ;; ")
    t.check("RISC-V: live while it runs", got[0], "emb: 15: \u25cf RSTSCK = 0x10000000*  SWRSTF=1* | 16: \u25cf OUTPUT_EN = 0x00000020*  PIN5=1* | 18: \u25cf OUTPUT_VAL = 0x00000000  PIN5=0")
    t.check("RISC-V: the hover on a register its header names another way", re.sub(r"0x000000[02]0|PIN5 = 0x[01]", "#", got[1]),
            "GPIO0->OUTPUT_VAL  0x1001200c  32 bits, read-write / Levels driven / = # /   PIN6 = 0x0  Nothing /   #  The LED")


def test_read_at_a_stop_only(t):
    # An ESP32-S3's memory cannot be read while its program runs, though
    # OpenOCD's Tcl port is open: said when they are shown, not that they are
    # live and then that they could not be read. (In OpenOCD's place, and the
    # chip's: QEMU's RISC-V, on the same pipe.)
    f = setup(t, "rv")
    run_json = open(t.path("fw/.blit/run.json")).read()
    board = '"chip": "esp32s3", "probe": { "kind": "esp-usb-jtag", "usb": "303a:1001" }, '
    t.write("fw/.blit/run.json", run_json.replace('"chip": "sifive_e", ', board).replace('"preset": "qemu"', '"preset": "openocd"'))
    for name in ("openocd", "openocd-esp32"):
        t.write("bin/" + name, '#!/bin/sh\nexec qemu-system-riscv32 -M sifive_e -display none -monitor none -serial none -bios none -kernel "%s" -S -gdb stdio\n' % t.path("fw/fw.elf"), 0o755)
    t.env["PATH"] = t.path("bin") + os.pathsep + t.env["PATH"]
    got = run(t, f, "command:Attach to the running board;debugwait:stopped;break:18;key:F5;debugwait:stopped;" + SHOW, "embwait:regs=OUTPUT_VAL = 0x;embdump:regs",
              "break:18;key:F5;debugwait:answers;wait:400;frame;embdump:regs;toastdump", "key:F6;debugwait:stopped",
              "key:cmd+f;text:++turns;key:Return;key:Escape;key:End;key:Left;key:Left;command:Probe this (its value beside the code while the board runs);debugwait:answers", "key:F5;debugwait:answers;frame;livepwait:read at the next stop;livepdump",
              "key:F6;debugwait:stopped", END).split(" ;; ")
    t.check("an ESP32-S3: said to be read at each stop", got[0],
            "blit: Registers are read at each stop, not live: an ESP32-S3's memory can be read only while its program is stopped: pause it to see the values as they are then")
    t.check("at the stop, then as it runs", [got[1].count("(at the last stop)"), got[2].count("(at the last stop)")], [0, 3])
    t.check("nothing said to have failed", "could not be read" in " ".join(got), False)
    t.check("a probe", got[-2:], ["blit: Probing turns at each stop: an ESP32-S3's memory can be read only while its program is stopped: pause it to see the values as they are then",
                                  "probes: 6: turns (read at the next stop) | 19: turns (read at the next stop)"])


def test_reset_rules_of_the_projects(t):
    # No SVD: the core's registers alone are known, and the reset cause by
    # the project's own rule, which says where its register and flags are.
    f = setup(t, "arm", svd=False)
    unknown = "emb: This chip's reset cause is not known to blit|%s||Which register keeps it and what its bits mean can be told in .blit/chip.json,|the project's own: docs/embedded.md, \"Why it last reset\", has the form."
    core = "Only the core's own are known: board.svd in the run configuration names the chip's SVD"
    got = run(t, f, "key:F5;debugwait:stopped;" + SHOW + ";frame;embdump:regs;" + WHY + ";embdump:reset", END).split(" ;; ")
    t.check("no SVD: said", got[0].split(". ")[-1], core)
    t.check("no SVD: nothing in the source", got[1], "emb: no registers shown")
    t.check("no SVD: the reset cause not known", got[2:], [unknown % core])
    t.write("fw/.blit/chip.json", '{ "resets": [ { "name": "Our board", "registers": ["SYS.WHY@0x20100074"], "flags": [ { "field": "DOG", "bits": "29", "cause": "the dog bit", "implies": ["PIN"] }, { "field": "PIN", "bits": "26", "cause": "the button was pressed" } ] } ] }')
    t.check("the project's rule", run(t, f, "key:F5;debugwait:stopped;break:20;key:F5;debugwait:stopped;" + WHY + ";embwait:reset=DOG = 1;embdump:reset", END),
            "emb: The dog bit (DOG)|Our board, read at this stop||SYS.WHY  0x20100074  = 0x24000000||\u25cf DOG = 1  the dog bit|\u25cf PIN = 1  the button was pressed (set along with DOG)" + HINT)
    t.write("fw/.blit/chip.json", '{ "resets": [ { "name": "Our board" } ] }')
    t.check("a rule that is none: said", run(t, f, "key:F5;debugwait:stopped;" + WHY + ";embdump:reset", END), unknown % (core + "|.blit/chip.json: \"Our board\" names no \"registers\""))


def test_memory_compared(t):
    f = setup(t, "arm")
    typed = ";key:cmd+A;text:%s;key:Return;debugwait:answers;settle;"
    row = "20000000  00 01 %s 00 00 00 00  00 00 00 00 00 00 00 00  ................"
    b0, b1, b2, rest = row % "00 00", row % "02 00", row % "02 03", "|          \u2026 48 bytes the same"
    got = words(run(t, f, TAKE + ";" + COMPARE + ";settle",
                    # Two of rx_buf (its size the debugger's), a pass of the loop apart; one with a register that reading changes; one of nothing.
                    "key:F5;debugwait:stopped;break:25;key:F5;debugwait:stopped;" + TAKE + typed % "rx_buf" + "key:F5;debugwait:stopped;" + TAKE + typed % "rx_buf",
                    TAKE + typed % "0x40004000, 16" + "finddump;" + TAKE + typed % "nothing" + "finddump;" + TAKE + typed % "&rx_buf[2], 1Q" + "finddump;key:Escape",
                    # The older (the second in the list) with the newer (after "The memory now").
                    COMPARE + ";settle;key:Down;key:Return;settle;key:Down;key:Return;settle;embdump:snap",
                    # The older with the memory now, which the next stop reads again; every row, then only those that differ.
                    COMPARE + ";settle;key:Down;key:Return;settle;key:Return;debugwait:answers;settle;embdump:snap",
                    "key:F5;debugwait:stopped;debugwait:answers;settle;command:Go to the last tab;embdump:snap;key:A;embdump:snap;key:N;key:A;embdump:snap", END)).split(" ;; ")
    t.check("no board, no snapshot", got[:2], ["blit: No board is being debugged: F5 starts a session on one, \"Attach to the running board\" joins it as it runs",
                                               "blit: No memory snapshot is kept for this project: \"Take a memory snapshot\u2026\" makes one"])
    t.check("two taken", got[2:4], ["blit: Kept: WHEN  rx_buf  0x20000000, 64 bytes (\"Compare two memory snapshots\u2026\")"] * 2)
    t.check("none of what reading changes, of nothing, of no length", got[4:7],
            ["input [0x40004000, 16] (No snapshot: reading UART0.DATA changes it, and it is in there) 0 :", "input [nothing] (No snapshot: No symbol \"nothing\" in current context.) 0 :", "input [&rx_buf[2], 1Q] (No snapshot: \"1Q\" is no length: 256, 0x100 or 4K) 0 :"])
    names = "|left   WHEN  rx_buf  0x20000000, 64 bytes|right  WHEN  rx_buf  0x20000000, 64 bytes||"
    one, two = "emb: 1 byte differs of 64, in 1 place" + names, "emb: 2 bytes differ of 64, in 1 place" + names
    beside = lambda a, b: a + "  \u2502 " + b[len("20000000  "):]  # noqa: E731
    t.check("the two compared", got[7], one + beside(b0, b1) + rest)
    t.check("one and the memory now", got[8], one + beside(b0, b1) + rest)
    t.check("read again at the next stop", got[9], two + beside(b0, b2) + rest)
    zeros = "00 00 00 00 00 00 00 00  00 00 00 00 00 00 00 00  ................"
    t.check("every row, and folded again", got[10:], [two + beside(b0, b2) + "".join("|200000%d0  %s  \u2502 %s" % (n, zeros, zeros) for n in (1, 2, 3)), two + beside(b0, b2) + rest])
