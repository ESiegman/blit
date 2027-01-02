"""Long refactors followed (src/app/apprefactorsteps.cpp): a plan in the
project's refactors/ folder, what is left of its steps counted as one types
and as other programs write, a step finished noted in the plan, one that
comes back a problem and marked; steps ticked by hand, the start's counts
written, and a plan started from the name at the cursor.
"""

import os
import re
import subprocess
import sys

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
    subprocess.run(["git", "-c", "maintenance.auto=false", "-c", "gc.auto=0", "-C", t.path("p")] + list(args), env=e, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=True)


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
    b("workdir:%s;settle;command:Plan a refactor\u2026;frame;key:Return;settle;frame;key:Return;settle;frame" % p)
    text = plan(t, "widget")
    t.check("the name at the cursor, a step a folder", [l for l in text.split("\n") if l.startswith(("name", "files", "was", "exclude"))],
            ['name = "Replace Widget"', 'exclude = ["vendor/"]', 'name = "core"', 'files = ["core/**"]', "was = 2", 'name = "view"', 'files = ["view/**"]', "was = 1", 'name = "Nothing says Widget"', "was = 3"])
    got = rows(b(SHOW))
    t.check("and counted", "2 left of 2, in 2 of 2 files" in got[0] and "3 left of 3" in got[2], True)


MAKE = "key:cmd+Return" if sys.platform == "darwin" else "key:ctrl+Return"


def said(out):
    return [l[6:] for l in out if l.startswith("blit: ")]


def test_carried_out_step_by_step(t):
    """A plan with the new name: each of its three steps replaced through the
    preview, and what is left counts down."""
    t.tool("git")
    p = project(t, None)
    t.write("p/core/b.c", "int b;\nWidget *b, *c = (Widget *)b;\n")
    t.write("p/top.c", "Widget *top; Widgets *other;\n")
    git(t, "init", "-q", "-b", "main")
    git(t, "add", "-A")
    git(t, "commit", "-q", "-m", "Start")
    b = t.blit(p + "/core/a.c", cwd=p)
    b("workdir:%s;settle;command:Plan a refactor\u2026;frame;key:Return;settle;frame;text:my Widget;key:Return;settle;frame" % p)
    t.check("a new name with the old in it is refused", os.path.exists(p + "/refactors/widget.toml"), False)
    b("key:cmd+A;text:Panel;key:Return;settle;frame")
    text = plan(t, "widget")
    t.check("each step has the new name", (text.count('word = "Widget"\nto = "Panel"\n'), [l for l in text.split("\n") if l.startswith("name")]),
            (4, ['name = "Replace Widget"', 'name = "The top folder"', 'name = "core"', 'name = "view"', 'name = "Nothing says Widget"']))
    # (Three steps: the top folder's is the last one's here.)
    parts = text.split("\n[[step]]\n")
    t.write("p/refactors/widget.toml", "\n[[step]]\n".join([parts[0]] + parts[2:]))
    git(t, "add", "-A")
    git(t, "commit", "-q", "-m", "Plan")
    b = t.blit(p + "/core/a.c", cwd=p)
    left = lambda got: [re.sub(r"^[^ ]* (.*?) [\u2588\u2591].*?(\d+) left of (\d+).*", r"\1 \2/\3", l) if " left of " in l else re.sub(r" [\u2588\u2591]+| \d{4}-.*", "", l)[2:] for l in rows(got)]
    got = b("workdir:%s;settle;%s" % (p, SHOW))
    t.check("what there is", left(got), ["core 3/3", "view 1/1", "Nothing says Widget 5/5"])
    got = b("key:R;settle;frame;lsptext")
    shown = got[-1].split(" / ")
    t.check("the first step's files, all ticked, the changes first", (shown[0], shown[3:5]),
            ("Replace Widget with Panel: core  \u00b7 2 changes in 2 files", ["[x] core/a.c  1 change", "[x] core/b.c  1 change"]))
    t.check("nothing made yet", open(p + "/core/a.c").read(), "Widget *a;\n")
    b(MAKE + ";settle")
    t.check("made", (open(p + "/core/a.c").read(), open(p + "/core/b.c").read()), ("Panel *a;\n", "int b;\nPanel *b, *c = (Panel *)b;\n"))
    got = wait(b, "2 left of 5")
    t.check("back in the tab: the first is finished, the last has less left", left(got), ["\u2713 core finished", "view 1/1", "Nothing says Widget 2/5"])
    # (The cursor stays at its step: down to the next one.)
    b("command:Go to line\u2026;text:%d;key:Return;frame;key:R;settle;frame;%s;settle" % (line_of(got, "view"), MAKE))
    got = wait(b, "1 left of 5")
    t.check("the second", left(got), ["\u2713 core finished", "\u2713 view finished", "Nothing says Widget 1/5"])
    b("command:Go to line\u2026;text:%d;key:Return;frame;key:R;settle;frame;%s;settle" % (line_of(got, "Nothing says"), MAKE))
    got = wait(b, "Finished")
    t.check("the third, and a longer word left alone", (left(got), open(p + "/top.c").read()), (["\u2713 core finished", "\u2713 view finished", "\u2713 Nothing says Widget finished"], "Panel *top; Widgets *other;\n"))
    t.check("each noted in the plan", len(re.findall(r'done = "\d{4}-\d\d-\d\d"', plan(t, "widget"))), 3)


def line_of(got, name):
    """The tab's line with a step, from 1."""
    lines = [l for l in got if re.search("[\u25b8\u25be]", l)][-1].split("|")
    return 1 + next(i for i, l in enumerate(lines) if re.search("[\u25b8\u25be].*" + name, l))


def test_a_step_without_the_new_text(t):
    p = project(t, PLAN + 'why = "by post"\n')
    b = t.blit(p + "/core/a.c", cwd=p)
    b("workdir:%s;settle;%s;key:R;settle;frame;text:Panel;key:Return;settle;frame" % (p, SHOW))
    t.check("asked for, and written in the plan", 'name = "The core"\nto = "Panel"\nfiles = "core/**"\n' in plan(t), True)
    t.check("then its changes first", b("lsptext")[-1].split(" / ")[0], "Replace Widget with Panel: The core  \u00b7 2 changes in 2 files")
    got = b("key:cmd+W;settle;frame;resultsdump")
    t.check("put aside: as it was", (open(p + "/core/a.c").read(), "2 left of 4" in " ".join(rows(got))), ("Widget *a;\n", True))
