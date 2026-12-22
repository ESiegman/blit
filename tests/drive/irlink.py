"""The source, its IR and its assembly side by side (src/app/appasm.cpp,
panes_open): a line chosen in one lights its lines in the others, every copy
of a function inlined and of a loop unrolled, for Clang and GCC, each for
RISC-V and another target, at -O0 and -O2. The compilers are stand-ins that
note how they were called and print what the real ones made of
tests/ir/link/dot.cpp (its make.sh).
"""

import json
import os
import re
import shutil

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"
COMMAND = "command:Show the source, its IR and its assembly side by side;irdump"

CLANG = """#!/bin/sh
case "$*" in
  *--version*) echo "clang version 23.1.8"; echo "Target: x86_64-pc-linux-gnu"; exit;;
esac
echo "${0##*/} $*" >> "@LOG@"
o=O0; t=x86_64; kind=s
case "$*" in *-O2*) o=O2;; esac
case "$*" in *--target=riscv64*) t=riscv64;; esac
case "$*" in *-emit-llvm*) kind=ll;; esac
sed "s|/src|@DIR@|g" "@IR@/clang-$t-$o.$kind"
"""
# (The one for RISC-V says no instruction's line at -O2 unless it is told how, as the real one does.)
GCC = """#!/bin/sh
case "$*" in
  *--version*) echo "${0##*/} (GCC) 16.2.0"; echo "Copyright (C) 2026 Free Software Foundation, Inc."; exit;;
esac
echo "${0##*/} $*" >> "@LOG@"
o=O0; t=other
case "$*" in *-O2*) o=O2;; esac
case "$0" in *riscv64*) t=riscv64;; esac
case "$*" in
  *-fdump-tree-optimized-lineno=stdout*) cat "@IR@/gcc-$t-$o.optimized"; exit;;
  *-fdump-rtl-final=stdout*) cat "@IR@/gcc-$t-$o.final"; exit;;
esac
case "$t$o$*" in
  riscv64O2*-gno-variable-location-views*|other*|*O0*) sed "s|/src|@DIR@|g" "@IR@/gcc-$t-$o.s";;
  *) grep -v "[.]loc" "@IR@/gcc-$t-$o.s"; printf '\\t.section\\t.debug_line,"",@progbits\\n';;
esac
"""


def setup(t, own, level, there):
    """A project of dot.cpp, built by `own` (a compiler and its options), on a machine with only these compilers: the file."""
    ir = os.path.join(t.here, "ir")
    d = t.path("link")
    for name, to in (("link/dot.cpp", "link/dot.cpp"), ("clip.hpp", "clip.hpp")):
        with open(os.path.join(ir, name)) as f:
            t.write(to, f.read())
    t.write("link/build/compile_commands.json", json.dumps([{"directory": d, "file": "dot.cpp", "arguments": ["ccache"] + own + [level, "-I..", "-c", "dot.cpp", "-o", "dot.o"]}]))
    os.makedirs(t.path("bin"), exist_ok=True)
    for tool in ("sh", "head", "cat", "grep", "sed", "uname", "env"):
        if not os.path.exists(t.path("bin", tool)):
            os.symlink(shutil.which(tool), t.path("bin", tool))
    for name in there:
        text = CLANG if "clang" in name else GCC
        t.write("bin/" + name, text.replace("@LOG@", t.path("log")).replace("@IR@", os.path.join(ir, "link")).replace("@DIR@", d), 0o755)
    if os.path.exists(t.path("log")):
        os.remove(t.path("log"))
    return d + "/dot.cpp"


def blit(t, f):
    return t.blit(f, size="1800x900", cwd=os.path.dirname(f), env={"BLIT_INIT": t.write("plain.lua", INIT), "PATH": t.path("bin"), "SHELL": "/bin/sh"})


def called(t):
    with open(t.path("log")) as f:
        return f.read().splitlines()


