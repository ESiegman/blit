"""Pull requests and Actions runs of a Gitea and of a Forgejo, end to end:
origin on a server on this machine that gives recorded answers of their API
(fakegitea.py), the same commands and tabs as GitHub's, and what the server
was asked. Its token is kept in the keychain (a stand-in for secret-tool),
one for each server, and sent to no other.
"""

import os
import re
import shutil
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from fakegitea import TOKEN, Forge
from git import DOC_END, INIT, ci_list, ci_sums, fresh, git, lines, merged, new_branch_to_merged, path_without, push_refused, run, setup

PRS = "frame;gitwait;command:Git: Pull requests;settle;frame"
RUNS = "frame;gitwait;command:CI: Show the runs;settle;frame"
TAB = PRS + ";key:Return;frame;text:in a tab;findwait;key:Return;settle;frame"


def down(n):
    return ";key:Down" * n


def project(t, f, ssh=False, token=True):
    """ada's copy, its origin on the server (over ssh: the server's address said in init.lua), its token kept."""
    setup(t)
    fresh(t)
    host = "git.example.edu" if ssh else f.host
    t.init(INIT + 'blit.opt.git.forges["%s"] = "gitea"\n' % host + ('blit.opt.git.forge_urls["%s"] = "http://%s"\n' % (host, f.host) if ssh else ""))
    url = "git@git.example.edu:ada/poem.git" if ssh else "http://%s/ada/poem.git" % f.host
    git(t, "ada", "remote", "set-url", "origin", url)
    git(t, "ada", "config", "url.%s.insteadOf" % t.path("server.git"), url)  # (what git itself fetches: from this disk)
    # The pull request's head there, as such a server has it.
    git(t, "bo", "checkout", "-q", "-B", "loud")
    t.write("bo/poem.txt", "one\nTWO\nthree\nfour\nfive\n")
    git(t, "bo", "commit", "-q", "-a", "-m", "Louder")
    git(t, "bo", "push", "-q", "origin", "loud:refs/pull/12/head")
    if token:
        t.write("secrets/" + kept_as(f), TOKEN)
    return t.path("ada/poem.txt")


def kept_as(f):
    """The stand-in keychain's file for the server's token (its key: "token:gitea:ADDRESS")."""
    return re.sub(r"[^A-Za-z0-9._-]", "_", "token:gitea:http://" + f.host)


def last(t, script, poem, **kw):
    return run(t, poem, script, **kw)


def test_token_for_each_server(t):
    # Without a token a private repository is not to be had, and what to do
    # is said; "Keep a token in the keychain…" offers origin's server, the
    # token hidden as typed; then it is sent, there and nowhere else.
    with Forge("gitea") as f, Forge("gitea") as other:
        poem = project(t, f, token=False)
        out = [l for l in lines(t, PRS, poem) if l.startswith("blit: ")]
        t.check("a private one, not signed in", out, ["blit: %s has no such thing in ada/poem, or it is private: \"Keep a token in the keychain\u2026\" signs in" % f.host])
        out = lines(t, "frame;gitwait;command:Keep a token in the keychain\u2026;findwait;text:Gitea;findwait;key:Return;frame;finddump;key:Return;text:%s;finddump;key:Return;frame" % TOKEN, poem)
        t.check("origin's server offered, the token hidden, kept", [l for l in out if l.startswith(("input", "blit: "))],
                ["input [http://%s] 0 :" % f.host, "input [%s] 0 :" % ("*" * len(TOKEN)), "blit: The token of http://%s kept in the keychain: blit signs in there with it from now on" % f.host])
        with open(t.path("secrets", kept_as(f))) as s:
            t.check("(in the keychain)", s.read(), TOKEN)
        t.check("then the open ones", last(t, PRS + ";finddump", poem), "pick [] 3 : >#12  Louder poem  \u00b7 bo, loud #9  WIP: Draft idea  \u00b7 cy, idea  \u00b7 draft Closed and merged pull requests\u2026")
        t.check("(sent to it)", "token " + TOKEN in f.signed, True)
        # Another server of the same kind gets none.
        t.init(INIT + 'blit.opt.git.forge = "gitea"\n')
        git(t, "ada", "remote", "set-url", "origin", "http://%s/ada/poem.git" % other.host)
        lines(t, PRS, poem)
        t.check("another server asked, not sent it", (bool(other.asked), other.signed), (True, {None}))
        git(t, "ada", "remote", "set-url", "origin", "http://%s/ada/poem.git" % f.host)
        out = [l for l in lines(t, "frame;gitwait;command:Forget a token kept in the keychain\u2026;findwait;text:Gitea;findwait;key:Return;frame;key:Return;frame", poem) if l.startswith("blit: ")]
        t.check("forgotten", (out, os.path.exists(t.path("secrets", kept_as(f)))), (["blit: The token of http://%s is no longer kept in the keychain" % f.host], False))


