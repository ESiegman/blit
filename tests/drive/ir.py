"""A compiler's IR beside its source (src/app/appasm.cpp, src/app/appir.cpp):
the same C++ file as LLVM IR and as GIMPLE through the one tab, each made
with the file's own command, linked to the file line by line; definitions,
uses, folds and the outline in both, and in an IR's own file. The compilers
are stand-ins that note how they were called and print what the real ones
did (tests/ir: Clang 22 and GCC 16, of tests/ir/sum.cpp). And the compilers'
syntax trees in the same tab, linked to the source by the piece of it each
node is of.
"""

import json
import os
import shutil

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"

# What they answer: their --version, and the file for what is asked of them.
CLANG = """#!/bin/sh
case "$*" in
  *--version*) echo "clang version 22.1.8"; echo "Target: x86_64-pc-linux-gnu"; exit;;
esac
echo "${0##*/} $*" >> "@LOG@"
grep -q BROKEN sum.cpp && { echo "sum.cpp:1:1: error: BROKEN"; exit 1; } >&2
case "$*" in
  *-ast-dump*) cat "@IR@/sum.cpp.ast";;
  *) cat "@IR@/sum.ll";;
esac
"""
GCC = """#!/bin/sh
case "$*" in
  *--version*) echo "${0##*/} (GCC) 16.1.0"; echo "Copyright (C) 2026 Free Software Foundation, Inc."; exit;;
esac
echo "${0##*/} $*" >> "@LOG@"
case "$*" in
  *-fdump-tree-gimple-lineno=stdout*) cat "@IR@/sum.cpp.007t.gimple";;
  *-fdump-tree-optimized-lineno=stdout*) cat "@IR@/sum.cpp.273t.optimized";;
  *-fdump-tree-original-lineno=stdout*) cat "@IR@/sum.cpp.original";;
esac
"""


def setup(t, own="g++", there=("g++", "clang++")):
    """A project of sum.cpp, built by `own`, on a machine with only these compilers: its folder."""
    ir = os.path.join(t.here, "ir")
    d = t.path("sum")
    for name in ("sum.cpp", "clip.hpp"):
        with open(os.path.join(ir, name)) as f:
            t.write("sum/" + name, f.read())
    t.write("sum/build/compile_commands.json", json.dumps([{"directory": d, "file": "sum.cpp", "arguments": ["ccache", own, "-DX=1", "-Wall", "-O1", "-c", "sum.cpp", "-o", "sum.o"]}]))
    # (Their folder is the whole PATH, so that this machine's own compilers are not found.)
    os.makedirs(t.path("bin"), exist_ok=True)
    for tool in ("sh", "head", "cat", "grep", "uname", "env"):
        if not os.path.exists(t.path("bin", tool)):
            os.symlink(shutil.which(tool), t.path("bin", tool))
    for name in there:
        t.write("bin/" + name, (CLANG if "clang" in name or "hipcc" in name else GCC).replace("@LOG@", t.path("log")).replace("@IR@", ir), 0o755)
    return d


def blit(t, d, *files):
    return t.blit(*files, cwd=d, env={"BLIT_INIT": t.write("plain.lua", INIT), "PATH": t.path("bin"), "SHELL": "/bin/sh"})


def called(t):
    with open(t.path("log")) as f:
        return f.read().splitlines()


def title(out):
    return out.splitlines()[0] if isinstance(out, str) else out[0]


