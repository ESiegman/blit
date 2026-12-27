"""Crash dumps in a run's output decoded in place (src/core/crashscan.*): a
firmware built here from tests/elf's sources (Arm's GNU toolchain for a
Cortex-M0+, else this machine's cc where it makes ELFs), and dumps printed
by tasks in the shapes ESP-IDF v6.1.1 prints them (their sources are cited
in crashscan.cpp; no board is run here), with that firmware's addresses in
them. Each address's frames go into the terminal under the dump's line,
dim; the innermost frame of the project's own code is a problem with the
frames as its notes; Cmd+click on a decoded line opens its place.
"""

import glob
import hashlib
import os
import re
import shutil
import subprocess
import sys

REAL_HOME = os.environ.get("BLIT_TEST_REAL_HOME") or os.environ.get("HOME", "")
INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"


def elftest(t):
    return os.path.join(os.path.dirname(t.binary), "blit_elf_test")


def gcc():
    return shutil.which("arm-none-eabi-gcc") or next(iter(sorted(glob.glob(REAL_HOME + "/.local/opt/arm-gnu-toolchain-*/bin/arm-none-eabi-gcc"))), None)


def project(t):
    """The firmware (the project's own code in main/, a fetched component's in
    managed_components/, built in the project so that its debug information
    names its files there), its addresses, the board's image in run.json and
    each dump as a task's output."""
    e = elftest(t)
    if not os.access(e, os.X_OK):
        t.check("blit_elf_test beside blit", "no " + e, "there")
        return None
    t.init(INIT)
    t.env["HOME"] = t.path("home")
    t.env["SHELL"] = "/bin/sh"
    os.makedirs(t.env["HOME"], exist_ok=True)
    p = t.path("proj")
    for d in ("main", "managed_components/ring", "build", ".blit"):
        os.makedirs(os.path.join(p, d), exist_ok=True)
    for f in ("main.c", "motor.c", "motor.h"):
        shutil.copy(os.path.join(t.here, "elf", f), os.path.join(p, "main"))
    shutil.copy(os.path.join(t.here, "elf", "ring.c"), os.path.join(p, "managed_components/ring"))
    sources = ["main/main.c", "main/motor.c", "managed_components/ring/ring.c"]
    cc = gcc()
    if cc:
        subprocess.run([cc, "-mcpu=cortex-m0plus", "-mthumb", "-O2", "-g", "-nostdlib", "-e", "_start"] + sources + ["-o", "build/fw.elf"], cwd=p)
    elif sys.platform.startswith("linux") and shutil.which("cc"):
        subprocess.run(["cc", "-O2", "-g", "-nostdlib", "-static", "-no-pie", "-fno-stack-protector", "-e", "_start"] + sources + ["-o", "build/fw.elf"], cwd=p)
    else:
        t.skip("crash needs arm-none-eabi-gcc (or, on Linux, cc) to build its firmware, and this machine has neither")
    if not os.path.isfile(os.path.join(p, "build/fw.elf")):
        t.check("the firmware built", "not built", "built")
        return None

    def at(f, line):
        out = subprocess.run([e, "at", os.path.join(p, "build/fw.elf"), f, str(line)], capture_output=True, text=True).stdout.strip()
        return re.sub(r"^0x", "", out)

    # Its addresses: where the write through a null pointer is (store,
    # inlined into pid_step), the call in motor_run, the call in main, and
    # ring_put.
    a = {"STORE": at("motor.c", 9), "CALL": at("motor.c", 22), "MAIN": at("main.c", 14), "RING": at("ring.c", 5)}
    if not all(a.values()):
        t.check("the firmware's addresses found", a, "all found")
        return None

    with open(os.path.join(p, "build/fw.elf"), "rb") as f:
        sha = hashlib.sha256(f.read()).hexdigest()[:9]  # (as much as a board says)

    def pad(k):
        return "%08x" % int(a[k], 16)

    t.write("proj/.blit/run.json", '{ "configurations": [ { "name": "fw", "program": "build/fw.elf", "board": { "chip": "esp32s3", "elf": "build/fw.elf" } } ] }\n')
    t.write(
        "proj/xtensa.sh",
        "printf 'I (312) main_task: Calling app_main()\\r\\n'\n"
        "printf \"Guru Meditation Error: Core  0 panic'ed (StoreProhibited). Exception was unhandled.\\r\\n\\r\\n\"\n"
        "printf 'Core  0 register dump:\\r\\nPC      : 0x%s  PS      : 0x00060730  A0      : 0x8%s  A1      : 0x3fc9a0a0  \\r\\n'\n"
        "printf 'EXCVADDR: 0x00000000  LBEG    : 0x400556d5  LEND    : 0x400556e5  LCOUNT  : 0xfffffffd  \\r\\n'\n"
        "printf '\\r\\n\\r\\nBacktrace: 0x%s:0x3fc9a0a0 0x%s:0x3fc9a0c0 0x%s:0x3fc9a0e0 0x40379a2d:0x3fc9a100 |<-CORRUPTED\\r\\n\\r\\n'\n"
        "printf '\\r\\n\\r\\nELF file SHA256: %s\\r\\n\\r\\nRebooting...\\r\\n'\n" % (pad("STORE"), pad("CALL")[1:], pad("STORE"), pad("CALL"), pad("MAIN"), sha),
    )
    t.write(
        "proj/riscv.sh",
        "printf \"Guru Meditation Error: Core  0 panic'ed (Store access fault). Exception was unhandled.\\r\\n\\r\\n\"\n"
        "printf 'Core  0 register dump:\\r\\nMEPC    : 0x%s  RA      : 0x%s  SP      : 0x3fc8f3b0  GP      : 0x3fc8b200  \\r\\n'\n"
        "printf 'MSTATUS : 0x00001881  MTVEC   : 0x40380001  MCAUSE  : 0x00000007  MTVAL   : 0x00000000  \\r\\nMHARTID : 0x00000000  \\r\\n'\n"
        "printf '\\r\\nStack memory:\\r\\n3fc8f3b0: 0x00000000 0x00000000\\r\\n\\r\\nELF file SHA256: %s\\r\\n'\n" % (pad("STORE"), pad("CALL"), sha),
    )
    # (A board that runs another build: a real ESP32-S3, its project built again and not flashed.)
    t.write("proj/other.sh", "sed 's/%s/c8e38e353/' xtensa.sh | sh\n" % sha)
    t.write("proj/own.sh", "printf 'tick 41\\r\\nPANIC: hard fault\\r\\nbt: 0x%s 0x%s\\r\\nbt: 0x%s\\r\\nhalted\\r\\n'\n" % (a["STORE"], a["CALL"], a["MAIN"]))
    t.write(
        "proj/abort.sh",
        "printf '\\r\\nabort() was called at PC 0x%s on core 0\\r\\n\\r\\n\\r\\nBacktrace: 0x%s:0x3fc9a0c0 0x%s:0x3fc9a0e0\\r\\n\\r\\n'\nprintf 'Rebooting...\\r\\n'\n" % (a["CALL"], pad("CALL"), pad("MAIN")),
    )
    t.write(
        "proj/vendor.sh",
        "printf \"Guru Meditation Error: Core  0 panic'ed (StoreProhibited). Exception was unhandled.\\r\\n\"\n"
        "printf '\\r\\n\\r\\nBacktrace: 0x%s:0x3fc9a0a0 0x%s:0x3fc9a0c0\\r\\n\\r\\n'\n" % (pad("RING"), pad("CALL")),
    )
    t.write(
        "proj/twice.sh",
        "for i in 1 2; do\n"
        "printf \"Guru Meditation Error: Core  0 panic'ed (StoreProhibited). Exception was unhandled.\\r\\n\"\n"
        "printf '\\r\\n\\r\\nBacktrace: 0x%s:0x3fc9a0a0 0x%s:0x3fc9a0c0\\r\\n\\r\\nRebooting...\\r\\n'\n"
        "done\n" % (pad("STORE"), pad("CALL")),
    )
    t.write(
        "proj/wdt.sh",
        "printf 'E (5312) task_wdt: Task watchdog got triggered. The following tasks/users did not reset the watchdog in time:\\r\\n'\n"
        "printf 'E (5312) task_wdt: CPU 0: main\\r\\n\\r\\nBacktrace: 0x%s:0x3fc9a0c0 0x%s:0x3fc9a0e0\\r\\n\\r\\n'\n" % (pad("CALL"), pad("MAIN")),
    )
    # idf.py monitor decodes its own: a stand-in that prints the dump and its decoding as esp-idf-monitor does.
    t.write(
        "proj/idf.py",
        "printf \"Guru Meditation Error: Core  0 panic'ed (StoreProhibited). Exception was unhandled.\\r\\n\"\n"
        "printf '\\r\\n\\r\\nBacktrace: 0x%s:0x3fc9a0a0 0x%s:0x3fc9a0c0\\r\\n'\n"
        "printf -- '--- 0x%s: pid_step at %s/main/motor.c:15\\r\\n\\r\\nRebooting...\\r\\n'\n" % (pad("STORE"), pad("CALL"), pad("STORE"), p),
    )
    t.write(
        "proj/.blit/tasks.json",
        """{ "tasks": [
  { "label": "xtensa", "command": "sh xtensa.sh" },
  { "label": "other", "command": "sh other.sh" },
  { "label": "riscv", "command": "sh riscv.sh" },
  { "label": "own", "command": "sh own.sh" },
  { "label": "abort", "command": "sh abort.sh" },
  { "label": "vendor", "command": "sh vendor.sh" },
  { "label": "twice", "command": "sh twice.sh" },
  { "label": "wdt", "command": "sh wdt.sh" },
  { "label": "monitor", "command": "sh ./idf.py monitor" } ] }
""",
    )
    a["M"] = "~/proj/main"
    return a