def test_wrong_token(t):
    with Forge("forgejo") as f:
        poem = project(t, f)
        t.write("secrets/" + kept_as(f), "stale")
        out = [l for l in lines(t, PRS, poem) if l.startswith("blit: ")]
        t.check("one the server does not take: said", out, ["blit: %s does not take the token kept for it: \"Keep a token in the keychain\u2026\" keeps another" % f.host])


def test_pull_requests(t):
    # Listed; one's line comments as threads, checked out (its comments after
    # their lines), its changes, approved, answered; its tab; merged; a
    # pending review; a new one: what posts asked first, naming the server.
    with Forge("forgejo") as f:
        poem = project(t, f, ssh=True)
        t.check("the open ones (the address said for an ssh origin)", last(t, PRS + ";finddump", poem), "pick [] 3 : >#12  Louder poem  \u00b7 bo, loud #9  WIP: Draft idea  \u00b7 cy, idea  \u00b7 draft Closed and merged pull requests\u2026")
        t.check("the comments on its lines, as threads", last(t, PRS + ";key:Return;frame" + down(2) + ";key:Return;settle;frame;finddump", poem),
                "pick [] 4 : >poem.txt:2  ada: Why shout?     poem.txt:2  bo: For effect. poem.txt:4  ada: Nice. poem.txt (taken out)  cy: Keep it.")
        t.check("its changes in a tab", last(t, PRS + ";key:Return;frame;key:Down;key:Return;settle;frame;lsptext", poem),
                "diff --git a/poem.txt b/poem.txt / index 1111111..2222222 100644 / --- a/poem.txt / +++ b/poem.txt / @@ -1,3 +1,3 @@ /  one / -two / +TWO /  three")
        f.asked.clear()
        t.check("approved, asked first", last(t, PRS + ";key:Return;frame" + down(3) + ";key:Return;settle;asked", poem), "Approve #12 on %s?" % f.host)
        t.check("(told)", f.posts(), ['POST /pulls/12/reviews {"event":"APPROVED","body":"","comments":[]}'])
        f.asked.clear()
        lines(t, PRS + ";key:Return;frame" + down(2) + ";key:Return;settle;frame;key:Down;key:Return;frame;key:Down;key:Return;frame;text:Fair \"enough\";key:Return;settle", poem)
        t.check("an answer: on the same line, so in its thread", f.posts(), ['POST /pulls/12/reviews {"event":"COMMENT","body":"","comments":[{"path":"poem.txt","body":"Fair \\"enough\\"","new_position":2,"old_position":0}]}'])
        got = lines(t, TAB + ";tabsdump;lsptext", poem)
        t.check("its tab", got[-2:], ["poem.txt | PR #12",
                "# #12 Louder poem /  / bo \u00b7 loud \u2192 main \u00b7 open \u00b7 changes requested \u00b7 +1 \u22121 \u00b7 mergeable / http://" + f.host + "/ada/poem/pulls/12 /  / ## Description /  / Makes the second line louder. /  / "
                "## Checks /  / \u2717 tests.yml / build (push) / \u2713 lint /  / ## Files /  / poem.txt  +1 \u22121 /  / ## Conversation /  / ### cy \u00b7 2026-11-30 /  / Looks good to me. /  / "
                "### ada \u00b7 2026-11-30 /  / Quieter, please. /  / "
                "## Review threads /  / ### poem.txt:2 / ada: Why shout? It is loud. /   bo: For effect. /  / ### poem.txt:4 / ada: Nice. /  / ### poem.txt (taken out) / cy: Keep it."])
        t.check("Enter on a check: its run, by the run's own id", last(t, TAB + down(11) + ";key:Return;settle;frame;tabsdump", poem), "poem.txt | PR #12 | CI: run 901")
        f.asked.clear()
        t.check("a comment, asked first", "Post this comment on #12 on %s?" % f.host in "\n".join(lines(t, TAB + ";command:Git: Comment on the pull request\u2026;text:Nice;key:Return;settle;asked", poem)), True)
        t.check("(told)", f.posts(), ['POST /issues/12/comments {"body":"Nice"}'])
        f.asked.clear()
        t.check("merged (squashed), asked first", last(t, TAB + ";command:Git: Merge the pull request\u2026;frame;key:Down;key:Return;settle;asked", poem), "Merge #12 on %s (squashed)?" % f.host)
        t.check("(told)", f.posts(), ['POST /pulls/12/merge {"Do":"squash"}'])
        f.asked.clear()
        got = last(t, TAB + ";open:%s;key:Down;key:Down;command:Git: Add a line comment to the pending review\u2026;text:Too loud;key:Return;settle;frame;command:Git: Send the pending review\u2026;frame;key:Down;key:Down;key:Return;text:Please;key:Return;settle;asked" % poem, poem)
        t.check("a pending review, sent as one", got, "Send a review of #12 with 1 line comment on %s?" % f.host)
        t.check("(told)", f.posts(), ['POST /pulls/12/reviews {"event":"REQUEST_CHANGES","body":"Please","comments":[{"path":"poem.txt","body":"Too loud","new_position":3,"old_position":0}]}'])
        make = "frame;gitwait;command:Git: Make a pull request of this branch\u2026;settle;frame;key:Return;frame;text:Why;key:Return;settle;asked"
        f.asked.clear()
        out = lines(t, make, poem)
        t.check("a new one, of the branch it would go into: said", ("blit: main is the branch it would go into: make one for the change" in out, f.posts()), (True, []))
        git(t, "ada", "checkout", "-q", "-b", "soft")
        t.check("of another branch, not pushed, asked first", last(t, make, poem), "Push soft to origin, then make a pull request on %s of it: \u201cStart\u201d?" % f.host)
        t.check("(pushed)", git(t, None, "--git-dir", t.path("server.git"), "rev-parse", "soft"), git(t, "ada", "rev-parse", "soft"))
        t.check("(told)", f.posts(), ['POST /pulls {"title":"Start","body":"Why","head":"soft","base":"main"}'])


