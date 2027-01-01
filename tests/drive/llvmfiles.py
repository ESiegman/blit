"""LLVM IR and assembly files of their own (src/app/appasm.cpp, appmca.cpp):
an IR file's assembly made by llc with the target and options of its RUN line,
and an assembly file's instructions given straight to llvm-mca, for what its
RUN line, its compile command or its text says it is for. llc and llvm-mca are
stand-ins that note what they were given; the last test has the real ones.
"""

import json
import os
import re
import shutil

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"
ASSEMBLY = "command:Show the assembly beside the file;asmdump"
THROUGHPUT = "command:Analyze the throughput of the selected instructions (llvm-mca);settle;frame"
OPTIONS = "command:Change the compiler's options for the assembly…"

ADD = """; RUN: llc -mtriple=riscv32 -mattr=+m -verify-machineinstrs < %s | FileCheck %s --check-prefix=RV32
; RUN: llc -mtriple=riscv64 -O1 \\
; RUN:   -mcpu=sifive-u74 < %s | FileCheck %s --check-prefix=RV64
target triple = "x86_64-unknown-linux-gnu"

define i32 @scale(i32 %a, i32 %b) {
; RV32-LABEL: scale:
; RV64-LABEL: scale:
  %r = mul i32 %a, %b
  ret i32 %r
}
"""
PLAIN = """target datalayout = "e-m:e-i64:64"
target triple = "aarch64-unknown-linux-gnu"

define i32 @scale(i32 %a, i32 %b) {
  %r = mul i32 %a, %b
  ret i32 %r
}
"""
RISCV = """# The dot product of two arrays of ints, by hand.
\t.text
\t.globl\tdot
dot:
\tli\ta3, 0
\tbeqz\ta2, 2f
1:\tlw\tt0, 0(a0)\t# the next of each
\tlw\tt1, 0(a1)
\tmul\tt0, t0, t1
\taddw\ta3, a3, t0
\taddi\ta0, a0, 4; addi\ta1, a1, 4
\taddi\ta2, a2, -1
\tbnez\ta2, 1b
2:\tmv\ta0, a3
\tret
"""
LOOP = ["lw\tt0, 0(a0)", "lw\tt1, 0(a1)", "mul\tt0, t0, t1", "addw\ta3, a3, t0", "addi\ta0, a0, 4", "addi\ta1, a1, 4", "addi\ta2, a2, -1", "bnez\ta2, .L1b"]
X86 = """\t.globl\tsum
sum:
\txorl\t%eax, %eax
.Lnext:
\taddl\t(%rdi), %eax\t# the next
\taddq\t$4, %rdi
\tdecq\t%rsi
\tjnz\t.Lnext
\tret
"""
# As LLVM's own tests of llvm-mca are: no label, its CPU and views named.
TESTED = """# RUN: llvm-mca -mtriple=x86_64-unknown-unknown -mcpu=btver2 -iterations=5 -noalias=false < %s | FileCheck %s
# RUN: llvm-mca -mtriple=x86_64-unknown-unknown -mcpu=znver4 < %s | FileCheck %s

vaddps %xmm0, %xmm1, %xmm2
vmulps %xmm2, %xmm2, %xmm3

# CHECK: Iterations: 5
"""
LLC = """#!/bin/sh
echo "llc $*" >> "@KEPT@/log"
printf '\\t.text\\nscale:\\n\\tmul\\ta0, a0, a1\\n\\tret\\n'
"""
MCA = """#!/bin/sh
echo "llvm-mca $*" >> "@KEPT@/log"
for f; do :; done
cat "$f" > "@KEPT@/input"
if grep -q nosuch "$f"; then
  echo "$f:$(grep -n nosuch "$f" | cut -d: -f1):2: error: invalid instruction mnemonic 'nosuch'" >&2
  exit 1
fi
cat "@HERE@/cputune/zen5-mca.txt"
"""


