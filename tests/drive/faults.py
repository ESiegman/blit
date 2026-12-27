"""The fault report (fault.cpp, appdebug.cpp's board part): a board stopped
in a fault handler shows a "Fault" section at the top of the Debug tab,
what the fault is in a line, and "Show the fault report" opens it wide in
a tab, where Enter on the stacked PC opens its source and disassembly.
Against QEMU: Cortex-M3 (mps2-an385) UsageFaults, bus faults, a
MemManage fault and a HardFault escalated, on the main stack and the
process stack; a Cortex-M4 with its FPU frame (mps2-an386); a Cortex-M33
(mps2-an505, ARMv8-M); a Cortex-M0 with no fault status registers
(microbit); RISC-V (sifive_e) access faults and illegal instructions.
Each firmware's handler spins, and the session is paused there (F6), as
one looks at a board that has hung. Skipped, saying why, where QEMU, a
toolchain or a gdb that speaks DAP (14 or later, built with Python) is
not installed.
"""

import glob
import os
import re
import shutil
import subprocess
import sys
import time

REAL_HOME = os.environ.get("BLIT_TEST_REAL_HOME") or os.environ.get("HOME", "")
INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"


def dap_gdb(arch, *names):
    """The first of these gdbs built for arch and with Python."""
    for g in names:
        p = shutil.which(g)
        if not p:
            continue
        try:
            out = subprocess.run([p, "-q", "-batch", "-ex", "set architecture " + arch, "-ex", "python print(41 + 1)"], capture_output=True, text=True, timeout=60).stdout
        except (OSError, subprocess.SubprocessError):
            continue
        if out.strip().split("\n")[-1:] == ["42"]:
            return p
    return None


def setup(t):
    """The project (fw/), blit's environment for it."""
    t.init(INIT)
    t.env["HOME"] = t.path("home")
    t.env["REPLAY_HOLD"] = t.path("hold")
    os.makedirs(t.path("home"), exist_ok=True)
    os.makedirs(t.path("hold"), exist_ok=True)
    os.makedirs(t.path("fw/.blit"), exist_ok=True)
    return t.path("fw")


def board(t, machine, gdb=None):
    """The run configuration "fw", its program fw.elf, QEMU's MACHINE."""
    g = ', "gdb": "%s"' % gdb if gdb else ""
    t.write("fw/.blit/run.json", '{ "configurations": [ { "name": "fw", "program": "fw.elf", "board": { "chip": "%s", "debug": { "preset": "qemu"%s } } } ] }\n' % (machine, g))


def said(b, script):
    """What a script printed: the lines since the last command, then its own."""
    a = b._send({"script": script})
    if "error" in a:
        raise RuntimeError(a["error"])
    return a.get("log", []) + a.get("out", [])


def go(b):
    """F5 to main, on into the fault, paused in its handler (F6). The
    firmware reaches its handler as soon as it runs on, but when is QEMU's
    to say: it is paused until it is there (debugfault, unprinted, says
    "no fault" while it is not), and let run on again each time it is not."""
    out = said(b, "key:F5;debugwait:stopped;key:F5;debugwait:answers")
    for _ in range(200):
        out += said(b, "key:F6;debugwait:stopped")
        if b.last("debugfault") != "no fault":
            break
        out += said(b, "key:F5;debugwait:answers")
    return out


def end_left(t):
    """What a session left running (QEMU, gdb: their command lines name the
    test's folder), ended by its pids."""
    out = subprocess.run(["ps", "-axo", "pid=,command="], capture_output=True, text=True).stdout
    for l in out.splitlines():
        pid, _, cmd = l.strip().partition(" ")
        if t.dir + "/" in cmd and int(pid) != os.getpid():
            try:
                os.kill(int(pid), 9)
            except ProcessLookupError:
                pass


def run(t, src, *steps):
    """The lines a run printed, joined by " ;; " (each step a script, or go).
    What the compiler's code decides (where the code is and the stack, what
    the registers held) is written #: the source lines the stacked PC and LR
    are at, and every word of the status registers, are what is checked."""
    p = t.path("fw")
    b = t.blit(p + "/" + src, size="1600x900", cwd=p)
    try:
        out = list(b.started) + said(b, "workdir:" + p)
        for s in steps:
            out += go(b) if s is go else said(b, s)
    finally:
        b.close()
        end_left(t)
    lines = []
    for l in out:
        l = l.replace(t.dir, "@").replace("\t", " ")
        l = re.sub(r"(stacked PC|mepc|stacked at|SP before)( +)0x[0-9a-f]{8}", r"\1\2#", l)
        l = re.sub(r"(R0|R1|R2|R3|R12|LR|PC|xPSR|mepc|mtvec) ( *)0x[0-9a-f]{8}", r"\1 \2#", l)
        l = re.sub(r"; a word of padding above( / +| )the frame", "", l)
        l = re.sub(r"^0x[0-9a-f]+ ", "# ", l)
        lines.append(l)
    return " ;; ".join(lines)


FAULT = ("debugfault;key:shift+F5;debugwait:idle",)
REPORT = ("debugfault;debugfault:report;key:shift+F5;debugwait:idle",)


def arm(t):
    cc = shutil.which("arm-none-eabi-gcc") or next(iter(sorted(glob.glob(REAL_HOME + "/.local/opt/arm-gnu-toolchain-*/bin/arm-none-eabi-gcc"))[-1:]), None)
    if not cc:
        t.skip("no arm-none-eabi-gcc (Arm's GNU toolchain)")
    if not shutil.which("qemu-system-arm"):
        t.skip("no qemu-system-arm (QEMU)")
    gdb = dap_gdb("arm", "arm-none-eabi-gdb", "gdb-multiarch", "gdb")
    if not gdb:
        t.skip("no arm-none-eabi-gdb, gdb-multiarch or gdb built for Arm with Python (gdb -i dap needs it)")
    p = setup(t)
    shutil.copy(os.path.join(t.here, "faults/cm.c"), p)

    def fw(mode, cpu, ld, flags=()):
        """fw.elf built."""
        r = subprocess.run([cc, "-mcpu=" + cpu, "-mthumb", "-g", "-O0", "-nostdlib", "-Wl,--no-warn-rwx-segments", "-T", os.path.join(t.here, ld), "-DMODE=%d" % mode] + list(flags) + ["-o", "fw.elf", "cm.c"], cwd=p)
        if r.returncode != 0:
            raise RuntimeError("cm.c did not build (MODE=%d, %s)" % (mode, cpu))

    return gdb, fw


