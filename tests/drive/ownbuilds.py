"""One compiler and one set of options for every view that compiles a file
(src/app/appfilecompile.cpp): the one in a build of LLVM or GCC of your own
(compiler.builds), in place of the file's own, for its assembly, IR, syntax
tree, preprocessed text, passes, loops, shared lines, layouts and the rest;
llc, llvm-mca and opt from there too; and an option set in one view in all of
them. The compilers are stand-ins that note how they were called and answer
as the real ones did (the other suites' files).
"""

import gzip
import json
import os
import re
import shutil

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"
OPTIONS = "command:Change the compiler's options for the assembly…"
ASSEMBLY = "command:Show the assembly beside the file;asmdump"
SAYS = {"gcc": "g++ (GCC) 17.0.0\nCopyright (C) 2026 Free Software Foundation, Inc.", "clang": "clang version 23.0.0git\nTarget: x86_64-pc-linux-gnu"}

# One of a kind: what it is asked for is told by its options, and which file's by its name.
HEAD = """#!/bin/sh
case "$*" in *--version*) cat "@KEPT@/@KIND@.version"; exit;; esac
echo "@WHO@ $*" >> "@KEPT@/log"
for a; do
  case $a in -fopt-info-*=*|-foptimization-record-file=*) said=${a#*=};; esac
  [ "$last" = -o ] && out=$a
  last=$a
done
if [ -n "$said" ]; then cat "@KEPT@/@KIND@.said" > "$said"; cat "@KEPT@/@KIND@.ir" > "$out"; exit; fi
case "$*" in *" -E "*) echo '# 1 "dot.cpp"'; cat dot.cpp; exit;; esac
"""
OBJECTS = """
case "$out $*" in
  *.o*share.cpp*) cat "@HERE@/speed/share-@KIND@.o" > "$out"; exit;;
  *.o*sim.cpp*) cat "@HERE@/datalayout/sim-@KIND@.o" > "$out"; exit;;
  */o" "*sample.cpp*) cat "@HERE@/cxxlayout/@KIND@-x86-64.o" > "$out"; exit;;
esac
"""
CLANG = HEAD + OBJECTS + """
case "$*" in
  *-fdump-record-layouts*) cat "@KEPT@/record"; exit;;
  *-ast-dump*) cat "@HERE@/ir/expand/orders.cpp.ast"; exit;;
  *-print-changed*) sed '/^@@ end/,$d' "@HERE@/ir/passes/llvm.txt" >&2; sed '1,/^@@ end/d' "@HERE@/ir/passes/llvm.txt"; exit;;
  *shapes.cpp*) cat "@HERE@/concepts/shapes.clang22" >&2; exit 1;;
  *-emit-llvm*) kind=ll;;
  *) kind=s;;
esac
sed "s|/src|@DIR@|g" "@HERE@/ir/link/clang-x86_64-O2.$kind"
"""
GCC = HEAD + OBJECTS + """
case "$*" in
  *-fdump-tree-all*) for f in "@HERE@"/ir/passes/gcc/scale.cpp.*; do cat "$f" > "${out%.s}.cpp.${f##*/scale.cpp.}"; done; exit;;
  *-fdump-tree-original*) cat "@HERE@/ir/expand/orders.cpp.original"; exit;;
  *-fdump-tree-optimized*) cat "@HERE@/ir/link/gcc-other-O2.optimized"; exit;;
  *shapes.cpp*) cat "@HERE@/concepts/shapes.gcc16" >&2; exit 1;;
esac
sed "s|/src|@DIR@|g" "@HERE@/ir/link/gcc-other-O2.s"
"""
# The others: what each is given noted, an answer of its kind made.
LLC = """#!/bin/sh
echo "@WHO@ $*" >> "@KEPT@/log"
sed "s|/src|@DIR@|g" "@HERE@/ir/link/clang-x86_64-O2.s"
"""
MCA = """#!/bin/sh
case "$*" in *--version*) echo "LLVM version 23.0.0git"; exit;; esac
echo "@WHO@ $*" >> "@KEPT@/log"
cat > /dev/null
cat "@HERE@/cputune/zen5-mca.txt"
"""
OPT = """#!/bin/sh
echo "@WHO@ $*" >> "@KEPT@/log"
cat "@HERE@/ir/passes/mlir.txt" >&2
"""
RECORD = """
*** Dumping AST Record Layout
         0 | struct Pair
         0 |   char tag
         8 |   double value
           | [sizeof=16, dsize=16, align=8,
           |  nvsize=16, nvalign=8]

"""
FILES = ("ir/link/dot.cpp", "ir/clip.hpp", "ir/passes/scale.mlir", "ir/expand/orders.cpp", "concepts/shapes.cpp", "speed/share.cpp", "speed/threads.hpp", "datalayout/sim.cpp", "datalayout/particle.hpp",
         "cxxlayout/sample.cpp", "cxxlayout/sample.hpp")