def x(a):
    """An address as the dumps above are made to read here."""
    return "0x%x" % int(a, 16)


def run(t, script):
    """The run's output, the folders made here written ~, and addresses
    without their leading zeros."""
    out = t.once("workdir:%s;frame;%s" % (t.path("proj"), script), size="4800x1800")
    return [re.sub(r"0x0+([0-9a-f])", r"0x\1", l.replace(t.dir, "~")) for l in out]


def last(lines):
    return lines[-1] if lines else ""


def decoded(t, task, start="Backtrace:"):
    """The task run, and the decoded frames on the terminal's rows after the
    one with START in it (the dump's line), to the first row after them
    that is not one."""
    rows = last(run(t, "buildrun:%s;buildwait;frame;key:cmd+alt+Down;frame;termdump" % task)).split("|")
    out, on = [], False
    for r in rows:
        if start in r:
            on = True
        elif on and re.match(r"^(0x|MEPC 0x|RA 0x| \(inlined by\))", r):
            out.append(r)
        elif on and out:
            break
    return " | ".join(out)


def problems(t, task):
    lines = run(t, "buildrun:%s;buildwait;frame;scandump" % task)
    for i, l in enumerate(lines):
        if l.startswith("problems:"):
            return "|".join(lines[i:])
    return ""