def setup(t, tools=("llc", "llvm-mca")):
    d = t.path("code")
    for name, text in (("add.ll", ADD), ("plain.ll", PLAIN), ("dot.s", RISCV), ("sum.S", X86), ("tested.s", TESTED)):
        t.write("code/" + name, text)
    t.write("kept/log", "")
    os.makedirs(t.path("bin"), exist_ok=True)
    for tool in ("sh", "cat", "grep", "cut", "uname", "env"):
        if not os.path.exists(t.path("bin", tool)):
            os.symlink(shutil.which(tool), t.path("bin", tool))
    for name, text in (("llc", LLC), ("llvm-mca", MCA)):
        if name in tools:
            t.write("bin/" + name, text.replace("@KEPT@", t.path("kept")).replace("@HERE@", t.here), 0o755)
    return d


def blit(t, d, name, lua=""):
    b = t.blit(d + "/" + name, size="1800x900", cwd=d, env={"BLIT_INIT": t.write("plain.lua", INIT + lua), "PATH": t.path("bin"), "SHELL": "/bin/sh"})
    b("workdir:" + d + ";frame")
    return b


def asked(t, b, script):
    """What a script had run: each command line, the files left out."""
    with open(t.path("kept/log")) as f:
        had = len(f.read().splitlines())
    b(script)
    with open(t.path("kept/log")) as f:
        return [re.sub(r" /\S+$", "", l) for l in f.read().splitlines()[had:]]


def given(t):
    with open(t.path("kept/input")) as f:
        return f.read().splitlines()


def titled(b, heading):
    tabs = b("dump")[-1]
    return heading if re.search(r"[\[ ]" + re.escape(heading) + r"[*\] ]", tabs) else tabs


def report(t, name):
    with open(t.path("cache/mca/%s throughput.txt" % name)) as f:
        return f.read().split("\n")


VIEWS = " -iterations=100 -bottleneck-analysis -timeline -timeline-max-iterations=3"
LATER = " -bottleneck-analysis -timeline -timeline-max-iterations=3"


def test_ir_as_its_run_line(t):
    d = setup(t)
    b = blit(t, d, "add.ll")
    t.check("the first RUN line's target and options", asked(t, b, "vim:9G;" + ASSEMBLY), ["llc -O2 -mtriple=riscv32 -mattr=+m -verify-machineinstrs -o -"])
    t.check("shown", b.one("asmdump:grep:mul").split(), ["mul", "a0,", "a0,", "a1"])
    heading = "Assembly: add.ll (llc -O2 -mtriple=riscv32 -mattr=+m -verify-machineinstrs, RUN line 1)"
    t.check("its heading", titled(b, heading), heading)
    # llvm-mca on it: for that target.
    t.check("its throughput", asked(t, b, "command:Go to the split on the right;" + THROUGHPUT), ["llvm-mca -mtriple=riscv32 -mcpu=sifive-e76 -mattr=+m" + VIEWS])
    t.check("its report's heading", report(t, "add.ll")[1].startswith("add.ll (llc -O2 -mtriple=riscv32"), True)


def test_the_run_line_the_cursor_is_on(t):
    d = setup(t)
    b = blit(t, d, "add.ll")
    b("vim:9G;" + ASSEMBLY)
    second = "llc -mtriple=riscv64 -O1 -mcpu=sifive-u74 -o -"
    t.check("on the second's second line", asked(t, b, "vim:3G;" + ASSEMBLY), [second])
    heading = "Assembly: add.ll (llc -mtriple=riscv64 -O1 -mcpu=sifive-u74, RUN line 2)"
    t.check("its heading", titled(b, heading), heading)
    t.check("and as the file is saved", asked(t, b, "vim:9G;key:End;text: ;save;settle;asmdump"), [second])
    t.check("asked for from elsewhere: as it was", asked(t, b, ASSEMBLY), [second])
    # The options set for the file take the place of the RUN line's own.
    calls = asked(t, b, OPTIONS + ";text:-O3 -mattr=+v;key:Return;settle;asmdump")
    t.check("options set for it", calls, ["llc -mtriple=riscv64 -O3 -mcpu=sifive-u74 -mattr=+v -o -"])


