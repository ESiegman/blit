"""What holds a file's code back, marked at its lines (src/app/appspeed.cpp):
the loops the compiler left a tail of or did not vectorize, and the fields
that threads share a cache line on. By GCC and by Clang, for lines of 64 and
of 128 bytes. The compilers are stand-ins that note how they were called and
answer as the real ones did (tests/speed, by its make.sh: GCC 16, Clang 22).
"""

import gzip
import json
import os
import re
import shutil

LOOPS = "command:Explain the file's loops (on or off)"
SHARING = "command:Mark the fields threads share a cache line on (on or off)"
INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"
SAYS = {"gcc": "gcc-16 (GCC) 16.2.0\nCopyright (C) 2026 Free Software Foundation, Inc.", "clang": "clang version 22.1.8\nTarget: x86_64-pc-linux-gnu"}

# (A report goes where its options say; an object where -o does.)
CC = """#!/bin/sh
case "$*" in *--version*) cat "@KEPT@/version"; exit;; esac
echo "$*" >> "@KEPT@/log"
grep -q BROKEN *.c *.cpp && { echo "loops.c:4:2: error: BROKEN" >&2; exit 1; }
for a; do
  case $a in
    -fopt-info-*=*) said=${a#*=};;
    -foptimization-record-file=*) said=${a#*=};;
  esac
  [ "$last" = -o ] && out=$a
  last=$a
done
case "$out" in *.o) cat "@KEPT@/object" > "$out"; exit;; esac
cat "@KEPT@/said" > "$said"
cat "@KEPT@/ir" > "$out"
"""


def setup(t, by, optimise="-O2"):
    """A project of loops.c and share.cpp, built by a stand-in for `by`: its folder."""
    kept = os.path.join(t.here, "speed")
    d = t.path("fast")
    for name in ("loops.c", "share.cpp", "threads.hpp"):
        with open(os.path.join(kept, name)) as f:
            t.write("fast/" + name, f.read())
    with gzip.open(os.path.join(kept, by + "-x86.txt.gz"), "rt") as f:
        said, _, ir = f.read().partition("@@ blit: the IR\n")
    t.write("kept/said", said)
    t.write("kept/ir", ir)
    t.write("kept/version", SAYS[by] + "\n")
    shutil.copy(os.path.join(kept, "share-%s.o" % by), t.path("kept/object"))
    cc = t.write("bin/cc-here", CC.replace("@KEPT@", t.path("kept")), 0o755)
    command = lambda name: {"directory": d, "file": name, "arguments": [cc] + ([optimise] if optimise else []) + ["-c", name, "-o", name + ".o"]}
    t.write("fast/build/compile_commands.json", json.dumps([command("loops.c"), command("share.cpp")]))
    return d


def blit(t, d, name, extra=""):
    return t.blit(d + "/" + name, cwd=d, env={"BLIT_INIT": t.write("plain.lua", INIT + extra), "SHELL": "/bin/sh"})


def marks(b, script=""):
    return [l for l in b((script + ";" if script else "") + "frame;speed;frame") if not l.startswith("blit: ")]


def called(t):
    with open(t.path("kept/log")) as f:
        return f.read().splitlines()


KNOWN = {
    "gcc": ["loops:", "3 * 8 at a time, then 4, up to 3 left one by one, 2 unaligned accesses", "7 * 8 at a time, 2 unaligned accesses", "12   8 at a time",
            "16 * 8 at a time, then 4, the last one alone", "21 * not vectorized: unsupported use in stmt", "26 * 8 at a time, up to 7 left one by one", "31 * not vectorized"],
    "clang": ["loops:", "3 * 8 at a time, then 4, up to 3 left one by one, 2 unaligned accesses", "7 * 8 at a time, 2 unaligned accesses", "12   8 at a time",
              "16 * 8 at a time, then 4, the last one alone", "21 * not vectorized: value that could not be identified as reduction is used outside the loop",
              "26 * not vectorized: auto-vectorization of loops with potentially faulting load is not supported", "31 * not vectorized: call instruction cannot be vectorized"],
}


def test_loops_by_gcc(t):
    loops(t, "gcc", "GCC")


def test_loops_by_clang(t):
    loops(t, "clang", "Clang")


def loops(t, by, name):
    d = setup(t, by)
    b = blit(t, d, "loops.c")
    t.check("each loop, the known tail among them", marks(b, LOOPS), KNOWN[by])
    t.check("said", b.last("toastdump"), "7 loops, %s with a tail, 2 with unaligned accesses (%s)" % ("2 not vectorized, 3" if by == "gcc" else "3 not vectorized, 2", name))
    asked = called(t)[-1].split()
    t.check("its own command, its object left out", ["-O2" in asked, "-O3" in asked, "loops.c.o" in asked, asked.count("-o")], [True, False, False, 1])
    # A line typed above: what is under it is not known until the file is saved, then it is made again.
    t.check("typed in: gone from there on", marks(b, "vim:10GO// new<Esc>"), KNOWN[by][:3])
    had = len(called(t))
    marks(b, "save;frame")
    t.check("saved: asked again", len(called(t)) - had, 1)
    t.check("off", marks(b, LOOPS), ["speed: no marks"])


def problems(b):
    """The Problems tab: each set's name and count, each file, each problem; the one gone to marked ">"."""
    return [l.strip() for l in b.last("frame;problemsdump").split(" | ")[1:]]


