"""Every call a program made on the CPU, in the Trace tab
(src/editor/tracecpu.hpp): a uftrace recording (tests/trace/uftrace, a real
one; and ones written here as uftrace writes them) and a Fuchsia trace,
written here as magic-trace's writer writes one. The readers by themselves
(tests/tracecpu_test.cpp), then both opened in blit: the tree of calls, a
function's source, a range as a profile.
"""

import gzip
import os
import re
import shutil
import struct
import subprocess
import sys

import drive

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"


def reader(t, *args):
    b = os.path.join(os.path.dirname(t.binary), "blit_tracecpu_test")
    return subprocess.run([b, *map(str, args)], capture_output=True, text=True, timeout=60).stdout.splitlines()


def real(t, to="proj/uftrace.data"):
    """The recording, in a folder of the test's, its program's source beside it (as it is in /work)."""
    shutil.copytree(os.path.join(t.here, "trace", "uftrace"), t.path(to))
    shutil.move(t.path(to + "/shop.c"), t.path("proj/shop.c"))
    return t.path(to)


# ---------------------------------------------------------------- uftrace, written

ENTRY, EXIT, LOST, EVENT = 0, 1, 2, 3


def rec(kind, time, depth=0, addr=0, more=b""):
    """One record of a TID.dat: its time, then type:2 more:1 magic:3 depth:10 addr:48; its arguments, padded to 8."""
    word = kind | (4 if more else 0) | 5 << 3 | depth << 6 | (addr & (1 << 48) - 1) << 16
    return struct.pack("<QQ", time, word) + more + b"\0" * (-len(more) % 8)


def uftrace(folder, program, threads, syms, base=0x10000, build="", dbg="", info=(), tasks=(), sess=()):
    """A recording: `threads` {tid: records}, `syms` [(address, name)] of `program`, loaded at `base`."""
    os.makedirs(folder)
    name = os.path.basename(program)

    def put(f, data):
        with open(os.path.join(folder, f), "wb") as o:
            o.write(data if isinstance(data, bytes) else data.encode())

    lines = ["exename:" + program, "cmdline:uftrace record " + program, *info]
    put("info", b"Ftrace!\0" + struct.pack("<IHBBQQQ", 4, 40, 1, 2, 1 << 5, 0xfff, 0) + ("\n".join(lines) + "\n").encode())
    first = min(threads)
    put("task.txt", "".join(l + "\n" for l in [
        'SESS timestamp=1.000000000 pid=%d sid=00000000000000a1 exename="%s"' % (first, program),
        *["TASK timestamp=1.000000001 tid=%d pid=%d" % (tid, first) for tid in threads if tid not in dict(tasks)], *[l for _, l in tasks], *sess]))
    put("sid-00000000000000a1.map", "%x-%x r-xp 00000000 00:00 0                          %s%s\n" % (base, base + 0x100000, program, " build-id:" + build if build else ""))
    put(name + ".sym", "# symbols: %d\n# path name: %s\n# build-id: %s\n" % (len(syms), program, build) + "".join("%016x %08x T %s\n" % (a, 0x10, n) for a, n in syms))
    if dbg:
        put(name + ".dbg", "# path name: %s\n# build-id: %s\n%s" % (program, build, dbg))
    for tid, records in threads.items():
        put("%d.dat" % tid, b"".join(records))
    return folder


def test_a_real_recording(t):
    """uftrace 0.19's own, of tests/trace/uftrace/shop.c: against what `uftrace replay` says of it."""
    f = real(t)
    got = reader(t, "calls", f)
    t.check("what it is", got[0], "uftrace | /work/shop | 28 calls, 0 skipped | ")
    t.check("its threads", [l for l in got if l.startswith("track")], ["track shop 24620 / Main thread 24620", "track shop 24620 / Thread 24622"])
    src = " @" + t.path("proj/shop.c")
    t.check("an order's calls: how long, its arguments and what it gave, its line", [l.replace(src, " @") for l in got[4:12]], [
        "  main 3681+7217148 [shop] @:22 {= 0}",
        '    order 3821+188271 [shop] @:12 {("apple", 3) = 16}',
        '      price_of 187690+1195 [shop] @:6 {("apple", 3) = 15}',
        '        strlen 187979+225 [shop] {("apple") = 5}',
        "      with_tax 189116+117 [shop] @:8 {(15) = 16}",
        "      depth 189421+2559 [shop] @:10 {(2) = 0}",
        "        depth 189511+2369 [shop] @:10 {(1) = 0}",
        "          depth 189578+2082 [shop] @:10 {(0) = 0}"])
    t.check("a wait inside a call: when it was not running", [l.strip() for l in got if "not running" in l], ["not running (switched out) 277571+6920513"])