def test_cortex_m3(t):
    gdb, fw = arm(t)
    board(t, "mps2-an385", gdb)
    fw(1, "cortex-m3", "boards/cm.ld")
    t.check(
        "Cortex-M3, UDF: a UsageFault, UNDEFINSTR, on the main stack; the report",
        run(t, "cm.c", go, *REPORT),
        "UsageFault: UNDEFINSTR, undefined instruction; main stack (MSP); no FPU frame; stacked PC # in cm.c:32 ;; Cause: The core ran an undefined instruction: data executed as code, or code built for another core. At motor_step, cm.c:32. | UsageFault: UNDEFINSTR, undefined instruction  (Cortex-M3 r0p1) | Fault status | CFSR        0x00010000 | UNDEFINSTR (UsageFault): undefined instruction | HFSR        0x00000000  none set | MMFAR       0x00000000  not valid (MMARVALID is clear) | BFAR        0x00000000  not valid (BFARVALID is clear) | AFSR        0x00000000  the implementation's own | Exception return | EXC_RETURN  0xfffffff9  thread mode, main stack (MSP), no FPU frame (8 words) | stacked at # (MSP at the exception's entry) | Stacked frame | R0          # | R1          # | R2          # | R3          # | R12         # | LR          #  main, cm.c:81 | PC          #  motor_step, cm.c:32 | xPSR        #  thread mode | SP before   #  the stack pointer before the exception",
    )
    # (The Debug tab's section; "Show the fault report"; Enter on its stacked
    # PC: the faulting frame chosen, its source in front, its instruction in
    # the disassembly beside it.)
    t.check(
        "the Fault section, the report's tab, Enter on the stacked PC",
        run(t, "cm.c", go, "debugpanel;debugrows:Fault:4;debugpick:fault;tabsdump;debugfaultline:PC;key:Return;debugwait:answers;views;debugdisasm;debugrows:Call stack:4;key:shift+F5;debugwait:idle;debugfault"),
        "Fault | UsageFault: UNDEFINSTR, | undefined instruction; main | stack (MSP); no FPU frame; ;; cm.c | Fault report ;; views: [cm.c#1 31:0     __asm volatile(\"udf #0\");]< ;; #  udf #0 ;; Call stack 4 | UsageFault_Handler cm.c:20 | <signal handler called> | ▸ motor_step cm.c:32 ;; no fault",
    )
    # (Not at a fault: nothing said.)
    t.check("stopped at main: no fault", run(t, "cm.c", "key:F5;debugwait:stopped;debugfault;debugpanel;debugrows:Fault:2;key:shift+F5;debugwait:idle"), "no fault ;; no Fault")
    # (A breakpoint in the handler, rather than a pause: the same.)
    t.check(
        "stopped at a breakpoint in the handler",
        run(t, "cm.c", "break:20;key:F5;debugwait:stopped;key:F5;debugwait:stopped;debugdump;debugfault;key:shift+F5;debugwait:idle"),
        "stopped (breakpoint); stack: UsageFault_Handler@20 <signal handler called>; vars: ;; UsageFault: UNDEFINSTR, undefined instruction; main stack (MSP); no FPU frame; stacked PC # in cm.c:32",
    )

    fw(1, "cortex-m3", "boards/cm.ld", ["-DPSP"])
    t.check(
        "UDF in thread mode on the process stack",
        run(t, "cm.c", go, *REPORT),
        "UsageFault: UNDEFINSTR, undefined instruction; thread stack (PSP); no FPU frame; stacked PC # in cm.c:32 ;; Cause: The core ran an undefined instruction: data executed as code, or code built for another core. At motor_step, cm.c:32. | UsageFault: UNDEFINSTR, undefined instruction  (Cortex-M3 r0p1) | Fault status | CFSR        0x00010000 | UNDEFINSTR (UsageFault): undefined instruction | HFSR        0x00000000  none set | MMFAR       0x00000000  not valid (MMARVALID is clear) | BFAR        0x00000000  not valid (BFARVALID is clear) | AFSR        0x00000000  the implementation's own | Exception return | EXC_RETURN  0xfffffffd  thread mode, process stack (PSP), no FPU frame (8 words) | stacked at # (PSP) | Stacked frame | R0          # | R1          # | R2          # | R3          # | R12         # | LR          #  main, cm.c:81 | PC          #  motor_step, cm.c:32 | xPSR        #  thread mode | SP before   #  the stack pointer before the exception",
    )
    fw(2, "cortex-m3", "boards/cm.ld")
    t.check("divide by zero (CCR.DIV_0_TRP): DIVBYZERO", run(t, "cm.c", go, *FAULT), "UsageFault: DIVBYZERO, divide by zero; main stack (MSP); no FPU frame; stacked PC # in cm.c:34")
    fw(3, "cortex-m3", "boards/cm.ld")
    t.check(
        "a load from an unmapped address: a precise BusFault, BFAR valid",
        run(t, "cm.c", go, *REPORT),
        "BusFault: PRECISERR, precise data bus error at 0x5ff00000; main stack (MSP); no FPU frame; stacked PC # in cm.c:36 ;; Cause: The program read or wrote an address at 0x5ff00000 with nothing there: a stray or uninitialized pointer. At motor_step, cm.c:36. | BusFault: PRECISERR, precise data bus error at 0x5ff00000  (Cortex-M3 r0p1) | Fault status | CFSR        0x00008200 | PRECISERR (BusFault): precise data bus error: the stacked PC is the instruction that faulted | BFARVALID: BFAR holds the address that faulted | HFSR        0x00000000  none set | MMFAR       0x00000000  not valid (MMARVALID is clear) | BFAR        0x5ff00000  the address of the bus fault | AFSR        0x00000000  the implementation's own | Exception return | EXC_RETURN  0xfffffff9  thread mode, main stack (MSP), no FPU frame (8 words) | stacked at # (MSP at the exception's entry) | Stacked frame | R0          # | R1          # | R2          # | R3          # | R12         # | LR          #  main, cm.c:81 | PC          #  motor_step, cm.c:36 | xPSR        #  thread mode | SP before   #  the stack pointer before the exception",
    )
    # (The report's tab laid out for its split: its long lines broken between
    # words, a register's under its words; laid out again, wider, when the
    # side panel goes.)
    t.check(
        "the report's lines fit its split, and fit it again when it widens",
        run(t, "cm.c", go, "debugpick:fault;frame;lsptext;command:Show or hide the side panel;frame;lsptext;key:shift+F5;debugwait:idle"),
        "Cause: The program read or wrote an address at 0x5ff00000 with /   nothing there: a stray or uninitialized pointer. At /   motor_step, cm.c:36. /  / BusFault: PRECISERR, precise data bus error at 0x5ff00000 /   (Cortex-M3 r0p1) /  / Fault status /   CFSR        0x00008200 /       PRECISERR (BusFault): precise data bus error: the stacked /         PC is the instruction that faulted /       BFARVALID: BFAR holds the address that faulted /   HFSR        0x00000000  none set /   MMFAR       0x00000000  not valid (MMARVALID is clear) /   BFAR        0x5ff00000  the address of the bus fault /   AFSR        0x00000000  the implementation's own /  / Exception return /   EXC_RETURN  0xfffffff9  thread mode, main stack (MSP), no FPU /                           frame (8 words) /   stacked at # (MSP at the exception's entry) /  / Stacked frame /   R0          # /   R1          # /   R2          # /   R3          # /   R12         # /   LR          #  main, cm.c:81 /   PC          #  motor_step, cm.c:36 /   xPSR        #  thread mode /   SP before   #  the stack pointer before the /                           exception ;; Cause: The program read or wrote an address at 0x5ff00000 with nothing there: a stray or /   uninitialized pointer. At motor_step, cm.c:36. /  / BusFault: PRECISERR, precise data bus error at 0x5ff00000  (Cortex-M3 r0p1) /  / Fault status /   CFSR        0x00008200 /       PRECISERR (BusFault): precise data bus error: the stacked PC is the instruction that /         faulted /       BFARVALID: BFAR holds the address that faulted /   HFSR        0x00000000  none set /   MMFAR       0x00000000  not valid (MMARVALID is clear) /   BFAR        0x5ff00000  the address of the bus fault /   AFSR        0x00000000  the implementation's own /  / Exception return /   EXC_RETURN  0xfffffff9  thread mode, main stack (MSP), no FPU frame (8 words) /   stacked at # (MSP at the exception's entry) /  / Stacked frame /   R0          # /   R1          # /   R2          # /   R3          # /   R12         # /   LR          #  main, cm.c:81 /   PC          #  motor_step, cm.c:36 /   xPSR        #  thread mode /   SP before   #  the stack pointer before the exception",
    )
    fw(4, "cortex-m3", "boards/cm.ld")
    t.check(
        "a store to an unmapped address: precise on QEMU (a real M3's write buffer makes it imprecise)",
        run(t, "cm.c", go, *FAULT),
        "BusFault: PRECISERR, precise data bus error at 0x5ff00000; main stack (MSP); no FPU frame; stacked PC # in cm.c:38",
    )
    fw(5, "cortex-m3", "boards/cm.ld")
    t.check("a load the MPU forbids: MemManage, DACCVIOL, MMFAR valid", run(t, "cm.c", go, *FAULT), "MemManage: DACCVIOL, data access violation at 0x20000100; main stack (MSP); no FPU frame; stacked PC # in cm.c:40")
    fw(6, "cortex-m3", "boards/cm.ld")
    t.check(
        "UDF with the fault handlers off: a HardFault, forced from the UsageFault",
        run(t, "cm.c", go, *REPORT),
        "HardFault, forced from UsageFault: UNDEFINSTR, undefined instruction; main stack (MSP); no FPU frame; stacked PC # in cm.c:32 ;; Cause: The core ran an undefined instruction: data executed as code, or code built for another core. At motor_step, cm.c:32. | HardFault, forced from UsageFault: UNDEFINSTR, undefined instruction  (Cortex-M3 r0p1) | Fault status | CFSR        0x00010000 | UNDEFINSTR (UsageFault): undefined instruction | HFSR        0x40000000 | FORCED (HardFault): forced: a configurable fault escalated to HardFault (its handler disabled, or no higher in priority than what ran) | MMFAR       0x00000000  not valid (MMARVALID is clear) | BFAR        0x00000000  not valid (BFARVALID is clear) | AFSR        0x00000000  the implementation's own | Exception return | EXC_RETURN  0xfffffff9  thread mode, main stack (MSP), no FPU frame (8 words) | stacked at # (MSP at the exception's entry) | Stacked frame | R0          # | R1          # | R2          # | R3          # | R12         # | LR          #  main, cm.c:81 | PC          #  motor_step, cm.c:32 | xPSR        #  thread mode | SP before   #  the stack pointer before the exception",
    )


