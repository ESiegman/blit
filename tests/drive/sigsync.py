"""A C or C++ function's declaration and its definition kept matching
(src/app/appsigsync.cpp): marked in both files where they differ, one side
carried to the other through the preview of changes, the missing one
written, and nothing changed before it is made there. With no language
server, in C++ and in C; what is made still compiles.
"""

import os
import shutil
import subprocess

import drive

MAKE = "key:cmd+Return" if drive.sys.platform == "darwin" else "key:ctrl+Return"
UNDO = "command:Undo the last change to files;remotewait;settle;frame"
MATCH = "command:Match the other side's signature to this one…;settle;frame"
TAKE = "command:Match this signature to the other side's…;settle;frame"
CREATE = "command:Create the missing declaration or definition…;settle;frame"
LIST = "command:List the signatures that do not match…;settle;frame"

HPP = """#pragma once
#include <string>

namespace shop {

class Cart {
public:
    struct Line {};
    explicit Cart(int size = 4);
    virtual void add(const std::string& name, int count = 1);
    Line first() const noexcept;
    int total(int from);
    void clear();
private:
    int size_ = 0;
};

}  // namespace shop
"""
CPP = """#include "cart.hpp"

namespace shop {

Cart::Cart(int size) : size_(size) {}

void Cart::add(const std::string& name, int count, bool gift = false) {
    size_ += count + (gift ? 1 : 0) + static_cast<int>(name.size());
}

Cart::Line Cart::first() const noexcept { return {}; }

int Cart::total(int from) const { return size_ - from; }

}  // namespace shop
"""
MADE_HPP = HPP.replace("int count = 1);", "int count = 1, bool gift = false);")
MADE_CPP = CPP.replace("bool gift = false)", "bool gift)")
H = "#ifndef PUT_H\n#define PUT_H\nint put(char c);\n#endif\n"
C = '#include "put.h"\n\nint put(char c, int times)\n{\n    return c * times;\n}\n'


def setup(t, more="", modal=False):
    t.init("blit.opt.git.enabled = false\nblit.opt.editor.restore = false\nblit.opt.lsp.enabled = false\nblit.opt.editor.modal = %s\n%s" % ("true" if modal else "false", more))
    shutil.rmtree(t.path("proj"), ignore_errors=True)
    for name, text in (("CMakeLists.txt", ""), ("include/shop/cart.hpp", HPP), ("src/cart.cpp", CPP.replace('"cart.hpp"', '"shop/cart.hpp"')), ("c/put.h", H), ("c/put.c", C)):
        t.write("proj/" + name, text)
    return t.path("proj")


def run(t, P, script, file="src/cart.cpp", env=None):
    return t.once("workdir:%s;frame;settle;%s" % (P, script), P + "/" + file, size="1400x800", env=env)


def read(path):
    with open(path) as f:
        return f.read()


def said(out):
    return [l[6:] for l in out if l.startswith("blit: ")]


def down(n):
    return ";".join(["key:Down"] * n)


def both(P):
    return read(P + "/include/shop/cart.hpp"), read(P + "/src/cart.cpp").replace('"shop/cart.hpp"', '"cart.hpp"')


def compiles(t, P, *files):
    cxx = shutil.which("c++") or shutil.which("g++") or shutil.which("clang++")
    if not cxx:
        return True
    r = [subprocess.run([cxx, "-std=c++17", "-fsyntax-only", "-I", P + "/include", P + "/" + f], capture_output=True, text=True) for f in files]
    return all(x.returncode == 0 for x in r) or "\n".join(x.stderr for x in r)


def test_marked_in_both(t):
    P = setup(t)
    out = run(t, P, "syncdump")
    t.check("in the source", out[-1], "signatures: 4 pairs; 7 add cart.hpp:10 parameters and default argument; 13 total cart.hpp:12 const")
    out = run(t, P, "syncdump", "include/shop/cart.hpp")
    t.check("in the header", out[-1], "signatures: 4 pairs; 10 add cart.cpp:7 parameters and default argument; 12 total cart.cpp:13 const")
    out = run(t, P, "syncdump", "c/put.c")
    t.check("in C", out[-1], "signatures: 1 pair; 3 put put.h:3 parameters")
    out = run(t, P, down(12) + ";syncdump;" + LIST + ";finddump")
    t.check("listed", ("7  void Cart::add(const std::string& name, int count, bool gift = false)" in out[-1], "13  int Cart::total(int from) const" in out[-1]), (True, True))
    P = setup(t, more="blit.opt.lsp.signature_marks = false\n")
    out = run(t, P, "syncdump")
    t.check("turned off", out[-1], "signatures: off")