def test_from_a_new_branch_to_merged(t):
    # A branch only here: pushed and its pull request made (one question);
    # merged from the list; then in the list of those closed and merged.
    with Forge("gitea", repo=t.path("server.git")) as f:
        poem = project(t, f)
        t.check("made, and its tab", *new_branch_to_merged(t, poem, f.host, ";settle;frame"))
        t.check("(told)", f.posts(), ['POST /pulls {"title":"Softly","body":"Why","head":"soft","base":"main"}', 'POST /pulls/13/merge {"Do":"squash"}'])
        merged(t, poem, ";settle;frame", "#13  Softly  \u00b7 ada, soft  \u00b7 merged #8  Softer poem  \u00b7 ada, softer  \u00b7 merged #6  In prose  \u00b7 cy, prose  \u00b7 closed")


def test_a_push_refused(t):
    with Forge("forgejo", repo=t.path("server.git")) as f:
        poem = project(t, f)
        push_refused(t, poem, ";settle;frame", f.posts)


def test_checked_out(t):
    # Its head fetched and the branch pr-12 made of it, its comments after
    # their lines; again, once the pull request has moved on: brought up to it.
    with Forge("gitea") as f:
        poem = project(t, f)
        out = PRS + ";key:Return;frame;key:Return;settle;frame;prdump"
        t.check("its comments after their lines", last(t, out, poem), "#12: poem.txt:2 ada poem.txt:2 bo(answer) poem.txt:4 ada poem.txt:3 cy(taken out) | notes 2")
        t.check("on its branch", (git(t, "ada", "branch", "--show-current").strip(), git(t, "ada", "show", "HEAD:poem.txt").split("\n")[1]), ("pr-12", "TWO"))
        t.write("bo/poem.txt", "one\nTWO!\nthree\nfour\nfive\n")
        git(t, "bo", "commit", "-q", "-a", "-m", "Louder still")
        git(t, "bo", "push", "-q", "origin", "loud:refs/pull/12/head")
        git(t, "ada", "checkout", "-q", "main")
        lines(t, out, poem)
        t.check("again: brought up to date", git(t, "ada", "show", "pr-12:poem.txt").split("\n")[1], "TWO!")
        git(t, "ada", "checkout", "-q", "pr-12")
        got = last(t, "frame;gitwait;frame;settle;frame;statusdump", poem)
        t.check("the status bar: the branch's pull request and its checks", re.findall(r"#12 \S+ \S+", got), ["#12 \u27131 \u27171"])