def test_loops_in_problems(t):
    # Each loop that is marked is in Problems, and F8 goes from one to the next.
    d = setup(t, "clang")
    b = blit(t, d, "loops.c", "blit.opt.editor.modal = true\n")
    marks(b, LOOPS)
    listed = problems(b)
    slow = [m for m in KNOWN["clang"][1:] if " * " in m]
    t.check("one for each loop that is marked", (listed[0].strip(">"), [re.sub(r"^>?W (\d+)(:\d+)? Loop: ", r"\1 * ", l) for l in listed if " Loop: " in l]), ("Slow loops %d" % len(slow), slow))
    lines = [int(m.split()[0]) for m in slow]
    step = lambda: int(b.last("key:F8;frame;lua:print((blit.cursor()))").removeprefix("blit: "))
    t.check("F8 walks them, and round", [step() for _ in range(len(slow) + 1)], lines + lines[:1])
    # Compiled again with the same loops in it: F8 goes on from where it was.
    b("vim:Go// more<Esc>;save;settle;frame")
    t.check("saved: on from there", step(), lines[1])
    b(LOOPS + ";frame")
    t.check("off: gone from there", [l for l in problems(b) if "Loop" in l or "loops" in l], [])
    b(LOOPS + ";settle;frame;speed;frame")
    t.check("on again", len([l for l in problems(b) if " Loop: " in l]), len(slow))
    b("open:%s/share.cpp;frame;open:%s/loops.c;frame;command:Close the tab;frame;frame" % (d, d))
    t.check("its tab closed: gone too", [l for l in problems(b) if "Loop" in l or "loops" in l], [])


def test_a_build_that_does_not_optimise(t):
    d = setup(t, "gcc", "-O0")
    b = blit(t, d, "loops.c")
    marks(b, LOOPS)
    t.check("said", b.last("toastdump"), "7 loops, 2 not vectorized, 3 with a tail, 2 with unaligned accesses (GCC, with -O3: its build does not optimise)")
    t.check("asked with it", "-O3" in called(t)[-1].split(), True)


SHARED = ["sharing:", "9 * shares a %d-byte line with tail and slots, which push() writes", "10 * shares a %d-byte line with head, which pop() writes", "11 * shares a %d-byte line with head, which pop() writes",
          "38 * its elements share %d-byte lines, and each thread that runs count() writes its own", "42 * the next Slot in its array is on the same %d-byte line, and each thread that runs work() writes its own"]
APART = ["32 * shares a 128-byte line with tail, which put_all() writes", "33 * shares a 128-byte line with head, which take_all() writes"]


def shared(line):
    out = [s % line if "%" in s else s for s in SHARED]
    return out if line == 64 else out[:4] + APART + out[4:]


def test_fields_on_a_line_by_gcc(t):
    fields(t, "gcc")


def test_fields_on_a_line_by_clang(t):
    fields(t, "clang")


def fields(t, by):
    d = setup(t, by)
    for line in (64, 128):
        b = blit(t, d, "share.cpp", "blit.opt.perf.cache_line = %d\n" % line)
        t.check("lines of %d" % line, marks(b, SHARING), shared(line))
        t.check("said", b.last("toastdump"), "%d fields share a %d-byte cache line between threads: alignas(%d) parts them" % (len(shared(line)) - 1, line, line))
        b.close()
    asked = called(t)[-1].split()
    t.check("every type asked for", ["-g" in asked, "-fno-eliminate-unused-debug-types" in asked, "-fstandalone-debug" in asked], [True, True, by == "clang"])
    t.check("its object is not left", os.listdir(t.path("cache/speed")), [])


def test_what_fails_is_said(t):
    d = setup(t, "gcc")
    b = blit(t, d, "loops.c")
    t.check("a file that does not compile", [marks(b, "vim:ggOBROKEN<Esc>;save;" + LOOPS), b.last("toastdump")], [["speed: no marks"], "The loops are not known: BROKEN"])
    t.write("kept/version", "Tiny C Compiler 0.9.27\n")
    b = blit(t, d, "loops.c")
    t.check("another compiler: named, and which are read", [marks(b, LOOPS), b.last("toastdump")],
            [["speed: no marks"], "The loops are not known: cc-here does not report on its loops as a compiler blit reads does (GCC, Clang)"])
    os.remove(t.path("bin/cc-here"))
    b = blit(t, d, "share.cpp")
    t.check("a compiler that is not there: named", [marks(b, SHARING), b.last("toastdump")],
            [["speed: no marks"], "What lies on a cache line is not known: %s does not run: the file's own compiler is what is asked" % t.path("bin/cc-here")])
    b = t.blit(t.write("notes.txt", "for\n"), env={"BLIT_INIT": t.write("plain.lua", INIT)})
    t.check("not C or C++", [marks(b, LOOPS), b.last("toastdump")], [["speed: no marks"], "Loops are explained in a C or C++ file saved on this machine: open one"])


def test_gccs_own_record(t):
    # -fsave-optimization-record of a GCC build, read by the command Clang's are read by.
    d = setup(t, "gcc")
    shutil.copy(os.path.join(t.here, "speed", "loops.c.opt-record.json.gz"), d + "/build/loops.c.opt-record.json.gz")
    b = blit(t, d, "loops.c")
    out = b("remarksread:%s/build;buildwait;settle;tablewait;frame;buildproblemsdump" % d)
    t.check("what it did not do, as problems", [x.replace(t.dir, "~") for x in out[-1].split(" | ") if "/loops.c:21:" in x], ["W ~/fast/loops.c:21:23 [vect] couldn't vectorize loop (in chain)"])
    t.check("each loop at its line", marks(b, "open:%s/loops.c" % d), KNOWN["gcc"])
    # Changed since that build: its lines are others.
    b.close()
    os.utime(d + "/loops.c", (4e9, 4e9))
    b = blit(t, d, "loops.c")
    t.check("a source newer than its record", marks(b, "remarksread:%s/build;buildwait;settle;tablewait;open:%s/loops.c" % (d, d)), ["speed: no marks"])