def panes(b, script):
    """What asmdump:panes says after a script: the place chosen, then each tab's lines of it."""
    out = b(script + ";frame;asmdump:panes")[-1].split(" | ")
    return out[0], {k: v.split() for k, v in (p.split(":", 1) for p in out[1:])}


CASES = (
    ("clang, RISC-V", ["clang++", "--target=riscv64-unknown-elf"], "LLVM IR"),
    ("clang, x86", ["clang++"], "LLVM IR"),
    ("gcc, RISC-V", ["riscv64-elf-g++"], "GIMPLE"),
    ("gcc, arm64", ["g++"], "GIMPLE"),
)


def test_every_copy(t):
    """Line 4 is a function's body, inlined five times at -O2, four of them in the loop unrolled; line 11 the loop's body."""
    for name, own, ir in CASES:
        for level in ("-O0", "-O2"):
            what = "%s %s: " % (name, level)
            b = blit(t, setup(t, own, level, (own[0],)))
            b("vim:4G;" + COMMAND)
            made = called(t)
            t.check(what + "the IR, then the assembly, by the file's own compiler", [c.split()[0] for c in made], [own[0]] * (3 if name == "gcc, RISC-V" and level == "-O2" else 2))
            t.check(what + "each with the file's own options", all(level in c and "-I.." in c for c in made), True)
            at, lines = panes(b, "settle")
            t.check(what + "the place chosen, and the tabs", (at, sorted(lines)), ("4", sorted([ir, "assembly"])))
            for tab in (ir, "assembly"):
                # Every exclusive or there is in the tab is that function's: each is lit.
                b("command:Go to the split on the right")
                text = [l[2:] for l in b("vim:gg0;docdump:9999")[1:]]
                flips = [str(i + 1) for i, l in enumerate(text) if re.search(r"= xor |x?or[il]? +\S*, ?\S+(, ?\S+)?$| \^ 5", l) and "%eax, %eax" not in l]
                t.check(what + "every copy of the function lit in the " + tab, (len(flips), [m for m in flips if m not in lines[tab]]), (5 if level == "-O2" else 1, []))
                # One of them chosen there: the function's line in the file, and every copy in the other two.
                at, back = panes(b, "vim:%sG0" % flips[-1])
                t.check(what + "and one chosen there is of its line, with every copy", (at.split(" @ ")[0], back), ("4", lines))
            b("command:Go to the split on the left;command:Go to the split on the left")
            at, lines = panes(b, "vim:11G")
            t.check(what + "the loop's body: in both", (at, [k for k, v in lines.items() if len(v) < 4]), ("11", []))
            b.close()


def test_calls_and_headers(t):
    """A header's function: chosen in the header, each copy is lit; Clang says where it was inlined too."""
    b = blit(t, setup(t, ["clang++", "--target=riscv64-unknown-elf"], "-O2", ("clang++",)))
    b("vim:16G;" + COMMAND + ";settle")
    t.check("the line of a call has what was inlined there", panes(b, "vim:16G"), ("16", {"LLVM IR": ["33", "34", "35", "36"], "assembly": ["19", "20", "21", "24", "25"]}))
    b("command:Go to the split on the right")
    t.check("a line of the IR inlined: its place, and the call's", panes(b, "vim:gg/llvm.smin<CR>"), ("clip.hpp:1 @ 16", {"LLVM IR": ["34"], "assembly": ["19", "21"]}))
    b("command:Go to the split on the left")
    t.check("the header in front in the source's place: its function's copies", panes(b, "open:%s;vim:1G" % t.path("clip.hpp")), ("clip.hpp:1", {"LLVM IR": ["34"], "assembly": ["19", "21"]}))
    b.close()
    b = blit(t, setup(t, ["g++"], "-O2", ("g++",)))
    b("vim:16G;" + COMMAND + ";settle")
    t.check("GCC says only the place itself: the call's line has its own code", panes(b, "vim:16G"), ("16", {"GIMPLE": ["46", "47"], "assembly": []}))
    t.check("and the header's line its function's", panes(b, "open:%s;vim:1G" % t.path("clip.hpp")), ("clip.hpp:1", {"GIMPLE": ["45"], "assembly": ["21", "23", "24"]}))