def test_uftrace_threads_forks_losses(t):
    main, work, leaf = 0x10100, 0x10200, 0x10300
    syms = [(0x100, "main"), (0x200, "_Z4workd"), (0x300, "leaf")]
    T0 = 2_000_000_000
    strings = struct.pack("<H", 5) + b"a\nb\xff\xe9" + b"\0"
    f = uftrace(t.path("rec"), "/away/prog", {
        10: [rec(ENTRY, T0, 0, main), rec(ENTRY, T0 + 100, 1, work, struct.pack("<d", 2.5)), rec(ENTRY, T0 + 150, 2, leaf, strings), rec(EXIT, T0 + 180, 2, leaf),
             rec(EXIT, T0 + 300, 1, work, struct.pack("<i", -7)), rec(LOST, T0 + 310, 0, 42), rec(EVENT, T0 + 320, 1, 100001),
             rec(ENTRY, T0 + 400, 1, 0x99999999), rec(EXIT, T0 + 450, 1, 0x99999999), rec(ENTRY, T0 + 500, 1, work, struct.pack("<d", 0.5))],
        11: [rec(ENTRY, T0 + 200, 0, leaf, struct.pack("<H", 4) + b"\xff\xff\xff\xff"), rec(EXIT, T0 + 260, 0, leaf)],
        12: [rec(EXIT, T0 + 220, 1, work), rec(EXIT, T0 + 280, 0, main), rec(ENTRY, T0 + 290, 0, leaf, struct.pack("<H", 0)), rec(EXIT, T0 + 291, 0, leaf)],
    }, syms, info=["argspec:lines=4", "argspec:^work$@fparg1/64;leaf@arg1/s", "retspec:work@retval/i32"], tasks=[(12, "FORK timestamp=2.000000190 pid=12 ppid=10")])
    got = reader(t, "calls", f)
    t.check("all that was there", got[0].split(" | ")[:3], ["uftrace", "/away/prog", "10 calls, 0 skipped"])
    t.check("the records lost are said", "42" in got[0].split(" | ")[3] or got[0], True)
    want = {"  main 0+310 [prog] {records were lost while it ran}": "a call some records were lost in",
            "  (called while records were lost) 400+101 ": "what is inside of what after that, by its depth",
            "    work(double) 500+1 [prog] {(0.5) · did not return in the recording}": "a call the recording ended in",
            "    work(double) 100+200 [prog] {(2.5) = -7}": "a number with a point, a number less than none given back",
            '      leaf 150+30 [prog] {("a\\nb..")}': "a string that is no text",
            "  leaf 200+60 [prog] {(NULL)}": "a string that is none"}
    for line, what in want.items():
        t.check(what, any(l.startswith(line) for l in got) or got, True)
    t.check("an address no program has a name for", any(re.match(r"    0x99999999 400\+50", l) for l in got) or got, True)
    t.check("a forked process, a group of its own", "track prog 12 / Main thread 12" in got or got, True)
    t.check("calls that began before the recording of it did, named as they return", [l.split(" [")[0] for l in got[got.index("track prog 12 / Main thread 12") + 1:][:3]], ["  main 220+60", "    work(double) 220+0", "  leaf 290+1"])
    with open(f + "/10.dat", "r+b") as cut:
        cut.truncate(os.path.getsize(f + "/10.dat") - 9)
    t.check("cut short: what is whole is read", reader(t, "calls", f)[0].split(" | ")[2], "9 calls, 0 skipped")
    with open(f + "/info", "r+b") as bad:
        bad.write(b"nonsense")
    t.check("not a recording: said", reader(t, "calls", f), ["cannot read it: no such trace"])


