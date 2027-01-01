"""Show what the new #includes cost (src/app/appincludecost.cpp): a header
typed into a file and not saved, in a project whose sources reach that file
through a diamond of includes. Which files read more for it, with the times
Ninja's log has and with none, and that nothing was saved or built.
"""

import json
import re

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\n"
LOG = "# ninja log v5\n0\t1500\t0\ta.o\taa\n0\t400\t0\tb.o\tbb\n0\t700\t0\tc.o\tcc\n"


def project(t, log=None, database=True):
    t.init(INIT)
    files = {
        "core.hpp": "#pragma once\nint core();\n",
        "left.hpp": '#include "core.hpp"\n',
        "right.hpp": '#include "core.hpp"\n',
        "a.cpp": '#include "left.hpp"\n#include "right.hpp"\n',
        "b.cpp": '#include "core.hpp"\n#include "heavy.hpp"\n',
        "c.cpp": "int c;\n",
        "heavy.hpp": '#pragma once\n#include "base.hpp"\n',
        "base.hpp": "#pragma once\n",
    }
    for name, text in files.items():
        t.write("p/src/" + name, text)
    if database:
        db = [{"directory": t.path("p/out"), "file": "../src/%s.cpp" % n, "command": "c++ -c ../src/%s.cpp -o %s.o" % (n, n)} for n in "abc"]
        t.write("p/out/compile_commands.json", json.dumps(db))
        t.write("p/compile_commands.json", json.dumps(db))
    if log:
        t.write("p/out/.ninja_log", log)


def page(t, file, typed, then="lsptext"):
    """The page after this line is typed at the top of the file."""
    script = "workdir:%s;frame;text:%s;key:Return;command:Show what the new #includes cost;includecostwait;frame;%s" % (t.path("p"), typed, then)
    out = t.once(script, t.path("p/src/" + file))
    return re.sub(r" +", " ", (out or [""])[-1])


def test_the_units_and_their_times(t):
    project(t, LOG)
    md = page(t, "core.hpp", '#include "heavy.hpp"')
    t.check("the unit that reads it two ways counts once, the one that has the header not", "1 translation unit gets more to read, of the 2 that read this file. Compiling it again is about 1.5 s of work." in md, True)
    t.check("what it brings, and whom a change to it compiles", re.findall(r"\| `src/heavy.hpp` \| ([^/]*) \|", md), ["1 | 1 file | 1 \u2192 2"])
    t.check("saving compiles both, whatever the edit", re.findall(r"All that read it \| (\d+) \| ([^|]*) \|", md), [("2", "1.9 s")])
    t.check("what the estimate assumes", "Compiler cache:" in md and "At once:" in md, True)
    t.check("the file is not saved", open(t.path("p/src/core.hpp")).read(), "#pragma once\nint core();\n")


def test_a_header_read_already(t):
    project(t, LOG)
    md = page(t, "b.cpp", '#include "base.hpp"')
    t.check("adds no work", "Adds no work: the translation unit that reads this file reads all of it already." in md, True)


def test_no_times(t):
    project(t)
    md = page(t, "core.hpp", '#include "heavy.hpp"')
    t.check("the units, and no time made up", ("1 translation unit gets more to read, of the 2" in md, "there is no time to give" in md, re.findall(r"\d (?:ms|s|min)\b", md)), (True, True, []))


def test_no_database(t):
    project(t, database=False)
    md = page(t, "core.hpp", '#include "heavy.hpp"')
    t.check("the folder's sources stand for it, and it says so", ("1 translation unit gets more to read, of the 2" in md, "There is no compile_commands.json" in md), (True, True))


def test_nothing_added(t):
    project(t, LOG)
    said = t.once("workdir:%s;frame;text:int x\\;;command:Show what the new #includes cost;messagewait:No #include here;tabs" % t.path("p"), t.path("p/src/c.cpp"))
    t.check("nothing to work out, said", [l for l in said if "nothing said" in l], [])