def test_one_file_two_irs(t):
    d = setup(t)
    b = blit(t, d, d + "/sum.cpp")
    b("vim:9G;irdump:open:LLVM IR")
    t.check("LLVM IR, by another compiler with the file's own options", called(t)[-1], "clang++ -S -emit-llvm -g -fno-discard-value-names -o - -DX=1 -O1 sum.cpp")
    t.check("line 9 of the file: its instructions", b.one("asmdump"), "9: 14 15 16")
    b("command:Go to the split on the right")
    t.check("its tab: which, of what, by whose command", title(b("docdump")), "LLVM IR: sum.cpp (build, clang++)")
    t.check("coloured as LLVM IR", "LLVM IR" in b.one("statusdump"), True)
    b("vim:gg/%arrayidx, align<CR>")
    t.check("a value: its definition, its uses", b.one("irdump"), "%arrayidx: defined 44, used 45 50, 3 lit")
    t.check("F12 goes to its definition", b("key:F12;docdump")[-1], ">   |%arrayidx = getelementptr inbounds nuw %struct.Point, ptr %p, i64 %indvars.iv")
    t.check("and back", b("vim:<C-o>;docdump")[-1], ">   %0 = load i32, ptr |%arrayidx, align 4, !tbaa !41")
    t.check("Shift+F12 lists its uses", b.one("key:shift+F12;finddump"), "pick [] 2 : >45  %0 = load i32, ptr %arrayidx, align 4, !tbaa !41 50  %call = tail call noundef i32 @_Z4normRK5Point(ptr noundef nonnull align 4 dereferenceable(8) %arrayidx)")
    t.check("one chosen, then F4 to the next", b.one("key:Down;key:Return;irdump;key:F4;docdump"),
            "blit: %arrayidx: use 2 of 2|%arrayidx: defined 44, used 45 50, 3 lit|blit: %arrayidx: use 1 of 2|LLVM IR: sum.cpp (build, clang++)|>   %0 = load i32, ptr |%arrayidx, align 4, !tbaa !41")
    t.check("grr in Vim's keys", b.one("vim:grr;finddump;key:Escape")[:13], "pick [] 2 : >")
    t.check("Cmd+click on a name goes to its definition too", b("vim:gg0;settle;frame;click:@13,23,cmd;docdump")[-1], "> |@_ZL5calls = internal unnamed_addr global i32 0, align 4")
    t.check("the lines of the cursor's in the file go with it", b.one("vim:gg/store i32<CR>;frame;command:Go to the split on the left;docdump"), "|> |    ++calls;")
    b("command:Go to the split on the left;irdump:open:GIMPLE")
    t.check("GIMPLE, by the file's own compiler", called(t)[-1], "g++ -S -fdump-tree-gimple-lineno=stdout -o /dev/null -DX=1 -Wall -O1 sum.cpp")
    b("command:Go to the split on the right")
    t.check("its tab", title(b("docdump")), "GIMPLE: sum.cpp (build, g++)")
    t.check("line 9 of the file: its statements", b.one("asmdump"), "9: 6 7 8")
    b("vim:gg/_1 [*]<CR>")
    t.check("a value there", b.one("irdump"), "_1: defined 32, used 33, 2 lit")
    t.check("gd goes to its definition", b("vim:gd;docdump")[-1], ">     |_1 = (long unsigned int) i;")
    b("vim:/clip (_<CR>")
    t.check("a function called", b.one("irdump;key:F12;docdump"), "clip: defined 57, used 42, 1 lit|GIMPLE: sum.cpp (build, g++)|> int |clip (int v)")


def test_choosing(t):
    d = setup(t)
    b = blit(t, d, d + "/sum.cpp")
    t.check("the forms there are", b.one("command:Show the compiler's IR beside the file…;finddump"), "pick [] 4 : >LLVM IR LLVM IR, before its passes GIMPLE GIMPLE, optimized")
    b("text:optimized;key:Return;irdump")
    t.check("one chosen", called(t)[-1], "g++ -S -fdump-tree-optimized-lineno=stdout -o /dev/null -DX=1 -Wall -O1 sum.cpp")
    b("command:Go to the split on the right")
    t.check("a PHI's value, from the block it is used in", b.one("vim:gg/s_6(<CR>;irdump"), "s_6: defined 69, used 54 77, 1 lit")
    t.check("a block", b.one("vim:gg/<lt>bb 6><CR>;irdump"), "<bb 6>: defined 68, used 54 55 61 77, 3 lit")
    b("command:Show the compiler's IR beside the file…;text:before;key:Return;irdump")
    t.check("another in its tab: the tab is that one's now", [called(t)[-1], title(b("docdump"))], ["clang++ -S -emit-llvm -g -fno-discard-value-names -Xclang -disable-llvm-passes -o - -DX=1 -O1 sum.cpp", "LLVM IR, before its passes: sum.cpp (build, clang++)"])
    t.check("the debug information, asked for", b.one("asmdump:grep:!DILocation"), "no line with !DILocation")
    b("command:Show the IR's debug information (on or off);irdump")
    t.check("and shown", b.one("asmdump:grep:!DILocation"), "!36 = !DILocation(line: 0, scope: !25)")
    b("command:Change the compiler's options for the assembly…;text:-O3 -DY;key:Return;irdump")
    t.check("options of one's own, last", called(t)[-1].split(" -o - ")[1], "-DX=1 -O1 sum.cpp -O3 -DY")
    n = len(called(t))
    b("command:Go to the split on the left;vim:Ox<Esc>;save;irdump")
    t.check("made again as the file is saved", len(called(t)) - n, 1)


