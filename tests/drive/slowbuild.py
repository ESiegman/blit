"""Find what makes the build slow (src/app/appslowbuild.cpp): a project
Ninja builds, with a header known to be slow, built from blit at two
commits by GCC and by Clang (with its -ftime-trace and without): the page
names that header, the critical path, and the commit since which the files
that include it take longer.
"""

import os
import re
import shutil
import subprocess
import time

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\n"

# A constant the compiler works out as it reads the header: most of a
# second by GCC and by Clang alike, and nothing in the code made.
SLOW = """#pragma once
#include <cstddef>
constexpr unsigned spin(unsigned n) {
    unsigned x = 1;
    for (unsigned i = 0; i < n; ++i) x = x * 7 + i;
    return x;
}
template <int N> struct Row { static constexpr unsigned v = spin(ROUNDS + N); };
template <int... I> struct Sum { static constexpr unsigned v = (Row<I>::v + ...); };
static_assert(Sum<0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19>::v != 1);
"""

NINJA = """cxx = %s
rule cxx
  command = $cxx -std=c++20 %s -MD -MF $out.d -c $in -o $out
  depfile = $out.d
  deps = gcc
rule link
  command = $cxx $in -o $out
rule stamp
  command = echo 'int stamp;' > $out
build gen/stamp.h: stamp
build order: phony gen/stamp.h
build obj/a.o: cxx ../src/a.cpp || order
build obj/b.o: cxx ../src/b.cpp || order
build obj/main.o: cxx ../src/main.cpp || order
build app: link obj/a.o obj/b.o obj/main.o
build all: phony app
default all
"""


def git_in(t, where, *args):
    e = dict(t.env)
    e.update({"GIT_AUTHOR_NAME": "t", "GIT_AUTHOR_EMAIL": "t@example.invalid", "GIT_COMMITTER_NAME": "t", "GIT_COMMITTER_EMAIL": "t@example.invalid"})
    return subprocess.run(["git", "-C", t.path(where)] + list(args), env=e, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True).stdout.strip()


def project(t, compiler, flags=""):
    t.tool("git")
    t.tool("ninja")
    t.init(INIT)
    t.write("p/src/slow.hpp", SLOW.replace("ROUNDS", "10"))
    t.write("p/src/quick.hpp", "#pragma once\nint a();\nint b();\n")
    for f in ("a", "b"):
        t.write("p/src/%s.cpp" % f, '#include "slow.hpp"\n#include "quick.hpp"\nint %s() { return 1; }\n' % f)
    t.write("p/src/main.cpp", '#include "slow.hpp"\n#include "quick.hpp"\nint main() { return a() + b() - 2; }\n')
    t.write("p/out/build.ninja", NINJA % (compiler, flags))
    t.write("p/.gitignore", "out/\n.blit/\n")
    t.write("p/.blit/tasks.json", '{ "tasks": [ { "label": "Build app", "command": "ninja -C out" } ] }\n')
    git_in(t, "p", "init", "-q", "-b", "main")


def commit(t, what):
    git_in(t, "p", "add", "-A")
    git_in(t, "p", "commit", "-q", "-m", what)
    return git_in(t, "p", "rev-parse", "HEAD")


def built(t, then=""):
    """The project built by its task, and what blit says after `then`."""
    P = t.path("p")
    return t.once("workdir:%s;frame;buildrun:Build app;buildwait;runswait%s" % (P, then), P + "/src/main.cpp", timeout=180)


WRAP = "command:Soft wrap (on or off);"
FIND = ";command:Find what makes the build slow;slowbuildwait;frame;wrapdump;" + WRAP + WRAP + "frame;wrapdump;lsptext"


def names_the_header(t, compiler, flags, how):
    project(t, compiler, flags)
    first = commit(t, "one")
    # (Built once before blit builds it: the compiler read from the disk for the
    # first time takes seconds, more than the slow header, and the commit it is
    # timed at would then be no faster than the next.)
    subprocess.run(["ninja", "-C", t.path("p/out")], env=t.env, stdout=subprocess.DEVNULL, check=True)
    shutil.rmtree(t.path("p/out/obj"))
    os.remove(t.path("p/out/.ninja_log"))
    built(t)
    t.write("p/src/slow.hpp", SLOW.replace("ROUNDS", "60000"))
    second = commit(t, "two")
    time.sleep(1.1)  # (a second later: the commits' builds told apart by when they ended)
    out = built(t, FIND)
    md = out[-1] if out else ""
    t.check("the slow header named", re.findall(r"Slowest header: `([^`]*)` takes .*? in each of (\d) files", md), [("src/slow.hpp", "3")])
    t.check("the page made again wraps as its new text does", len(out) > 2 and out[-3].startswith("width ") and out[-3] == out[-2], True)
    t.check("by the compiler's own times", how in md, True)
    path = md.split("## Critical path")[-1].split("## ")[0]
    t.check("the critical path: a compile, then the link", [re.sub(r"obj/.*\.o", "obj/X.o", s) for s in re.findall(r"\| `([^`]*)` +\| \w+ +\|", path)], ["obj/X.o", "app"])
    grown = md.split("## Slower than before")[-1].split("## ")[0]
    t.check("the files that take longer, and since which commit", sorted(re.findall(r"\| `([^`]*)` +\| [^|]* \| [^|]* \| `([0-9a-f]+)`", grown)), [("src/%s.cpp" % f, second[:10]) for f in ("a", "b", "main")])
    t.check("not since the first", first[:10] in grown, False)
    t.check("a precompiled header of it advised, or timed and not worth it", "## Precompiled headers" in md and "not timed" not in md, True)
    t.check("nothing left in blit's cache", os.listdir(t.path("cache", "slowbuild")), [])


def test_slow_header_by_gcc(t):
    # GCC times no header itself: each is timed on its own, with the build's flags.
    names_the_header(t, os.path.basename(t.tool("g++-16", "g++")), "", "As GCC (`g++")


def test_slow_header_by_clang(t):
    names_the_header(t, os.path.basename(t.tool("clang++")), "", "As Clang (`clang++`) takes to read each alone")


def test_slow_header_by_clangs_trace(t):
    # The build's own -ftime-trace, read: nothing timed again but the advice.
    names_the_header(t, os.path.basename(t.tool("clang++")), "-ftime-trace -ftime-trace-granularity=100", "As Clang timed them while it built")


def test_no_ninja_build(t):
    # A folder Ninja never built: its build folder asked for, and one with no
    # build in it said so.
    t.init(INIT)
    t.write("q/a.cpp", "int a;\n")
    t.write("other/x.txt", "\n")
    out = t.once("workdir:%s;command:Find what makes the build slow;slowbuildwait;frame;finddump;key:Escape" % t.path("q"), t.path("q/a.cpp"))
    t.check("its build folder asked for", [l.split(" ")[0] for l in out if l.startswith("folder [%s/]" % t.dir)], ["folder"])
