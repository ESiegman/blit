"""Stepping through a compiler's passes (src/app/apppasses.cpp): the same C++
file through LLVM's passes, with a plugin's among them, and through GCC's, by
the same steps; an MLIR file through its tool's, and a GCC dump file with the
others beside it. The compilers are stand-ins that note how they were called
and print what the real ones did (tests/ir/passes: Clang 22, GCC 16 and
mlir-opt 22).
"""

import json
import os
import shutil

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"
STEP = "command:Step through the compiler's passes…"

CLANG = """#!/bin/sh
case "$*" in
  *--version*) echo "clang version 22.1.8"; echo "Target: x86_64-pc-linux-gnu"; exit;;
esac
echo "${0##*/} $*" >> "@LOG@"
grep -q BROKEN scale.cpp && { echo "clang++: warning: an unused option"; echo "scale.cpp:1:1: error: BROKEN"; exit 1; } >&2
case "$*" in
  *-print-inst-debug-locs*) grep -q OLD scale.cpp && { echo "Unknown command line argument '-print-inst-debug-locs'"; exit 1; } >&2;;
esac
if grep -q CRASH scale.cpp; then { sed '/After ReassociatePass/,$d' "@IR@/llvm.txt"; echo 'Running pass "reassociate" on function "_Z5totalPKii"'; } >&2; exit 134; fi
sed '/^@@ end/,$d' "@IR@/llvm.txt" >&2
sed '1,/^@@ end/d' "@IR@/llvm.txt"
"""
GCC = """#!/bin/sh
case "$*" in
  *--version*) echo "${0##*/} (GCC) 16.1.0"; echo "Copyright (C) 2026 Free Software Foundation, Inc."; exit;;
esac
all="${0##*/} $*"; echo "${all%% -o *}" >> "@LOG@"
while [ $# -gt 0 ]; do [ "$1" = -o ] && out=${2%.s}; shift; done
for f in "@IR@"/gcc/scale.cpp.*; do cat "$f" > "$out.cpp.${f##*/scale.cpp.}"; done
"""
MLIR = """#!/bin/sh
echo "${0##*/} $*" >> "@LOG@"
cat "@IR@/mlir.txt" >&2
"""


def setup(t, own="clang++"):
    """A project of scale.cpp, built by `own`: its folder."""
    ir = os.path.join(t.here, "ir", "passes")
    d = t.path("scale")
    for name in ("scale.cpp", "scale.mlir"):
        with open(os.path.join(ir, name)) as f:
            t.write("scale/" + name, f.read())
    t.write("scale/build/compile_commands.json", json.dumps([{"directory": d, "file": "scale.cpp", "arguments": [own, "-O1", "-fpass-plugin=stamp.so", "-c", "scale.cpp", "-o", "scale.o"] if own == "clang++" else [own, "-O1", "-c", "scale.cpp"]}]))
    # (Their folder is the whole PATH, so that this machine's own compilers are not found.)
    os.makedirs(t.path("bin"), exist_ok=True)
    for tool in ("sh", "head", "cat", "grep", "uname", "env", "mktemp", "rm", "tail", "sed"):
        if not os.path.exists(t.path("bin", tool)):
            os.symlink(shutil.which(tool), t.path("bin", tool))
    for name, text in (("clang++", CLANG), ("g++", GCC), ("mlir-opt", MLIR)):
        t.write("bin/" + name, text.replace("@LOG@", t.path("log")).replace("@IR@", ir), 0o755)
    return d


def blit(t, d, *files):
    return t.blit(*files, cwd=d, env={"BLIT_INIT": t.write("plain.lua", INIT), "PATH": t.path("bin"), "SHELL": "/bin/sh"})


def called(t):
    with open(t.path("log")) as f:
        return f.read().splitlines()


def changes(b):
    """Each step of the list that changed something, the one on show between > and <; without the heading."""
    return b.one("passdump").split(": ", 1)[1].split(" ")


def on(b):
    """The step on show, as the list has it."""
    return next(x for x in changes(b) if x.startswith(">"))


