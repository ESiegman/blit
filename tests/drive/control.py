"""blit asked from outside and about itself: a script's asks of the blit
running (--remote-query, --remote-eval, --remote-command) and stdin handed
over (`blit -`), through the instance socket; a folder's own files held
back until it is trusted (and git's settings of its own); messages muted by kind; and the views of
what blit is doing (its own state, the network log, the language servers).
"""

import json
import os
import re
import stat
import subprocess
import time


def setup(t):
    t.write("work/a.txt", "one\ntwo\nthree\n")
    t.env["BLIT_INSTANCE_SOCKET"] = t.path("sock")


def ask(t, b, args, stdin=None):
    """A `blit ARGS` of its own (a script's), answered by blit b, whose main
    loop is run until it is: its exit code and what it printed."""
    p = subprocess.Popen([t.binary] + args, stdin=subprocess.PIPE if stdin is not None else subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=t.env, cwd=t.path("work"), text=True)
    if stdin is not None:
        p.stdin.write(stdin)
        p.stdin.close()
    end = time.time() + 30
    while p.poll() is None and time.time() < end:
        b("wait:100")  # (kept: blit's loop run in steps while the asker's answer is waited for)
    if p.poll() is None:
        p.kill()
    out = p.stdout.read()
    p.wait()
    return p.returncode, out.strip()


def test_remote_control(t):
    setup(t)
    b = t.blit(t.path("work/a.txt"), cwd=t.path("work"))
    b("workdir:%s;frame;settle" % t.path("work"))
    mode = os.stat(t.path("sock")).st_mode
    t.check("the socket: a socket, this account's alone", (stat.S_ISSOCK(mode), mode & 0o077), (True, 0))
    rc, out = ask(t, b, ["--remote-query", "state"])
    state = json.loads(out) if out.startswith("{") else {}
    t.check(
        "the state: the folder, the files open, the cursor",
        (rc, state.get("ok"), state.get("folder"), [os.path.basename(f["path"]) for f in state.get("files", [])], state.get("cursor", {}).get("line")),
        (0, True, t.path("work"), ["a.txt"], 1),
    )
    t.check("Lua's value, as JSON", ask(t, b, ["--remote-eval", "1 + 2"]), (0, '{"ok":true,"value":3}'))
    rc, out = ask(t, b, ["--remote-eval", "{ lines = blit.info().lines, name = blit.info().name, list = { 1, 'two' } }"])
    t.check("a table: an object, a list", (rc, json.loads(out) if out.startswith("{") else out), (0, {"ok": True, "value": {"lines": 3, "name": "a.txt", "list": [1, "two"]}}))
    rc, out = ask(t, b, ["--remote-eval", "error('on purpose')"])
    t.check("Lua that fails: why, and exit 1", (rc, re.sub(r'"error":".*on purpose.*"', '"error":"...on purpose"', out)), (1, '{"ok":false,"error":"...on purpose"}'))
    b("lua:for i = 1, 205 do blit.notify('note ' .. i) end;frame")
    rc, out = ask(t, b, ["--remote-eval", "error('after many')"])
    t.check("the same with the messages' list full", "after many" in out, True)
    t.check("a command by its name", ask(t, b, ["--remote-command", "New file"]), (0, '{"ok":true,"command":"New file"}'))
    rc, out = ask(t, b, ["--remote-query", "state"])
    t.check("and done: two tabs", len(json.loads(out).get("files", [])) if rc == 0 else out, 2)
    t.check("a command that is not one", ask(t, b, ["--remote-command", "Frobnicate everything"]), (1, '{"ok":false,"error":"no command called \\"Frobnicate everything\\""}'))
    t.check("a query that is not one", ask(t, b, ["--remote-query", "weather"])[0], 1)
    rc, out = ask(t, b, ["-"], stdin="from a pipe\nsecond line\n")
    t.check("stdin handed over: a new tab with it, not saved", (rc, ask(t, b, ["--remote-eval", "{ blit.text(blit.buf()), blit.info().modified, blit.info().path }"])), (0, (0, '{"ok":true,"value":["from a pipe\\nsecond line\\n",true,""]}')))