def test_lines_from_the_program(t):
    """A recording without --srcline: its functions' lines from the
    program's own debug information, wherever it is loaded, and by name if
    it was built again since."""
    if not sys.platform.startswith("linux") or not shutil.which("cc") or not shutil.which("nm"):
        return print("skipped: a Linux program, cc and nm")
    src = t.write("work/app.c", "int near(int a) { return a + 1; }\n\nint far_away(int a) {\n    return near(a) * 2;\n}\n\nint main(void) {\n    return far_away(1);\n}\n")
    for how in ("-pie -fPIE", "-no-pie"):
        prog = t.path("work/app" + how[:4])
        subprocess.run(["cc", "-g", "-O0", "-Wl,--build-id", *how.split(), "-o", prog, src], check=True)
        syms = {n: int(a, 16) for a, _, n in (l.split() for l in subprocess.run(["nm", "--defined-only", prog], capture_output=True, text=True).stdout.splitlines())}
        low = 0
        for l in subprocess.run(["readelf", "-lW", prog], capture_output=True, text=True).stdout.splitlines():
            if l.split()[:1] == ["LOAD"]:
                low = int(l.split()[2], 16)
                break
        build = re.search(r"Build ID: (\w+)", subprocess.run(["readelf", "-n", prog], capture_output=True, text=True).stdout).group(1)
        names = [(syms[n] - low, n) for n in ("near", "far_away", "main")]
        at = {n: 0x7000000 + a for a, n in names}
        calls = [rec(ENTRY, 10, 0, at["main"]), rec(ENTRY, 20, 1, at["far_away"]), rec(ENTRY, 30, 2, at["near"]), rec(EXIT, 40, 2, at["near"]), rec(EXIT, 50, 1, at["far_away"]), rec(EXIT, 60, 0, at["main"])]
        folder = uftrace(t.path("rec" + how[:4]), prog, {5: calls}, names, base=0x7000000, build=build)
        want = ["  main 0+50 [%s] @%s:7" % (os.path.basename(prog), src), "    far_away 10+30 [%s] @%s:3" % (os.path.basename(prog), src), "      near 20+10 [%s] @%s:1" % (os.path.basename(prog), src)]
        t.check(how + ": each function's line", reader(t, "calls", folder)[2:], want)
        t.write("work/app.c", "/* a line more */\n" + open(src).read())
        subprocess.run(["cc", "-g", "-O0", "-Wl,--build-id", *how.split(), "-o", prog, src], check=True)
        t.check(how + ": built again since: by their names", [l.rsplit(":", 1)[1] for l in reader(t, "calls", folder)[2:]], ["8", "4", "2"])
        t.write("work/app.c", open(src).read().split("\n", 1)[1])


# ---------------------------------------------------------------- Fuchsia's, written as magic-trace writes it

