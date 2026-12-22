"""Compiler definition files (src/app/appcompdefs.cpp, src/editor/compdefs.hpp):
LLVM's TableGen (.td) and GCC's machine descriptions (.md in a GCC tree),
on the small compilers of tests/compdefs, each with RISC-V and MSP430 and a
build beside its source. Their colours; an entry followed to the code
generated from it and back; Go to the definition (F12, gd, a Cmd+click)
with no language server; what an entry expands to, by a stand-in for
llvm-tblgen and by the real one where it is installed; a build kept
elsewhere (compiler.builds); and what is said where something is missing.
"""

import os
import re
import shutil

INIT = "blit.opt.git.enabled = false\nblit.opt.editor.restore = false\nblit.opt.lsp.enabled = false\nblit.opt.editor.modal = false\n"
GO = "command:Go between a compiler definition and its generated code;settle"
EXPAND = "command:Show what the compiler definition expands to;settle"
PATH = "/usr/bin:/bin"

RV = "llvm/lib/Target/RISCV/RISCVInstrInfo.td"
MSP = "llvm/lib/Target/MSP430/MSP430InstrInfo.td"
INC = "llvm/build/lib/Target/RISCV/RISCVGenInstrInfo.inc"
RVMD = "gcc/gcc/config/riscv/riscv.md"


def setup(t, more=""):
    """The trees and their builds; a stand-in for llvm-tblgen that prints
    what the real one does of RISC-V's, and logs what it is asked."""
    src = os.path.join(t.here, "compdefs")
    for name, to, tree in (("llvm", "llvm", ""), ("llvm-build", "llvm/build", "llvm"), ("gcc", "gcc", ""), ("gcc-build-riscv", "gcc/build-riscv", "gcc"), ("gcc-build-msp430", "gcc/build-msp430", "gcc")):
        for d, _, files in os.walk(os.path.join(src, name)):
            for f in files:
                with open(os.path.join(d, f)) as g:
                    text = g.read().replace("@SOURCE@", t.path("w", tree))
                t.write(os.path.join("w", to, os.path.relpath(d, os.path.join(src, name)), f), text)
    t.write("bin/llvm-tblgen", '#!/bin/sh\necho "$@" >> "%s"\ncase "$*" in *RISCV.td) cat "%s";; *) echo "MSP430.td:1:1: error: not this one" >&2; exit 1;; esac\n' % (t.path("asked"), os.path.join(src, "records.txt")), 0o755)
    # (Tools of blit's own that are looked for on the PATH: a home with none.)
    os.makedirs(t.path("home"), exist_ok=True)
    os.makedirs(t.path("nobin"), exist_ok=True)
    for tool in ("sh", "cat", "ls", "uname", "env"):
        if not os.path.exists(t.path("nobin", tool)):
            os.symlink(shutil.which(tool, path=PATH), t.path("nobin", tool))
    t.init(INIT + more)
    return t.path("w")


def run(t, script, file, tblgen=True, init=None):
    """What a run said, the test's folder written ~."""
    env = {"PATH": (t.path("bin") + ":" + PATH) if tblgen else t.path("nobin")}
    if init:
        env["BLIT_INIT"] = init
    out = t.once("workdir:%s;frame;%s" % (t.path("w"), script), t.path("w", file), size="1600x900", env=env)
    return [re.sub(r"^blit: ", "", l).replace(t.dir, "~") for l in out]



def where(t, script, file, **kw):
    """The place gone to: "FILE | Ln L, Col C"."""
    got = [l for l in run(t, script + ";frame;statusdump", file, **kw) if " | Ln " in l]
    return re.sub(r"^(?:.*/)?([^/ ]+)[^|]*(\| Ln \d+, Col \d+).*", r"\1 \2", got[-1]) if got else "nowhere"


def said(t, script, file, **kw):
    out = run(t, script, file, **kw)
    return out[-1] if out else ""


def expansion(t, name):
    """What an entry was expanded to, as blit wrote it."""
    with open(os.path.join(t.env["BLIT_CACHE_DIR"], "compdefs", name)) as f:
        return f.read()


def line_of(t, file, text):
    with open(t.path("w", file)) as f:
        for i, l in enumerate(f, 1):
            if text in l:
                return i, l.index(text) + 1
    raise AssertionError("no %r in %s" % (text, file))


def to(t, file, text, into=0):
    """The cursor on the first `text` of a file."""
    l, c = line_of(t, file, text)
    return "key:cmd+p;text::%d;key:Return;key:Home;" % l + "key:Right;" * (c - 1 + into)


def test_which_files(t):
    setup(t)
    lang = "lua:print('[' .. (blit.info(0).language or '') .. ']')"
    t.write("w/notes.md", "# Notes\n\nWords.\n")
    t.check("a .td file", said(t, lang, RV), "[tablegen]")
    t.check("a .md file of GCC's", said(t, lang, RVMD), "[gccmd]")
    t.check("one that starts with a definition", said(t, lang, "gcc/gcc/config/riscv/predicates.md"), "[gccmd]")
    t.check("any other .md file is Markdown", said(t, lang, "notes.md"), "[markdown]")
    t.check("their names in the status bar", [re.sub(r".*LF ", "", run(t, "statusdump", f)[-1]).replace(" (no colours)", "") for f in (RV, RVMD)], ["TableGen", "GCC machine description"])