def test_a_plugins_pass(t):
    d = setup(t)
    b = blit(t, d, d + "/scale.cpp")
    t.check("whose passes", b.one("vim:6G;" + STEP + ";finddump"), "pick [] 3 : >LLVM's passes MLIR's passes (ClangIR) GCC's passes")
    b("key:Return")
    had = changes(b)
    t.check("asked with the file's own command", called(t)[-1], "clang++ -S -emit-llvm -g -fno-discard-value-names -mllvm -print-changed -o - -O1 -fpass-plugin=stamp.so scale.cpp -mllvm -print-loop-func-scope -mllvm -print-inst-debug-locs")
    t.check("the cursor's function, whose passes, how many", b.one("passdump").split(":")[0], "total(int const*, int) (clang++, build) 104")
    t.check("at the first that changed it", had[:3], [">SimplifyCFGPass+3-9<", "SROAPass+8-27", "GlobalOptPass+2-2"])
    t.check("the plugin's, by its name, last", had[-1], "StampTheReturns+2-1")
    t.check("every one that ran is listed", len(b.one("passdump:all").split(": ", 1)[1].split(" ")) > 104, True)
    t.check("the next that changed it", [b("key:];key:P")[-1:], on(b)][1], ">SROAPass+8-27<")
    t.check("and back, by its command", [b("command:Go to the previous pass that changed something"), on(b)][1], ">SimplifyCFGPass+3-9<")
    b("command:Go to the previous pass that changed something")
    t.check("before it, none", on(b), ">SimplifyCFGPass+3-9<")
    b("vim:/Stamp<CR>")
    t.check("the list's cursor on one: its change", b.one("frame;passdump:ir"), "207 StampTheReturns: scale.cpp|-7 ret i32 %s.0.lcssa|+ %stamped = xor i32 %s.0.lcssa, 42|+7 ret i32 %stamped")
    b("key:Return")
    t.check("Enter goes to the IR, at the change", b("docdump")[-1].lstrip("> |"), "ret i32 %s.0.lcssa")
    t.check("its line goes with the source's", b.one("frame;asmdump:panes"), "7 | LLVM IR: 13 15")
    t.check("a name's definition", b("key:];key:C;vim:/%stamped$<CR>;key:F12;docdump")[-1].lstrip("> "), "|%stamped = xor i32 %s.0.lcssa, 42")
    b("command:Show the lines a pass removed (on or off)")
    t.check("without what it removed", b.one("passdump:ir"), "207 StampTheReturns: scale.cpp|+ %stamped = xor i32 %s.0.lcssa, 42|+7 ret i32 %stamped")
    b("command:Show the lines a pass removed (on or off);key:[;key:P")
    t.check("the pass before, from the IR", on(b), ">SimplifyCFGPass+2-5<")


def test_any_two_steps(t):
    d = setup(t)
    b = blit(t, d, d + "/scale.cpp")
    b("vim:6G;passdump:open:LLVM;vim:/Stamp<CR>;frame")
    t.check("the steps to compare with", b.one("command:Compare the IR with another pass's…;finddump")[:59], "pick [] 30 : >The step before it 0  The IR the passes get 9")
    b("text:InstSimplify;key:Return")
    out = b.one("passdump:ir").split("|")
    t.check("compared with an earlier one", [out[0], "+ %stamped = xor i32 %s.0.lcssa, 42" in out, "-7 br label %for.cond.cleanup" in out], ["170 → 207 StampTheReturns: scale.cpp", True, True])
    b("vim:gg/InstCombine<CR>;key:M;frame;key:Down;frame")
    t.check("m: with this one, wherever the cursor goes", b.one("passdump:ir").split("|")[0], "27 → 28 SimplifyCFGPass: scale.cpp")
    b("key:Up;key:M")
    t.check("m again: with the one before each", b.one("passdump:ir").split("|")[0], "27 InstCombinePass: scale.cpp")


def test_the_pass_of_a_line(t):
    d = setup(t)
    b = blit(t, d, d + "/scale.cpp")
    b("vim:6G;passdump:open:LLVM;passdump")
    b("command:Find the pass that added or removed a line…;text:xor i32;key:Return")
    t.check("the one that added it", [on(b), b.one("passdump:ir").split("|")[0]], [">StampTheReturns+2-1<", "207 StampTheReturns: scale.cpp"])
    t.check("one there from the start, and what removed it", b.one("command:Find the pass that added or removed a line…;key:cmd+a;text:%s = alloca;key:Return;finddump"), "pick [] 2 : >there before the passes: %s = alloca i32, align 4 - 10 SROAPass: %s = alloca i32, align 4")
    b("key:Down;key:Return")
    t.check("chosen", on(b), ">SROAPass+8-27<")
    t.check("no such line", b.one("command:Find the pass that added or removed a line…;key:cmd+a;text:nowhere;key:Return;settle;finddump"), "input [nowhere] (No pass added or removed a line with nowhere, and there was none before them) 0 :")
    t.check("the functions", b.one("command:Choose the function whose passes are shown…;finddump"), "pick [] 5 : The whole file >total(int const*, int) twice(int) clear(int*, int) what is in no function")
    b("text:clear;key:Return")
    t.check("another's passes", b.one("passdump").split(": ")[0], "clear(int*, int) (clang++, build) 100")
    b("command:Choose the function whose passes are shown…;text:whole;key:Return")
    t.check("the whole file's", b.one("passdump").split(": ")[0], "the whole file (clang++, build) 215")