def test_syntax_trees(t):
    """Clang's and GCC's syntax trees: a node chosen lights its source, and the source its node."""
    d = setup(t)
    b = blit(t, d, d + "/sum.cpp")
    t.check("the trees there are", b.one("command:Show the compiler's syntax tree beside the file…;finddump;key:Escape"), "pick [] 2 : >Clang syntax tree GCC syntax tree")
    b("vim:9G$h;irdump:open:Clang syntax tree")
    t.check("Clang's, with the file's own options", called(t)[-1], "clang++ -fsyntax-only -fno-color-diagnostics -Xclang -ast-dump -DX=1 -O1 sum.cpp")
    t.check("the cursor on a name: its node", b.one("asmdump:lit"), "23 DeclRefExpr 'int' lvalue Var #4 'calls' 'int'")
    t.check("on a return: its statement", b.one("vim:10G^;frame;asmdump:lit"), "24 ReturnStmt")
    t.check("on the + of it: the sum", b.one("vim:f+;frame;asmdump:lit"), "25 BinaryOperator 'int' '+'")
    t.check("before a line's text: the statement it starts with", b.one("vim:0;frame;asmdump:lit"), "24 ReturnStmt")
    b("command:Go to the split on the right")
    t.check("its tab", title(b("docdump")), "Clang syntax tree: sum.cpp (build, clang++)")
    t.check("a node chosen: its piece of the source", b.one("vim:gg/BinaryOperator 'int' '\\*'<CR>;frame;asmdump:lit"), "10 p.x * p.x")
    t.check("one of several lines: each", b.one("vim:/ForStmt<CR>;frame;asmdump:lit"), "14 for (int i = 0; i < n; ++i) { + 15 if (p[i].x > 0) s += clip(norm(p[i])); + 16 }")
    t.check("a number: where that node is", b.one("vim:gg/Var #4<CR>w;irdump")[:12], "#4: defined ")
    t.check("F12 goes there", b("key:F12;docdump")[-1], "> VarDecl |#4 used calls 'int' static cinit")
    t.check("its outline", b.one("command:Show the file's outline;settle;finddump;key:Escape")[:16], "pick [] 3 : >pri")
    t.check("folded: the line it is folded under is lit", b.one("vim:gg/FunctionDecl #5<CR>zc;command:Go to the split on the left;vim:9G^;frame;asmdump:lit"), "19 FunctionDecl #5 used norm 'int (const Point &)'")
    b("irdump:open:GCC syntax tree")
    t.check("GCC's, by the file's own compiler", called(t)[-1], "g++ -S -fdump-tree-original-lineno=stdout -o /dev/null -DX=1 -Wall -O1 sum.cpp")
    t.check("the same place in it, and still in the other", b.one("vim:9G^;frame;asmdump:lit"), "19 FunctionDecl #5 used norm 'int (const Point &)' + 2 cleanup_point + 3 expr_stmt + 4 cast (void) ++calls + 5 ++ ++calls")
    b("command:Go to the split on the right")
    t.check("its tab too", title(b("docdump")), "GCC syntax tree: sum.cpp (build, g++)")
    t.check("a node of its chosen: its source, and the other compiler's node of it", b.one("vim:gg/call norm<CR>;frame;asmdump:lit"), "15 norm(p[i]) + 76 CallExpr 'int'")
    t.check("its places written out, asked for", b.one("command:Show the IR's debug information (on or off);irdump;asmdump:grep:call norm")[-14:], "<15:35, 15:45>")


def test_reading(t):
    """An IR's own files, opened from the disk: colours, folds, the outline, and no compiler."""
    d = setup(t, there=())
    ir = os.path.join(t.here, "ir")
    for f in ("sum.ll", "sum.cpp.007t.gimple"):
        shutil.copy(os.path.join(ir, f), d)
    b = blit(t, d, d + "/sum.ll")
    b("settle")
    t.check("a .ll file's language", "LLVM IR" in b.one("statusdump"), True)
    t.check("its functions and blocks fold", b.one("command:Fold every block;frame;folddump").split(" | ")[0], "folds 12-24 13-24 28-70 29-35 37-39 41-44 46-54 56-62 64-70 79-82 84-87 89-184")
    t.check("its outline", b.one("command:Unfold every block;command:Show the file's outline;settle;finddump"), "pick [] 5 : >struct.Point  · struct _ZL5calls  · variable .str  · variable _Z4normRK5Point  · function _Z5totalPK5Pointi  · function")
    b("key:Escape;vim:gg/!37<CR>")
    t.check("a metadata node, defined far below its use", b.one("irdump"), "!37: defined 126, used 15, 1 lit")
    t.check("nothing named there", b.one("vim:gg;key:F12"), "blit: No name here to go to the definition of")
    b("open:%s/sum.cpp.007t.gimple;settle" % d)
    t.check("a GIMPLE dump's language", "GIMPLE" in b.one("statusdump"), True)
    t.check("a variable that is not defined in it", b.one("vim:gg/= calls<CR>w;key:F12"), "blit: calls is not defined in this file")
    t.check("its folds", b.one("vim:gg;command:Fold every block;frame;folddump").split(" | ")[0], "folds 2-18 22-65 31-59 69-75")