def test_esp_idf_dumps(t):
    a = project(t)
    if not a:
        return
    M = a["M"]
    t.check(
        "ESP-IDF on Xtensa: each PC of the backtrace decoded under it (inlined frames too); a PC not in the ELF (the ROM's) left out",
        decoded(t, "xtensa"),
        "%s: store at %s/motor.c:9 |  (inlined by) pid_step at %s/motor.c:15 | %s: motor_run at %s/motor.c:22 | %s: main at %s/main.c:14" % (x(a["STORE"]), M, M, x(a["CALL"]), M, x(a["MAIN"]), M),
    )
    t.check(
        "its problem: the innermost frame of the project's own code, the exception as its code, every frame a note",
        problems(t, "xtensa"),
        "problems: 1|E main/motor.c:9:13 [StoreProhibited] Crash at motor.c:9 in store (StoreProhibited)|  note main/motor.c:9:13 store (inlined)|  note main/motor.c:15:5 pid_step|  note main/motor.c:22:9 motor_run|  note main/main.c:14:5 main",
    )
    t.check(
        "ESP-IDF on RISC-V: the register dump's MEPC and RA decoded under their line",
        decoded(t, "riscv", "register dump:"),
        "MEPC %s: store at %s/motor.c:9 |  (inlined by) pid_step at %s/motor.c:15 | RA %s: motor_run at %s/motor.c:22" % (x(a["STORE"]), M, M, x(a["CALL"]), M),
    )
    t.check(
        "its problem",
        problems(t, "riscv"),
        "problems: 1|E main/motor.c:9:13 [Store access fault] Crash at motor.c:9 in store (Store access fault)|  note main/motor.c:9:13 store (inlined)|  note main/motor.c:15:5 pid_step|  note main/motor.c:22:9 motor_run",
    )


def test_another_build(t):
    # The board says which ELF it runs: decoded with another build's, the
    # places may be wrong, which is said under that line, and not when it is
    # the ELF's own.
    a = project(t)
    if not a:
        return
    says = "The board runs another build than this ELF"

    def after(task):
        rows = last(run(t, "buildrun:%s;buildwait;frame;key:cmd+alt+Down;frame;termdump" % task)).split("|")
        return [r[:len(says)] for r in rows[next(i for i, r in enumerate(rows) if "ELF file SHA256" in r) + 1:] if r][0]

    t.check("another build's: said", after("other"), says)
    t.check("the ELF's own: nothing", after("xtensa"), "Rebooting...")