def test_carried_to_the_header(t):
    P = setup(t)
    env = {"BLIT_STATE_DB": t.path("state/state.db")}
    out = run(t, P, down(6) + ";" + MATCH + ";dump;lsptext", env=env)
    t.check("shown first, in a tab", (out[-2], both(P)), (">[cart.cpp Match add*]", (HPP, CPP)))
    t.check("both files in it: the default moves to the declaration", ("cart.hpp  (1 change)" in out[-1], "cart.cpp  (1 change)" in out[-1], "bool gift = false);" in out[-1]), (True, True, True))
    out = run(t, P, down(6) + ";" + MATCH + ";" + MAKE + ";settle;syncdump", env=env)
    t.check("made", both(P), (MADE_HPP, MADE_CPP))
    t.check("said, and its mark is gone", (said(out)[-1], out[-1]), ("Signature matched: 2 edits in 2 files", "signatures: 4 pairs; 13 total cart.hpp:12 const"))
    t.check("one undo", (run(t, P, UNDO, env=env) and both(P)), (HPP, CPP))
    # Closed with nothing made; and a file unticked.
    run(t, P, down(6) + ";" + MATCH + ";key:cmd+W;settle")
    t.check("closed: nothing changed", both(P), (HPP, CPP))
    run(t, P, down(12) + ";" + MATCH + ";" + MAKE + ";settle")
    run(t, P, down(6) + ";" + MATCH + ";" + MAKE + ";settle")
    t.check("both functions matched, and it compiles", compiles(t, P, "src/cart.cpp"), True)


def test_taken_from_the_header(t):
    P = setup(t)
    run(t, P, down(6) + ";" + TAKE + ";" + MAKE + ";settle")
    t.check("the definition as the header has it", both(P), (HPP, CPP.replace(", bool gift = false)", ")")))
    P = setup(t)
    run(t, P, down(2) + ";" + MATCH + ";" + MAKE + ";settle", "c/put.h")
    t.check("in C, from the header", read(P + "/c/put.c"), C.replace(", int times", ""))
    out = run(t, P, down(2) + ";" + MATCH, "c/put.h")
    t.check("nothing left to do: said", said(out)[-1], "put matches its definition (put.c:3)")
    out = run(t, P, MATCH, "c/put.h")
    t.check("on no function", said(out)[-1], "No function's declaration or definition at the cursor")


def test_as_it_is_typed(t):
    P = setup(t)
    # (Not saved: the open tabs' texts are what is compared.)
    out = run(t, P, down(10) + ";key:End;" + ";".join(["key:Left"] * 31) + ";text:int n;syncdump")
    t.check("an edit is marked before it is saved", "11 first cart.hpp:11 parameters" in out[-1], True)
    out = run(t, P, down(4) + ";syncdump;key:alt+Return;settle;finddump")
    t.check("nothing to offer where they match", "Match" in out[-1], False)
    out = run(t, P, down(6) + ";syncdump;key:alt+Return;settle;finddump;key:Return;settle;frame;dump")
    t.check("Option+Enter offers it", ("Match the declaration to this one (cart.hpp:10)…" in "\n".join(out), "Match this definition to its declaration (cart.hpp:10)…" in "\n".join(out), out[-1]),
            (True, True, ">[cart.cpp Match add*]"))
    # A signature typed in meanwhile: the preview is of the text as it is, or not made.
    P = setup(t, modal=True)
    run(t, P, "vim:6j;leader:cHm;settle;frame;" + MAKE + ";settle")
    t.check("by the command menu's keys", both(P), (MADE_HPP, MADE_CPP))


