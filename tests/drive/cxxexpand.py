"""C++ written out plainly beside its file (src/app/appexpand.cpp), as Clang
reads it and as GCC does, and why a constraint failed (src/app/appconcept.cpp),
by the errors of either. The compilers are stand-ins that note how they were
called and print what the real ones did (tests/ir/expand and tests/concepts:
Clang 22 and GCC 16); one refuses what the test tells it to, as a real one
would a text that does not compile.
"""

import json
import os
import shutil

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"
SHOW = "command:Show the C++ written out plainly beside the file"
OTHER = "command:Write the C++ out as another compiler reads it"
WHY = "command:Show why a concept or requires failed"

# (A check of a written-out text: its file is a copy, blit-NUMBER-orders.cpp.
# @REFUSE@ has a word it is refused for, where it is.)
CHECK = """
for f; do :; done
case "$f" in
  *blit-*-orders.cpp)
    echo "check ${0##*/}" >> "@LOG@"
    [ -s "@REFUSE@" ] || exit 0
    n=$(grep -n -F -f "@REFUSE@" "$f" | head -n 1); n=${n%%:*}
    [ -z "$n" ] || { echo "$f:$n:12: error: no"; exit 1; } >&2
    exit 0;;
esac
echo "${0##*/} $*" >> "@LOG@"
grep -q BROKEN orders.cpp && { echo "orders.cpp:1:1: error: BROKEN"; exit 1; } >&2
"""
CLANG = """#!/bin/sh
case "$*" in *--version*) echo "clang version 22.1.8"; echo "Target: x86_64-pc-linux-gnu"; exit;; esac
""" + CHECK + """
case "$*" in
  *-ast-dump*) cat "@HERE@/ir/expand/orders.cpp.ast"; exit;;
  *shapes.cpp*) cat "@HERE@/concepts/shapes.clang22" >&2; exit 1;;
esac
"""
GCC = """#!/bin/sh
case "$*" in *--version*) echo "${0##*/} (GCC) 16.1.0"; echo "Copyright (C) 2026 Free Software Foundation, Inc."; exit;; esac
""" + CHECK + """
case "$*" in
  *-fdump-tree-original*) cat "@HERE@/ir/expand/orders.cpp.original"; exit;;
  *shapes.cpp*) cat "@HERE@/concepts/shapes.gcc16" >&2; exit 1;;
esac
"""


def setup(t, own="clang++", there=("clang++", "g++")):
    """A project of orders.cpp and shapes.cpp, built by `own`, with these compilers: its folder."""
    d = t.path("shop")
    for at, name in (("ir/expand", "orders.cpp"), ("concepts", "shapes.cpp")):
        with open(os.path.join(t.here, at, name)) as f:
            t.write("shop/" + name, f.read())
    t.write("shop/build/compile_commands.json", json.dumps([{"directory": d, "file": n, "arguments": [own, "-std=c++20", "-DX=1", "-c", n, "-o", n + ".o"]} for n in ("orders.cpp", "shapes.cpp")]))
    # (Their folder is the whole PATH, so that this machine's own compilers are not found.)
    os.makedirs(t.path("bin"), exist_ok=True)
    for tool in ("sh", "head", "cat", "grep", "uname", "env", "mktemp", "rm", "tail", "sed", "mkdir"):
        if not os.path.exists(t.path("bin", tool)):
            os.symlink(shutil.which(tool), t.path("bin", tool))
    for name, text in (("clang++", CLANG), ("g++", GCC)):
        if name in there:
            t.write("bin/" + name, text.replace("@LOG@", t.path("log")).replace("@HERE@", t.here).replace("@REFUSE@", t.path("refuse")), 0o755)
    t.write("log", "")
    return d


def blit(t, d, *files):
    return t.blit(*files, cwd=d, env={"BLIT_INIT": t.write("plain.lua", INIT), "PATH": t.path("bin")})


def called(t):
    with open(t.path("log")) as f:
        return f.read().splitlines()


def made(t, name):
    """What the text is, as tests/cxxexpand_test.cpp has it."""
    with open(os.path.join(t.here, "ir", "expand", name)) as f:
        return f.read()