def test_another_ir(t):
    """GCC's RTL in the IR's place: an instruction is several lines, all of them lit."""
    b = blit(t, setup(t, ["riscv64-elf-g++"], "-O2", ("riscv64-elf-g++",)))
    b("vim:4G;" + COMMAND + ";settle;command:Go to the split on the right")
    b("command:Show the compiler's IR beside the file…;text:GCC RTL, final;key:Return;irdump;settle")
    t.check("the RTL, by the same compiler", b("docdump")[0], "GCC RTL, final: dot.cpp (build, riscv64-elf-g++)")
    text = [l[2:] for l in b("vim:gg0;docdump:9999")[1:]]
    flips = [str(i + 1) for i, l in enumerate(text) if "{*xordi3}" in l]
    at, lines = panes(b, "command:Go to the split on the left;vim:4G")
    t.check("every copy of the function lit in it", (at, len(flips), [m for m in flips if m not in lines["GCC RTL"]]), ("4", 5, []))
    b("command:Go to the split on the right")
    t.check("and one chosen there lights them all", panes(b, "vim:%sG0" % flips[2]), ("4", lines))


def test_the_panes(t):
    f = setup(t, ["g++"], "-O2", ("g++", "clang++"))
    b = blit(t, f)
    t.check("a file never saved", b.one("key:cmd+N;leader:c3"), "blit: The IR and the assembly are made from the file on disk: save it first")
    b("command:Close the tab")
    b("leader:c3;irdump;settle")
    sizes = b.one("splitsizes").split(", ")
    t.check("three splits side by side, of a size", (len(sizes), len({s.split()[-1] for s in sizes})), (3, 1))
    b("leader:c3;irdump;settle")
    t.check("asked for again: the same three", (b.one("splitsizes").split(", "), len(called(t))), (sizes, 4))
    title = lambda: b("docdump")[0]
    b("command:Go to the split on the right")
    t.check("the IR its own compiler makes, in the form nearest the assembly", title(), "GIMPLE, optimized: dot.cpp (build, g++)")
    b("command:Go to the split on the right")
    t.check("and the assembly, by the same", title(), "Assembly: dot.cpp (build, g++)")
    b("command:Go to the split on the left;command:Show the compiler's IR beside the file…;text:LLVM IR;key:Return;irdump;settle")
    t.check("another compiler's IR put there: the assembly is that compiler's too", sorted(c.split()[0] + (" IR" if "-emit-llvm" in c else "") for c in called(t)[4:]), ["clang++", "clang++ IR"])
    b("command:Go to the split on the right")
    t.check("and says so", title(), "Assembly: dot.cpp (build, clang++)")
    n = len(called(t))
    b("command:Change the compiler's options for the assembly…;text:-DZ=1;key:Return;irdump;settle")
    t.check("options of one's own: both made with them", sorted((c.split()[0], "-emit-llvm" in c, "-DZ=1" in c) for c in called(t)[n:]), [("clang++", False, True), ("clang++", True, True)])
    n = len(called(t))
    b("command:Go to the split on the left;command:Go to the split on the left;vim:Ox<Esc>;save;irdump;settle")
    t.check("saved: both made again", len(called(t)) - n, 2)
    b.close()
    # One that shares the source's split is put beside it.
    b = blit(t, f)
    b("command:Show the assembly beside the file;asmdump;leader:c3;irdump;settle")
    t.check("the assembly there already: kept, the IR made beside", sorted(panes(b, "vim:4G")[1]), ["GIMPLE", "assembly"])


def test_no_ir_of_its_own(t):
    b = blit(t, setup(t, ["other++"], "-O2", ("clang++",)))
    b("vim:4G;" + COMMAND + ";settle")
    t.check("a compiler that makes none: one's that does, and the assembly by it", [c.split()[0] for c in called(t)], ["clang++", "clang++"])