def test_no_blit_to_ask(t):
    setup(t)
    p = subprocess.run([t.binary, "--remote-query", "state"], env=t.env, capture_output=True, text=True, timeout=30)
    t.check("nobody listening: said, exit 1", (p.returncode, p.stderr.strip()), (1, "blit: no blit of this program is running to ask"))


def git(t, *args):
    subprocess.run(["git"] + list(args), check=True, capture_output=True, env=dict(t.env, GIT_CONFIG_GLOBAL="/dev/null", GIT_CONFIG_NOSYSTEM="1"))


def cloned(t):
    t.tool("git")
    t.write("proj/a.txt", "x\n")
    t.write("proj/.blit/init.lua", "blit.opt.editor.tab_width = 3\n")
    git(t, "init", "-q", t.path("proj"))
    git(t, "-C", t.path("proj"), "remote", "add", "origin", "https://example.invalid/proj.git")


def test_trust(t):
    # Trust is the user's choice alone: a folder with no git remote (a ZIP
    # unpacked) waits as a clone does; the message's button asks, in a box
    # with Trust and Not now; a changed .blit/init.lua asks again.
    real = {"BLIT_TRUST_PROJECTS": None}  # (the real thing: not every folder trusted, as the other tests have it)
    t.write("proj/a.txt", "x\n")
    t.write("proj/.blit/init.lua", "blit.opt.editor.tab_width = 3\n")
    show = "lua:print(blit.opt.editor.tab_width)"
    out = t.once("workdir:%s;frame;settle;%s;toastdump" % (t.path("proj"), show), t.path("proj/a.txt"), env=real)
    asked = [l for l in out if "[Trust\u2026]" in l]
    t.check("an unpacked folder's .blit/init.lua: not run", out[-2:-1], ["blit: 4"])
    t.check("and the folder offered to be trusted", asked[0].split(" | ")[0].replace(t.dir, "~") if asked else out,
            '~/proj is not trusted, so blit runs none of its own files: .blit/init.lua. Trust\u2026 shows them, with Trust and Not now ("Trust this folder" in the command search asks again). [Trust\u2026]')
    out = t.once("workdir:%s;frame;settle;toastclick;settle;asked;%s" % (t.path("proj"), show), t.path("proj/a.txt"), env=real)
    box = "\n".join(out).replace(t.dir, "~")
    t.check("its button: a box that asks, what would run shown", ("Trust ~/proj?" in box, ".blit/init.lua:\n    blit.opt.editor.tab_width = 3" in box), (True, True))
    t.check("Trust: run", out[-1:], ["blit: 3"])
    out = t.once("workdir:%s;frame;settle;%s" % (t.path("proj"), show), t.path("proj/a.txt"), env=real)
    t.check("and remembered", out[-1:], ["blit: 3"])
    t.write("proj/.blit/init.lua", "blit.opt.editor.tab_width = 5\n")
    out = t.once("workdir:%s;frame;settle;%s;toastdump" % (t.path("proj"), show), t.path("proj/a.txt"), env=real)
    t.check("changed since (a pull): not run", out[-2:-1], ["blit: 4"])
    t.check("and asked again", [l.split(" | ")[0].replace(t.dir, "~") for l in out if "[Trust\u2026]" in l],
            ["~/proj/.blit/init.lua is new or changed since you trusted the folder, so it waits. Trust\u2026 shows it, with Trust and Not now. [Trust\u2026]"])
    out = t.once("workdir:%s;frame;settle;toastclick;settle;%s" % (t.path("proj"), show), t.path("proj/a.txt"), env=real)
    t.check("trusted again: run", out[-1:], ["blit: 5"])
    # A project's own init.lua cannot say folders are trusted.
    t.write("proj/.blit/init.lua", "blit.opt.trust.projects = false\n")
    out = t.once("workdir:%s;frame;settle;toastclick;settle;lua:print(blit.opt.trust.projects)" % t.path("proj"), t.path("proj/a.txt"), env=real)
    t.check("trust.projects from a project's file: refused", out[-1:], ["blit: true"])
    t.write("init.lua", "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.trust.projects = false\n")
    t.write("other/a.txt", "x\n")
    t.write("other/.blit/init.lua", "blit.opt.editor.tab_width = 2\n")
    out = t.once("workdir:%s;frame;settle;%s" % (t.path("other"), show), t.path("other/a.txt"), env=real)
    t.check("trust.projects off: every folder's run", out[-1:], ["blit: 2"])