def test_no_compiler(t):
    d = setup(t, there=("g++",))
    b = blit(t, d, d + "/sum.cpp")
    b("irdump:open:LLVM IR")
    t.check("the compiler that is not there, named", b.one("asmdump"), "clang is not installed on %s." % t.machine)
    b("irdump:open:GIMPLE;vim:9G")
    t.check("and the other IR made all the same", called(t)[-1][:40], "g++ -S -fdump-tree-gimple-lineno=stdout ")
    # A build for another target: its own cross compiler, or none.
    d = setup(t, own="riscv64-unknown-elf-clang++", there=("clang++", "riscv64-unknown-elf-clang++", "riscv64-unknown-elf-g++-14"))
    b = blit(t, d, d + "/sum.cpp")
    b("irdump:open:GIMPLE")
    t.check("GIMPLE of a file Clang builds for another target: that target's GCC", called(t)[-1], "riscv64-unknown-elf-g++-14 -S -fdump-tree-gimple-lineno=stdout -o /dev/null -DX=1 -O1 sum.cpp")
    os.remove(t.path("bin/riscv64-unknown-elf-g++-14"))
    b = blit(t, d, d + "/sum.cpp")
    b("irdump:open:GIMPLE")
    t.check("none for it: said", b.one("asmdump"), "gcc is not installed on %s for riscv64-unknown-elf." % t.machine)
    t.write("sum/sum.cpp", "BROKEN\n")
    b = blit(t, d, d + "/sum.cpp")
    b("irdump:open:LLVM IR")
    t.check("a file that does not compile: the compiler's words", b.one("asmdump"), "sum.cpp:1:1: error: BROKEN")
    t.check("a file never saved", b.one("key:cmd+N;irdump:open:LLVM IR"), "blit: LLVM IR is made from the file on disk: save it first")


def test_elsewhere(t):
    """A file on another machine: its compilers asked there, and run there."""
    d = setup(t)
    t.write("home/.ssh/config", "Host box\n    HostName example.invalid\n")
    # (First on the PATH its login shell ends with: macOS's puts /usr/bin before what it was given.)
    t.write("there/.profile", 'PATH="%s:$PATH"\n' % t.path("bin"))
    b = t.blit("ssh://box%s/sum.cpp" % d, env={"BLIT_INIT": t.write("plain.lua", INIT), "BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.path("there"),
                                               "BLIT_FAKE_DOWN": t.path("down")})
    b("remotewait;vim:9G;irdump:open:LLVM IR")
    t.check("made there, by the compiler there", called(t)[-1], "clang++ -S -emit-llvm -g -fno-discard-value-names -o - -DX=1 -O1 sum.cpp")
    t.check("and linked to the file", b.one("asmdump"), "9: 14 15 16")


def test_gpu_code(t):
    """A HIP file's is its GPU code's, for the architecture its command names."""
    d = setup(t, there=("hipcc", "clang++"))
    shutil.copy(d + "/sum.cpp", d + "/sum.hip")
    t.write("sum/build/compile_commands.json", json.dumps([{"directory": d, "file": "sum.hip", "arguments": ["hipcc", "--offload-arch=gfx942", "-O1", "-c", "sum.hip", "-o", "sum.o"]}]))
    b = blit(t, d, d + "/sum.hip")
    b("irdump:open:LLVM IR")
    t.check("the device's alone", called(t)[-1], "hipcc -S -emit-llvm -g -fno-discard-value-names -o - --cuda-device-only --offload-arch=gfx942 -Rpass-analysis=kernel-resource-usage -O1 sum.hip")


def test_this_machines_own(t):
    """GCC's GIMPLE and Clang's LLVM IR from the compilers there are, no stand-ins."""
    found = []
    for form, tools, want in (("GIMPLE", ("g++-16", "g++-15", "g++-14"), "twice (int x)"), ("LLVM IR", ("clang++",), "@_Z5twicei(")):
        if not any(shutil.which(p) for p in tools):
            continue
        t.write("own/two.cpp", "int twice(int x) {\n    return 2 * x;\n}\n")
        b = t.blit(t.path("own/two.cpp"), env={"BLIT_INIT": t.write("plain.lua", INIT)})
        b("irdump:open:%s" % form)
        found.append(form)
        t.check("%s: the function in it" % form, want in b.one("asmdump:grep:" + want), True)
        t.check("%s: line 2 of the file has some of it" % form, len(b.one("vim:2G;asmdump")) > len("2:"), True)
    if not found:
        t.skip("neither GCC (as g++-16) nor Clang is here")