def runs_of(t, kind, first, jobs, rerun, cancel, steps=False):
    with Forge(kind) as f:
        poem = project(t, f)
        got = last(t, RUNS + ";finddump", poem)
        LOUD, MAIN, OK = "\u2717 tests.yml #13  Loudest poem  \u00b7 loud, push, AGO", "\u2717 tests.yml #12  Louder poem  \u00b7 main, push, AGO", "\u2713 tests.yml #11  Quieter poem  \u00b7 main, push, AGO"
        t.check(kind + ": the branch's runs", ci_list(got), "pick [] (Alt+A: all branches, Alt+F: only failed) 2 : >" + MAIN + " " + OK)
        got = [ci_list(l) for l in lines(t, RUNS + ";key:alt+a;settle;frame;findprompt;finddump;key:alt+f;settle;frame;findprompt;finddump", poem)[-4:]]
        t.check(kind + ": Alt+A: every branch's; Alt+F: those that failed", got,
                ["CI runs of all branches", "pick [] (Alt+A: only main, Alt+F: only failed) 3 : >" + LOUD + " " + MAIN + " " + OK, "Failed CI runs of all branches", "pick [] (Alt+A: only main, Alt+F: passed ones too) 2 : >" + LOUD + " " + MAIN])
        t.check(kind + ": (the server asked for those alone)", "GET /actions/runs?limit=50&status=failure" in f.asked, True)
        tab = RUNS + ";key:Return;settle;frame"
        got = lines(t, tab + ";caretdump;lsptext", poem)
        t.check(kind + ": one's jobs, the cursor on the failed one", got[-2:], ["*5:1", "\u2717 tests.yml #12  Louder poem / main, push, 0123456789 / http://" + f.host + "/ada/poem/actions/runs/" + ("12" if kind == "forgejo" else "7001") + " /  / " + jobs + " /  / Artefacts /     \U0001f4e6 reports  2 KB /     \U0001f4e6 old-logs  4.8 MB  (expired)"])
        log = tab + ";key:Return;settle;frame;tablewait;"
        t.check(kind + ": the cursor on the error, which Enter goes to in the file", lines(t, log + "key:Return;frame;tabsdump;caretdump", poem)[-2:], ["poem.txt | CI: tests.yml #12 | CI log: tests.yml #12 build", "*2:1"])
        got = lines(t, log + "tabsdump;problemsdump;logdump", poem)
        t.check(kind + ": Enter: the job's log, its error a problem in the file here", ("CI log: tests.yml #12 build" in " ".join(got), "poem.txt | >E 2:1 the poem is too loud" in " ".join(got)), (True, True))
        step = lambda name: " step=" + name if steps else ""
        said = ["1 info 2026-11-30T10:00:01.000Z act_runner(version:v0.2.13) received task" + step("Set up job"), "2 info 2026-11-30T10:00:02.000Z [1/2] Building CXX object poem.o" + step("Build"),
                "3 error 2026-11-30T10:00:03.000Z poem.txt:2:1: error: the poem is too loud" + step("Build"), "4 info 2026-11-30T10:00:04.000Z ninja: build stopped: subcommand failed." + step("Build")]
        log_of = lambda l: l.split(" | ")[1:]
        t.check(kind + ": the log, each line's time, level and step, without colours", log_of(got[-1]), said)
        if steps:
            t.check(kind + ": filtered by step", log_of(last(t, log + 'key:f;text:step="Set up job";key:Return;tablewait;frame;logdump', poem)), said[:1])
            t.check(kind + ": the steps add up to their job", ci_sums(jobs), {"build": (72, 72)})
        f.asked.clear()
        t.check(kind + ": its failed jobs run again, asked first", last(t, tab + ";command:Run the CI run's failed jobs again;settle;asked", poem), "Run the failed jobs of tests.yml #12 again?")
        t.check(kind + ": (told)", f.posts(), rerun)
        f.asked.clear()
        out = lines(t, tab + ";command:CI: Cancel the run;settle", poem)
        t.check(kind + ": cancelled", (f.posts(), out[-1]), (["POST /actions/runs/%d/cancel" % first], "blit: " + cancel.replace("HOST", f.host)))
        f.asked.clear()
        lines(t, "frame;gitwait;command:Git: Read the failed CI jobs' logs into Problems;settle", poem)
        t.check(kind + ": the branch's latest run's failed logs", [a for a in f.asked if "logs" in a], ["GET /actions/jobs/8001/logs"])
        # An artefact: downloaded, taken out of its zip here, and read.
        cache = t.path("cache-" + kind)
        shutil.rmtree(cache, ignore_errors=True)
        env = {"XDG_CACHE_HOME": cache, "BLIT_CACHE_DIR": cache}
        art = tab + ";key:" + DOC_END + ";key:Up;key:Return;settle;frame;asked;lsptext;coveragedump"
        got = lines(t, art, poem, env=env)
        t.check(kind + ": an artefact, asked first", "Download the artefact reports (2 KB) of tests.yml #12 from %s?" % f.host in got, True)
        t.check(kind + ": what was read in it", "2 tests (1 failed); coverage of 1 file of the project" in " ".join(got) and "poem.txt=67%" in " ".join(got), True)
        t.check(kind + ": from the server's storage, the token not sent there", f.stored, [("/reports.zip?signed=1", None)])
        f.asked.clear()
        lines(t, art, poem, env=env)
        t.check(kind + ": downloaded once", [a for a in f.asked if a.endswith("/zip")], [])