class Fxt:
    """Tracing.Writer's records (github.com/janestreet/tracing, zero_writer.ml), as magic-trace makes them."""

    def __init__(self, provider=b"jane_tracing", ticks=1_000_000_000):
        self.out = bytearray(struct.pack("<Q", 0x0016547846040010))
        self.strings, self.threads = {}, {}
        if provider:
            self.words(0 | (1 + (len(provider) + 7) // 8) << 4 | 1 << 16 | 1 << 20 | len(provider) << 52, provider)
        self.words(1 | 2 << 4, ticks)

    def words(self, *w):
        for x in w:
            if isinstance(x, bytes):
                self.out += x + b"\0" * (-len(x) % 8)
            else:
                self.out += struct.pack("<Q", x & (1 << 64) - 1)

    def string(self, s):
        if s not in self.strings:
            b = s.encode()
            n = self.strings[s] = len(self.strings) + 1
            self.words(2 | (1 + (len(b) + 7) // 8) << 4 | n << 16 | len(b) << 32, b)
        return self.strings[s]

    def process(self, pid, name):
        self.words(7 | 2 << 4 | 1 << 16 | self.string(name) << 24, pid)

    def thread(self, pid, tid, name):
        ref, key = self.string(name), self.string("process")
        self.words(7 | 4 << 4 | 2 << 16 | ref << 24 | 1 << 40, tid, 8 | 2 << 4 | key << 16, pid)
        self.threads[pid, tid] = len(self.threads) + 1
        self.words(3 | 3 << 4 | self.threads[pid, tid] << 16, pid, tid)

    def event(self, kind, who, time, name, args=(), *more):
        packed = []
        for key, v in args:
            k = self.string(key)
            if isinstance(v, str):
                packed.append((6 | 1 << 4 | k << 16 | self.string(v) << 32,))
            elif isinstance(v, float):
                packed.append((5 | 2 << 4 | k << 16, struct.pack("<d", v)))
            elif key in ("address", "addr"):
                packed.append((7 | 2 << 4 | k << 16, v))
            else:
                packed.append((3 | 2 << 4 | k << 16, v))
        size = 2 + sum(map(len, packed)) + len(more)
        ref = self.string(name)
        self.words(4 | size << 4 | kind << 16 | len(args) << 20 | self.threads[who] << 24 | ref << 48, time)
        for p in packed:
            self.words(*p)
        self.words(*more)

    def begin(self, who, time, name, args=()):
        self.event(2, who, time, name, args)

    def end(self, who, time, name):
        self.event(3, who, time, name)


def magic(at, symbol, line=0, file="", more=()):
    return [("address", at), *([("line", line), ("col", 5)] if line else []), ("symbol", symbol), *([("file", file)] if file else []), *more]


def magic_trace(t, name="trace.fxt"):
    f = Fxt()
    f.process(1, "/work/shop --fast [pid=900] [tid=900]")
    f.thread(1, 1, "main")
    f.process(2, "/work/shop --fast [pid=900] [tid=901]")
    f.thread(2, 2, "main")
    a, b = (1, 1), (2, 2)
    f.begin(a, 1000, "main", magic(0x401391, "main", 22, "shop.c", [("inferred_start_time", "true")]))
    f.begin(a, 1100, "order", magic(0x401317, "order", 12, "shop.c"))
    f.begin(b, 1150, "night_shift", magic(0x401362, "night_shift", 17, "shop.c"))
    f.begin(a, 1200, "price_of", magic(0x401289, "price_of", 6, "shop.c"))
    f.begin(a, 1210, "strlen", magic(0x7f0010, "strlen"))
    f.end(a, 1260, "strlen")
    f.end(a, 1300, "price_of")
    f.end(b, 1350, "night_shift")
    f.end(a, 1500, "order")
    f.begin(a, 1600, "order", magic(0x401317, "order", 12, "shop.c"))
    f.end(a, 1900, "order")
    f.end(a, 2000, "main")
    with open(t.path(name), "wb") as o:
        o.write(f.out)
    return t.path(name)


MAGIC = ["  main 0+1000 @%s:22 {address 0x401391 · when it began is not known: shown as early as it could be}", "    order 100+400 @%s:12 {address 0x401317}", "      price_of 200+100 @%s:6 {address 0x401289}",
         "        strlen 210+50 {address 0x7f0010}", "    order 600+300 @%s:12 {address 0x401317}"]


def test_a_magic_trace(t):
    p = magic_trace(t)
    got = reader(t, "calls", p)
    t.check("what it is", got[0].split(" | ")[:3], ["magic-trace", "/work/shop", "6 calls, 0 skipped"])
    t.check("its two threads in one process, by the names it gives them", [l for l in got if l.startswith("track")], ["track shop 900 / Main thread 900", "track shop 900 / Thread 901"])
    t.check("its calls, as they nest, with their lines", got[2:7], [l % "shop.c" if "%s" in l else l for l in MAGIC])
    t.write("shop.c", "\n")
    t.check("a file named from the folder it was built in, found beside the trace", got != reader(t, "calls", p) and reader(t, "calls", p)[2].split("@")[1].split(":")[0], t.path("shop.c"))
    plain = open(p, "rb").read()
    with gzip.open(t.path("trace2.fxt.gz"), "wb") as z:
        z.write(plain)
    t.check("gzipped, as magic-trace writes it unless told", reader(t, "calls", t.path("trace2.fxt.gz"))[2:], reader(t, "calls", p)[2:])
    # (zstd's frame, by hand: its magic, a head of one segment with the size in 4 bytes, one raw block, the last.)
    with open(t.path("trace3.fxt.zst"), "wb") as z:
        z.write(b"\x28\xb5\x2f\xfd\xa0" + struct.pack("<I", len(plain)) + struct.pack("<I", 1 | len(plain) << 3)[:3] + plain)
    t.check("and by zstd", reader(t, "calls", t.path("trace3.fxt.zst"))[2:], reader(t, "calls", p)[2:])
    with open(t.path("cut.fxt"), "wb") as z:
        z.write(plain[:-20])
    got = reader(t, "calls", t.path("cut.fxt"))
    t.check("cut short: the calls it has, those still open to its end", len([l for l in got[1:] if l.startswith("  ")]), 6)
    with open(t.path("not.fxt"), "wb") as z:
        z.write(b"something else entirely")
    t.check("not one: said", reader(t, "calls", t.path("not.fxt")), ["cannot read it: not a Fuchsia trace"])


def test_other_fuchsia_records(t):
    """What another program's Fuchsia trace has: spans whole, async ones,
    flows between threads, counters, instants, its own ticks."""
    f = Fxt(provider=b"", ticks=1_000_000)
    f.process(5, "server")
    f.thread(5, 6, "io")
    f.thread(5, 7, "worker")
    io, worker = (5, 6), (5, 7)
    f.event(4, io, 100, "read", [("bytes", 512), ("rate", 1.5)], 300)
    f.event(8, io, 150, "job", (), 77)
    f.event(4, worker, 400, "handle", (), 700)
    f.event(10, worker, 410, "job", (), 77)
    f.event(0, io, 500, "tick")
    f.event(1, io, 200, "queue", [("waiting", 3)], 0)
    f.event(1, io, 600, "queue", [("waiting", 1)], 0)
    f.event(5, io, 120, "request", (), 9)
    f.event(7, io, 720, "request", (), 9)
    with open(t.path("other.ftf"), "wb") as o:
        o.write(f.out)
    got = reader(t, "calls", t.path("other.ftf"))
    t.check("what it is", got[0].split(" | ")[0], "Fuchsia trace")
    for what, line in (("a span, its ticks as time, its fields", "  read 0+200000 {bytes 512 · rate 1.5} ~1"), ("the one it led to, on another thread", "  handle 300000+300000 ~1"), ("one that ends on any thread", "  request 20000+600000"),
                       ("an instant", "  * tick 400000"), ("a counter", "  = 3 100000"), ("and its next", "  = 1 500000")):
        t.check(what, line in got or got, True)


def test_a_range_as_a_profile(t):
    """Each path's own time in a range, against a sum made here call by call."""
    for p in (real(t), magic_trace(t)):
        lines = reader(t, "calls", p)
        end, calls, track = 0, [], ""
        for l in lines[1:]:
            if l.startswith("track "):
                track, stack = l.split(" / ")[-1], []
                continue
            m = re.match(r"( +)(.*?) (\d+)\+(\d+)( |$)", l)
            depth, name, t0, t1 = len(m[1]) // 2 - 1, m[2], int(m[3]), int(m[3]) + int(m[4])
            stack = stack[:depth] + [name]
            calls.append((track, tuple(stack), t0, t1))
            end = max(end, t1)
        for a, b in ((0, 1), (0.02, 0.5), (0.1, 0.11)):
            lo, hi = int(a * end), int(b * end)
            own = {}
            for tr, path, t0, t1 in calls:
                took = max(0, min(t1, hi) - max(t0, lo))
                own[tr, path] = own.get((tr, path), 0) + took
                if len(path) > 1:
                    own[tr, path[:-1]] -= took
            want = sorted(";".join((tr, *path)) + " %d" % n for (tr, path), n in own.items() if n > 0)
            t.check("%s, %g to %g" % (os.path.basename(p), a, b), reader(t, "profile", p, a, b)[1:], want)


# ---------------------------------------------------------------- in blit

def opened(t, what, after=""):
    return t.once("workdir:%s;frame;command:Open a trace…;key:ctrl+U;text:%s;key:Return;tracewait;frame;%s" % (t.path("proj"), what, after), size="1400x900")


def test_uftrace_in_blit(t):
    os.makedirs(t.path("proj"))
    f = real(t)
    t.init(INIT)
    got = opened(t, f, "tracedump")
    t.check("the tab named for the recording", got[0], "Trace: uftrace.data")
    t.check("the heading", got[1].strip().split("   ")[0], "shop on shopbox  uftrace · 7.22 ms · 28 spans")
    got = opened(t, f, "key:/;text:price;key:Return;key:n;frame;tracedump:status")
    t.check("a function found, the next of it", got[-1].startswith('price_of · ') or got[-1], True)
    got = opened(t, f, "key:/;text:price;key:Return;key:Return;frame;docdump:0")
    t.check("Enter: its source, the recording's /work/shop.c the folder's own", got[-1], "> |static int price_of(const char *item, int count) { return (int)strlen(item) * count; }")
    got = opened(t, f, "key:/;text:strlen;key:Return;key:Return;settle;frame;toastdump")
    t.check("a function with none: why", "No source recorded for strlen" in " ".join(got) and "--srcline" in " ".join(got) or got[-3:], True)
    got = opened(t, f, "key:v;key:shift+L;key:Return;settle;frame;profdump")
    t.check("a range as a profile", " ".join(got[-1:]).startswith("1 profiles; shop (trace) by uftrace") or got[-1], True)
    got = t.once("tracewait;frame;tracedump", f, size="1400x900")
    t.check("the folder on the command line", got[0], "Trace: uftrace.data")
    got = opened(t, f + "/task.txt", "tracedump")
    t.check("a file in it: the recording", got[2].strip(), "0 ns – 7.22 ms (7.37 ms shown)")
    show = "workdir:%s;command:Show or hide the side panel;panel;frame;" % t.path("proj")
    out = t.once(show + "layoutdump;treedump", size="1000x600")
    row = re.search(r" uftrace\.data/?@([0-9]+)", " ".join(l for l in out if l.startswith("tree:")))
    t.check("the folder in the tree", bool(row) or out[-3:], True)
    got = t.once(show + "rclick:%d,%s;contextpick:Open its trace;tracewait;frame;tracedump" % (drive.Layout(out).panel[0] + 60, row[1]), size="1000x600")
    t.check("the folder's menu in the tree", any("Trace: uftrace.data" in l for l in got) or got[-5:], True)


def test_magic_trace_in_blit(t):
    os.makedirs(t.path("proj/src"))
    p = magic_trace(t, "proj/trace.fxt")
    with open(p, "rb") as plain, gzip.open(p + ".gz", "wb") as z:
        z.write(plain.read())
    os.remove(p)
    shutil.copy(os.path.join(t.here, "trace", "uftrace", "shop.c"), t.path("proj/shop.c"))
    t.init(INIT)
    got = t.once("tracewait;frame;tracedump", p + ".gz", size="1400x900")
    t.check("the file on the command line", got[0], "Trace: trace.fxt.gz")
    t.check("the heading", got[1].strip().split("   ")[0], "shop  magic-trace · 1.00 µs · 6 spans")
    t.check("its two threads under their one process", [l.strip().split("  ")[0].strip()[:8] for l in got if "\u25be" in l or "hread 90" in l], ["\u25be shop 9", "Main thr", "Thread 9"])
    got = opened(t, p + ".gz", "key:/;text:night;key:Return;key:Return;frame;docdump:0")
    t.check("Enter: its source", got[-1], "> |void *night_shift(void *arg) {")


def test_tasks_that_overlap(t):
    # A queue's tasks that overlap, not nested: each keeps all of its own time
    # but what another covers of it, not less the whole of that other.
    b = os.path.join(os.path.dirname(t.binary), "blit_tracecpu_test")
    out = subprocess.run([b, "overlap", "0"], stdout=subprocess.PIPE, text=True, check=True).stdout
    t.check("each task's own time", sorted(l.strip() for l in out.splitlines()[1:]), ["queue;a 5", "queue;a;b;c 2", "queue;b 13"])