def test_no_longer_trusted(t):
    # "Stop trusting this folder": what its init.lua set goes at once, and it
    # is held back from then on, until it is trusted again.
    real = {"BLIT_TRUST_PROJECTS": None}
    t.write("proj/a.txt", "x\n")
    t.write("proj/.blit/init.lua", "blit.opt.editor.tab_width = 3\nblit.command('Mine', function() print('mine ran') end, { title = 'Mine' })\n")
    show = "lua:print(blit.opt.editor.tab_width)"
    go = "workdir:%s;frame;settle;" % t.path("proj")
    stop = "command:Stop trusting this folder;settle;frame;settle;"
    f = t.path("proj/a.txt")
    out = t.once(go + stop + "toastdump", f, env=real)
    t.check("one that is not", "~/proj is not trusted" in "\n".join(out).replace(t.dir, "~"), True)
    out = t.once(go + "toastclick;settle;%s;command:Mine;settle;" % show + stop + show + ";command:Mine;settle;asked", f, env=real)
    t.check("what it set is gone, and its commands", [l for l in out if l in ("blit: 3", "blit: 4", "blit: mine ran")], ["blit: 3", "blit: mine ran", "blit: 4"])
    t.check("said", any("Stopped trusting" in l for l in out), True)
    out = t.once(go + show + ";toastdump", f, env=real)
    t.check("and remembered: offered as a folder never trusted is", (out[-2:-1], "[Trust\u2026]" in out[-1]), (["blit: 4"], True))
    # Trusted because the folder it is in is: asked first, that one named.
    os.makedirs(t.path("cache"), exist_ok=True)
    t.once("workdir:%s;frame;settle;command:Trust this folder;settle" % t.dir, f, env=real)
    out = t.once(go + show + ";" + stop + "asked;" + show, f, env=real)
    box = "\n".join(out).replace(t.dir, "~")
    t.check("inside a trusted folder: that one is named in the question", "It is trusted together with these, which stop being trusted too:\n\n  ~\n" in box, True)


def test_trust_each_script(t):
    # Each script of a trusted folder is as it was shown: a local.lua that
    # comes later waits; one saved in blit is trusted, that one alone.
    real = {"BLIT_TRUST_PROJECTS": None}
    show = "lua:print(blit.opt.editor.tab_width)"
    offered = lambda out: [l.split(" | ")[0].split(". Trust\u2026")[0].replace(t.dir, "~") for l in out if "[Trust\u2026]" in l]
    t.write("proj/a.txt", "x\n")
    t.write("proj/.blit/init.lua", "blit.opt.editor.tab_width = 3\n")
    go = "workdir:%s;frame;settle;" % t.path("proj")
    t.once(go + "toastclick;settle", t.path("proj/a.txt"), env=real)
    t.write("proj/.blit/local.lua", "blit.opt.editor.tab_width = 7\n")
    out = t.once(go + show + ";toastdump", t.path("proj/a.txt"), env=real)
    t.check("a local.lua added since: neither run, and said", ([l for l in out if l.startswith("blit: ")][-1:], offered(out)),
            (["blit: 4"], ["~/proj/.blit/local.lua is not approved yet (the folder is trusted, but each script of it is approved by itself), so it waits"]))
    out = t.once(go + "toastclick;settle;asked;" + show, t.path("proj/a.txt"), env=real)
    t.check("shown, and run once trusted", (".blit/local.lua:\n    blit.opt.editor.tab_width = 7" in "\n".join(out), out[-1:]), (True, ["blit: 7"]))
    # local.lua saved here: still trusted; init.lua, changed meanwhile, is not.
    t.once(go + "key:End;text: ;save;frame", t.path("proj/.blit/local.lua"), env=real)
    out = t.once(go + show, t.path("proj/a.txt"), env=real)
    t.check("saved in blit: still trusted", out[-1:], ["blit: 7"])
    t.write("proj/.blit/init.lua", "blit.opt.editor.tab_width = 5\n")
    t.once(go + "key:End;text: ;save;frame", t.path("proj/.blit/local.lua"), env=real)
    out = t.once(go + show + ";toastdump", t.path("proj/a.txt"), env=real)
    t.check("the one saved, not the other", offered(out), ["~/proj/.blit/init.lua is new or changed since you trusted the folder, so it waits"])


