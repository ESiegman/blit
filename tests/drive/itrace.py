"""Instruction traces recorded from a board (appitrace.cpp; the decoders
have a test of their own, itrace_test.cpp). Against QEMU, on two
architectures: a Cortex-M3 (mps2-an385) whose unit writes a Micro Trace
Buffer's packets, and a RISC-V (sifive_e) whose unit writes E-Trace. QEMU
has no trace unit: the firmware has a stand-in, registers in its RAM that
blit sets up as the project's .blit/chip.json says, and a buffer that is
then filled with a recording of what the program really ran
(tests/itrace/README.md). Skipped, saying why, where QEMU, a toolchain or
a gdb that speaks DAP is not installed.
"""

import glob
import os
import re
import shutil
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import drive  # noqa: E402
import boards  # noqa: E402
import faults  # noqa: E402

RECORD = "command:Record an instruction trace (or end it)"
SHOW = "command:Show the instruction trace"
TIMELINE = "command:Show the instruction trace's timeline"
COVERAGE = "command:Show the instruction trace's coverage"
END = "key:shift+F5;debugwait:idle"
KEYS = "Enter goes to the line \u00b7 n to where the place was lost \u00b7 t the timeline \u00b7 c the coverage"
RECORDING = "blit: Recording what fw.elf runs (%s): the next stop ends it, or \"Record an instruction trace (or end it)\""
LOOP = 75  # (work.c's "stopped here")


def recorded_text(t, name):
    """What recorded.txt has under a name."""
    out, on = "", False
    for l in open(os.path.join(t.here, "itrace", "recorded.txt")):
        if not l.startswith(" "):
            on = l.strip() == name
        elif on:
            out += l.strip() + " "
    return out


def recorded(t, name):
    return bytes.fromhex(recorded_text(t, name))


def tools(t, arch):
    if arch == "arm":
        tl = boards.tools(t)
        return [tl["cc"], "-mcpu=cortex-m3", "-mthumb"], tl["gdb"], "mps2-an385", "boards/cm.ld"
    cc = next((c for c in ("riscv64-elf-gcc", "riscv64-unknown-elf-gcc", "riscv-none-elf-gcc") if shutil.which(c)), None)
    if not cc:
        t.skip("no RISC-V GCC")
    if not shutil.which("qemu-system-riscv32"):
        t.skip("no qemu-system-riscv32 (QEMU)")
    gdb = faults.dap_gdb("riscv:rv32", "riscv64-elf-gdb", "riscv64-unknown-elf-gdb", "riscv-none-elf-gdb", "gdb-multiarch", "gdb")
    if not gdb:
        t.skip("no gdb built for RISC-V with Python (gdb -i dap needs it)")
    return [cc, "-march=rv32imac_zicsr", "-mabi=ilp32", "-mcmodel=medany"], gdb, "sifive_e", "faults/sifive_e.ld"


def build(t, tl, arch, buffer, at=None, wrapped=0):
    """The firmware (fw/fw.elf), its stand-in unit about to record `buffer`; where the unit's registers are."""
    cc, _, _, ld = tl
    p = faults.setup(t)
    here = os.path.join(t.here, "itrace")
    for f in ("work.c", "unit.c", "recorded.S"):
        shutil.copy(os.path.join(here, f), p)
    with open(os.path.join(here, arch + ".s")) as f:
        t.write("fw/%s.s" % arch, f.read().replace("@DIR@", p))
    with open(p + "/recorded.bin", "wb") as f:
        f.write(buffer)
    r = subprocess.run(cc + ["-g", "-O0", "-nostdlib", "-Wl,--no-warn-rwx-segments", "-DAT=%d" % (len(buffer) if at is None else at), "-DWRAPPED=%d" % wrapped,
                             "-T", os.path.join(t.here, ld), "-o", "fw.elf", arch + ".s", "unit.c", "recorded.S"], cwd=p)
    if r.returncode:
        raise drive.Failed("the firmware did not build")
    out = subprocess.run([cc[0][:-3] + "nm", "fw.elf"], cwd=p, capture_output=True, text=True).stdout
    return "0x" + re.search(r"^([0-9a-f]+) \w unit$", out, re.M)[1]


def project(t, tl, unit, form, more="", chip=None):
    _, gdb, machine, _ = tl
    t.write("fw/.blit/run.json", '{ "configurations": [ { "name": "fw", "program": "fw.elf", "board": { "chip": "%s", "debug": { "preset": "qemu", "gdb": "%s", "machine": "%s" } } } ] }\n' % (chip or machine, gdb, machine))
    t.write("fw/.blit/chip.json", """{ "traces": [ { "name": "Stand-in", "format": "%s", "chips": { "%s": { "UNIT": "%s" } }, "buffer": { "symbols": ["blit_trace"] }, %s
  "start": ["[UNIT + 4] = base", "[UNIT + 8] = size", "[UNIT] |= 1"],
  "stop": ["wait [UNIT + 16] & 1", "[UNIT] &= ~1", "pointer = [UNIT + 12]", "wrapped = [UNIT + 16] >> 1", "with stop = 0"] } ] }
""" % (form, machine[:4] + "*", unit, more))


