"""A heap as a live map (src/app/appheapmap.cpp). A C program run with
blit's allocator: a leak planted in it, seen to grow while the rest holds
still, its line gone to; the same program with every other block freed, its
heap said to be fragmented; a process it starts, on the map too. Then two
boards under QEMU, each allocator on an architecture of its own: FreeRTOS's
heap_4 on a Cortex-M3 (mps2-an385) and picolibc's malloc on a RISC-V
(sifive_e), both tests/boards/heap.c, which breaks its heap up and then
leaks: read at the debugger's stops, and live as it runs. The walks over
each allocator's blocks, the growth and the drawing have tests of their
own (tests/heapmap_test.cpp). The boards are skipped, saying why, where
QEMU, a toolchain or a gdb that speaks DAP is not installed.
"""

import os
import re
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import drive  # noqa: E402
import boards  # noqa: E402
import faults  # noqa: E402

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.look.reduce_motion = true\n"

# (Each round is a file's doing: the test writes "go" when it has seen what came before.)
LEAKY = r"""#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

struct session { char user[88]; };

static void *kept[2000];

__attribute__((noinline)) void *load_message(void) { return malloc(1000); }

__attribute__((noinline)) struct session *open_session(void) {
    return calloc(1, sizeof(struct session));
}

int main(int argc, char **argv) {
    const char *what = argc > 1 ? argv[1] : "leak";
    for (int i = 0; i < 2000; ++i) kept[i] = load_message();
    if (!strcmp(what, "holes"))
        for (int i = 0; i < 2000; i += 2) free(kept[i]), kept[i] = 0;
    if (!strcmp(what, "child") && fork() == 0) execl(argv[0], argv[0], "holes", (char *)0);
    for (int i = 0; i < 600 && access("stop", F_OK) != 0; ++i) {
        void *scratch = malloc(900);
        if (!strcmp(what, "leak"))
            for (int k = 0; k < 40; ++k) (void)open_session();
        usleep(50000);
        free(scratch);
    }
    return 0;
}
"""


def desktop(t):
    t.init(INIT)
    t.write("w/leaky.c", LEAKY)
    subprocess.run(["cc", "-g", "-O1", "-fno-omit-frame-pointer", "-fno-optimize-sibling-calls", "-o", "leaky", "leaky.c"], cwd=t.path("w"), check=True)
    return t.blit(t.path("w/leaky.c"), size="1500x1000", cwd=t.path("w"))


def start(b, t, what, until):
    b("workdir:%s;command:Run the program with a live heap map\u2026;key:cmd+a;text:%s %s;key:Return;heapwait:%s" % (t.path("w"), t.path("w/leaky"), what, until))


def page(b):
    return b.one("heapdump").split("|")


def holders(lines):
    """The list's rows: each holder's bytes, blocks and name."""
    return [l.split() for l in lines if re.match(r" +\d", l)]


def holes(b):
    """How much of the map is holes and how much is red, and how much of the heap is free, in percent."""
    m = re.search(r"holes (\d+)% of the map, (\d+)% of the heap, growing (\d+)%", b.one("heapwait:held by;heapdump:picture"))
    return (int(m.group(1)), int(m.group(3)), int(m.group(2))) if m else (-1, -1, -1)


def test_a_leak(t):
    b = desktop(t)
    start(b, t, "leak", "Keeps growing")
    lines = page(b)
    t.check("live", "live" in lines[0] and lines[0].startswith("leaky "), True)
    grows = next((l for l in lines if l.startswith("Keeps growing")), "")
    t.check("the planted leak, by its line, and nothing else", bool(re.match(r"Keeps growing: open_session \(leaky\.c:13\), \+[\d.]+ [KM]B in [\d,]+ blocks over [\d.]+ m?s$", grows)) or grows, True)
    rows = [l for l in lines if "open_session" in l or "load_message" in l][1:]
    t.check("the holders: the leak first, then what is held still", [r.split("  ")[-2].split()[-1] for r in rows], ["open_session", "load_message"])
    t.check("what is held still: 2000 blocks, none freed", re.findall(r"\b2000\b", rows[1]), ["2000", "2000"])
    t.check("the leak is on the map, in red", holes(b)[1] > 0, True)
    # A block pressed on: what it is; its holder's line, and its call stack.
    said = b.one("heapdump:click:open_session")
    t.check("a block: its address, size, age and holder", bool(re.match(r"0x[0-9a-f]+ \u00b7 88 B( \(takes \d+ B\))? \u00b7 held for [\d.]+ (s|ms) \u00b7 open_session \(leaky\.c:13\)$", said)) or said, True)
    said = b.one("key:s;floatdump")
    t.check("s: the call stack", [bool(re.search(w, said)) for w in ("open_session.*leaky.c:13", "main.*leaky.c:")], [True, True])
    b("key:Escape;key:Return")
    for _ in range(50):
        said = b.one("wait:50;statusdump")  # (the file is read first)
        if "Ln 13," in said:
            break
    t.check("Enter: the line that allocates it", "leaky.c" in said and "Ln 13," in said or said, True)
    # The program ended: what it held then.
    t.write("w/stop", "")
    b("command:Go to the previous tab;heapwait:ended")
    t.check("ended: what it held then", "ended: what it held then" in page(b)[0], True)


