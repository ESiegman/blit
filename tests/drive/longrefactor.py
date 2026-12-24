"""Long refactors followed (src/app/apprefactorsteps.cpp): a plan in the
project's refactors/ folder, what is left of its steps counted as one types
and as other programs write, a step finished noted in the plan, one that
comes back a problem and marked; steps ticked by hand, the start's counts
written, and a plan started from the name at the cursor.
"""

import os
import re
import subprocess

INIT = "blit.opt.lsp.enabled = false\nblit.opt.editor.modal = false\n"

PLAN = """name = "Panels, not widgets"

[[step]]
name = "The core"
files = "core/**"
word = "Widget"
was = 4

[[step]]
name = "The views"
files = "view/**"
word = "Widget"

[[step]]
name = "Tell the others"
"""


def git(t, *args):
    e = dict(t.env)
    e.update({"GIT_CONFIG_GLOBAL": "/dev/null", "GIT_CONFIG_SYSTEM": "/dev/null", "GIT_AUTHOR_NAME": "a", "GIT_AUTHOR_EMAIL": "a@example.invalid",
              "GIT_COMMITTER_NAME": "a", "GIT_COMMITTER_EMAIL": "a@example.invalid"})
    subprocess.run(["git", "-C", t.path("p")] + list(args), env=e, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=True)


def project(t, plan=PLAN):
    t.init(INIT)
    t.env.update({"GIT_CONFIG_GLOBAL": "/dev/null", "GIT_CONFIG_SYSTEM": "/dev/null"})
    t.write("p/core/a.c", "Widget *a;\n")
    t.write("p/core/b.c", "int b;\nWidget *b;\n")
    t.write("p/view/v.c", "Widget *v;\n")
    if plan:
        t.write("p/refactors/panels.toml", plan)
    return t.path("p")


def plan(t, name="panels"):
    return open(t.path("p/refactors/%s.toml" % name)).read()


def rows(lines):
    """The tab's steps, each on one line, without its keys."""
    return [re.sub(r"\s+", " ", l).strip(" >") for l in "\n".join(lines).replace("|", "\n").split("\n") if re.search("[\u25b8\u25be]", l)]


def problems(lines):
    return [l for l in lines if l.startswith(("problems: ", "E ", "W ", "  note "))]


SHOW = "command:Show the refactors;settle;frame;resultsdump"


def test_counted_as_one_types(t):
    p = project(t)
    b = t.blit(p + "/core/a.c", cwd=p)
    got = rows(b("workdir:%s;settle;%s" % (p, SHOW)))
    t.check("each step, what is left", got, ["\u25be The core \u2588\u2588\u2588\u2588\u2588\u2591\u2591\u2591\u2591\u2591 2 left of 4, in 2 of 2 files", "\u25b8 The views 1 left, in 1 of 1 file", "\u25b8 Tell the others to do, ticked by hand"])
    t.write("p/core/c.c", "Widget c, Widget;\n")
    t.check("written by another program", "4 left of 4, in 3 of 3 files" in " ".join(rows(wait(b, "4 left of 4"))), True)
    got = " ".join(b("open:%s;settle;key:Delete;settle;%s" % (p + "/core/a.c", SHOW)))
    t.check("typed, not saved", "3 left of 4, in 2 of 3 files" in re.sub(r"\s+", " ", got), True)


def wait(b, what, tries=100):
    got = []
    for _ in range(tries):
        got = b("wait:50;settle;frame;resultsdump")
        if what in " ".join(got):
            break
    return got