def test_colours_of_gccs(t):
    # The grammar is blit's own: there with nothing installed.
    setup(t)
    kinds = run(t, "frame;tokensdump", RVMD)[-1].split(" ")
    t.check("a machine description's colours", [k for k in ("comment", "keyword", "string", "function", "constant") if not any(re.match(k + r"(\.|$)", x) for x in kinds)], [])


def test_outline_of_gccs(t):
    setup(t)
    got = run(t, "command:Show the file's outline;finddump", RVMD)[-1]
    t.check("its definitions in the outline, a nameless one by its kind", [n for n in ("add<mode>3", "*addsi3_extended", "define_split", "unspec") if n not in got], [])


def test_colours_of_tablegen(t):
    setup(t)
    t.grammar("tablegen")
    kinds = run(t, "frame;tokensdump", RV)[-1].split(" ")
    t.check("TableGen's colours", [k for k in ("comment", "keyword", "string", "type", "number") if not any(re.match(k + r"(\.|$)", x) for x in kinds)], [])


def test_to_the_generated_code(t):
    setup(t)
    got = run(t, to(t, RV, "def ADDI", 5) + GO + ";finddump;findheading", RV)
    t.check("ADDI's code listed, the place the generator says first", got[-2], "pick [] 5 : >ADDI = 1, // RISCVInstrInfo.td:12 4242U, // ADDI case RISCV::ADDI: // ADDI /* 4 */ \"ADDI\\000\"")
    t.check("of what, said", got[-1], "Generated from def ADDI")
    t.check("one chosen", where(t, to(t, RV, "def ADDI", 5) + GO + ";key:Return", RV), "RISCVGenInstrInfo.inc | Ln 12, Col 5")
    t.check("and back to where it was asked", where(t, to(t, RV, "def ADDI", 5) + GO + ";key:Return;keyof:Go back", RV), "RISCVInstrInfo.td | Ln 12, Col 6")
    t.check("another one typed for", where(t, to(t, RV, "defm VADD_V", 6) + GO + ";text:vadd_vx;key:Return", RV), "RISCVGenInstrInfo.inc | Ln 14, Col 5")
    t.check("MSP430's: a multiclass's def, for each that uses it", where(t, to(t, MSP, "def 16rr", 5) + GO + ";text:xor;key:Return", MSP), "MSP430GenInstrInfo.inc | Ln 15, Col 5")
    t.check("GCC's RISC-V, by the iterator's names", where(t, to(t, RVMD, "add<mode>3", 1) + GO + ";text:gen_adddf3;key:Return", RVMD), "insn-emit.cc | Ln 13, Col 1")
    M = "gcc/gcc/config/msp430/msp430.md"
    t.check("GCC's MSP430, in its own build", where(t, to(t, M, "add<mode>3", 1) + GO + ";text:gen_addhi3;key:Return", M), "insn-emit.cc | Ln 13, Col 1")
    t.check("the keys", where(t, to(t, RV, "def ADDI", 5) + "text:\\;text:c;text:H;text:g;settle;key:Return", RV, init=t.write("vim.lua", INIT.replace("modal = false", "modal = true"))), "RISCVGenInstrInfo.inc | Ln 12, Col 5")


def test_back_to_the_definition(t):
    setup(t)
    t.check("from a name in the generated code", where(t, to(t, INC, "VADD_VX", 2) + GO, INC), "RISCVInstrInfo.td | Ln 27, Col 6")
    t.check("from the place written on the line", where(t, to(t, INC, "ADDI  ") + "key:Home;" + GO, INC), "RISCVInstrInfo.td | Ln 12, Col 1")
    out = "gcc/build-riscv/gcc/insn-output.cc"
    t.check("GCC's: from inside a function, by the place above it", where(t, to(t, out, "return which", 1) + GO, out), "riscv.md | Ln 23, Col 1")
    codes = "gcc/build-riscv/gcc/insn-codes.h"
    t.check("GCC's: from a name", where(t, to(t, codes, "CODE_FOR_adddf3", 3) + GO, codes), "riscv.md | Ln 15, Col 15")


def test_go_to_the_definition(t):
    setup(t)
    t.check("F12, no server: the class", where(t, to(t, RV, "ALU_ri<0b000", 2) + "key:F12;settle", RV), "RISCVInstrInfo.td | Ln 8, Col 7")
    t.check("in a file it includes", where(t, to(t, RV, ": Instruction", 4) + "key:F12;settle", RV), "Target.td | Ln 2, Col 7")
    vim = t.write("vim.lua", INIT.replace("modal = false", "modal = true"))
    t.check("gd in a machine description: the predicate", where(t, to(t, RVMD, "arith_operand", 2) + "text:gd;settle", RVMD, init=vim), "predicates.md | Ln 1, Col 20")
    l, c = line_of(t, RVMD, "<fmt>")
    t.check("a Cmd+click: the attribute", where(t, "frame;click:@%d,%d,cmd;settle" % (l - 1, c + 1), RVMD), "iterators.md | Ln 4, Col 19")
    t.check("on the definition itself, said", said(t, to(t, RV, "ADDI", 1) + "key:F12;settle", RV), "ADDI is defined here")
    t.check("every entry, to choose from", where(t, "command:Go to a compiler definition…;settle;text:vsub;key:Return", RV), "RISCVInstrInfo.td | Ln 28, Col 6")