def test_trust_is_of_one_place(t):
    # A path with ".." in it is the folder it leads to; a folder further in
    # shows the work tree's own files; the command asks as the message does.
    real = {"BLIT_TRUST_PROJECTS": None}
    show = "lua:print(blit.opt.editor.tab_width)"
    for d, width in (("proj", 3), ("next", 6), ("repo", 7)):
        t.write(d + "/a.txt", "x\n")
        t.write(d + "/.blit/init.lua", "blit.opt.editor.tab_width = %d\n" % width)
    out = t.once("workdir:%s;frame;settle;command:Trust this folder;settle;asked;%s" % (t.path("proj"), show), t.path("proj/a.txt"), env=real)
    t.check("\"Trust this folder\": asked, what would run shown", ("Trust %s?" % t.path("proj") in "\n".join(out), "    blit.opt.editor.tab_width = 3" in out, out[-1:]), (True, True, ["blit: 3"]))
    for way in ("workdir:%s/../next" % t.path("proj"), "folder:%s/../next" % t.path("proj")):
        out = t.once("%s;frame;settle;%s" % (way, show), env=real)
        t.check("a folder beside a trusted one, by a path through it: not trusted (%s)" % way.split(":")[0], out[-1:], ["blit: 4"])
    # The work tree's top trusted from a folder in it: its script shown.
    t.write("repo/sub/b.txt", "x\n")
    os.makedirs(t.path("repo/.git"))
    out = t.once("workdir:%s;frame;settle;command:Trust this folder;settle;asked" % t.path("repo/sub"), t.path("repo/sub/b.txt"), env=real)
    t.check("the box shows the top folder's script", ("%s/.blit/init.lua:" % t.path("repo") in out, "    blit.opt.editor.tab_width = 7" in out), (True, True))
    out = t.once("workdir:%s;frame;settle;%s" % (t.path("repo"), show), t.path("repo/a.txt"), env=real)
    t.check("and it runs there, as it was shown", out[-1:], ["blit: 7"])


def test_trust_to_run_a_task(t):
    # Trusted to run a task: the folder's scripts, which that box did not
    # show, wait, and are offered.
    real = {"BLIT_TRUST_PROJECTS": None}
    t.write("proj/a.txt", "x\n")
    t.write("proj/.blit/init.lua", "blit.opt.editor.tab_width = 3\n")
    t.write("proj/.blit/tasks.json", '{ "tasks": [ { "label": "Say", "command": "echo said" } ] }\n')
    out = t.once("workdir:%s;frame;settle;buildwait;buildrun:Say;buildwait;settle;frame;lua:print(blit.opt.editor.tab_width);toastdump" % t.path("proj"), t.path("proj/a.txt"), env=real)
    t.check("the script not run", "blit: 4" in out, True)
    t.check("and offered", any("/.blit/init.lua is not approved yet (the folder is trusted" in l for l in out), True)