def test_the_missing_one_written(t):
    P = setup(t)
    out = run(t, P, down(12) + ";" + CREATE + ";dump;" + MAKE + ";settle", "include/shop/cart.hpp")
    t.check("a definition, after its neighbour's", (out[-1] and both(P)), (HPP, CPP.replace("return size_ - from; }\n", "return size_ - from; }\n\nvoid Cart::clear() {\n}\n")))
    t.check("said", said(out)[-1].split(":")[0], "Wrote the definition of clear")
    out = run(t, P, down(12) + ";" + CREATE, "include/shop/cart.hpp")
    t.check("it has one: where", said(out)[-1], "clear has its definition (cart.cpp:15)")
    # A declaration, of a definition with a default.
    P = setup(t)
    t.write("proj/src/cart.cpp", read(P + "/src/cart.cpp").replace("\n}  // namespace shop", "\nvoid Cart::drop(int at = 0) { size_ -= at; }\n\n}  // namespace shop"))
    run(t, P, down(14) + ";" + CREATE + ";" + MAKE + ";settle")
    t.check("a declaration, its default with it", both(P),
            (HPP.replace("    int total(int from);\n", "    int total(int from);\n    void drop(int at = 0);\n"), CPP.replace("\n}  // namespace shop", "\nvoid Cart::drop(int at) { size_ -= at; }\n\n}  // namespace shop")))
    # A header with no source: one made, beside an include folder.
    t.write("proj/include/shop/till.hpp", "#pragma once\nnamespace shop {\nstruct Till {\n    struct Coin {};\n    Coin open(int by);\n};\n}\n")
    out = run(t, P, down(4) + ";" + CREATE + ";" + MAKE + ";settle", "include/shop/till.hpp")
    made = [os.path.join(d, f) for d, _, fs in os.walk(P) for f in fs if f == "till.cpp"]
    t.check("a source made, in src", made, [P + "/src/till.cpp"])
    t.check("that includes it", [read(m) for m in made], ['#include "shop/till.hpp"\n\nnamespace shop {\n\nTill::Coin Till::open(int by) {\n}\n\n}  // namespace shop\n'])


def test_getters_and_setters(t):
    # Written for the field at the cursor among the class's public functions, one undo taking them back.
    P = setup(t)
    ask = "command:Generate getters and setters\u2026;frame;"
    made = HPP.replace("    void clear();\n", "    void clear();\n    int size() const { return size_; }\n    void set_size(int size) { size_ = size; }\n")
    out = run(t, P, down(14) + ";" + ask + "finddump;key:Return;settle;frame;key:cmd+s;settle", "include/shop/cart.hpp")
    t.check("the field here first, then each alone", [w in "\n".join(out) for w in ("size_: getter and setter", "size_: getter", "size_: setter")], [True] * 3)
    t.check("written", read(P + "/include/shop/cart.hpp"), made)
    t.write("proj/src/cart.cpp", '#include "shop/cart.hpp"\nint f(shop::Cart& c) { c.set_size(3); return c.size(); }\n')
    t.check("and it compiles", compiles(t, P, "src/cart.cpp"), True)
    t.check("in no class", said(run(t, P, ask))[-1], "No class at the cursor")
    out = run(t, P, down(14) + ";" + ask, "include/shop/cart.hpp")
    t.check("none lacks", said(out)[-1], "shop::Cart needs no getter or setter: each field has its own, or can have none")


def test_defined_for_two_platforms(t):
    P = setup(t)
    t.write("proj/include/shop/clock.hpp", "#pragma once\nlong now(int zone);\n")
    for f in ("clock_a.cpp", "clock_b.cpp"):
        t.write("proj/src/" + f, '#include "shop/clock.hpp"\n\nlong now() { return 0; }\n')
    out = run(t, P, down(1) + ";syncdump;" + MATCH + ";" + MAKE + ";settle", "include/shop/clock.hpp")
    t.check("both found, by what they include", [l for l in out if l.startswith("signatures")], ["signatures: 2 pairs; 2 now clock_a.cpp:3 parameters; 2 now clock_b.cpp:3 parameters"])
    t.check("both changed", [read(P + "/src/" + f).split("\n")[2] for f in ("clock_a.cpp", "clock_b.cpp")], ["long now(int zone) { return 0; }"] * 2)
    t.check("and they compile", compiles(t, P, "src/clock_a.cpp", "src/clock_b.cpp"), True)