def test_cortex_m4(t):
    gdb, fw = arm(t)
    board(t, "mps2-an386", gdb)
    fw(1, "cortex-m4", "boards/cm.ld", ["-mfloat-abi=hard", "-mfpu=fpv4-sp-d16", "-DFPU"])
    t.check(
        "Cortex-M4 with its FPU on: the FP state stacked (26 words)",
        run(t, "cm.c", go, *REPORT),
        "UsageFault: UNDEFINSTR, undefined instruction; main stack (MSP); FPU frame; stacked PC # in cm.c:32 ;; Cause: The core ran an undefined instruction: data executed as code, or code built for another core. At motor_step, cm.c:32. | UsageFault: UNDEFINSTR, undefined instruction  (Cortex-M4 r0p0) | Fault status | CFSR        0x00010000 | UNDEFINSTR (UsageFault): undefined instruction | HFSR        0x00000000  none set | MMFAR       0x00000000  not valid (MMARVALID is clear) | BFAR        0x00000000  not valid (BFARVALID is clear) | AFSR        0x00000000  the implementation's own | Exception return | EXC_RETURN  0xffffffe9  thread mode, main stack (MSP), FPU frame (26 words) | stacked at # (MSP at the exception's entry) | Stacked frame | R0          # | R1          # | R2          # | R3          # | R12         # | LR          #  main, cm.c:81 | PC          #  motor_step, cm.c:32 | xPSR        #  thread mode | SP before   #  the stack pointer before the exception",
    )


def test_cortex_m33(t):
    gdb, fw = arm(t)
    board(t, "mps2-an505", gdb)
    fw(1, "cortex-m33", "faults/an505.ld")
    t.check(
        "Cortex-M33 (ARMv8-M, secure): EXC_RETURN's secure stack, SFSR read",
        run(t, "cm.c", go, *REPORT),
        "UsageFault: UNDEFINSTR, undefined instruction; main stack (MSP); no FPU frame; stacked PC # in cm.c:32 ;; Cause: The core ran an undefined instruction: data executed as code, or code built for another core. At motor_step, cm.c:32. | UsageFault: UNDEFINSTR, undefined instruction  (Cortex-M33 r0p3) | Fault status | CFSR        0x00010000 | UNDEFINSTR (UsageFault): undefined instruction | HFSR        0x00000000  none set | MMFAR       0x00000000  not valid (MMARVALID is clear) | BFAR        0x00000000  not valid (BFARVALID is clear) | AFSR        0x00000000  the implementation's own | SFSR        0x00000000  none set | SFAR        0x00000000  not valid (SFARVALID is clear) | Exception return | EXC_RETURN  0xfffffff9  thread mode, main stack (MSP), no FPU frame (8 words); secure stack, secure exception | stacked at # (MSP at the exception's entry) | Stacked frame | R0          # | R1          # | R2          # | R3          # | R12         # | LR          #  main, cm.c:81 | PC          #  motor_step, cm.c:32 | xPSR        #  thread mode | SP before   #  the stack pointer before the exception",
    )


def test_cortex_m0(t):
    gdb, fw = arm(t)
    board(t, "microbit", gdb)
    fw(6, "cortex-m0", "faults/microbit.ld")
    t.check(
        "Cortex-M0: a HardFault, no fault status registers, the stacked frame",
        run(t, "cm.c", go, *REPORT),
        "HardFault (Cortex-M0: no fault status registers); main stack (MSP); no FPU frame; stacked PC # in cm.c:32 ;; Cause: A HardFault: this core keeps no record of why, so the stacked PC below is where it happened. At motor_step, cm.c:32. | HardFault  (Cortex-M0 r0p0: no fault status registers) | Fault status | ARMv6-M and v8-M Baseline have no CFSR, HFSR or fault address registers: every fault is a HardFault, and the stacked frame is all there is. | Exception return | EXC_RETURN  0xfffffff9  thread mode, main stack (MSP), no FPU frame (8 words) | stacked at # (MSP at the exception's entry) | Stacked frame | R0          # | R1          # | R2          # | R3          # | R12         # | LR          #  main, cm.c:81 | PC          #  motor_step, cm.c:32 | xPSR        #  thread mode | SP before   #  the stack pointer before the exception",
    )