def test_gitea_runs(t):
    runs_of(t, "gitea", 7001, "\u2717 build  1 min 12 s /     \u2713 Set up job  2 s /     \u2717 Build  1 min 10 s / \u2713 lint", ["POST /actions/runs/7001/rerun-failed-jobs"],
            "HOST has no way to cancel a run from outside its pages: Forgejo 16 and the Gitea after 1.26 have one", steps=True)


def test_forgejo_runs(t):
    # (It runs a job at a time again: the one that failed.)
    runs_of(t, "forgejo", 901, "\u2717 build / \u2713 lint", ["POST /actions/runs/901/rerun-failed-jobs", "POST /actions/jobs/8001/rerun"], "tests.yml #12 cancelled")


def test_no_server(t):
    with Forge("gitea") as f:
        poem = project(t, f)
    out = [l for l in lines(t, PRS, poem) if l.startswith("blit: ")]
    t.check("no answer: said, naming the server", (len(out), out[-1].startswith("blit: %s: " % f.host) if out else out), (1, True))


def test_no_curl(t):
    with Forge("gitea") as f:
        poem = project(t, f)
        out = [l for l in lines(t, PRS, poem, env={"PATH": path_without(t, "curl")}) if l.startswith("blit: ")]
        t.check("curl not installed: said", out[-1:], ["blit: curl is not installed on %s, which blit asks %s with" % (t.machine, f.host)])