def test_own_format(t):
    # The program's own format: a pattern in run.json, its lines one dump.
    a = project(t)
    if not a:
        return
    M = a["M"]
    t.write("proj/.blit/run.json", '{ "configurations": [ { "name": "fw", "program": "build/fw.elf", "board": { "elf": "build/fw.elf" }, "crash": "^bt:(.*)$" } ] }\n')
    rows = last(run(t, "buildrun:own;buildwait;frame;key:cmd+alt+Down;frame;termdump")).split("|")
    got, on = [], False
    for r in rows:
        on = on or r.startswith("bt:")
        if on:
            got.append(r)
            if r.startswith("halted"):
                break
    t.check(
        "the program's own panic format (a pattern in run.json): each line's addresses under it",
        "|".join(got),
        "bt: 0x%s 0x%s|%s: store at %s/motor.c:9| (inlined by) pid_step at %s/motor.c:15|%s: motor_run at %s/motor.c:22|bt: 0x%s|%s: main at %s/main.c:14|halted"
        % (a["STORE"], a["CALL"], x(a["STORE"]), M, M, x(a["CALL"]), M, a["MAIN"], x(a["MAIN"]), M),
    )
    t.check(
        "and the lines one after another one crash",
        problems(t, "own"),
        "problems: 1|E main/motor.c:9:13 [panic] Crash at motor.c:9 in store|  note main/motor.c:9:13 store (inlined)|  note main/motor.c:15:5 pid_step|  note main/motor.c:22:9 motor_run|  note main/main.c:14:5 main",
    )
    t.write("proj/.blit/run.json", '{ "configurations": [ { "name": "fw", "program": "build/fw.elf", "crash": ["^bt:(.*)$", "%b()"] } ] }\n')
    said = [l for l in run(t, "builddump") if l.startswith("blit: ")]
    t.check("a pattern that is not one is said", last(said), 'blit: .blit/run.json: fw\'s crash pattern "%b()": %b and %f are not supported')


def test_no_board_elf(t):
    # No board ELF named: the newest ELF the build made.
    a = project(t)
    if not a:
        return
    M = a["M"]
    no_board(t)
    t.check("abort()'s PC decoded; with no board's elf, the newest the build made is used", decoded(t, "abort", "abort() was called"), "%s: motor_run at %s/motor.c:22" % (x(a["CALL"]), M))
    t.check(
        "a fetched component's frame (managed_components) is not the project's own: the problem is at the first that is",
        problems(t, "vendor"),
        "problems: 1|E main/motor.c:22:9 [StoreProhibited] Crash at motor.c:22 in motor_run (StoreProhibited)|  note managed_components/ring/ring.c:5:11 ring_put|  note main/motor.c:22:9 motor_run",
    )
    t.check(
        "the same crash again (a board that crashes at each start) is the one problem, counted",
        last(run(t, "buildrun:twice;buildwait;frame;problemsdump")),
        "button: ▶ twice · 1 error | twice 1 · done | file main/motor.c | >▸E 9:13 Crash at motor.c:9 in store (StoreProhibited) ×2",
    )
    t.check("a backtrace with no crash (the task watchdog's) is decoded", decoded(t, "wdt"), "%s: motor_run at %s/motor.c:22 | %s: main at %s/main.c:14" % (x(a["CALL"]), M, x(a["MAIN"]), M))
    t.check("but is no problem", problems(t, "wdt"), "problems: 0")
    t.check("idf.py monitor decodes its own: nothing added", decoded(t, "monitor"), "")
    t.check(
        "the problem still is",
        problems(t, "monitor"),
        "problems: 1|E main/motor.c:9:13 [StoreProhibited] Crash at motor.c:9 in store (StoreProhibited)|  note main/motor.c:9:13 store (inlined)|  note main/motor.c:15:5 pid_step|  note main/motor.c:22:9 motor_run",
    )


def no_board(t):
    """run.json as the cases before these leave it: a configuration with no board."""
    t.write("proj/.blit/run.json", '{ "configurations": [ { "name": "fw", "program": "build/fw.elf" } ] }\n')


def test_cmd_click(t):
    # Cmd+click on a decoded line opens its place.
    if not project(t):
        return
    no_board(t)
    got = last(run(t, "buildrun:xtensa;buildwait;frame;termclick:main/motor.c:22;frame;statusdump"))
    t.check("Cmd+click on a decoded frame opens the file at its line", got.rsplit(" LF ", 1)[0], "main/motor.c | × 1 ▲ 0 Ln 22, Col 1 Spaces: 4")


def test_no_elf(t):
    # No ELF anywhere: said once, under the dump, and no problem.
    if not project(t):
        return
    no_board(t)
    os.remove(t.path("proj/build/fw.elf"))
    rows = last(run(t, "buildrun:xtensa;buildwait;frame;key:cmd+alt+Down;frame;termdump")).split("|")
    said = "Not decoded: no ELF (*.elf, *.axf) under ~/proj, and no board elf in .blit/run.json"
    t.check("no ELF to decode with: said once", str(sum(said in r for r in rows)), "1")
    t.check("and no problem", problems(t, "xtensa"), "problems: 0")
