"""The project's settings files (src/app/appprojfiles.cpp; what is read of
each is tests/projectfiles_test.cpp's): "Open a project settings file…"
lists every file blit reads from the .blit folder as present, absent or
broken; a present one is opened, a broken one where it is wrong, an absent
one is made from its template and opened, and a file somebody has is never
written over.
"""

import json
import os
import re

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"
PICK = "workdir:%s;frame;command:Open a project settings file…;settle;findwait;finddump"


def run(t, script, *files):
    out = t.once(script, *files, size="1400x1000")
    return [l.replace(t.dir, "~") for l in out if not l.startswith("[")]


def listed(out):
    return next((l for l in out if l.startswith("pick")), "no list")


def test_the_list(t):
    t.init(INIT)
    t.write("p/a.c", "int main(void) { return 0; }\n")
    t.write("p/.blit/run.json", '{ "configurations": [ { "name": "a", "program": "a.out" } ] }\n')
    broken = "{\n  \"configs\": [\n    { \"name\" \"a\" }\n  ]\n}\n"
    t.write("p/.blit/sim.json", broken)
    p = t.path("p")
    out = run(t, PICK % p, p + "/a.c")
    got = re.sub(r" +", " ", listed(out))
    t.check("the broken one first, then what is there, then what is not",
            [w for w in re.findall(r"\.blit/[\w.-]+", got)][:3], [".blit/sim.json", ".blit/run.json", ".blit/tasks.json"])
    names = ["sim.json", "run.json", "sync.toml", "cosim.json", "chip.json", "rails.csv"]
    out = run(t, PICK % p + "".join(";key:ctrl+U;text:blit/%s;frame;finddump:%s;findnotes" % (n, n) for n in names), p + "/a.c")
    said = {n: [out[i + 1].split(" | ")[0]] for i, l in enumerate(out[:-1]) for n in names if l.startswith(n + ": ")}
    t.check("each one's state", [said.get(n) for n in names], [["broken"], ["present"]] + [["absent"]] * 4)
    # The broken one: opened where it is wrong, and why.
    out = run(t, PICK % p + ";text:sim.json;frame;key:Return;settle;tabsdump;toastdump;caretdump", p + "/a.c")
    t.check("why it is broken", any(".blit/sim.json: not JSON (at line 3, column 14)" in l for l in out) or out, True)
    t.check("the cursor on its line", any(re.search(r"\b3:1\b", l) for l in out) or out, True)
    with open(p + "/.blit/sim.json") as f:
        t.check("not written over", f.read(), broken)


def test_one_made(t):
    # An absent one: made from its template, opened, and present from then on.
    t.init(INIT)
    t.write("p/a.c", "int main(void) { return 0; }\n")
    p = t.path("p")
    out = run(t, PICK % p + ";text:pinouts;frame;key:Return;settle;tabsdump;toastdump", p + "/a.c")
    t.check("made and said", any("Made .blit/pinouts.json from a template" in l for l in out) or out, True)
    t.check("opened", any("pinouts.json" in l for l in out if "Made" not in l and not l.startswith("pick")) or out, True)
    with open(p + "/.blit/pinouts.json") as f:
        t.check("its template", json.load(f)["cards"][0]["name"], "Motor board J3")
    t.check("only that one", sorted(os.listdir(p + "/.blit")), ["pinouts.json"])
    got = listed(run(t, PICK % p, p + "/a.c"))
    t.check("present now: first", re.findall(r"\.blit/[\w.-]+", got)[0], ".blit/pinouts.json")
    # One whose command knows the project: made of its file list, as that command makes it.
    t.write("p/design.f", "top.sv\n")
    out = run(t, PICK % p + ";text:blit/sim.json;frame;key:Return;settle;tabsdump", p + "/a.c")
    t.check("opened too", any("| sim.json" in l for l in out) or out, True)
    with open(p + "/.blit/sim.json") as f:
        t.check("of the project", json.load(f)["configs"][0]["filelists"], ["design.f"])
    # One that somebody writes while the list is open is opened, and left.
    out = run(t, PICK % p + ";text:clocks;frame;watchheld:echo '{}' > %s/.blit/clocks.json;key:Return;settle;tabsdump" % p, p + "/a.c")
    with open(p + "/.blit/clocks.json") as f:
        t.check("never written over", f.read(), "{}\n")


def test_the_projects_script(t):
    # A Lua file made here is the user's own: not asked about at the next start.
    t.init(INIT)
    t.write("p/a.c", "int main(void) { return 0; }\n")
    p = t.path("p")
    run(t, PICK % p + ";text:init.lua;frame;key:Return;settle", p + "/a.c")
    with open(p + "/.blit/init.lua") as f:
        t.check("only comments", [l for l in f.read().splitlines() if not l.startswith("--")], [])


def test_no_folder(t):
    t.init(INIT)
    t.write("a.c", "int a;\n")
    out = run(t, "frame;command:Open a project settings file…;settle;toastdump", t.path("a.c"))
    t.check("said", any("Open the project's folder first" in l for l in out) or out, True)