def test_written_out(t):
    d = setup(t)
    b = blit(t, d, d + "/orders.cpp")
    b("vim:58G;%s;asmdump" % SHOW)
    t.check("its tree asked of its own compiler, with the file's options, and the text checked by it", called(t), ["clang++ -fsyntax-only -fno-color-diagnostics -Xclang -ast-dump -std=c++20 -DX=1 orders.cpp", "check clang++"])
    t.check("the keys stay in the file", b("docdump")[-1], "> |    int (*negate)(int) = [](int n) { return -n; };")
    t.check("line 58, a lambda made a pointer to a function: all it became", b.one("asmdump"), "58: 111 112 113 114 115 116 117 118 119 120 121")
    b("command:Go to the split on the right")
    t.check("its tab", b("docdump")[0], "Written out: orders.cpp")
    t.check("the whole text", [l[2:].replace("|", "", 1) if l.startswith("> ") else l[2:] for l in b("vim:gg0;docdump:200")[1:]], made(t, "orders.clang.txt").splitlines())
    t.check("coloured as C++", "C++" in b.one("frame;statusdump"), True)
    t.check("a line of it: the file's", b.one("vim:gg/__begin2 !=<CR>;frame;asmdump:panes"), "28 | assembly: 40 41 42 43 44 45 48 49")
    b(OTHER + ";asmdump")
    t.check("as the other compiler reads it", called(t)[-2:], ["g++ -S -fdump-tree-original-lineno-asmname=stdout -o /dev/null -std=c++20 -DX=1 orders.cpp", "check g++"])
    t.check("which its heading says", "as GCC reads it" in b.one("asmdump:grep:written out"), True)
    b(OTHER + ";asmdump")
    t.check("and back", "as Clang reads it" in b.one("asmdump:grep:written out"), True)


def test_taken_back(t):
    d = setup(t)
    t.write("refuse", "__lambda_56_16\n")
    b = blit(t, d, d + "/orders.cpp")
    b(SHOW + ";asmdump")
    t.check("what the compiler refuses is left as it was", b.one("asmdump:grep:auto add"), "    auto add = [&calls, step, big = 1 + step](int n) mutable { ++calls; return step++ + big + n; };")
    t.check("the rest is not", b.one("asmdump:grep:__lambda_40_20 {").strip(), "struct __lambda_40_20 {")
    t.check("the heading says so", b.one("asmdump:grep:compiles again"), "// It compiles again, with 1 place left as in the source.")
    t.write("refuse", "")
    n = len(called(t))
    b("vim:ggO// saved<Esc>;key:cmd+s;asmdump")
    t.check("saved: made again", [c for c in called(t)[n:] if c.startswith("check")][:1], ["check clang++"])
    t.write("shop/orders.cpp", "BROKEN\n")
    b("%s;asmdump" % SHOW)
    t.check("a file that does not compile: its error", b.one("asmdump:grep:BROKEN"), "orders.cpp:1:1: error: BROKEN")


def test_compilers_there(t):
    d = setup(t, own="xc++", there=("g++",))
    b = blit(t, d, d + "/orders.cpp")
    b(SHOW + ";asmdump")
    t.check("the file's compiler is of neither kind: one that is there", called(t)[0], "g++ -S -fdump-tree-original-lineno-asmname=stdout -o /dev/null -std=c++20 -DX=1 orders.cpp")
    t.check("no other", b.one(OTHER), "blit: No other compiler that can be read: clang is not installed on " + t.machine)
    os.remove(t.path("bin", "g++"))
    b(SHOW + ";asmdump")
    t.check("none at all, named", b.one("asmdump:grep:is not installed"), "clang or gcc is not installed on " + t.machine + ".")
    t.check("the rest goes on", b.one("command:Go to the split on the left;vim:gg0;docdump"), "|> |// What C++ leaves unsaid, for tests/cxxexpand_test.cpp.")
    t.write("shop/a.py", "x = 1\n")
    t.check("not C++", b.one("open:%s/a.py;%s" % (d, SHOW)), "blit: Not a C++ file")


def test_why_it_failed(t):
    d = setup(t)
    b = blit(t, d, d + "/shapes.cpp")
    b("vim:70G;%s;conceptwait" % WHY)
    t.check("everything asked of the file's compiler", called(t)[-1], "clang++ -fsyntax-only -w -ferror-limit=0 -ftemplate-backtrace-limit=0 -fno-color-diagnostics -fno-caret-diagnostics -std=c++20 -DX=1 shapes.cpp")
    b("command:Go to the split on the right")
    t.check("the cursor's error, on its template", b("docdump"), ["Why it failed: shapes.cpp", "> |✗ template <class T> requires Shape<T> void draw(const T&)   with T = Text"])
    rows = b("vim:gg0;docdump:8")
    t.check("the tree", rows, ["Why it failed: shapes.cpp", "> |shapes.cpp:70  no matching function for call to 'draw'", "  ✗ failed   ✓ met   · not checked   Enter goes to its source", "  ",
                               "  ✗ template <class T> requires Shape<T> void draw(const T&)   with T = Text", "    ✗ Shape<T>   'Text' does not satisfy 'Shape'", "      ✓ Small<T>", "      ✗ HasArea<T>   'Text' does not satisfy 'HasArea'", "        ✗ requires(const T& t)", "          ✗ { t.area() } -> Number   'const char *' does not satisfy 'Number'"])
    t.check("Enter: the part's place, in the file's split", b("vim:/typename<CR>;key:Return;docdump"), ["", ">     |typename T::unit;"])
    b("vim:1G;%s;conceptwait" % WHY)
    t.check("on a line with none: all of them, to choose from", b.one("finddump")[:51].rstrip(), "pick [] 8 : >shapes.cpp:62  static assertion failed")
    t.check("one chosen, in the same tab", b("text:Canvas;key:Return;command:Go to the split on the right;docdump")[-1], "> |✗ template <Shape T> struct Canvas   with T = int")