def test_ir_with_no_run_line(t):
    d = setup(t)
    b = blit(t, d, "plain.ll")
    t.check("for the target the file names", asked(t, b, ASSEMBLY), ["llc -O2 -mtriple=aarch64-unknown-linux-gnu -o -"])
    t.check("its heading", titled(b, "Assembly: plain.ll (llc -O2)"), "Assembly: plain.ll (llc -O2)")


def test_assembly_by_hand(t):
    d = setup(t)
    b = blit(t, d, "dot.s")
    t.check("a RISC-V file: read as one", asked(t, b, "vim:9G;" + THROUGHPUT), ["llvm-mca -mtriple=riscv64-unknown-linux-gnu -mcpu=sifive-u74 -mattr=+m,+a,+f,+d,+c,+v,+zba,+zbb,+zbs" + VIEWS])
    t.check("the loop the cursor is in", given(t), LOOP)
    t.check("what it comes to", "dot.s, lines 7–13, read as RISC-V (RV64) for sifive-u74: 3.03 cycles an iteration (at best 1.00)" in b.last("toastdump"), True)
    said = report(t, "dot.s")
    t.check("its report", (said[0].startswith("llvm-mca -mtriple=riscv64"), said[1]), (True, "dot.s (read as RISC-V (RV64) for sifive-u74), lines 7–13:"))
    t.check("the lines chosen alone", (len(asked(t, b, "open:%s/dot.s;vim:8GVj;%s;vim:<Esc>" % (d, THROUGHPUT))), given(t)), (1, LOOP[1:3]))
    # An x86 one, opened and asked for at once: the first block with instructions.
    calls = asked(t, b, "open:%s/sum.S;%s" % (d, THROUGHPUT))
    t.check("an x86 file", [re.sub("-mcpu=(native|x86-64) ", "", c) for c in calls], ["llvm-mca -mtriple=x86_64-unknown-linux-gnu" + VIEWS])
    t.check("its first block", given(t), ["xorl\t%eax, %eax"])
    # A CPU named for the file.
    b("open:%s/dot.s;%s;text:-mcpu=sifive-u74;key:Return;settle" % (d, OPTIONS))
    t.check("a CPU set for it", asked(t, b, THROUGHPUT), ["llvm-mca -mtriple=riscv64-unknown-linux-gnu -mcpu=sifive-u74" + VIEWS])


def test_lines_chosen_without_vim(t):
    d = setup(t)
    b = blit(t, d, "dot.s", "blit.opt.editor.modal = false\n")
    calls = asked(t, b, ";".join(["key:Down"] * 7 + ["key:shift+Down"] * 2) + ";" + THROUGHPUT)
    t.check("the lines selected alone", (len(calls), given(t)), (1, LOOP[1:3]))


def test_lines_chosen_in_the_assembly_beside(t):
    d = setup(t)
    b = blit(t, d, "add.ll")
    b("vim:9G;" + ASSEMBLY + ";command:Go to the split on the right")
    asked(t, b, "vim:gg/mul<CR>V;" + THROUGHPUT)
    t.check("Visual mode's line alone", [l.split() for l in given(t)], [["mul", "a0,", "a0,", "a1"]])


def test_assembly_as_its_run_line(t):
    d = setup(t)
    b = blit(t, d, "tested.s")
    t.check("the RUN line's target, options and views", asked(t, b, "vim:4G;" + THROUGHPUT), ["llvm-mca -mtriple=x86_64-unknown-unknown -mcpu=btver2 -iterations=5 -noalias=false" + LATER])
    t.check("the file's instructions", given(t), ["vaddps %xmm0, %xmm1, %xmm2", "vmulps %xmm2, %xmm2, %xmm3"])
    t.check("its report", report(t, "tested.s")[1], "tested.s (RUN line 1), lines 4–5:")
    t.check("the one the cursor is on", asked(t, b, "open:%s/tested.s;vim:2G;%s" % (d, THROUGHPUT)), ["llvm-mca -mtriple=x86_64-unknown-unknown -mcpu=znver4" + VIEWS])