def setup(t, own="g++"):
    """A project of the files the views are of, built by `own`, on a machine with g++, clang++ and the rest on its PATH, and a build of each of LLVM and GCC: its folder."""
    d = t.path("code")
    for name in FILES:
        with open(os.path.join(t.here, name)) as f:
            t.write("code/" + os.path.basename(name), f.read())
    t.write("clip.hpp", open(os.path.join(t.here, "ir/clip.hpp")).read())
    t.write("code/pair.cpp", "struct Pair {\n    char tag;\n    double value;\n};\n")
    with open(os.path.join(t.here, "ir/link/clang-x86_64-O2.ll")) as f:
        t.write("code/kept.ll", f.read().replace("/src", d))
    names = [os.path.basename(n) for n in FILES if n.endswith(".cpp")] + ["pair.cpp"]
    t.write("code/build/compile_commands.json", json.dumps([{"directory": d, "file": n, "arguments": [own, "-O2", "-DX=1", "-c", n, "-o", n + ".o"]} for n in names]))
    for by in SAYS:
        with gzip.open(os.path.join(t.here, "speed", by + "-x86.txt.gz"), "rt") as f:
            said, _, ir = f.read().replace("loops.c", "dot.cpp").partition("@@ blit: the IR\n")
        t.write("kept/%s.said" % by, said)
        t.write("kept/%s.ir" % by, ir)
        t.write("kept/%s.version" % by, SAYS[by] + "\n")
    t.write("kept/record", RECORD)
    t.write("kept/log", "")
    # (Their folder is the whole PATH, so that this machine's own compilers are not found.)
    os.makedirs(t.path("bin"), exist_ok=True)
    for tool in ("sh", "head", "cat", "grep", "uname", "env", "mktemp", "rm", "tail", "sed", "mkdir", "base64", "fold"):
        if not os.path.exists(t.path("bin", tool)):
            os.symlink(shutil.which(tool), t.path("bin", tool))

    def put(at, who, kind, text):
        for a, b in (("@WHO@", who), ("@KIND@", kind), ("@KEPT@", t.path("kept")), ("@HERE@", t.here), ("@DIR@", d)):
            text = text.replace(a, b)
        t.write(at, text, 0o755)
    for folder, whose in (("bin", "path"), ("mine/llvm/bin", "llvm")):
        for name, text in (("clang", CLANG), ("clang++", CLANG), ("llc", LLC), ("llvm-mca", MCA), ("mlir-opt", OPT)):
            put("%s/%s" % (folder, name), "%s:%s" % (whose, name), "clang", text)
    for at, who in (("bin/gcc", "path:gcc"), ("bin/g++", "path:g++"), ("mine/gcc/build/gcc/xgcc", "gcc:gcc"), ("mine/gcc/build/gcc/xg++", "gcc:g++")):
        put(at, who, "gcc", GCC)
    return d


def blit(t, d, name, *builds, more=""):
    """blit in the project with a file, and these of `mine` named in the setting."""
    lua = INIT + "blit.opt.compiler.builds = {%s}\n" % ", ".join('"%s"' % t.path("mine", b) for b in builds) + more
    b = t.blit(d + "/" + name, size="1800x900", cwd=d, env={"BLIT_INIT": t.write("plain.lua", lua), "PATH": t.path("bin"), "SHELL": "/bin/sh", "SDKROOT": "/"})
    b("workdir:" + d + ";frame")
    return b


def asked(t, b, script):
    """Which programs a script had run, and how: [(whose, its options)]."""
    with open(t.path("kept/log")) as f:
        had = len(f.read().splitlines())
    b(script)
    with open(t.path("kept/log")) as f:
        return [tuple(l.split(" ", 1)) for l in f.read().splitlines()[had:]]


def whose(calls):
    return sorted({who for who, _ in calls})


