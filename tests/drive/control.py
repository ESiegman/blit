"""blit asked from outside and about itself: a script's asks of the blit
running (--remote-query, --remote-eval, --remote-command) and stdin handed
over (`blit -`), through the instance socket; a cloned folder's own files
held back until it is trusted; messages muted by kind; and the views of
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
        b("wait:100")
    if p.poll() is None:
        p.kill()
    out = p.stdout.read()
    p.wait()
    return p.returncode, out.strip()


def git(t, *args):
    subprocess.run(["git"] + list(args), check=True, capture_output=True, env=dict(t.env, GIT_CONFIG_GLOBAL="/dev/null", GIT_CONFIG_NOSYSTEM="1"))


def cloned(t):
    t.tool("git")
    t.write("proj/a.txt", "x\n")
    t.write("proj/.blit/init.lua", "blit.opt.editor.tab_width = 3\n")
    git(t, "init", "-q", t.path("proj"))
    git(t, "-C", t.path("proj"), "remote", "add", "origin", "https://example.invalid/proj.git")


def test_trust(t):
    cloned(t)
    show = "lua:print(blit.opt.editor.tab_width)"
    out = t.once("workdir:%s;frame;settle;%s;toastdump" % (t.path("proj"), show), t.path("proj/a.txt"))
    asked = [l for l in out if "[Trust]" in l]
    t.check("a cloned folder's .blit/init.lua: not run", out[-2:-1], ["blit: 4"])
    t.check("and the folder asked to be trusted", asked[0].split(" | ")[0].replace(t.dir, "~") if asked else out, '~/proj came from elsewhere (it has a git remote), so its own files wait until you trust it: .blit/init.lua. Not now: close this ("Trust this folder" in the command search asks again). [Trust]')
    out = t.once("workdir:%s;frame;settle;toastclick;settle;%s" % (t.path("proj"), show), t.path("proj/a.txt"))
    t.check("Trust: run", out[-1:], ["blit: 3"])
    out = t.once("workdir:%s;frame;settle;%s" % (t.path("proj"), show), t.path("proj/a.txt"))
    t.check("and remembered", out[-1:], ["blit: 3"])
    t.write("init.lua", "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.trust.projects = false\n")
    t.write("other/a.txt", "x\n")
    t.write("other/.blit/init.lua", "blit.opt.editor.tab_width = 2\n")
    git(t, "init", "-q", t.path("other"))
    git(t, "-C", t.path("other"), "remote", "add", "origin", "https://example.invalid/other.git")
    out = t.once("workdir:%s;frame;settle;%s" % (t.path("other"), show), t.path("other/a.txt"))
    t.check("trust.projects off: every folder's run", out[-1:], ["blit: 2"])


def test_local_settings(t):
    # .blit/local.lua runs after .blit/init.lua; one git would commit is
    # offered to be ignored.
    cloned(t)
    t.write("proj/.blit/local.lua", "blit.opt.editor.tab_width = 2\n")
    t.write("init.lua", "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.trust.projects = false\n")
    out = t.once("workdir:%s;frame;settle;lua:print(blit.opt.editor.tab_width);toastdump;toastclick;wait:300" % t.path("proj"), t.path("proj/a.txt"))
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
    t.once('lua:blit.notify("Saved 3 files to /tmp/x/y");command:Mute messages like;key:Return;wait:100', t.path("work/a.txt"))
    with open(t.path("init.lua")) as f:
        t.check("muted from the history's picker: kept in init.lua, the numbers and paths any", [l for l in f.read().split("\n") if "muted" in l], ['blit.opt.notify.muted = { "Saved # files to ..." }'])
    out = t.once('lua:blit.notify("Saved 9 files to /elsewhere");toastdump', t.path("work/a.txt"))
    t.check("and then not shown", [l for l in out if "Saved" in l and not l.startswith("blit:")], [])