def test_assembly_as_its_project_builds_it(t):
    d = setup(t)
    t.write("code/build/compile_commands.json", json.dumps([{"directory": d, "file": "dot.s", "arguments": ["riscv32-esp-elf-gcc", "-march=rv32imc", "-c", "dot.s", "-o", "dot.o"]}]))
    b = blit(t, d, "dot.s")
    t.check("its compile command's target", asked(t, b, "vim:9G;" + THROUGHPUT), ["llvm-mca -mtriple=riscv32-unknown-elf -mcpu=sifive-e76 -mattr=+m,+c" + VIEWS])
    t.check("its report", report(t, "dot.s")[1], "dot.s (its compile command), lines 7–13:")


def test_what_cannot_be(t):
    d = setup(t, tools=("llvm-mca",))
    t.write("code/odd.s", "\tnop\n")
    t.write("code/data.s", "\t.data\nx:\t.word 1\n\t.option norvc\n")
    t.write("code/wrong.s", X86.replace("\tdecq", "\tnosuch"))
    b = blit(t, d, "wrong.s")
    b("vim:6G;" + THROUGHPUT)
    t.check("an error on the file's own line", "llvm-mca on wrong.s: line 7: invalid instruction mnemonic 'nosuch'" in b.last("toastdump"), True)
    b("open:%s/odd.s;%s" % (d, THROUGHPUT))
    t.check("no telling what it is for", "What CPU it is for is not told by its text" in b.last("toastdump"), True)
    b("open:%s/data.s;%s" % (d, THROUGHPUT))
    t.check("nothing but data", "No instructions there" in b.last("toastdump"), True)
    t.check("its assembly", b.last("open:%s/odd.s;%s" % (d, ASSEMBLY)).startswith("This file is assembly already"), True)
    if not any(os.path.exists(f + "/llc") for f in ("/opt/homebrew/opt/llvm/bin", "/usr/local/opt/llvm/bin", "/opt/rocm/llvm/bin", "/usr/lib/llvm/bin")):
        t.check("no llc", b.last("open:%s/add.ll;%s" % (d, ASSEMBLY)).startswith("llc is not installed on this "), True)


def test_the_real_ones(t):
    # LLVM's own, where they are: an IR file's assembly for its RUN line's
    # target, and a RISC-V and an x86 file modelled.
    folders = os.environ["PATH"].split(":") + ["/opt/homebrew/opt/llvm/bin", "/usr/local/opt/llvm/bin"] + ["/usr/lib/llvm-%d/bin" % v for v in range(24, 17, -1)]
    at = next((f for f in folders if all(os.access(os.path.join(f, p), os.X_OK) for p in ("llc", "llvm-mca"))), None)
    if not at:
        t.skip("no llc and llvm-mca (LLVM's)")
    d = setup(t, tools=())
    for p in ("llc", "llvm-mca"):
        os.symlink(os.path.join(at, p), t.path("bin", p))
    b = blit(t, d, "add.ll")
    b("vim:9G;" + ASSEMBLY)
    if "no targets" in b.one("asmdump") or "unable to get target" in b.one("asmdump"):
        t.skip("an LLVM without RISC-V")
    t.check("riscv32's multiplication", re.sub(r"\s+", " ", b.one("asmdump:grep:mul")).strip(), "mul a0, a0, a1")
    b("command:Go to the split on the right;" + THROUGHPUT)
    t.check("modelled", re.search(r"cycles an iteration \(at best [0-9.]+\) · IPC [0-9.]+", b.last("toastdump")) is not None, True)
    for name, line, what in (("dot.s", 9, "dot.s, lines 7–13, read as RISC-V (RV64) for sifive-u74: "), ("sum.S", 6, "sum.S, lines 5–9, read as x86-64 for "), ("tested.s", 4, "tested.s, lines 4–5: ")):
        b("open:%s/%s;vim:%dG;%s" % (d, name, line, THROUGHPUT))
        said = b.last("toastdump")
        t.check(name, re.search(re.escape(what) + r"(this [^:]*: |LLVM[^:]*: )?[0-9.]+ cycles an iteration \(at best [0-9.]+\) · IPC [0-9.]+", said) is not None or said, True)
        t.check(name + "'s timeline", "Timeline view:" in report(t, name), True)