def titled(b, heading):
    """Whether one of the tabs in the splits has this heading (else what they say)."""
    tabs = b("dump")[-1]
    return heading if re.search(r"[\[ ]" + re.escape(heading) + r"[*\] ]", tabs) else tabs


PASSES = "command:Step through the compiler's passes…;settle;frame"
LOOPS = "command:Explain the file's loops (on or off);frame;speed;frame"
SHARING = "command:Mark the fields threads share a cache line on (on or off);frame;speed;frame"
# Each view: the file it is of, where in it, and how it is asked for, until it is made.
VIEWS = (
    ("the assembly", "dot.cpp", ASSEMBLY),
    ("the file preprocessed", "dot.cpp", "command:Show the file preprocessed beside it;asmdump"),
    ("the source, IR and assembly side by side", "dot.cpp", "command:Show the source, its IR and its assembly side by side;irdump"),
    ("the loops", "dot.cpp", LOOPS),
    ("the lines threads share", "share.cpp", SHARING),
    ("the file written out", "orders.cpp", "command:Show the C++ written out plainly beside the file;asmdump"),
    ("why a concept failed", "shapes.cpp", "command:Show why a concept or requires failed;settle;frame"),
    ("the coroutines' frames", "sample.cpp", "vim:gg;command:Show the coroutine's frame;cxxdump"),
    ("the data layout", "sim.cpp", "vim:/Particle<CR>;command:Plan the struct's data layout;settle;frame"),
)


def throughput(t, b, mca, heading):
    """llvm-mca on the file's assembly: whose, and how its report begins."""
    calls = asked(t, b, ASSEMBLY + ";command:Go to the split on the left;vim:/out = s<CR>;command:Analyze the throughput of the selected instructions (llvm-mca);settle;frame")
    t.check("llvm-mca", [who for who, _ in calls if "mca" in who], [mca])
    with open(t.path("cache/mca/dot.cpp throughput.txt")) as f:
        t.check("its report's heading", [l[:len(h)] for l, h in zip(f.read().splitlines(), heading)], heading)


def every_view(t, build, own, name):
    d = setup(t, own)
    b = blit(t, d, "dot.cpp", build)
    for what, file, script in VIEWS:
        calls = asked(t, b, "open:%s/%s;%s" % (d, file, script))
        t.check(what, (whose(calls), all("-DX=1" in options for _, options in calls)), ([name], True))
    return d, b


def test_an_llvm_build_of_your_own(t):
    d, b = every_view(t, "llvm", "g++", "llvm:clang++")
    b("open:%s/dot.cpp;%s" % (d, ASSEMBLY))
    t.check("its heading", titled(b, "Assembly: dot.cpp (build, llvm's clang++)"), "Assembly: dot.cpp (build, llvm's clang++)")
    t.check("a struct's layout", whose(asked(t, b, "open:%s/pair.cpp;vim:2G;command:Show the struct's layout;clangwait:padding" % d)), ["llvm:clang++"])
    t.check("the passes", whose(asked(t, b, "open:%s/dot.cpp;passdump:open:LLVM" % d)), ["llvm:clang++"])
    t.check("the passes of an IR's own file", whose(asked(t, b, "open:%s/scale.mlir;%s;key:Return;passdump" % (d, PASSES))), ["llvm:mlir-opt"])
    calls = asked(t, b, "open:%s/kept.ll;%s" % (d, ASSEMBLY))
    t.check("the assembly of an IR's own file", (whose(calls), "-mtriple=x86_64" in calls[-1][1]), (["llvm:llc"], True))
    t.check("its heading", titled(b, "Assembly: kept.ll (llvm's llc -O2)"), "Assembly: kept.ll (llvm's llc -O2)")
    b = blit(t, d, "dot.cpp", "llvm")
    throughput(t, b, "llvm:llvm-mca", ["llvm's llvm-mca", "dot.cpp (build, llvm's clang++), "])


def test_a_gcc_build_of_your_own(t):
    d, b = every_view(t, "gcc/build", "clang++", "gcc:g++")
    b("open:%s/dot.cpp;%s" % (d, ASSEMBLY))
    t.check("its heading", titled(b, "Assembly: dot.cpp (build, gcc/build's g++)"), "Assembly: dot.cpp (build, gcc/build's g++)")
    calls = asked(t, b, "open:%s/dot.cpp;passdump:open:GCC" % d)
    t.check("the passes, the compiler told where the rest of it is", (whose(calls), "-B%s/ " % t.path("mine/gcc/build/gcc") in calls[-1][1]), (["gcc:g++"], True))
    throughput(t, blit(t, d, "dot.cpp", "gcc/build"), "path:llvm-mca", ["llvm-mca", "dot.cpp (build, gcc/build's g++), "])