def test_risc_v(t):
    rvcc = shutil.which("riscv64-elf-gcc") or shutil.which("riscv64-unknown-elf-gcc") or shutil.which("riscv-none-elf-gcc")
    if not rvcc:
        t.skip("no riscv64-elf-gcc (nor riscv64-unknown-elf-gcc, riscv-none-elf-gcc)")
    if not shutil.which("qemu-system-riscv32"):
        t.skip("no qemu-system-riscv32 (QEMU)")
    rvgdb = dap_gdb("riscv:rv32", "riscv64-elf-gdb", "riscv64-unknown-elf-gdb", "riscv-none-elf-gdb", "gdb-multiarch", "gdb")
    if not rvgdb:
        t.skip("no riscv64-elf-gdb (nor riscv64-unknown-elf-gdb, riscv-none-elf-gdb, gdb-multiarch, a gdb built for RISC-V) built with Python")
    p = setup(t)
    shutil.copy(os.path.join(t.here, "faults/rv.c"), p)

    def rvfw(mode):
        r = subprocess.run([rvcc, "-march=rv32imac_zicsr", "-mabi=ilp32", "-g", "-O0", "-nostdlib", "-Wl,--no-warn-rwx-segments", "-T", os.path.join(t.here, "faults/sifive_e.ld"), "-DMODE=%d" % mode, "-o", "fw.elf", "rv.c"], cwd=p)
        if r.returncode != 0:
            raise RuntimeError("rv.c did not build (MODE=%d)" % mode)

    board(t, "sifive_e", rvgdb)
    rvfw(1)
    t.check(
        "RISC-V, a load from an unmapped address: load access fault, mtval the address",
        run(t, "rv.c", go, *REPORT),
        "Load access fault (mcause 5) at 0x60000000 (mtval); mepc # in rv.c:15 ;; Cause: The program read an address with nothing there: a stray or uninitialized pointer. At motor_step, rv.c:15. | Load access fault (mcause 5) | Trap | mcause      0x00000005  exception 5: Load access fault | mepc        #  motor_step, rv.c:15 | mtval       0x60000000  the address that faulted | mtvec       #  trap_handler, rv.c:9 (direct) | mstatus     0x00001800  MPP 3: it was in machine mode",
    )
    # (Enter on mepc, which is in no frame of the stack: the ELF's line, and the instruction there.)
    t.check(
        "Enter on mepc: its source and its instruction",
        run(t, "rv.c", go, "debugpick:fault;debugfaultline:mepc;key:Return;debugwait:answers;views;debugdisasm;key:shift+F5;debugwait:idle"),
        "views: [rv.c#1 14:0     sink = *(volatile u32*)0x60000000;]< ;; #  lw a4,0(a5)",
    )
    rvfw(2)
    t.check("RISC-V, an illegal instruction", run(t, "rv.c", go, *FAULT), "Illegal instruction (mcause 2); mepc # in rv.c:13")
    t.check("RISC-V stopped at main: no fault", run(t, "rv.c", "key:F5;debugwait:stopped;debugfault;key:shift+F5;debugwait:idle"), "no fault")
    # (The Variables view's Registers: QEMU cannot read the time and timeh
    # CSRs, which fails gdb's answer for all of them; the rest are read a
    # page at a time, and those two said to be unreadable; whole numbers in
    # hex, mcause put into words.)
    got = run(t, "rv.c", "key:F5;debugwait:stopped;debugpanel;debugpick:vars:1;debugwait:answers;debugrows:Variables:200;key:shift+F5;debugwait:idle")
    rows = []
    for r in got.split("|"):
        m = re.match(r"^ ?((zero|mcause|mtvec|time|timeh) .*[^ ]) *$", r)
        if m:
            rows.append(m.group(1))
    t.check(
        "the Variables view's Registers, two unreadable",
        " | ".join(rows),
        "zero = 0x00000000  (long) | mtvec = 0x00000000  (long) | mcause = 0x00000000  instruction address misaligned | time cannot be read (remote failure reply '14') | timeh cannot be read (remote failure reply '14')",
    )