def test_trust_of_a_folder_in_a_trusted_one(t):
    # A folder in a trusted one, with a script no box has shown: not said to
    # have changed; once approved and then changed, it is.
    real = {"BLIT_TRUST_PROJECTS": None}
    t.write("repo/a.txt", "x\n")
    t.write("repo/sub/b.txt", "x\n")
    t.write("repo/sub/.blit/init.lua", "blit.opt.editor.tab_width = 6\n")
    t.once("workdir:%s;frame;settle;command:Trust this folder;settle" % t.path("repo"), t.path("repo/a.txt"), env=real)
    go = "workdir:%s;frame;settle;" % t.path("repo/sub")
    offered = lambda out: [l.split(" | ")[0].split(". Trust\u2026")[0].replace(t.dir, "~") for l in out if "[Trust\u2026]" in l]
    out = t.once(go + "toastdump", t.path("repo/sub/b.txt"), env=real)
    t.check("not approved yet", offered(out), ["~/repo/sub/.blit/init.lua is not approved yet (the folder is trusted, but each script of it is approved by itself), so it waits"])
    out = t.once(go + "toastclick;settle;asked;lua:print(blit.opt.editor.tab_width)", t.path("repo/sub/b.txt"), env=real)
    t.check("so says the box, and Trust runs it", ("these of its files were not approved yet" in "\n".join(out), out[-1:]), (True, ["blit: 6"]))
    t.write("repo/sub/.blit/init.lua", "blit.opt.editor.tab_width = 7\n")
    out = t.once(go + "toastdump", t.path("repo/sub/b.txt"), env=real)
    t.check("changed since", offered(out), ["~/repo/sub/.blit/init.lua is new or changed since you trusted the folder, so it waits"])


def test_trust_git(t):
    # A folder not trusted whose own .git/config names a program (a tarball
    # can carry one): git runs without it, until the folder is trusted.
    t.tool("git")
    real = {"BLIT_TRUST_PROJECTS": None}
    t.write("init.lua", "blit.opt.lsp.enabled = false\n")
    t.write("repo/a.txt", "x\n")
    git(t, "init", "-q", t.path("repo"))
    marker = t.path("fsmonitor-ran")
    git(t, "-C", t.path("repo"), "config", "core.fsmonitor", "touch '%s'; true" % marker)
    t.write("repo/.git/hooks/post-checkout", "#!/bin/sh\ntouch '%s.hook'\n" % marker, 0o755)
    out = t.once("workdir:%s;frame;gitwait;settle;toastdump" % t.path("repo"), t.path("repo/a.txt"), env=real)
    t.check("its fsmonitor: not run", os.path.exists(marker), False)
    t.check("said in the offer", [l.split(" | ")[0].replace(t.dir, "~") for l in out if "[Trust\u2026]" in l],
            ['~/repo is not trusted, so blit runs none of its own files: its git hooks and programs its .git/config names. Trust\u2026 shows them, with Trust and Not now ("Trust this folder" in the command search asks again). [Trust\u2026]'])
    t.once("workdir:%s;frame;gitwait;settle;toastclick;settle;gitwait" % t.path("repo"), t.path("repo/a.txt"), env=real)
    t.check("trusted: git as the folder has it", os.path.exists(marker), True)


def test_trust_git_of_a_worktree(t):
    # A linked worktree's .git is a file: its hooks and settings are the
    # repository's, and are named as a repository's own are.
    t.tool("git")
    t.write("init.lua", "blit.opt.lsp.enabled = false\n")
    t.write("repo/a.txt", "x\n")
    git(t, "init", "-q", t.path("repo"))
    git(t, "-C", t.path("repo"), "add", "a.txt")
    git(t, "-C", t.path("repo"), "-c", "user.name=T", "-c", "user.email=t@example.invalid", "commit", "-qm", "one")
    git(t, "-C", t.path("repo"), "worktree", "add", "-q", t.path("side"))
    git(t, "-C", t.path("repo"), "config", "core.pager", "less")
    t.write("repo/.git/hooks/post-checkout", "#!/bin/sh\n", 0o755)
    out = t.once("workdir:%s;frame;gitwait;settle;toastdump" % t.path("side"), t.path("side/a.txt"), env={"BLIT_TRUST_PROJECTS": None})
    said = [l for l in out if "[Trust\u2026]" in l]
    t.check("its git hooks and programs", "its git hooks and programs its .git/config names" in (said[0] if said else ""), True)