def test_data_layout_page(t):
    d = setup(t)
    b = blit(t, d, "sim.cpp", "llvm")
    b(OPTIONS + ";text:-DSIM;key:Return;frame")
    page = " ".join("\n".join(b("vim:/Particle<CR>;command:Plan the struct's data layout;settle;frame;mdwait;mddump")).split())
    t.check("what it was compiled with, under its heading", "Compiled with llvm's clang++, -DSIM." in page, True)


def test_what_only_the_other_makes(t):
    d = setup(t, "g++")
    b = blit(t, d, "dot.cpp", "gcc/build", "llvm")
    t.check("the first named compiles the file", whose(asked(t, b, ASSEMBLY)), ["gcc:g++"])
    t.check("LLVM IR, by the LLVM named, before the PATH's", whose(asked(t, b, "command:Show the compiler's IR beside the file…;text:LLVM IR, as;key:Return;irdump")), ["llvm:clang++"])
    t.check("LLVM's passes as well", whose(asked(t, b, "command:Go to the split on the left;passdump:open:LLVM")), ["llvm:clang++"])
    t.check("and a struct's layout", whose(asked(t, b, "open:%s/pair.cpp;vim:2G;command:Show the struct's layout;clangwait:padding" % d)), ["llvm:clang++"])


def test_none_named(t):
    d = setup(t, "g++")
    b = blit(t, d, "dot.cpp")
    t.check("the file's own compiler", whose(asked(t, b, ASSEMBLY)), ["path:g++"])
    t.check("and heading", titled(b, "Assembly: dot.cpp (build)"), "Assembly: dot.cpp (build)")
    t.check("llc, the PATH's", whose(asked(t, b, "open:%s/kept.ll;%s" % (d, ASSEMBLY))), ["path:llc"])
    # Named while blit runs: used the next time, and by the loops' marks at once.
    asked(t, b, "open:%s/dot.cpp;%s" % (d, LOOPS))
    t.check("one named later", whose(asked(t, b, 'lua:blit.opt.compiler.builds = {"%s"};frame;%s' % (t.path("mine/llvm"), ASSEMBLY))), ["llvm:clang++"])


def test_compilers_compared(t):
    d = setup(t)
    b = blit(t, d, "dot.cpp", "llvm", "gcc/build")
    offered = b("command:Compare compilers' assembly…;finddump")[-1]
    t.check("your own first, by their builds, then the PATH's", ">llvm's clang++ llvm's clang gcc/build's g++ gcc/build's gcc g++ clang++" in offered, True)
    calls = asked(t, b, "key:Return;text:gcc/build's g++;key:Return;asmdump:columns")
    t.check("each column by its own", whose(calls), ["gcc:g++", "llvm:clang++"])
    t.check("named so", [c.split(":")[0] for c in b.one("asmdump:columns").split(" | ")], ["llvm's clang++", "gcc/build's g++"])