def test_finished_and_back(t):
    t.tool("git")
    p = project(t)
    git(t, "init", "-q", "-b", "main")
    git(t, "add", "-A")
    git(t, "commit", "-q", "-m", "Start")
    b = t.blit(p + "/view/v.c", cwd=p)
    b("workdir:%s;settle" % p)
    got = b("key:Delete;settle;scandump")
    t.check("not noted while it is not saved", "done" in plan(t), False)
    got = b("save;settle;scandump")
    t.check("the day in its plan, by its name", re.search(r'name = "The views"\ndone = "\d{4}-\d\d-\d\d"\nfiles = "view/\*\*"\nword = "Widget"\n', plan(t)) is not None, True)
    t.check("no problem", problems(got)[0], "problems: 0")
    got = b("key:Home;text:W;settle;scandump")
    day = re.search(r'done = "(.*)"', plan(t)).group(1)
    t.check("it came back, typed: a problem there", problems(got), ["problems: 1", 'W view/v.c:1:1 [refactor] "Widget" is back: "The views" was finished %s' % day, "  note refactors/panels.toml:9 the step"])
    got = rows(b(SHOW))
    t.check("marked in the tab", got[1].startswith("\u25be ! The views") and "came back, 1 left in 1 of 1 file (finished " + day in got[1], True)


def test_a_branch_brings_its_own_plan(t):
    t.tool("git")
    p = project(t)
    git(t, "init", "-q", "-b", "main")
    git(t, "add", "-A")
    git(t, "commit", "-q", "-m", "Start")
    git(t, "checkout", "-q", "-b", "done")
    t.write("p/view/v.c", "Panel *v;\n")
    git(t, "commit", "-q", "-a", "-m", "Views")
    git(t, "checkout", "-q", "main")
    b = t.blit(p + "/core/a.c", cwd=p)
    b("workdir:%s;settle;%s" % (p, SHOW))
    git(t, "checkout", "-q", "done")
    t.check("nothing left there", "nothing left, not noted as finished" in " ".join(rows(wait(b, "nothing left"))), True)
    t.check("and its plan is as the branch has it", plan(t), PLAN)


def test_by_hand(t):
    p = project(t)
    b = t.blit(p + "/core/a.c", cwd=p)
    b("workdir:%s;settle;%s" % (p, SHOW))
    # (The cursor is at the first step: its two files are under it.)
    got = b("key:X;settle")
    t.check("one with something left is not finished", "done" in plan(t), False)
    got = rows(b("key:Down;key:Down;key:Down;key:Down;key:W;settle;frame;resultsdump"))
    t.check("the start's count written", 'name = "The views"\nwas = 1\n' in plan(t) and "1 left of 1" in got[1], True)
    got = rows(b("key:Down;key:X;settle;frame;resultsdump"))
    t.check("ticked by hand", got[2].startswith("\u25b8 \u2713 Tell the others finished 2"), True)
    got = rows(b("key:X;settle;frame;resultsdump"))
    t.check("and not after all", got[2] + str("done" in plan(t)), "\u25b8 Tell the others to do, ticked by handFalse")
    got = b("key:Up;key:L;settle;frame;resultsdump")
    t.check("every place of a step", "v.c" in " ".join(got), True)


def test_a_plan_with_a_mistake(t):
    p = project(t, PLAN.replace("word", "wrod", 1))
    got = problems(t.blit(p + "/core/a.c", cwd=p)("workdir:%s;settle;scandump" % p))
    t.check("at its line", got[1].startswith("E refactors/panels.toml:6 [refactors] No such setting: wrod"), True)
    t.write("p/refactors/panels.toml", "[tool]\nx = 1\n")
    got = t.blit(p + "/core/a.c", cwd=p)("workdir:%s;settle;scandump" % p)
    t.check("another tool's file: nothing said", problems(got), ["problems: 0"])


def test_a_plan_from_a_name(t):
    p = project(t, None)
    t.write("p/vendor/w.h", "Widget\n")
    b = t.blit(p + "/core/a.c", cwd=p)
    b("workdir:%s;settle;command:Plan a refactor\u2026;frame;key:Return;settle;frame" % p)
    text = plan(t, "widget")
    t.check("the name at the cursor, a step a folder", [l for l in text.split("\n") if l.startswith(("name", "files", "was", "exclude"))],
            ['name = "Replace Widget"', 'exclude = ["vendor/"]', 'name = "core"', 'files = ["core/**"]', "was = 2", 'name = "view"', 'files = ["view/**"]', "was = 1", 'name = "Nothing says Widget"', "was = 3"])
    got = rows(b(SHOW))
    t.check("and counted", "2 left of 2, in 2 of 2 files" in got[0] and "3 left of 3" in got[2], True)