def test_tables(t):
    # The reports' tables, for what QEMU cannot make (an imprecise bus fault,
    # a SecureFault, ESP-IDF's panic frames, an ESP32-S3 stopped by its panic
    # handler's breakpoint: blit_fault_test beside blit).
    ft = os.path.join(os.path.dirname(t.binary), "blit_fault_test")
    if not os.access(ft, os.X_OK):
        t.skip("no blit_fault_test beside blit (a Debug build makes it)")

    def table(name, want):
        r = subprocess.run([ft, name], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        t.check("table: " + name, " ;; ".join(r.stdout.rstrip("\n").split("\n")) if r.stdout else "", want)

    table(
        "imprecise",
        "BusFault: IMPRECISERR, imprecise data bus error; main stack (MSP); no FPU frame; stacked PC 0x08001a40 in motor.c:212 ;; Cause: A write before the stacked PC failed on the bus: imprecise, as the write buffer let the program run on past it. At motor_step, motor.c:212. [->] | BusFault: IMPRECISERR, imprecise data bus error  (Cortex-M3 r2p1) | Fault status | CFSR        0x00000400 | IMPRECISERR (BusFault): imprecise data bus error: the stacked PC is after the instruction that faulted | HFSR        0x00000000  none set | MMFAR       0x00000000  not valid (MMARVALID is clear) | BFAR        0x00000000  not valid (BFARVALID is clear) | AFSR        0x00000000  the implementation's own | Exception return | EXC_RETURN  0xfffffff9  thread mode, main stack (MSP), no FPU frame (8 words) | stacked at 0x20001fe0 (MSP at the exception's entry) | Stacked frame | R0          0x0000002a | R1          0x40011000 | R2          0x00000000 | R3          0x00000000 | R12         0x00000000 | LR          0x08001b03  main, main.c:30 [->] | PC          0x08001a40  motor_step, motor.c:212 [->] | xPSR        0x21000000  thread mode | SP before   0x20002000  the stack pointer before the exception | Imprecise bus fault | The write buffer let the program run on before the error came back: the store that faulted is before the stacked PC. | Setting ACTLR.DISDEFWBUF (bit 1 of 0xE000E008) turns the write buffer off on Cortex-M3 and M4, which makes such faults precise, at a cost in speed.",
    )
    table(
        "imprecise-disdefwbuf",
        "BusFault: IMPRECISERR, imprecise data bus error; main stack (MSP); no FPU frame; stacked PC 0x08001a40 in motor.c:212 ;; Cause: A write before the stacked PC failed on the bus: imprecise, as the write buffer let the program run on past it. At motor_step, motor.c:212. [->] | BusFault: IMPRECISERR, imprecise data bus error  (Cortex-M3 r2p1) | Fault status | CFSR        0x00000400 | IMPRECISERR (BusFault): imprecise data bus error: the stacked PC is after the instruction that faulted | HFSR        0x00000000  none set | MMFAR       0x00000000  not valid (MMARVALID is clear) | BFAR        0x00000000  not valid (BFARVALID is clear) | AFSR        0x00000000  the implementation's own | Exception return | EXC_RETURN  0xfffffff9  thread mode, main stack (MSP), no FPU frame (8 words) | stacked at 0x20001fe0 (MSP at the exception's entry) | Stacked frame | R0          0x0000002a | R1          0x40011000 | R2          0x00000000 | R3          0x00000000 | R12         0x00000000 | LR          0x08001b03  main, main.c:30 [->] | PC          0x08001a40  motor_step, motor.c:212 [->] | xPSR        0x21000000  thread mode | SP before   0x20002000  the stack pointer before the exception | Imprecise bus fault | The write buffer let the program run on before the error came back: the store that faulted is before the stacked PC. | ACTLR.DISDEFWBUF is set already (ACTLR 0x00000002).",
    )
    table(
        "securefault",
        "SecureFault: INVEP, invalid entry point; thread stack (PSP); no FPU frame; stacked PC 0x10000800 ;; Cause: A SecureFault: the non-secure code reached secure memory or state it may not. [->] | SecureFault: INVEP, invalid entry point  (Cortex-M33 r0p4) | Fault status | CFSR        0x00000000  none set | HFSR        0x00000000  none set | MMFAR       0x00000000  not valid (MMARVALID is clear) | BFAR        0x00000000  not valid (BFARVALID is clear) | AFSR        0x00000000  the implementation's own | SFSR        0x00000001 | INVEP (SecureFault): invalid entry point: non-secure code called secure code where there is no SG instruction | SFAR        0x00000000  not valid (SFARVALID is clear) | Exception return | EXC_RETURN  0xffffffbd  thread mode, process stack (PSP), no FPU frame (8 words); non-secure stack, secure exception | stacked at 0x20003f00 (PSP) | Stacked frame | R0          0x00000000 | R1          0x00000000 | R2          0x00000000 | R3          0x00000000 | R12         0x00000000 | LR          0x00200101 [->] | PC          0x10000800 [->] | xPSR        0x01000000  thread mode | SP before   0x20003f20  the stack pointer before the exception",
    )
    # (Bits left set by faults handled before are listed, and give no cause.)
    table(
        "usage-stale",
        "UsageFault: DIVBYZERO, divide by zero; main stack (MSP); no FPU frame; stacked PC 0x08001a40 in stats.c:9 ;; Cause: A division by zero (CCR.DIV_0_TRP traps it). At average, stats.c:9. [->] | UsageFault: DIVBYZERO, divide by zero  (Cortex-M4 r0p1) | Fault status | CFSR        0x02008282 | DACCVIOL (MemManage): data access violation: a load or store the MPU does not allow | MMARVALID: MMFAR holds the address that faulted | PRECISERR (BusFault): precise data bus error: the stacked PC is the instruction that faulted | BFARVALID: BFAR holds the address that faulted | DIVBYZERO (UsageFault): divide by zero (CCR.DIV_0_TRP) | HFSR        0x40000002 | VECTTBL (HardFault): bus error reading the vector table | FORCED (HardFault): forced: a configurable fault escalated to HardFault (its handler disabled, or no higher in priority than what ran) | MMFAR       0x00000020  the address of the MemManage fault | BFAR        0x00000020  the address of the bus fault | AFSR        0x00000000  the implementation's own | Exception return | EXC_RETURN  0xfffffff9  thread mode, main stack (MSP), no FPU frame (8 words) | stacked at 0x20001fe0 (MSP at the exception's entry) | Stacked frame | R0          0x0000002a | R1          0x00000000 | R2          0x00000000 | R3          0x00000000 | R12         0x00000000 | LR          0x08001b03 [->] | PC          0x08001a40  average, stats.c:9 [->] | xPSR        0x21000000  thread mode | SP before   0x20002000  the stack pointer before the exception",
    )
    table("systick-stale", "no fault")
    table(
        "m0-forced",
        "HardFault (Cortex-M0+: no fault status registers); main stack (MSP); no FPU frame; stacked PC 0x10000410 in motor.c:40 ;; Cause: A HardFault: this core keeps no record of why, so the stacked PC below is where it happened. At motor_step, motor.c:40. [->] | HardFault  (Cortex-M0+ r0p1: no fault status registers) | Fault status | ARMv6-M and v8-M Baseline have no CFSR, HFSR or fault address registers: every fault is a HardFault, and the stacked frame is all there is. | Exception return | EXC_RETURN  0xfffffff9  thread mode, main stack (MSP), no FPU frame (8 words) | stacked at 0x20041f08 (MSP at the exception's entry) | Stacked frame | R0          0x00000001 | R1          0x00000002 | R2          0x00000003 | R3          0x00000004 | R12         0x0000000c | LR          0x10000451 [->] | PC          0x10000410  motor_step, motor.c:40 [->] | xPSR        0x01000000  thread mode | SP before   0x20041f28  the stack pointer before the exception",
    )
    table(
        "xtensa-rerun",
        "StoreProhibited (EXCCAUSE 29), cache attribute does not allow store at 0x00000000 (EXCVADDR); EPC1 0x42009126 in main.c:10 ;; Cause: The program wrote through a bad pointer: there is no memory at that address. At motor_step, main.c:10. [->] | StoreProhibited (EXCCAUSE 29), cache attribute does not allow store | Exception | EXCCAUSE    29  StoreProhibited: cache attribute does not allow store | EPC1        0x42009126  motor_step, main.c:10 [->] | EXCVADDR    0x00000000  the address that faulted | ESP-IDF's panic handler set a breakpoint at the instruction that faulted and returned to it: the core stopped there.",
    )
    table("xtensa-user-break", "no fault")
    table(
        "xtensa-panic",
        "LoadProhibited (EXCCAUSE 28), cache attribute does not allow load at 0x00000004 (EXCVADDR); EPC1 0x42009210 in sensor.c:77 ;; Cause: The program read through a bad pointer: there is no memory at that address. At read_sensor, sensor.c:77. [->] | LoadProhibited (EXCCAUSE 28), cache attribute does not allow load | Exception | EXCCAUSE    28  LoadProhibited: cache attribute does not allow load | EPC1        0x42009210  read_sensor, sensor.c:77 [->] | EXCVADDR    0x00000004  the address that faulted | A0          0x82009300  returns to 0x42009300 [->] | A1          0x3fc9a1c0  the stack pointer | from ESP-IDF's panic frame at 0x3fc9a0b0",
    )
    table(
        "xtensa-pseudo",
        "Interrupt wdt timeout on CPU0 (ESP-IDF's cause 5); EPC1 0x42009210 in sensor.c:77 ;; Cause: Interrupt wdt timeout on CPU0 (ESP-IDF's cause 5). At read_sensor, sensor.c:77. [->] | Interrupt wdt timeout on CPU0 (ESP-IDF's cause 5) | Exception | EXCCAUSE    5  written by ESP-IDF's panicHandler | EPC1        0x42009210  read_sensor, sensor.c:77 [->] | EXCVADDR    0x00000000  not about an address for this cause | A0          0x82009300  returns to 0x42009300 [->] | A1          0x3fc9a1c0  the stack pointer | from ESP-IDF's panic frame at 0x3fc9a0b0",
    )
    table(
        "xtensa-entry",
        "StoreProhibited (EXCCAUSE 29), cache attribute does not allow store at 0x00000000 (EXCVADDR); EPC1 0x42009126 in main.c:10 ;; Cause: The program wrote through a bad pointer: there is no memory at that address. At motor_step, main.c:10. [->] | StoreProhibited (EXCCAUSE 29), cache attribute does not allow store | Exception | EXCCAUSE    29  StoreProhibited: cache attribute does not allow store | EPC1        0x42009126  motor_step, main.c:10 [->] | EXCVADDR    0x00000000  the address that faulted | from the core's registers, in ESP-IDF's panic handler (its frame could not be read here)",
    )
    table(
        "riscv-pseudo",
        "ESP-IDF's panic from an interrupt (mcause 7): a cache error or an interrupt watchdog; mepc 0x42005d6a in motor.c:12 ;; Cause: ESP-IDF's panic from an interrupt (mcause 7): a cache error or an interrupt watchdog. At motor_step, motor.c:12. [->] | ESP-IDF's panic from an interrupt (mcause 7): a cache error or an interrupt watchdog | Trap | mcause      0x00000007  the interrupt ESP-IDF's panic came from, not an exception | mepc        0x42005d6a  motor_step, motor.c:12 [->] | mtvec       0x40380001  _vector_table (vectored) | mstatus     0x00001880  MPP 3: it was in machine mode | from ESP-IDF's panic frame at 0x3fc8e0a0",
    )
    table(
        "riscv-panic",
        "Store/AMO access fault (mcause 7); mepc 0x42005d6a in motor.c:12 ;; Cause: The program wrote an address with nothing there: a stray or uninitialized pointer. At motor_step, motor.c:12. [->] | Store/AMO access fault (mcause 7) | Trap | mcause      0x00000007  exception 7: Store/AMO access fault | mepc        0x42005d6a  motor_step, motor.c:12 [->] | mtval       0x00000000  the address 0, or the core gives none | mtvec       0x40380001  _vector_table (vectored) | mstatus     0x00001880  MPP 3: it was in machine mode | from ESP-IDF's panic frame at 0x3fc8e0a0",
    )
    table("riscv-interrupt", "no fault")
    table(
        "riscv-rerun",
        "Load access fault (mcause 5); mepc 0x42005d6a in motor.c:12 ;; Cause: The program read an address with nothing there: a stray or uninitialized pointer. At motor_step, motor.c:12. [->] | Load access fault (mcause 5) | Trap | mcause      0x00000005  exception 5: Load access fault | mepc        0x42005d6a  motor_step, motor.c:12 [->] | mtval       0x00000000  the address 0, or the core gives none | mtvec       0x40380001  (vectored) | ESP-IDF's panic handler had a breakpoint set at the instruction that faulted and returned to it: the core stopped there.",
    )
    table("riscv-step", "no fault")


def test_peripherals(t):
    # A board's peripherals from its SVD (tests/faults/core.svd: the
    # Cortex-M3's SCB and SysTick, and one derived from SysTick), read while
    # it is stopped (QEMU's mps2-an385 at main): the Peripherals tab, Enter
    # opening one (each register read, its fields named; one that reading
    # changes not read); and the hover on SCB->CPUID in the source.
    gdb, fw = arm(t)
    fw(1, "cortex-m3", "boards/cm.ld")
    shutil.copy(os.path.join(t.here, "faults/core.svd"), t.path("fw"))
    t.write("fw/.blit/run.json", '{ "configurations": [ { "name": "fw", "program": "fw.elf", "board": { "chip": "mps2-an385", "svd": "core.svd", "debug": { "preset": "qemu", "gdb": "%s" } } } ] }\n' % gdb)
    t.write("fw/probe.c", "unsigned id(void) { return SCB->CPUID; }\n")
    got = run(t, "cm.c", "key:F5;debugwait:stopped;command:Show the peripherals;frame;periphdump;key:Down;key:Return;debugwait:answers;frame;periphdump;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Return;debugwait:answers;frame;periphdump",
              "open:" + t.path("fw/probe.c") + ";frame;key:Home;key:End;key:Left;key:Left;key:Left;key:Left;key:cmd+I;debugwait:answers;frame;hoverdump:text;key:shift+F5;debugwait:idle")
    parts = got.split(" ;; ")
    t.check("the peripherals, each closed (the core's NVIC and MPU added after the SVD's own)", parts[0] if parts else "", "CM3_TEST \u00b7 5 peripherals|\u25b8 SCB  0xe000ed00  System Control Block|\u25b8 SysTick  0xe000e010  System Timer|\u25b8 SysTick2  0xe000e020  System Timer|\u25b8 NVIC  0xe000e100  Nested Vectored Interrupt Controller: each line's enable, pending, active and priority|\u25b8 MPU  0xe000ed90  Memory Protection Unit (the core's; RNR chooses the region RBAR and the rest show)")
    t.check("SCB opened: its registers read, CPUID's fields named (QEMU's Cortex-M3: r0p1)", parts[1] if len(parts) > 1 else "",
            "CM3_TEST \u00b7 5 peripherals|\u25be SCB  0xe000ed00  System Control Block|    CPUID  0xe000ed00  = 0x410fc231  CPUID Base Register|        IMPLEMENTER [31:24] = 0x41  ARM|        VARIANT [23:20] = 0x0|        PARTNO [15:4] = 0xc23|        REVISION [3:0] = 0x1|    VTOR  0xe000ed08  = 0x00000000  Vector Table Offset Register|\u25b8 SysTick  0xe000e010  System Timer|\u25b8 SysTick2  0xe000e020  System Timer|\u25b8 NVIC  0xe000e100  Nested Vectored Interrupt Controller: each line's enable, pending, active and priority|\u25b8 MPU  0xe000ed90  Memory Protection Unit (the core's; RNR chooses the region RBAR and the rest show)")
    t.check("SysTick opened: the register reading changes, not read", "    CTRL  0xe000e010  = (not read: reading it changes it; r reads it)" in (parts[2] if len(parts) > 2 else ""), True)
    t.check("the hover on SCB->CPUID: what it is and its value now", parts[3] if len(parts) > 3 else "",
            "SCB->CPUID  0xe000ed00  32 bits, read-only / CPUID Base Register / = 0x410fc231 /   IMPLEMENTER = 0x41 (ARM) /   VARIANT = 0x0 /   PARTNO = 0xc23 /   REVISION = 0x1")


def test_peripherals_written(t):
    # Milestone 18: the Peripherals tab while stopped. QEMU's gdb stub
    # writes no device's registers (only memory), so the peripheral written
    # is one in RAM (tests/faults/ram.svd: GPIOA, GPIOB derived from it).
    # / filters by name; F2 on a register writes it whole, on a field with
    # named values chooses one, on any field writes that field alone (read,
    # modified, written: the bits that a 1 clears written 0, so the field
    # beside them is left as it is on a chip), each read again after; h
    # shows values in binary, then decimal; F2 on a read-only field says why
    # not; p pins a peripheral to the top; the SVD's <cpu> brings the core's
    # peripherals, NVIC's lines named from its interrupts. MODER has a reset
    # value (resetValue): beside its own, and beside each field that differs.
    gdb, fw = arm(t)
    fw(1, "cortex-m3", "boards/cm.ld")
    shutil.copy(os.path.join(t.here, "faults/ram.svd"), t.path("fw"))
    t.write("fw/.blit/run.json", '{ "configurations": [ { "name": "fw", "program": "fw.elf", "board": { "chip": "mps2-an385", "svd": "ram.svd", "debug": { "preset": "qemu", "gdb": "%s" } } } ] }\n' % gdb)
    F2 = "key:F2;key:ctrl+U;text:%s;key:Return;debugwait:answers;frame;periphdump;"
    got = run(t, "cm.c", "key:F5;debugwait:stopped;command:Show the peripherals;frame;periphdump;key:/;text:GPIOA;key:Return;key:Down;key:Return;debugwait:answers;frame;periphdump;"
              "key:Down;" + F2 % "0" + "key:Down;key:Down;key:Down;" + F2 % "0x13" +
              "key:Up;key:Up;key:Up;key:Down;key:F2;text:Output;key:Return;debugwait:answers;frame;periphdump;"
              "key:Down;key:Down;key:Down;" + F2 % "2" + "key:Down;key:F2;frame;"
              "key:h;frame;periphdump;key:h;frame;periphdump;key:h;"
              "key:/;key:ctrl+U;key:Return;" + ("key:cmd+Down" if t.mac else "key:ctrl+End") + ";key:p;frame;periphdump;"
              "key:/;key:ctrl+U;text:IPR0;key:Return;key:Down;key:Return;debugwait:answers;frame;periphdump;key:shift+F5;debugwait:idle")
    parts = got.split(" ;; ")
    part = lambda i: parts[i] if len(parts) > i else ""
    t.check("the chip's peripherals and the core's (its <cpu> a Cortex-M3)", part(0),
            "RAM_TEST \u00b7 6 peripherals|\u25b8 GPIOA  0x20200000  General-purpose I/O|\u25b8 GPIOB  0x20200400  General-purpose I/O|\u25b8 NVIC  0xe000e100  Nested Vectored Interrupt Controller: each line's enable, pending, active and priority|"
            "\u25b8 SCB  0xe000ed00  System Control Block (the core's)|\u25b8 SysTick  0xe000e010  System Timer (the core's)|\u25b8 MPU  0xe000ed90  Memory Protection Unit (the core's; RNR chooses the region RBAR and the rest show)")
    head = "RAM_TEST \u00b7 6 peripherals \u00b7 \"GPIOA\": 1|\u25be GPIOA  0x20200000  General-purpose I/O|"
    t.check("filtered, GPIOA opened", part(1).startswith(head + "    MODER  0x20200000  = 0x"), True)
    t.check("F2 on MODER: written whole", part(2), head + "    MODER  0x20200000  = 0x00000000  (reset 0x00000008)  Mode register|        MODER1 [3:2] = 0x0  Input  (reset 0x2 Alternate)|        MODER0 [1:0] = 0x0  Input|" + part(2).split("|", 5)[5])
    t.check("F2 on SR: written whole (EOC and OVR set, MODE 1)", "    SR  0x20200004  = 0x00000013  Status register|        MODE [5:4] = 0x1|        BUSY [2] = 0|        OVR [1] = 1|        EOC [0] = 1" in part(3), True)
    t.check("F2 on MODER1: its named values, Output chosen", "    MODER  0x20200000  = 0x00000004  (reset 0x00000008)  Mode register|        MODER1 [3:2] = 0x1  Output  (reset 0x2 Alternate)|        MODER0 [1:0] = 0x0  Input" in part(4), True)
    t.check("F2 on SR.MODE: that field alone; the bits a 1 clears written 0", "    SR  0x20200004  = 0x00000020  Status register|        MODE [5:4] = 0x2|        BUSY [2] = 0|        OVR [1] = 0|        EOC [0] = 0" in part(5), True)
    t.check("F2 on a read-only field: why not", part(6), "blit: BUSY is read only")
    t.check("h: binary", "    SR  0x20200004  = 0b0000_0000_0000_0000_0000_0000_0010_0000  Status register|        MODE [5:4] = 0b10|" in part(7) and "binary" in part(7), True)
    t.check("h again: decimal", "    SR  0x20200004  = 32  Status register|        MODE [5:4] = 2|" in part(8) and "decimal" in part(8), True)
    t.check("p: MPU pinned to the top", part(9).startswith("RAM_TEST \u00b7 6 peripherals|\u25b8 \u2022 MPU  0xe000ed90  Memory Protection Unit (the core's; RNR chooses the region RBAR and the rest show)|\u25be GPIOA"), True)
    t.check("NVIC's priorities named from the SVD's interrupts, 3 bits each (its address hidden as run() hides R0's)", "    IPR0  #  = 0x00000000  Interrupt Priority Register: each line's priority (0 the most urgent)|        GPIOA_IRQ [31:29] = 0x0" in part(10), True)


PIO_SOURCE = """; WS2812 LEDs (pico-examples)
.program ws2812
.side_set 1

.define public T1 3
.define public T2 3
.define public T3 4

.wrap_target
bitloop:
    out x, 1       side 0 [T3 - 1] ; Side-set still takes place when instruction stalls
    jmp !x do_zero side 1 [T1 - 1] ; Branch on the bit we shifted out. Positive pulse
do_one:
    jmp  bitloop   side 1 [T2 - 1] ; Continue driving high, for a long pulse
do_zero:
    nop            side 0 [T2 - 1] ; Or drive low, for a short pulse
.wrap
"""

PIO_HEADER = """// This file is autogenerated by pioasm; do not edit! //
#pragma once

#define ws2812_wrap_target 0
#define ws2812_wrap 3
#define ws2812_pio_version 0

static const uint16_t ws2812_program_instructions[] = {
            //     .wrap_target
    0x6221, //  0: out    x, 1            side 0 [2]
    0x1123, //  1: jmp    !x, 3           side 1 [1]
    0x1400, //  2: jmp    0               side 1 [4]
    0xa442, //  3: nop                    side 0 [4]
            //     .wrap
};

#if !PICO_NO_HARDWARE
static const struct pio_program ws2812_program = {
    .instructions = ws2812_program_instructions,
    .length = 4,
    .origin = -1,
};
#endif
"""


def test_pio(t):
    # The PIO tab: a block's state machines read at a stop (cm.c built with
    # PIO_FAKE writes PIO0's registers into RAM, where tests/faults/pio.svd
    # puts it, as an RP2040's would be left running ws2812 loaded at 8):
    # SM0's instruction disassembled with its side-set and delay, its
    # FIFOs, divider, wrap and autopush/autopull, FDEBUG's stall; the
    # program found from pioasm's header in the build folder (its jmp moved
    # by where it was loaded) and its line in the .pio; the other machines
    # as reset leaves them. Enter goes to that line.
    gdb, fw = arm(t)
    fw(1, "cortex-m3", "boards/cm.ld", ["-DPIO_FAKE"])
    shutil.copy(os.path.join(t.here, "faults/pio.svd"), t.path("fw"))
    t.write("fw/.blit/run.json", '{ "configurations": [ { "name": "fw", "program": "fw.elf", "board": { "chip": "mps2-an385", "svd": "pio.svd", "debug": { "preset": "qemu", "gdb": "%s" } } } ] }\n' % gdb)
    t.write("fw/ws2812.pio", PIO_SOURCE)
    t.write("fw/build/ws2812.pio.h", PIO_HEADER)
    got = run(t, "cm.c", "break:80;command:Show the PIO state machines;frame;embdump:pio;key:F5;debugwait:stopped;key:F5;embwait:pio=running;"
              "command:Show the PIO state machines;embwait:pio=at the last stop;frame;embdump:pio;key:Down;key:Down;key:Down;key:Return;frame;statusdump;key:shift+F5;debugwait:idle")
    parts = got.split(" ;; ")
    part = lambda i: parts[i] if len(parts) > i else ""
    t.check("no board stopped: said", part(0), "emb: No board is stopped: the PIO's state machines are read at each stop (F5 starts a session)")
    t.check("read at the stop", part(1),
            "emb: PIO state machines at the last stop \u00b7 1 program known|Enter goes to a machine's instruction in its .pio \u00b7 r reads again|"
            "PIO0  0x20300000  IRQ flags 0x05|"
            "  SM0  running  pc  9  jmp !x, 11 side 1 [1]  \u00b7 ws2812 +1 (ws2812.pio:12)|"
            "        TX 3/4  RX 0/4  clock \u00f7 15.5  wrap 8..11  autopush 32  autopull 24|"
            "        since last cleared (FDEBUG):  pulled from an empty TX FIFO|"
            "  SM1  off      pc  0  jmp 0|  SM2  off      pc  0  jmp 0|  SM3  off      pc  0  jmp 0")
    t.check("Enter: the .pio at SM0's instruction", part(2).startswith("NORMAL ws2812.pio | Ln 12,") or part(2).startswith("ws2812.pio | Ln 12,"), True)


def test_pioasm_check(t):
    # A .pio checked by pioasm as it is opened (a stand-in pioasm on the
    # PATH, printing an error as bison's location writes it): the error
    # under "PIO (pioasm)" in the Problems tab, at its line and column.
    p = setup(t)
    t.write("fw/blink.pio", ".program blink\n    set pins, 1\n    blorp pins, 0\n")
    t.write("bin/pioasm", "#!/bin/sh\n# pioasm -o c-sdk FILE OUT\necho \"$3:3.5-9: syntax error, unexpected identifier\" >&2\nexit 1\n", 0o755)
    b = t.blit(p + "/blink.pio", size="1200x800", cwd=p, env={"PATH": t.path("bin") + ":" + os.environ.get("PATH", "")})
    try:
        got = said(b, "workdir:" + p + ";problemswait:PIO (pioasm);scandump")
    finally:
        b.close()
    t.check("pioasm's error a problem", "E blink.pio:3:5 syntax error, unexpected identifier" in " ".join(got), True)


def test_pioasm_that_does_not_run(t):
    # A check that did not run to its end (pioasm crashed, as here, or took
    # too long): why is said, and the problems found before stay.
    p = setup(t)
    t.write("fw/blink.pio", ".program blink\n    set pins, 1\n    blorp pins, 0\n")
    t.write("bin/pioasm", "#!/bin/sh\n[ -e \"%s\" ] && { echo 'pioasm: cannot allocate memory' >&2; exit 134; }\n: > \"%s\"\necho \"$3:3.5-9: syntax error, unexpected identifier\" >&2\nexit 1\n" % (t.path("ran"), t.path("ran")), 0o755)
    b = t.blit(p + "/blink.pio", size="1200x800", cwd=p, env={"PATH": t.path("bin") + ":" + os.environ.get("PATH", "")})
    try:
        said(b, "workdir:" + p + ";problemswait:PIO (pioasm);scandump")
        got = " ".join(said(b, "text: ;key:cmd+s;messagewait:pioasm did not check;frame;scandump"))
    finally:
        b.close()
    t.check("why it did not check, said", "pioasm did not check the file: pioasm: cannot allocate memory" in got, True)
    t.check("the problem found before still there", "E blink.pio:3:5 syntax error, unexpected identifier" in got, True)


def test_a_running_board_let_go(t):
    # Shift+F5 while the program runs: gdb cannot let go of a gdb server's
    # target that runs, so it is stopped first, and the server and the probe
    # are free at once. (Without that gdb hung until it was killed, 10 s
    # later.) A board's session, by OpenOCD: QEMU in its place, on the pipe
    # gdb starts it with.
    gdb, fw = arm(t)
    fw(0, "cortex-m3", "boards/cm.ld")
    p = t.path("fw")
    # (Ending once gdb has let go, as OpenOCD does and QEMU does not.)
    t.write("bin/openocd", """#!%s
import os, subprocess, threading
q = subprocess.Popen(["%s", "-M", "mps2-an385", "-display", "none", "-monitor", "none", "-serial", "none", "-S", "-gdb", "stdio", "-kernel", "%s/fw.elf"],
                     stdin=subprocess.PIPE, stdout=subprocess.PIPE, bufsize=0)
def answers():
    while d := q.stdout.read(4096):
        os.write(1, d)
threading.Thread(target=answers, daemon=True).start()
while d := os.read(0, 4096):
    q.stdin.write(d)
q.kill()
""" % (sys.executable, shutil.which("qemu-system-arm"), p))
    os.chmod(t.path("bin/openocd"), 0o755)
    t.write("fw/.blit/run.json", '{ "configurations": [ { "name": "fw", "program": "fw.elf", "board": { "chip": "STM32F205RB", "probe": { "kind": "stlink", "usb": "0483:3748" }, "debug": { "preset": "openocd", "gdb": "%s" } } } ] }\n' % gdb)

    def servers():
        out = subprocess.run(["ps", "-axo", "command="], capture_output=True, text=True).stdout
        return [l for l in out.splitlines() if p + "/fw.elf" in l and l.split()[0].endswith("qemu-system-arm")]

    t.env["PATH"] = t.path("bin") + os.pathsep + t.env.get("PATH", os.environ.get("PATH", ""))
    b = t.blit(p + "/cm.c", size="1600x900", cwd=p)
    try:
        said(b, "workdir:" + p)
        said(b, "command:Attach to the running board;debugwait:stopped;key:F5;debugwait:answers")
        t.check("running, its gdb server there", len(servers()), 1)
        said(b, "key:shift+F5")
        until = time.monotonic() + 5
        while servers() and time.monotonic() < until:
            time.sleep(0.1)
        t.check("ended: the gdb server gone within 5 s", servers(), [])
    finally:
        b.close()
        end_left(t)


def test_why_a_board_was_not_reached(t):
    # The gdb server's own words, which gdb passes on as output (OpenOCD
    # 0.12.0's, on an STM32H743 and an ST-LINK V2): the probe another program
    # has, of which OpenOCD says nothing at all, and a core that sleeps.
    gdb, fw = arm(t)
    fw(0, "cortex-m3", "boards/cm.ld")
    p = t.path("fw")
    t.write("fw/.blit/run.json", '{ "configurations": [ { "name": "fw", "program": "fw.elf", "board": { "chip": "STM32F205RB", "probe": { "kind": "stlink", "usb": "0483:3748" }, "debug": { "preset": "openocd", "gdb": "%s" } } } ] }\n' % gdb)
    t.env["PATH"] = t.path("bin") + os.pathsep + t.env.get("PATH", os.environ.get("PATH", ""))
    for sample, words in (("openocd-busy", "Another program has the probe"), ("openocd-asleep", "connecting under reset")):
        t.write("bin/openocd", "#!/bin/sh\ngrep -v '^#' %s/progress/%s.txt >&2\nexit 1\n" % (t.here, sample))
        os.chmod(t.path("bin/openocd"), 0o755)
        got = run(t, "cm.c", "command:Attach to the running board;debugwait:idle;debugdump")
        t.check(sample + ": said", words in got or got, True)


def test_cycles_at_the_clock_there_is(t):
    # Cycles counted from the first stop, before the firmware has set its
    # clocks: the time is by the SystemCoreClock of the stop that says it. The
    # next session's first stop says none: the counter holds what was before
    # its reset. (QEMU's Cortex-M3 has no cycle counter: it reads as 0.)
    gdb, _ = arm(t)
    cc = shutil.which("arm-none-eabi-gcc") or sorted(glob.glob(REAL_HOME + "/.local/opt/arm-gnu-toolchain-*/bin/arm-none-eabi-gcc"))[-1]
    board(t, "mps2-an385", gdb)
    p = t.path("fw")
    t.write("fw/clk.c", """extern unsigned _estack;
void reset(void);
__attribute__((section(".vectors"), used)) void *const vectors[] = {&_estack, (void *)reset};
unsigned SystemCoreClock;
int main(void) {
    SystemCoreClock = 25000000;
    __asm volatile("nop");
    SystemCoreClock = 400000000;
    for (;;) __asm volatile("nop");
}
void reset(void) { main(); }
""")
    subprocess.run([cc, "-mcpu=cortex-m3", "-mthumb", "-g", "-O0", "-nostdlib", "-Wl,--no-warn-rwx-segments", "-T", os.path.join(t.here, "boards/cm.ld"), "-o", "fw.elf", "clk.c"], cwd=p, check=True)
    COUNT = "command:Count cycles between stops (DWT), or stop counting;debugwait:answers"
    got = run(t, "clk.c", "break:7;break:9;key:F5;debugwait:stopped;key:F5;debugwait:stopped;" + COUNT, "key:F5;debugwait:stopped;debugwait:answers;embdump:cycles",
              "key:F5;debugwait:stopped;debugwait:answers;embdump:cycles", "key:shift+F5;debugwait:idle;key:F5;debugwait:stopped;debugwait:answers;frame").split(" ;; ")
    t.check("the clock as it is at the stop", [l for l in got if "counting | " in l][-1:], ["emb: counting | 0 cycles, 0 s at 400 MHz"])
    t.check("said twice, and not at the next session's first stop", len([l for l in got if "Since the last stop: " in l]), 2)


def test_the_core_without_an_svd(t):
    # Milestone 18: a Cortex-M board that names no SVD still has its core's
    # peripherals (NVIC, SCB, SysTick, MPU at the architecture's addresses),
    # and the Registers scope has xPSR, CONTROL and PRIMASK put into words.
    gdb, fw = arm(t)
    board(t, "mps2-an385", gdb)
    fw(1, "cortex-m3", "boards/cm.ld")
    got = run(t, "cm.c", "key:F5;debugwait:stopped;command:Show the peripherals;frame;periphdump;key:Down;key:Down;key:Return;debugwait:answers;frame;periphdump;"
              "debugpanel;debugpick:vars:1;debugwait:answers;debugrows:Variables:60;key:shift+F5;debugwait:idle")
    parts = got.split(" ;; ")
    t.check("no SVD: said, with where to find one", parts[0] if parts else "", "blit: Only the core's registers: there is no SVD for this chip yet. Its CMSIS pack has one")
    parts = parts[1:]
    part = lambda i: parts[i] if len(parts) > i else ""
    t.check("the core's peripherals, with no SVD", part(0),
            "Cortex-M core (no SVD: board.svd names the chip's) \u00b7 4 peripherals|\u25b8 NVIC  0xe000e100  Nested Vectored Interrupt Controller: each line's enable, pending, active and priority|\u25b8 SCB  0xe000ed00  System Control Block (the core's)|\u25b8 SysTick  0xe000e010  System Timer (the core's)|\u25b8 MPU  0xe000ed90  Memory Protection Unit (the core's; RNR chooses the region RBAR and the rest show)")
    t.check("SCB opened: CPUID read and named", "    CPUID  0xe000ed00  = 0x410fc231  CPUID Base Register|        IMPLEMENTER [31:24] = 0x41|" in part(1), True)
    t.check("SCB's CFSR read (no fault: 0)", "    CFSR  0xe000ed28  = 0x00000000" in part(1), True)
    rows = part(2)
    t.check("xPSR in words: thread mode", re.search(r"xpsr *= *0x[0-9a-f]{8}  [nN][zZ][cC][vV][qQ] T \u00b7 Thread mode", rows) is not None, True)
    t.check("CONTROL in words", re.search(r"control *= *0x0+  privileged, MSP", rows) is not None, True)
    t.check("PRIMASK in words", re.search(r"primask *= *0x0+  interrupts on", rows) is not None, True)