def test_trust_says_whose_python(t):
    # The Python a trusted project is run with, whatever made it: named with
    # what waits.
    t.write("init.lua", "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n")
    for name, files, says in (("pixi", {"pixi.toml": "", ".pixi/envs/default/bin/python": ""}, "pixi's Python"), ("poetry", {"pyproject.toml": "[tool.poetry]\n"}, "Poetry's Python"),
                              ("hatch", {"hatch.toml": ""}, "Hatch's Python"), ("uv", {"uv.lock": ""}, "uv's Python"),
                              ("both", {"uv.lock": "", ".venv/bin/python": ""}, ".venv's Python"), ("none", {"pyproject.toml": "[project]\nname = 'x'\n"}, None)):
        t.write(name + "/a.txt", "x\n")
        for f, text in files.items():
            t.write(name + "/" + f, text, 0o755)
        out = t.once("workdir:%s;frame;settle;toastdump" % t.path(name), t.path(name + "/a.txt"), env={"BLIT_TRUST_PROJECTS": None})
        said = re.findall(r"its own files: (.*?)\. Trust", "\n".join(out))
        t.check(name, said[:1], [says] if says else [])


def test_trust_a_scripts_git(t):
    # The git a script runs, itself or through a program, keeps to the same
    # trust as blit's own.
    t.tool("git")
    real = {"BLIT_TRUST_PROJECTS": None}
    marker = t.path("fsmonitor-ran")
    t.write("init.lua", "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"
            "function status(how, opts) local r = blit.system(how, opts) print(r.code, (r.stdout:gsub('%s+', ' '))) end\n")
    t.write("repo/a.txt", "x\n")
    git(t, "init", "-q", t.path("repo"))
    git(t, "-C", t.path("repo"), "config", "core.fsmonitor", "touch '%s'; true" % marker)
    ways = (("git in the folder", "status({ 'git', 'status', '--porcelain' }, { cwd = '%s' })" % t.path("repo")),
            ("git with -C", "status({ 'git', '-C', '%s', 'status', '--porcelain' }, { cwd = '/' })" % t.path("repo")),
            ("a program that runs git", "status({ 'sh', '-c', 'git status --porcelain' }, { cwd = '%s' })" % t.path("repo")),
            ("one given git settings of its own", "status({ 'sh', '-c', 'git status --porcelain && git config my.own' }, { cwd = '%s', env = { GIT_CONFIG_COUNT = '1', GIT_CONFIG_KEY_0 = 'my.own', GIT_CONFIG_VALUE_0 = 'kept' } })" % t.path("repo")))
    for what, lua in ways:
        out = t.once("frame;lua:%s" % lua, t.path("work.txt"), env=real)
        t.check(what + ": what it says, and nothing of the folder's run", (out[-1:], os.path.exists(marker)), (["blit: 0\t?? a.txt " + ("kept " if "own" in what else "")], False))
    t.once("frame;lua:%s" % ways[0][1], t.path("work.txt"))
    t.check("in a folder trusted: git as the folder has it", os.path.exists(marker), True)