def test_a_fragmented_heap(t):
    b = desktop(t)
    start(b, t, "holes", "Fragmented")
    # (The first read can come before the program has freed all it does.)
    for _ in range(100):
        lines = page(b)
        if re.search(r", 1,0\d\d frees", lines[1]):
            break
        b("wait:50")
    lines = page(b)
    m = re.match(r"Fragmented: ([\d.]+) [KM]B free (?:in .+ )?is in ([\d,]+) holes, the largest ([\d.]+) KB \((\d+)% of it elsewhere\)$", lines[2])
    # (glibc has them all in one arena; a Mac has a region for each megabyte.)
    t.check("said, first of all", bool(m) and int(m.group(2).replace(",", "")) >= 300 and int(m.group(4)) >= 80 or lines[2], True)
    t.check("and nothing grows", [l for l in lines if l.startswith("Keeps growing")], [])
    # (Less than is free: where a hole meets a block is neither's colour, and a
    # Mac has regions with other blocks, one row high each at the least.)
    h, red, free = holes(b)
    t.check("on the map: the holes the heap has", (0.6 * free <= h <= free + 5 or (h, free), free >= 25 or free, red), (True, True, 0))
    row = [l.split() for l in lines if "load_message" in l][0]
    t.check("its holder: 1000 blocks of the 2000 made", row[2:5], ["1000", "2000", "1000"])
    # Closer in, the rows are of fewer bytes; 0 shows all of it again.
    a = int(re.search(r"(\d+) bytes a row", b.one("heapdump:picture")).group(1))
    z = int(re.search(r"(\d+) bytes a row", b.one("key:+;key:+;heapwait:Fragmented;heapdump:picture")).group(1))
    back = int(re.search(r"(\d+) bytes a row", b.one("key:0;heapwait:Fragmented;heapdump:picture")).group(1))
    t.check("+ + and 0", (a // z, back), (4, a))
    t.check("a hole pressed on", bool(re.search(r"\u00b7 a hole of [\d.]+ [KM]?B$", b.one("heapdump:click:hole"))), True)
    t.check("c: by age", "just handed out" in b.one("key:c;heapwait:just handed out;heapdump"), True)
    t.write("w/stop", "")


def running():
    """The test's programs that run, and on a Mac where each is: said when one is not on the map."""
    if not shutil.which("ps"):
        return []
    got = [l for l in subprocess.run(["ps", "-axo", "pid,ppid,stat,args"], capture_output=True, text=True).stdout.splitlines() if "/w/leaky" in l]
    for l in got[:4] if shutil.which("sample") else []:
        # (To a file of the test's own: else sample writes one in /tmp, and every test then running fails for it.)
        with tempfile.TemporaryDirectory() as d:
            said = os.path.join(d, "said")
            subprocess.run(["sample", l.split()[0], "1", "-file", said], capture_output=True)
            if os.path.exists(said):
                with open(said, errors="replace") as f:
                    got += [s for s in f.read().splitlines() if re.match(r" *[+!:| ]*\d+ ", s)][:40]
    return got


def test_a_process_it_starts(t):
    b = desktop(t)
    start(b, t, "child", "process 1 of 2")
    t.check("the program first: nothing freed", "Fragmented" in "".join(page(b)), False)
    seen = running() if "process 1 of 2" not in page(b)[0] else []
    b("key:p;heapwait:process 2 of 2;heapwait:Fragmented")
    t.check("p: the one it started", page(b)[2].startswith("Fragmented") or seen or False, True)
    t.write("w/stop", "")


def test_what_cannot_be_mapped(t):
    b = desktop(t)
    t.write("w/stop", "")
    # One that is the shell's own, so nothing is loaded into it: it says so once it has ended.
    b("workdir:%s;command:Run the program with a live heap map\u2026;key:cmd+a;text:true;key:Return;heapwait:never seen" % t.path("w"))
    t.check("its heap was never seen", "never seen" in " ".join(page(b)), True)
    b("command:Show the board's heap as a map")
    t.check("no board", page(b), ["Board's heap", "No board is being debugged: F5 on a run configuration with a board starts a session, and its heap is read at each stop"])


def firmware(t, kind, *more):
    """The project (fw/): heap.c built, its board QEMU's; the file to open."""
    if kind == "freertos":
        tl = boards.tools(t)
        cc, gdb, machine, ld = [tl["cc"], "-mcpu=cortex-m3", "-mthumb"], tl["gdb"], "mps2-an385", "boards/cm.ld"
    else:
        cc = next((c for c in ("riscv64-elf-gcc", "riscv64-unknown-elf-gcc", "riscv-none-elf-gcc") if shutil.which(c)), None)
        if not cc:
            t.skip("no RISC-V GCC")
        if not shutil.which("qemu-system-riscv32"):
            t.skip("no qemu-system-riscv32 (QEMU)")
        gdb = faults.dap_gdb("riscv:rv32", "riscv64-elf-gdb", "riscv64-unknown-elf-gdb", "riscv-none-elf-gdb", "gdb-multiarch", "gdb")
        if not gdb:
            t.skip("no gdb built for RISC-V with Python (gdb -i dap needs it)")
        cc, machine, ld = [cc, "-march=rv32imac", "-mabi=ilp32", "-mcmodel=medany", "-DLIBC"], "sifive_e", "faults/sifive_e.ld"
    p = faults.setup(t)
    shutil.copy(os.path.join(t.here, "boards", "heap.c"), p)
    r = subprocess.run(cc + ["-g", "-O0", "-nostdlib", "-Wl,--no-warn-rwx-segments", *more, "-T", os.path.join(t.here, ld), "-o", "fw.elf", "heap.c", "-lgcc"], cwd=p)
    if r.returncode:
        raise drive.Failed("heap.c did not build")
    faults.board(t, machine, gdb)
    return p + "/heap.c"


def line_of(path, text):
    with open(path) as f:
        return next(i + 1 for i, l in enumerate(f) if text in l)


def at_stops(t, kind, allocator, sizes):
    """Read at each stop: broken up from the first, and after several rounds the leak seen."""
    file = firmware(t, kind)
    b = t.blit(file, size="1500x1000", cwd=t.path("fw"))
    try:
        b("workdir:%s;break:%d;key:F5;debugwait:stopped;key:F5;debugwait:stopped;command:Show the board's heap as a map;heapwait:%s" % (t.path("fw"), line_of(file, "++rounds"), allocator))
        first = page(b)
        t.check("what heap it is", first[0], "The board's heap \u00b7 %s \u00b7 at the last stop" % allocator)
        m = re.match(r"Fragmented: ([\d.]+) KB free is in (\d+) holes", first[2])
        t.check("broken up", bool(m) and int(m.group(2)) >= 40 or first[2], True)
        for _ in range(6):
            b("key:F5;debugwait:stopped;command:Show the board's heap as a map;heapwait:at the last stop")  # (F5 shows the source)
        lines = page(b)
        t.check("the leak, by its size", [bool(re.match(r"Keeps growing: blocks of %d B, \+\d+ B in 6 blocks" % sizes[1], l)) or l for l in lines if l.startswith("Keeps")], [True])
        t.check("who holds it all: the leak first", [r[-2] for r in holders(lines) if r[-1] == "B"][:2], [str(sizes[1]), str(sizes[0])])
        h, red, _ = holes(b)
        t.check("on the map: holes, and the leak in red", (h > 25 or h, red >= 5 or red), (True, True))
        t.check("a block: its address and size", bool(re.match(r"0x[0-9a-f]{8} \u00b7 %d B \u00b7 held for .* \u00b7 blocks of %d B$" % (sizes[1], sizes[1]), b.one("heapdump:click:blocks of %d B" % sizes[1]))), True)
        # The session ended: as it was at the last stop.
        b("key:shift+F5;debugwait:idle;command:Show the board's heap as a map;heapwait:at the last stop")
        t.check("kept after the session", page(b)[2], lines[2])
    finally:
        b.close()
        faults.end_left(t)


def test_freertos_heap_4(t):
    at_stops(t, "freertos", "FreeRTOS", (112, 128))


def test_picolibc(t):
    at_stops(t, "picolibc", "picolibc", (104, 128))


def live(t, kind, allocator):
    """Read as it runs, never stopped: the leak seen all the same."""
    file = firmware(t, kind, "-DLIVE")
    b = t.blit(file, size="1500x1000", cwd=t.path("fw"))
    try:
        b("workdir:%s;key:F5;debugwait:stopped;key:F5;debugwait:answers;command:Show the board's heap as a map;heapwait:Keeps growing" % t.path("fw"))
        lines = page(b)
        t.check("live", lines[0].startswith("The board's heap \u00b7 %s \u00b7 live, through " % allocator) or lines[0], True)
        t.check("the leak", [bool(re.match(r"Keeps growing: blocks of 128 B, ", l)) or l for l in lines if l.startswith("Keeps")], [True])
        t.check("broken up", any(l.startswith("Fragmented") for l in lines), True)
        b("key:shift+F5;debugwait:idle")
    finally:
        b.close()
        faults.end_left(t)


def test_freertos_live(t):
    live(t, "freertos", "FreeRTOS")


def test_picolibc_live(t):
    live(t, "picolibc", "picolibc")