def test_what_it_expands_to(t):
    setup(t)
    t.check("opened in a tab", where(t, to(t, RV, "defm VADD_V", 6) + EXPAND, RV), "VADD_V.td | Ln 1, Col 1")
    text = expansion(t, "VADD_V.td")
    t.check("a defm: the records llvm-tblgen makes of it, and no others", re.findall(r"^def (\w+) \{", text, re.M), ["VADD_VV", "VADD_VX"])
    t.check("each field with where it is set", "  bit isCommutable = 1;  // RISCVInstrInfo.td:17" in text, True)
    with open(t.path("asked")) as f:
        t.check("asked of the target's own file", re.sub(r".*(-I \S+) \S+/(\S+)\n", r"\2", f.read().splitlines(True)[-1]), "RISCV.td")
    t.check("from the expansion on to the generated code of that record", where(t, to(t, RV, "defm VADD_V", 6) + EXPAND + ";key:cmd+p;text::22;key:Return;" + GO, RV), "RISCVGenInstrInfo.inc | Ln 14, Col 5")
    t.check("and to a definition", where(t, to(t, RV, "defm VADD_V", 6) + EXPAND + ";key:cmd+p;text::6;key:Return;key:End;key:F12;settle", RV), "RISCVInstrInfo.td | Ln 2, Col 7")
    run(t, to(t, RVMD, "add<mode>3", 1) + EXPAND, RVMD, tblgen=False)
    text = expansion(t, "add_mode_3.md")
    t.check("GCC's: a copy for each of the iterator's values, with no tool", re.findall(r'^\(define_insn "(\w+)"', text, re.M) + re.findall(r'"(fadd\S*)\\t', text), ["addsf3", "adddf3", "fadd.s", "fadd.d"])
    t.check("a failure is the generator's own words", said(t, to(t, MSP, "defm ADD", 6) + EXPAND, MSP), "llvm-tblgen on MSP430.td: MSP430.td:1:1: error: not this one")


def test_the_real_llvm_tblgen(t):
    real = t.tool("llvm-tblgen", "llvm-tblgen-22", "llvm-tblgen-21", "llvm-tblgen-20")
    setup(t)
    os.remove(t.path("bin/llvm-tblgen"))
    os.symlink(real, t.path("bin/llvm-tblgen"))
    for file, entry, names in ((RV, "defm VADD_V", ["VADD_VV", "VADD_VX"]), (MSP, "defm ADD", ["ADD16rr", "ADD8rr"])):
        run(t, to(t, file, entry, 6) + EXPAND, file)
        t.check("%s of %s" % (entry, os.path.basename(file)), sorted(re.findall(r"^def (\w+) \{", expansion(t, entry[5:] + ".td"), re.M)), names)


def test_what_is_missing(t):
    setup(t)
    # (Homebrew's LLVM is found off the PATH too: with it there, it is not missing.)
    if not any(os.path.exists(d + "/llvm-tblgen") for d in ("/opt/homebrew/opt/llvm/bin", "/usr/local/opt/llvm/bin", "/usr/lib/llvm/bin")):
        t.check("no llvm-tblgen: named", "llvm-tblgen is not installed" in said(t, to(t, RV, "def ADDI", 5) + EXPAND, RV, tblgen=False), True)
    t.check("the rest carries on without it", where(t, to(t, RV, "def ADDI", 5) + GO + ";key:Return", RV, tblgen=False), "RISCVGenInstrInfo.inc | Ln 12, Col 5")
    t.write("w/plain.c", "int x;\n")
    t.check("another kind of file", said(t, GO, "plain.c"), "Not a compiler definition file, nor code generated from one: TableGen (.td), GCC machine description (.md)")
    os.makedirs(t.path("far", "away"))
    shutil.move(t.path("w/llvm/build"), t.path("far/away/llvm"))
    t.check("no build beside the source: the setting named", said(t, to(t, RV, "def ADDI", 5) + GO, RV), "No build of RISCV's compiler found beside its source: name its folder in compiler.builds (Settings)")
    t.init(INIT + 'blit.opt.compiler.builds = { "%s" }\n' % t.path("far/away/llvm"))
    t.check("compiler.builds: found there", where(t, to(t, RV, "def ADDI", 5) + GO + ";key:Return", RV), "RISCVGenInstrInfo.inc | Ln 12, Col 5")
    got = run(t, to(t, RV, "def ADDI", 5) + "key:Home;key:Return;" + GO + ";findfoot;key:Return;frame;statusdump", RV)
    t.check("changed since the build: said, and found by name", ["has changed since the compiler was built" in got[-2], "RISCVGenAsmWriter.inc" in got[-1]], [True, True])