def test_local_settings(t):
    # .blit/local.lua runs after .blit/init.lua; one git would commit is
    # offered to be ignored.
    cloned(t)
    t.write("proj/.blit/local.lua", "blit.opt.editor.tab_width = 2\n")
    t.write("init.lua", "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.trust.projects = false\n")
    # (git check-ignore runs as a job of its own, which settle does not wait for: its answer waited for)
    out = t.once("workdir:%s;frame;settle;messagewait:not ignored by git;lua:print(blit.opt.editor.tab_width);toastdump;toastclick;settle" % t.path("proj"), t.path("proj/a.txt"))
    t.check("local.lua's over init.lua's", [l for l in out if l.startswith("blit: 2")], ["blit: 2"])
    t.check("git not ignoring it: said, with a button", [l.replace(t.dir, "~") for l in out if "[Ignore it]" in l], ["~/proj/.blit/local.lua is not ignored by git: it would be committed with the project [Ignore it] | 2"])
    with open(t.path("proj/.blit/.gitignore")) as f:
        t.check("Ignore it: .blit/.gitignore has it", f.read(), "local.lua\n")
    out = t.once("workdir:%s;frame;settle;toastdump" % t.path("proj"), t.path("proj/a.txt"))
    t.check("and then not asked", [l for l in out if "local.lua" in l], [])


def test_muting(t):
    setup(t)
    t.write("init.lua", 'blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.notify.muted = { "Copied # lines" }\n')
    out = t.once('lua:blit.notify("Copied 12 lines");lua:blit.notify("Something else");toastdump;lua:print(#blit.messages())', t.path("work/a.txt"))
    t.check("a muted kind: no box, still in the history", [l for l in out if not l.startswith("blit: Something")][-2:], ["Something else", "blit: 2"])
    t.write("init.lua", "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n")
    t.once('lua:blit.notify("Saved 3 files to /tmp/x/y");command:Mute messages like;key:Return;settle', t.path("work/a.txt"))
    with open(t.path("overrides.conf")) as f:
        t.check("muted from the history's picker: kept in overrides.conf, the numbers and paths any", [l for l in f.read().split("\n") if "muted" in l], ['notify.muted = { "Saved # files to ..." }'])
    out = t.once('lua:blit.notify("Saved 9 files to /elsewhere");toastdump', t.path("work/a.txt"))
    t.check("and then not shown", [l for l in out if "Saved" in l and not l.startswith("blit:")], [])


def test_what_blit_says_about_itself(t):
    setup(t)
    out = t.once("command:Show blit's own state;lua:print(blit.info().name);lua:local s = blit.text(blit.buf()) print(s:find('Memory in use', 1, true) ~= nil, s:find('open tabs: 1', 1, true) ~= nil)", t.path("work/a.txt"))
    t.check("its own state, in a tab", out[-2:], ["blit: blit's own state", "blit: true\ttrue"])
    out = t.once("command:Show the network log;lua:print(blit.info().name);lua:print(select(2, blit.text(blit.buf()):gsub('\\n', '')))", t.path("work/a.txt"))
    t.check("the network log: nothing asked of it yet", out[-2:], ["blit: Network log", "blit: 3"])
    out = t.once("command:Show the language servers;lua:print(blit.text(blit.buf()):match('None running'))", t.path("work/a.txt"))
    t.check("the language servers: none", out[-1:], ["blit: None running"])
    out = t.once("command:Show the toolchains and PATH;settle;lua:print(blit.info().name);lua:local s = blit.text(blit.buf()) print(s:find('\\nmismatches  ') ~= nil, s:find('\\nPATH        ') ~= nil)", t.path("work/a.txt"))
    t.check("the toolchains and PATH, in a tab", out[-2:], ["blit: Toolchains and PATH", "blit: true\ttrue"])
    out = t.once("command:Stop a background job;settle", t.path("work/a.txt"))
    t.check("no job to stop: said", [l for l in out if "background" in l], ["blit: Nothing in the background that can be stopped"])