def run(t, *steps, file="work.c"):
    """The lines the steps printed; the session ended."""
    p = t.path("fw")
    b = t.blit(os.path.join(p, file), size="1700x1000", cwd=p)
    try:
        out = list(b.started) + faults.said(b, "workdir:" + p)
        for s in steps:
            out += faults.said(b, s)
    finally:
        b.close()
        faults.end_left(t)
    return [l.replace(t.dir, "@") for l in out]


# At main, the loop's breakpoint set, recorded up to it.
AT_LOOP = "break:%d;key:F5;debugwait:stopped;%s;embwait:itrace=instructions" % (LOOP, RECORD)


def rows(dump):
    """A dumped tab's lines run, "function:line" each (as they are in its rows: a name, then its lines), and its lines in red."""
    out, lost, function = [], [], "?"
    for l in dump.split("|"):
        m = re.match(r"^[ \d,]{9}  (.*)$", l)
        if not m:
            continue
        if l[8] == " ":  # (a function's name, its file)
            function = m[1].split()[0]
        elif re.match(r" *\d+  ", m[1]):
            out.append("%s:%s" % (function, m[1].split()[0]))
        else:
            lost.append(m[1].strip())
    return out, lost


def ran(t, tl, arch):
    """The same of what QEMU ran, by the toolchain's own tools."""
    text = recorded_text(t, arch + " ran")
    p, prefix = t.path("fw/fw.elf"), tl[0][0][:-3]
    code = [int(m[1], 16) for m in re.finditer(r"^\s*([0-9a-f]+):\t", subprocess.run([prefix + "objdump", "-d", p], capture_output=True, text=True).stdout, re.M)]
    pcs = []
    for r in text.split():
        a, b = (int(x, 16) for x in r.split("-"))
        pcs += [pc for pc in code if a <= pc < b]
    said = subprocess.run([prefix + "addr2line", "-f", "-s", "-e", p] + ["%#x" % pc for pc in pcs], capture_output=True, text=True).stdout.split("\n")
    out = []
    for i in range(0, 2 * len(pcs), 2):
        at = said[i] + ":" + re.search(r":(\d+)", said[i + 1])[1]
        if not out or out[-1] != at:
            out.append(at)
    return out, len(pcs)


def last_dump(got):
    return next(l for l in reversed(got) if l.startswith("emb: "))[5:]


def test_arm(t):
    # A Micro Trace Buffer's packets, ended by a breakpoint.
    tl = tools(t, "arm")
    project(t, tl, build(t, tl, "arm", recorded(t, "arm mtb")), "mtb")
    got = run(t, RECORD, AT_LOOP + ";embdump:itrace", "key:c" + ";key:Down" * 5 + ";key:Return;caretdump;coveragedump", TIMELINE + ";tracewait;frame;tracedump", END)
    lines, n = ran(t, tl, "arm")
    t.check("the lines that ran, as QEMU's log says", " ".join(rows(last_dump(got))[0]), " ".join(lines))
    t.check("asked for with no session", got[0], "blit: An instruction trace starts at a stop of a board's session (F5): stop where it is to begin")
    t.check("recorded", got[1], RECORDING % "Stand-in")
    t.check("its heading, and the first lines", "|".join(got[2].split("|")[:9]),
            "emb: %d instructions in 7 functions \u00b7 Stand-in, fw.elf|%s||           main  work.c|        0     72  samples[5] = work();|             work  work.c|        1       58  int work(void) {|"
            "        5       59  int sum = 0;|        6       61  samples[i] = steps[i](4 + i);" % (n, KEYS))
    t.check("its coverage; Enter goes to a row's line", got[3:6],
            ["blit: The trace ran 21 of 30 lines in 1 file, marked in the gutter", "*58:1",
             "here: ran 14 19 22 24 25 27 28 31 40 54 55 58 59 60 61 62 64 65 66 72 73, missed 32 34 35 36 37 43 71 75 81 | files: work.c=70%"])
    drawn = [l.rstrip() for l in got[6:]]
    t.check("its timeline", [re.sub(r"\d{8}-\d{6}", "WHEN", drawn[0]), drawn[1], drawn[4], drawn[5].split("\u2502")[1].split()[0], drawn[6].split()[0], "fold" in drawn[7]],
            ["Trace: WHEN-fw.itrace", " fw.elf  Stand-in \u00b7 278 instructions \u00b7 31 spans", "               \u258f0                 \u258f100                \u258f200", "main", "work", True])
    # Kept as a file: the newest is shown without a session, one opened by its name; of another build of the program, which is said.
    file = glob.glob(t.path("state") + "/**/*.itrace", recursive=True)
    t.check("one file kept", len(file), 1)
    build(t, tl, "arm", b"")
    old = "The program has been built again since: these lines may not be the ones that ran"
    for how, got in (("the command", run(t, SHOW + ";embwait:itrace=instructions;embdump:itrace")), ("its file", run(t, "embwait:itrace=instructions;embdump:itrace", file=file[0]))):
        t.check("shown again by " + how, (last_dump(got).split("|")[1], " ".join(rows(last_dump(got))[0])), (old, " ".join(lines)))


