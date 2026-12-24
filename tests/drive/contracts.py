"""Contracts and thread rules (src/app/appcontracts.cpp): "Show the contracts
and thread rules" over the project in tests/contracts, its planted violations
in Problems, the page of rules, one file's part of it, a violation mended,
and what is said where there is nothing to read. How the code is read is
tests/contracts_test.cpp's.
"""

import os
import re

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
ALL = "command:Show the contracts and thread rules;settle;frame"
ONE = "command:Show this file's contracts and thread rules;settle;frame"


def project(t):
    """A copy of tests/contracts, and somebody else's code beside it."""
    t.init(INIT)
    for name in ("queue.hpp", "queue.cpp", "uart.c"):
        with open(os.path.join(t.here, "contracts", name)) as f:
            t.write("p/" + name, f.read())
    t.write("p/third_party/lib.cpp", "void f(int n) pre(n > 0);\nvoid g() { f(0); }\n")
    return t.path("p")


def planted(p, name):
    """The lines of a file that say what is broken there."""
    with open(os.path.join(p, name)) as f:
        return [(n, m.group(1)) for n, l in enumerate(f, 1) if (m := re.search(r"BROKEN \w+: (.*?)(?: \*/)?$", l.rstrip()))]


def problems(b):
    """The Problems tab: each set's name and count, each file, each finding."""
    return [l.strip(" >\u25b8") for l in b.one("problemsdump").split(" | ")[1:]]


def found(b):
    """Its findings, less where each begins: (line, words)."""
    out = [re.match(r"[EWIN] (\d+):\d+ (.*)", l) for l in problems(b)]
    return [(int(m.group(1)), m.group(2)) for m in out if m]


def has(text, *words):
    return [w for w in words if w not in text]


def test_the_project(t):
    p = project(t)
    b = t.blit(p + "/queue.cpp", size="1600x900", cwd=p)
    said = " / ".join(b("workdir:" + p + ";" + ALL))
    want = planted(p, "queue.cpp") + planted(p, "uart.c")
    t.check("what it says at its end", "%d broken contracts and thread rules, in Problems" % len(want) in said, True)
    got = found(b)
    t.check("every planted violation is in Problems, and nothing else", [(n, w) for (n, w), (_, g) in zip(got, want) if g in w] == got and [n for n, _ in got] == [n for n, _ in want], True)
    page = "\n".join(b("docdump:80"))
    t.check("the page: what is broken, and each way a rule is said",
            has(page, "Contracts and thread rules", "## Broken", "## The rules", "| Function | Preconditions |", "`count > 0` (contract)", "(annotation)", "(comment)", "## Data and its locks"), [])
    t.check("somebody else's code is left out", "third_party" in page, False)


def test_one_file(t):
    p = project(t)
    b = t.blit(p + "/uart.c", size="1600x900", cwd=p)
    b("workdir:" + p + ";" + ONE)
    page = "\n".join(b("docdump:80"))
    t.check("its functions, not the other file's", (has(page, "Contracts and thread rules: uart.c", "ring_put", "uart_kick"), "Queue::" in page), ([], False))
    t.write("other.txt", "text\n")
    t.check("no C or C++ in front", "Contracts and thread rules: open a C or C++ file" in " / ".join(b("open:" + t.path("other.txt") + ";" + ONE)), True)
    t.write("other.c", "int a;\n")
    t.check("one from elsewhere", "the file is outside the project's folder" in " / ".join(b("open:" + t.path("other.c") + ";" + ONE)), True)


def test_mended(t):
    t.init(INIT)
    broken = "#include <mutex>\nstd::mutex mu;\n// Caller must hold mu.\nvoid step();\nvoid go() {\n    step();\n}\n"
    t.write("p/a.cpp", broken)
    p = t.path("p")
    b = t.blit(p + "/a.cpp", size="1600x900", cwd=p)
    said = " / ".join(b("workdir:" + p + ";" + ALL))
    t.check("one", "1 broken contract or thread rule, in Problems" in said, True)
    t.check("in Problems, with the rule's place", problems(b)[:3], ["Contracts 1", "file a.cpp", "W 6:5 step() needs mu held, and it isn't here"])
    t.write("p/a.cpp", broken.replace("    step", "    std::lock_guard hold(mu);\n    step"))
    said = " / ".join(b(ALL))
    t.check("mended: said, and gone from Problems", ("No call was seen to break a rule" in said, found(b)), (True, []))


def test_nothing_to_read(t):
    t.init(INIT)
    t.write("p/a.txt", "text\n")
    p = t.path("p")
    t.check("no C or C++", "No C or C++ files in the project" in " / ".join(t.once("workdir:" + p + ";" + ALL, p + "/a.txt", cwd=p)), True)
    t.write("q/a.c", "int a;\n")
    q = t.path("q")
    t.check("no rules", "No function here says a precondition" in " / ".join(t.once("workdir:" + q + ";" + ALL, q + "/a.c", cwd=q)), True)