def test_difftool_and_mergetool(t):
    # blit as git's difftool and mergetool: `blit --diff A B NAME` and
    # `blit --merge LOCAL REMOTE BASE MERGED` handed to the blit running,
    # each waiting until the tab it made is closed.
    setup(t)
    t.write("work/old.c", "int a;\nint b;\nint c;\n")
    t.write("work/new.c", "int a;\nint B;\nint c;\n")
    t.write("work/base.txt", "one\ntwo\nthree\n")
    t.write("work/local.txt", "one\nmine\nthree\n")
    t.write("work/remote.txt", "one\ntheirs\nthree\n")
    t.write("work/poem.txt", "one\n<<<<<<<\n")
    t.write("left/same.txt", "s\n")
    t.write("left/changed.txt", "1\n")
    t.write("left/sub/gone.txt", "g\n")
    t.write("right/same.txt", "s\n")
    t.write("right/changed.txt", "2\n")
    t.write("right/added.txt", "a\n")
    t.write("right/sub/.keep", "")
    t.write("init.lua", "blit.opt.editor.modal = true\n")
    b = t.blit(t.path("work/a.txt"), cwd=t.path("work"), args=("--config", t.path("init.lua")))
    b("workdir:%s;frame;settle" % t.path("work"))

    def start(args):
        return subprocess.Popen([t.binary] + args, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=t.env, cwd=t.path("work"), text=True)

    def until_ended(p):
        end = time.time() + 30
        while p.poll() is None and time.time() < end:
            b("wait:100")  # (kept: blit's loop run in steps while the asker ends)
        if p.poll() is None:
            p.kill()
        p.wait()
        return p.returncode

    p = start(["--diff", "old.c", "new.c", "src/thing.c"])
    for _ in range(50):
        if "thing.c" in b.one("tabsdump"):
            break
        b("wait:100")  # (kept: blit's loop run in steps until the asker's tab is open)
    got = b.one("hexdiffwait;frame;title").split(" \u2014 ")[0]
    t.check("a file diff: the file's own name on both sides, and the asker waits", (got, p.poll()), ("thing.c (A) ⇄ thing.c (B)", None))
    b("command:Close the tab")
    t.check("closing the tab ends the wait", until_ended(p), 0)

    p = start(["--merge", "local.txt", "remote.txt", "base.txt", "poem.txt"])
    for _ in range(50):
        if "poem.txt (merge)" in b.one("tabsdump"):
            break
        b("wait:100")  # (kept: blit's loop run in steps until the asker's tab is open)
    t.check("a merge of the three files: one conflict, open", (b.one("frame;mergedump"), p.poll()), ("conflict:open | open 1", None))
    b("key:y;key:cmd+s;frame")
    with open(t.path("work/poem.txt")) as f:
        t.check("yours taken and saved to MERGED", f.read(), "one\nmine\nthree\n")
    b("command:Close the tab")
    t.check("closing the merge tab ends the wait", until_ended(p), 0)

    p = start(["--diff", t.path("left"), t.path("right")])
    for _ in range(50):
        if "(folders)" in b.one("tabsdump"):
            break
        b("wait:100")  # (kept: blit's loop run in steps until the asker's tab is open)
    t.check(
        "two folders: what differs, and what is on one side only",
        b.one("foldercmpwait;foldercmpdump"),
        "b-only added.txt | differ changed.txt | b-only sub/.keep | a-only sub/gone.txt",
    )
    b("command:Close the tab")
    t.check("and its closing ends the wait", until_ended(p), 0)
    if os.geteuid() != 0:
        # One of the files cannot be read: said, with what diff did find.
        t.write("left/secret.txt", "s\n")
        t.write("right/secret.txt", "s\n")
        os.chmod(t.path("left/secret.txt"), 0)
        p = start(["--diff", t.path("left"), t.path("right")])
        for _ in range(50):
            if "(folders)" in b.one("tabsdump"):
                break
            b("wait:100")  # (kept: blit's loop run in steps until the asker's tab is open)
        got = b.one("foldercmpwait;foldercmpdump").split(" | ")
        t.check("a file that cannot be read: not all compared, why, and the rest", (got[0].startswith("Not everything could be compared: diff: "), "secret.txt" in got[0], got[1:]),
                (True, True, ["b-only added.txt", "differ changed.txt", "b-only sub/.keep", "a-only sub/gone.txt"]))
        b("command:Close the tab")
        until_ended(p)
    t.check("--diff with one file: said, exit 2", subprocess.run([t.binary, "--diff", "old.c"], env=t.env, cwd=t.path("work"), capture_output=True, text=True, timeout=30).returncode, 2)