def test_riscv(t):
    # E-Trace as Espressif's chips lay it out, the layout found by blit;
    # ended by the command itself. Then with a byte of it damaged, and after
    # the buffer has gone round.
    tl = tools(t, "rv")
    good = recorded(t, "rv espressif")
    unit = build(t, tl, "rv", good)
    project(t, tl, unit, "etrace", '"with": { "index": 1, "flags-first": 0, "privilege-bits": 1 }, "either": [ { "flags-first": 1 } ],')
    got = run(t, "key:F5;debugwait:stopped;" + RECORD + ";embwait:itrace=recording;debugwait:answers", RECORD + ";debugwait:stopped;embwait:itrace=instructions;embdump:itrace", END)
    lines, n = ran(t, tl, "rv")
    t.check("the lines that ran, as QEMU's log says", " ".join(rows(last_dump(got))[0]), " ".join(lines))
    bad = bytearray(good)
    bad[95] ^= 0xff
    build(t, tl, "rv", bytes(bad))
    got = run(t, AT_LOOP + ";embdump:itrace;key:n;caretdump;key:n;caretdump;key:n;caretdump", END)
    shown, lost = rows(last_dump(got))
    t.check("up to the damage, the same", shown[:36], lines[:36])
    t.check("where the place was lost", lost[0] + " ... " + lost[-2],
            "\u2500\u2500 place lost at byte 96 of 273: the last branch told of is not on the program's way to 0x2040003c ... "
            "\u2500\u2500 place lost at bytes 234 to 239 of 273: 1 branch more is told of than the program has on its way to 0x204000f4")
    t.check("picked up again after it", shown[-8:], lines[-8:])
    red = [i for i, l in enumerate(last_dump(got).split("|")) if "\u2500 place lost" in l]
    t.check("n goes from one to the next", got[-3:], ["*%d:1" % (i + 1) for i in red[:3]])
    build(t, tl, "rv", good[180:] + bytes(1024 - 80 - len(good[180:])) + good[100:180], at=len(good) - 180, wrapped=1)
    got = run(t, AT_LOOP + ";embdump:itrace", END)
    t.check("gone round: from the first point that says where the program was", rows(last_dump(got)),
            (lines[-8:], ["\u2500\u2500 place lost at bytes 0 to 990 of 1024: the buffer filled up: what ran before is written over", "\u2500\u2500 call from machine mode"]))
    t.check("and said above", last_dump(got).split("|")[1], "The buffer was full and older instructions were written over: these are the last that ran")


def test_what_is_missing(t):
    tl = tools(t, "arm")
    unit = build(t, tl, "arm", recorded(t, "arm mtb"))
    at_main = "key:F5;debugwait:stopped;" + RECORD + ";embwait:itrace="

    def told(json, first=""):
        t.write("fw/.blit/chip.json", '{ "traces": [ ' + json.replace("UNIT", unit) + " ] }")
        return run(t, first + at_main + "no instruction trace tab", END)

    project(t, tl, unit, "mtb")
    t.check("the session ended first", run(t, at_main + "recording", END), [RECORDING % "Stand-in", "blit: No instruction trace: the session ended before it was read"])
    none = "blit: blit knows of no trace unit in mps2-an385: one can be described in .blit/chip.json (docs/embedded.md, \"An instruction trace from the chip\")"
    t.check("a chip with no unit known", told(""), [none])
    t.check("a unit described wrongly", told('{ "name": "Ours", "format": "vax" }'), ['blit: .blit/chip.json: "Ours" has the format "vax", which blit does not read', none])
    ours = '{ "name": "Ours", "format": "%s", "chips": { "mps2*": {} }, %s, "start": ["%s"], "stop": ["%s"] }'
    t.check("no room in the program", told(ours % ("mtb", '"buffer": { "symbols": ["nowhere"] }', "a = 1", "a = 1")),
            ["blit: No instruction trace: it writes into the chip's RAM, and the program keeps no room for it. Add this to it: __attribute__((aligned(4), used)) unsigned char nowhere[4096];"])
    t.check("a unit that does not answer", [l.replace(unit, "UNIT") for l in told(ours % ("mtb", '"buffer": { "symbols": ["blit_trace"] }', "wait [UNIT] & 1", "a = 1"))],
            ['blit: No instruction trace: "wait [UNIT] & 1": waited for it in vain'])
    # One with memory of its own, read through a register (here always the same word): read whole, kept, and said to be no trace.
    got = told(ours % ("etm4", '"fifo": "UNIT + 4"', "[UNIT + 4] = 0x11223344", "size = 16"), "break:%d;" % LOOP)
    t.check("a unit's own memory that has no trace", got, [RECORDING % "Ours", "blit: The instruction trace can't be shown: none of the buffer's 16 bytes is a point to pick the trace up at (an alignment synchronisation)"])
    with open(sorted(glob.glob(t.path("state") + "/**/*.itrace", recursive=True))[-1], "rb") as f:
        t.check("each of its words", f.read()[-16:].hex(), "44332211" * 4)