def test_saved_and_failed(t):
    d = setup(t)
    b = blit(t, d, d + "/scale.cpp")
    b("vim:6G;passdump:open:LLVM;vim:/Stamp<CR>;frame")
    n = len(called(t))
    b("command:Go to the split on the left;vim:Go// OLD<Esc>;save;passdump")
    t.check("recorded again as the file is saved, by an older compiler without the newer options", [x.split(" -o - ")[1] for x in called(t)[n:]], ["-O1 -fpass-plugin=stamp.so scale.cpp -mllvm -print-loop-func-scope -mllvm -print-inst-debug-locs", "-O1 -fpass-plugin=stamp.so scale.cpp"])
    t.check("on the same pass", on(b), ">StampTheReturns+2-1<")
    b("vim:cc// CRASH<Esc>;save;passdump")
    t.check("a compiler that stops in a pass: those before it, at the last", changes(b)[-2:], ["InstCombinePass+3-3", ">AlwaysInlinerPass<"])
    t.check("and what it said", b("command:Go to the split on the right;vim:G;docdump")[-1], '> |Running pass "reassociate" on function "_Z5totalPKii"')
    b("command:Go to the split on the left;vim:cc// BROKEN<Esc>;save")
    t.check("a file that does not compile", b.one("passdump"), "scale.cpp:1:1: error: BROKEN")
    b("vim:cc// Good<Esc>;save;passdump")
    t.check("and once it does", [len(changes(b)) > 20, on(b)], [True, ">AlwaysInlinerPass<"])


def test_gcc(t):
    d = setup(t, "g++")
    b = blit(t, d, d + "/scale.cpp")
    b("vim:6G;passdump:open:GCC")
    t.check("GCC's, the same way", changes(b), [">cfg+23-18<", "ssa+18-12", "forwprop1+3-7", "inline+13-8", "fre3+1-5", "ivopts+35-17", "optimized+8-20", "expand+85-40", "vregs+16-16", "combine+56-56", "final+54-58"])
    t.check("asked with the file's own command", called(t)[-1], "g++ -S -fdump-tree-all-lineno -fdump-ipa-all-lineno -fdump-rtl-all -fdump-noaddr -fdump-unnumbered-links -O1 scale.cpp")
    b("key:];key:P;key:];key:P;key:];key:P")
    out = b.one("passdump:ir").split("|")
    t.check("the inliner's change: its call gone, the function's own line there", [out[0], "-6 _15 = twice (_4);" in out, "+2 _13 = _4 * 2;" in out], ["6 inline: scale.cpp", True, True])
    t.check("the pass that removed a line", b.one("command:Find the pass that added or removed a line…;key:cmd+a;text:_15 = twice;key:Return;finddump;key:Escape"), "pick [] 2 : >+ 2 ssa: _15 = twice (_4); - 6 inline: _15 = twice (_4);")
    # One of the dumps GCC left, opened: the others are beside it.
    b = blit(t, d, os.path.join(t.here, "ir", "passes", "gcc", "scale.cpp.125t.fre3"))
    n = len(called(t))
    b(STEP)
    t.check("a dump file's, with no compiler", [b.one("passdump").split(" ssa")[0], len(called(t)) - n], ["the whole file (recorded) 14: >cfg+46-32<", 0])


def test_an_irs_own_file(t):
    d = setup(t)
    b = blit(t, d, d + "/scale.mlir")
    b(STEP + ";key:Return;passdump")
    t.check("an MLIR file's, by its RUN line's command", called(t)[-1].split(" --mlir")[0], "mlir-opt " + d + "/scale.mlir --canonicalize --cse --convert-scf-to-cf")
    t.check("its passes", b.one("passdump"), "the whole file (mlir-opt) 3: >CanonicalizerPass+0-1< CSEPass+1-2 SCFToControlFlowPass+11-6")
    b("vim:/SCF<CR>;frame")
    out = b.one("passdump:ir").split("|")
    t.check("one's change", [out[0], "+7 cf.cond_br %2, ^bb2, ^bb3" in out, "-12 scf.yield %3 : i32" in out], ["3 SCFToControlFlowPass: scale.mlir", True, True])
    # A recording made elsewhere.
    b = blit(t, d, os.path.join(t.here, "ir", "passes", "llvm.txt"))
    b(STEP)
    t.check("a log of -print-changed", b.one("passdump").split("<")[0], "the whole file (recorded) 215: >InferFunctionAttrsPass+2-2")
