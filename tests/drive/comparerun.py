"""Two versions of a project built and tested in copies of their own
(src/app/appcomparerun.cpp): chosen and started from the command, what the
Comparison tab says, stopped, shown again by a later blit, run again and
taken away, with the project left as it is. The project is a few lines of sh.
"""

import json
import os
import subprocess

INIT = "blit.opt.lsp.enabled = false\nblit.opt.editor.modal = false\n"
RUN = "command:Git: Build and test two versions in copies…;findwait;"
KEPT = "command:Git: Show the versions built in copies…;settle;findwait;"
TEST = """if [ -f fails ]; then f='<failure message="no">x</failure>'; c=1; else f=; c=0; fi
echo "<testsuite><testcase name='adds' classname='sum'/><testcase name='carries' classname='sum'>$f</testcase></testsuite>" >$2
exit $c
"""


def git(t, *args):
    return subprocess.run(["git", "-C", t.path("sum")] + list(args), env=dict(t.env, GIT_OPTIONAL_LOCKS="0"), stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True).stdout


def setup(t):
    t.tool("git")
    t.init(INIT)
    t.env.update({"GIT_CONFIG_GLOBAL": "/dev/null", "GIT_CONFIG_SYSTEM": "/dev/null", "BLIT_CACHE_DIR": t.path("cache")})
    t.env.pop("BLIT_RECENT_FILE", None)
    t.write("sum/build.sh", "cat sum.c >$1/made\n")
    t.write("sum/test.sh", TEST)
    t.write("sum/sum.c", "one\n")
    git(t, "init", "-q", "-b", "main")
    git(t, "config", "user.name", "Ada")
    git(t, "config", "user.email", "ada@example.invalid")
    git(t, "add", "-A")
    git(t, "commit", "-q", "-m", "Start")
    git(t, "tag", "v1")
    t.write("sum/sum.c", "two\n")
    t.write("sum/notes.txt", "mine\n")


def state(t):
    """What must be as it was: git's status, the branch, the worktrees, the index, and the files."""
    with open(t.path("sum/.git/index"), "rb") as f:
        index = f.read()
    files = {}
    for where, dirs, names in os.walk(t.path("sum")):
        dirs[:] = [d for d in dirs if d != ".git"]
        for n in names:
            with open(os.path.join(where, n), "rb") as f:
                files[os.path.relpath(os.path.join(where, n), t.path("sum"))] = f.read()
    return dict(files, status=git(t, "status", "--porcelain", "--branch"), refs=git(t, "for-each-ref"), worktrees=git(t, "worktree", "list"), index=index)


def changed(was, now):
    """What of two such is not the same."""
    return sorted(k for k in set(was) | set(now) if was.get(k) != now.get(k))


def run(t, script, env=None):
    return t.once("frame;gitwait;" + script, t.path("sum/sum.c"), size="1200x700", env=env or {})


def typed(text):
    return "key:cmd+a;text:%s;key:Return;" % text


def asked(build="sh build.sh {build}", test="sh test.sh {build} {junit}"):
    """The base v1, against the files as they are, with these two commands."""
    return RUN + "text:v1;key:Return;gitwait;findwait;key:Return;settle;findwait;" + typed(build) + "findwait;" + typed(test)


def runs(t):
    apart = t.path("cache/apart")
    return sorted(os.listdir(apart)) if os.path.isdir(apart) else []


def has(out, *parts):
    text = out[-1] if out else ""
    return [p for p in parts if p not in text] or "all"


def test_two_versions(t):
    setup(t)
    t.write("sum/fails", "")
    was = state(t)
    out = run(t, asked() + "settle:120000;comparisondump")
    t.check("a test that fails in the files as they are and not in v1", has(out, "base: 2 tests passed; candidate: 1 of 2 tests failed", "v1 and the files as they are|", "base  v1 at ", "Fails in candidate and not in base: sum.carries"), "all")
    t.check("the project is as it was", changed(was, state(t)), [])
    t.check("the copies stay", len(runs(t)), 1)
    out = run(t, KEPT + "key:Return;settle;comparisondump")
    t.check("a later blit shows it", has(out, "base: 2 tests passed; candidate: 1 of 2 tests failed", "    sum.carries"), "all")
    os.remove(t.path("sum/fails"))
    out = run(t, KEPT + "key:Return;settle;key:r;settle:120000;comparisondump")
    t.check("run again, of the files as they are then", has(out, "base: 2 tests passed; candidate: 2 tests passed"), "all")
    before = runs(t)
    t.check("in copies of its own", len(before), 2)
    out = run(t, KEPT + "key:Return;settle;answer:yes;key:d;settle;comparisondump")
    t.check("taken away", (out[-1], len(runs(t))), ("Its copies were taken away.", 1))
    t.check("the project as it was, still", changed(was, state(t)), ["fails", "status"])  # (the file taken out above)


def test_a_build_that_fails_is_no_failed_test(t):
    setup(t)
    t.write("sum/build.sh", "echo \"$PWD/sum.c:1: error: no such thing\"; exit 1\n")
    out = run(t, asked() + "settle:120000;comparisondump")
    t.check("said so, with what it said last", has(out, "base: 2 tests passed; candidate: does not build", "  build  failed, exit status 1", "|    candidate/sum.c:1: error: no such thing|", "  test   not run"), "all")
    out = run(t, asked("sh build.sh {build}", "sh nothing.sh {junit}") + "settle:120000;comparisondump")
    t.check("and tests that cannot be run are none either", has(out, "base: could not be tested: the command wrote no report"), "all")
    out = run(t, asked("", "") + "frame;dump:status")
    t.check("nothing to do is refused, and nothing copied", len(runs(t)), 2)
    out = run(t, RUN + "text:nowhere;key:Return;gitwait;settle")
    t.check("nor a version that is not there", out[-1], "blit: Git knows no commit called nowhere")


def test_stopped_and_cleaned(t):
    setup(t)
    was = state(t)
    # (Its own word that it began: a file in its build folder.)
    out = run(t, asked("touch {build}/began && exec sleep 600", "true") + "comparisonwait:  build  running;key:x;settle:60000;comparisondump")
    t.check("stopped", has(out, "base: stopped; candidate: stopped"), "all")
    t.check("the project is as it was", changed(was, state(t)), [])
    (one,) = runs(t)
    with open(t.path("cache/apart/%s/run.json" % one)) as f:
        t.check("its record says what is its own", sorted(json.load(f)["owned"]) != [], True)
    t.write("cache/apart/other/keep.txt", "somebody else's\n")
    out = run(t, KEPT + "key:Return;settle;answer:yes;key:d;settle;comparisondump")
    t.check("and taken away, with nothing else", (out[-1], runs(t), os.path.exists(t.path("cache/apart/other/keep.txt"))), ("Its copies were taken away.", ["other"], True))


def test_a_folder_not_trusted(t):
    setup(t)
    out = run(t, "answer:no;" + asked() + "settle;asked;comparisondump", env={"BLIT_TRUST_PROJECTS": None})
    said = "What builds and tests it is this project's own code, and you have not trusted the folder yet"
    t.check("whose the commands are", any(said in l for l in out), True)
    t.check("asked first, and not run", ("sh build.sh {build}" in "\n".join(out), out[-1], runs(t)), (True, "no comparison tab", []))