def test_options_in_every_view(t):
    d = setup(t)
    b = blit(t, d, "dot.cpp", "llvm")
    loops = b(LOOPS) and b.last("toastdump")
    t.check("the loops' compiler said", "(Clang, llvm's clang++)" in loops, True)
    # Set on the assembly tab: the marks in the source are made again at once, with them.
    b(ASSEMBLY)
    calls = asked(t, b, OPTIONS + ";text:-O3 -DSET;key:Return;asmdump;frame;speed;frame")
    t.check("set on the assembly: it and the loops made again", (len(calls), all(" -O3 -DSET" in o for _, o in calls)), (2, True))
    t.check("the assembly's heading", titled(b, "Assembly: dot.cpp (build, llvm's clang++, -O3 -DSET)"), "Assembly: dot.cpp (build, llvm's clang++, -O3 -DSET)")
    t.check("the loops'", "(Clang, llvm's clang++, -O3 -DSET)" in b.last("toastdump"), True)
    for what, script, heading in (
            ("the IR", "command:Show the compiler's IR beside the file…;text:LLVM IR, as;key:Return;irdump", "LLVM IR, before its passes: dot.cpp (build, llvm's clang++, -O3 -DSET)"),
            ("the syntax tree", "command:Show the C++ written out plainly beside the file;asmdump", "Written out: dot.cpp (llvm's clang++, -O3 -DSET)")):
        calls = asked(t, b, "command:Go to the split on the left;" + script)
        t.check(what, all(" -O3 -DSET" in o for _, o in calls) and len(calls) > 0, True)
        t.check(what + "'s heading", titled(b, heading), heading)
    calls = asked(t, b, "passdump:open:LLVM")
    t.check("the passes", " -O3 -DSET" in calls[-1][1], True)
    t.check("the passes' heading", "llvm's clang++, build, -O3 -DSET" in b.one("passdump"), True)
    t.check("on a line of its own in the list", b("vim:gg0;docdump:3")[2].strip(), "llvm's clang++, build, -O3 -DSET")
    # Changed from the passes: the prompt has those set, and every view follows.
    calls = asked(t, b, OPTIONS + ";key:cmd+a;text:-DAGAIN;key:Return;settle;passdump;asmdump;frame;speed;frame")
    t.check("changed from the passes: every one open made again", (len(calls) >= 3, [o for _, o in calls if "-DSET" in o or "-DAGAIN" not in o]), (True, []))
    t.check("the assembly's heading with them", titled(b, "Assembly: dot.cpp (build, llvm's clang++, -DAGAIN)"), "Assembly: dot.cpp (build, llvm's clang++, -DAGAIN)")
    # Another file's are its own.
    t.check("another file has none of them", [o for _, o in asked(t, b, "open:%s/orders.cpp;%s" % (d, ASSEMBLY)) if "-DAGAIN" in o], [])
    # Set from a source with nothing open beside it.
    b("open:%s/sample.cpp;%s;text:-DFRAMES;key:Return;frame" % (d, OPTIONS))
    calls = asked(t, b, "vim:gg;command:Show the coroutine's frame;cxxdump")
    t.check("set from the source: a layout made with them, and its title", ("-DFRAMES" in calls[-1][1], b.one("cxxdump").split("|")[0]), (True, "Coroutine frames: sample.cpp (llvm's clang++, -DFRAMES)"))
    b("open:%s/pair.cpp;%s;text:-DPAIR;key:Return;frame;vim:2G" % (d, OPTIONS))
    calls = asked(t, b, "command:Show the struct's layout;clangwait:padding")
    t.check("a struct's layout", "-DPAIR" in calls[-1][1], True)
    b("open:%s/sim.cpp;%s;text:-DSIM;key:Return;frame" % (d, OPTIONS))
    calls = asked(t, b, "vim:/Particle<CR>;command:Plan the struct's data layout;settle;frame")
    t.check("the data layout", "-DSIM" in calls[-1][1], True)
    # Taken away again.
    b("open:%s/pair.cpp;%s;key:cmd+a;key:Backspace;key:Return;frame;vim:2G" % (d, OPTIONS))
    calls = asked(t, b, "command:Show the struct's layout;settle;frame")
    t.check("none any more", "-DPAIR" in calls[-1][1], False)


def test_a_file_in_no_database(t):
    # The plain compiler, with the same options for every view.
    d = setup(t)
    os.remove(d + "/build/compile_commands.json")
    b = blit(t, d, "dot.cpp", "llvm")
    plain = [" -std=c++20 " in " " + o and " -O2 " in " " + o for _, o in asked(t, b, LOOPS) + asked(t, b, ASSEMBLY)]
    t.check("the loops and the assembly", plain, [True, True])
    t.check("its heading", titled(b, "Assembly: dot.cpp (llvm's clang++ -O2)"), "Assembly: dot.cpp (llvm's clang++ -O2)")


def test_options_of_a_column(t):
    d = setup(t)
    b = blit(t, d, "dot.cpp", "llvm")
    b("command:Compare compilers' assembly…;key:Return;text:clang++;key:Return;asmdump:columns")
    calls = asked(t, b, "command:Go to the split on the right;%s;text:-DONE;key:Return;asmdump:columns" % OPTIONS)
    t.check("a comparison's column has its own", len(calls), 1)
    t.check("the file none of them", [o for _, o in asked(t, b, "command:Go to the split on the left;" + LOOPS) if "-DONE" in o], [])


def test_nothing_to_give_options(t):
    d = setup(t)
    t.write("code/notes.txt", "words\n")
    b = blit(t, d, "notes.txt")
    t.check("said", b.one(OPTIONS), "blit: No file here that a compiler is given options for: go to a C or C++ file, or to a tab made of one")