def test_why_by_gcc(t):
    d = setup(t, own="g++")
    b = blit(t, d, d + "/shapes.cpp")
    b("vim:70G;%s;conceptwait;command:Go to the split on the right" % WHY)
    t.check("GCC asked in its own words", called(t)[-1], "g++ -fsyntax-only -w -fmax-errors=0 -fconcepts-diagnostics-depth=50 -fdiagnostics-color=never -fno-diagnostics-show-caret -std=c++20 -DX=1 shapes.cpp")
    t.check("the same tree", b("vim:/scale<CR>;docdump")[-1], ">         ✗ t.|scale(2)   'const struct Text' has no member named 'scale'")


def test_nothing_failed(t):
    d = setup(t)
    b = blit(t, d, d + "/orders.cpp")
    t.check("a file that compiles", b.last(WHY + ";conceptwait"), "blit: orders.cpp compiles: no concept or requires fails in it")
    t.write("shop/orders.cpp", "BROKEN\n")
    t.check("an error of something else", b.last(WHY + ";conceptwait"), "blit: No concept or requires failed in orders.cpp, the compiler's first error: BROKEN")
    t.check("a file not saved", b.one("vim:ggOx<Esc>;" + WHY), "blit: What the compiler reads is the file on disk: save it first")
    d = setup(t, own="xc++")
    b = blit(t, d, d + "/shapes.cpp")
    t.check("its compiler not there, named", "xc++ is not installed on" in b.one(WHY + ";conceptwait"), True)


def test_elsewhere(t):
    """Files on another machine: compiled, checked and read there."""
    d = setup(t)
    t.write("home/.ssh/config", "Host box\n    HostName example.invalid\n")
    # (First on the PATH its login shell ends with: macOS's puts /usr/bin before what it was given.)
    t.write("there/.profile", 'PATH="%s:$PATH"\n' % t.path("bin"))
    env = {"BLIT_INIT": t.write("plain.lua", INIT), "BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.path("there"), "BLIT_FAKE_DOWN": t.path("down")}
    b = t.blit("ssh://box%s/orders.cpp" % d, env=env)
    b("remotewait;%s;asmdump" % SHOW)
    t.check("written out there, and checked there", called(t), ["clang++ -fsyntax-only -fno-color-diagnostics -Xclang -ast-dump -std=c++20 -DX=1 orders.cpp", "check clang++"])
    t.check("the text", b.one("asmdump:grep:compiles again"), "// It compiles again.")
    b("open:ssh://box%s/shapes.cpp;remotewait;vim:70G;%s;conceptwait;command:Go to the split on the right" % (d, WHY))
    t.check("why one failed, its concepts read from there", b("vim:/typename<CR>;docdump")[-1], ">         · |typename T::unit")
    t.check("Enter goes there", b("key:Return;remotewait;docdump")[-1], ">     |typename T::unit;")


def test_this_machines_own(t):
    """The compilers there are, no stand-ins: what they make of the text."""
    found = False
    for name, tools in (("GCC", ("g++-16",)), ("Clang", ("clang++",))):
        own = next((x for x in tools if shutil.which(x)), None)
        if not own:
            continue
        found = True
        d = setup(t, own=own)
        b = t.blit(d + "/orders.cpp", cwd=d, env={"BLIT_INIT": t.write("plain.lua", INIT)})
        b(SHOW + ";asmdump")
        t.check(name + ": it compiles", b.one("asmdump:grep:compiles again")[:23], "// It compiles again" + b.one("asmdump:grep:compiles again")[20:23])
        t.check(name + ": a lambda", b.one("asmdump:grep:struct __lambda_40_20").strip(), "struct __lambda_40_20 {")
        t.check(name + ": a loop", b.one("asmdump:grep:__begin1 != __end1").strip(), "for (; __begin1 != __end1; ++__begin1) {")
        b = t.blit(d + "/shapes.cpp", cwd=d, env={"BLIT_INIT": t.write("plain.lua", INIT)})
        b("vim:71G;%s;conceptwait;command:Go to the split on the right" % WHY)
        t.check(name + ": why a concept failed", b("vim:/✗ Small<CR>;docdump")[-1].startswith(">     |✗ Small<T>   " + ("with T = Big" if name == "GCC" else "'Big'")), True)
    if not found:
        t.skip("no g++-16 or clang++")
