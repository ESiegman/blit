"""Language servers through the editor, against the predictable test server
(tests/fake_lsp.cpp): several at once, every tab's file open on one, the
Problems tab across files, references, the other places a name leads to
(implementations, type definitions, declarations, the header or source,
the file's outline, the project's symbols, its other uses in the file),
rename, formatting, code actions, inlay hints and the servers' colours,
by their keys and Vim's.
"""

import json
import os
import re
import subprocess
import sys
import time

import drive

# (Ruff, where it is installed, would open each Python file beside its server.)
BASE = "blit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\nblit.opt.lsp.servers.ruff = { enabled = false }\n"


def servers(fake):
    return (
        'blit.opt.lsp.servers.fakec = { command = { "%s", "--name", "c" }, languages = { "cpp" }, roots = { ".root" } }\n'
        'blit.opt.lsp.servers.fakepy = { command = { "%s", "--utf8", "--name", "py" }, languages = { "python" }, roots = { ".root" } }\n'
        "blit.opt.git.enabled = false\n"
        "blit.opt.editor.restore = false\n"
        "blit.opt.lsp.servers.ruff = { enabled = false }\n" % (fake, fake)
    )


def one(name, fake, *flags):
    """One server, the test server under a name, with its flags."""
    words = "".join('"%s", ' % f for f in flags)
    return 'blit.opt.lsp.servers.%s = { command = { "%s", %s"--name", "c" }, languages = { "cpp" }, roots = { ".root" } }\n' % (name, fake, words) + BASE


def setup(t):
    fake = os.path.join(os.path.dirname(t.binary), "blit_fakelsp")
    if not os.access(fake, os.X_OK):
        raise RuntimeError("no %s" % fake)
    s = servers(fake)
    settings = {
        "init": s + "blit.opt.editor.modal = false\n",
        "vim": s + "blit.opt.editor.modal = true\n",
        "save": s + "blit.opt.editor.modal = false\nblit.opt.lsp.format_on_save = true\n",
        "saveactions": s + 'blit.opt.editor.modal = false\nblit.opt.lsp.code_actions_on_save = { "source.organizeImports" }\n',
        "hints": s + "blit.opt.editor.modal = false\nblit.opt.lsp.inlay_hints = true\n",
        "plain": s + "blit.opt.editor.modal = false\nblit.opt.lsp.semantic_colors = false\n",
        "themed": s + 'blit.opt.editor.modal = false\nblit.opt.syntax.styles["lsp.parameter"] = "#ff0000 italic"\n',
        "clangd": one("clangd", fake),
        "nouses": s + "blit.opt.editor.modal = false\nblit.opt.lsp.highlight_uses = false\n",
        "nolens": s + "blit.opt.editor.modal = false\nblit.opt.lsp.reference_counts = false\n",
        "nocodelens": s + "blit.opt.editor.modal = false\nblit.opt.lsp.code_lenses = false\n",
        # One that formats whole files only.
        "norange": one("fakec", fake, "--no-range"),
        "pull": one("fakec", fake, "--workspace"),
        "late": one("fakec", fake, "--late", "300"),
        "renamefile": one("fakec", fake, "--rename-file"),
        "slow": one("fakec", fake, "--slow", "400"),
        "definedsave": one("fakec", fake, "--hold-defs", "--defs", "all") + "blit.opt.lsp.format_on_save = true\n",
        "hintsonce": one("fakec", fake, "--hints-once") + "blit.opt.lsp.inlay_hints = true\n",
        "unasked": one("fakec", fake, "--unasked"),
        "noanswer": one("fakec", fake, "--no-answer"),
        # A save formats the lines changed alone, once formatting at a save is on.
        "changedonly": servers(fake).replace("blit.opt.git.enabled = false\n", "") + "blit.opt.editor.modal = false\nblit.opt.format.changed_lines = true\n",
        "closing": one("fakec", fake, "--close-input", "200"),
        # clangd (the test server under its name) indexing the project: for long,
        # or done at once. (For long: ten minutes, longer than any run; the
        # shell suite's five seconds were a guess at how long a run takes.)
        "indexlong": one("clangd", fake, "--index", "600000"),
        "index0": one("clangd", fake, "--index", "0"),
        # and with its index turned off.
        "indexoff": one("clangd", fake, "--background-index=false"),
        # Finding definitions as clangd does: with its index off (in the open
        # files only), and while it is built (in files that are not open too).
        "defsoff": one("clangd", fake, "--background-index=false", "--defs", "open"),
        "defsindex": one("clangd", fake, "--index", "600000", "--defs", "all"),
        "comments": one("fakec", fake, "--comments"),
        # A server with roles beside the file's own (as Ruff beside
        # basedpyright), and alone.
        "beside": one("fakec", fake) + 'blit.opt.lsp.servers.fakelint = { command = { "%s", "--name", "lint" }, languages = { "cpp" }, roots = { ".root" }, roles = { "diagnostics" } }\n' % fake,
        # The file's own server and one beside it for formatting and actions,
        # each signing what it answers; the one beside it without those roles.
        "besideroles": one("fakec", fake, "--signed") + 'blit.opt.lsp.servers.fakelint = { command = { "%s", "--name", "lint", "--signed" }, languages = { "cpp" }, roots = { ".root" }, roles = { "diagnostics", "formatting", "actions" } }\n' % fake,
        "besidenofmt": one("fakec", fake, "--signed", "--no-format") + 'blit.opt.lsp.servers.fakelint = { command = { "%s", "--name", "lint", "--signed" }, languages = { "cpp" }, roots = { ".root" }, roles = { "diagnostics" } }\n' % fake,
        # The file's own server with no navigation, and one beside it for it.
        "besidenav": one("fakec", fake, "--no-navigation", "--signed") + 'blit.opt.lsp.servers.fakenav = { command = { "%s", "--name", "nav", "--signed" }, languages = { "cpp" }, roots = { ".root" }, roles = { "navigation" } }\n' % fake,
        "besidenone": one("fakec", fake, "--no-navigation", "--signed") + 'blit.opt.lsp.servers.fakenav = { command = { "%s", "--name", "nav", "--signed" }, languages = { "cpp" }, roots = { ".root" }, roles = { "diagnostics" } }\n' % fake,
        "lintonly": 'blit.opt.lsp.servers.fakelint = { command = { "%s", "--name", "lint" }, languages = { "cpp" }, roots = { ".root" }, roles = { "diagnostics" } }\nblit.opt.lsp.servers.clangd = { enabled = false }\n' % fake + BASE,
    }
    for name, text in settings.items():
        t.write(name + ".lua", text)
    t.env["BLIT_INIT"] = t.path("init.lua")


def fresh(t):
    P = t.path("proj")
    subprocess.run(["rm", "-rf", P])
    files = {
        ".root": "",
        "a.cpp": "int shared = 1; // ERROR\ncall(1,   2, 3);   \nWARN shared  \n",
        "b.py": "shared = 2  # HINT\n",
        "c.cpp": "int c; // WARN\n",
        "d.cpp": "shared in d, not open\n",
        "h.cpp": "int x;\ncall(1, 2, 3);\nauto width = p_size;\nWidget w; MAX_SIZE\n",
        "e.cpp": "int one = 1;\nint two = one;\nint three = one + two;\n",
        "src/app.cpp": "struct Widget {\n    int size;\n    void draw() {\n    }\n};\nint total(int n) {\n    return n;\n}\n",
        "include/app.hpp": "struct Widget;\n",
        "src/util.cpp": "int util() {\n    return 1;\n}\n",
        "src/util.hpp": "// beside\n",
        "include/util.hpp": "// included\n",
        "w.cpp": "/* éé */ int wide(int n) {\n}\n",
        "long.cpp": "".join(("int zeta = 1;" if i == 150 else "int l%d = %d;" % (i, i)) + "\n" for i in range(1, 300)) + "int last = zeta;\n",
        "k.hip": "#if 0\nint off = 1;\n#elif 0\nint neither;\n#endif\n#ifdef __HIP_DEVICE_COMPILE__\nint device;\n#if 0\nint inner;\n#endif\n#else\nint host;\n#endif\n#ifndef __CUDA_ARCH__\nint host_too;\n#else\nint device_too;\n#endif\n#if defined(FOO) || \\\n    defined(__HIP_DEVICE_COMPILE__)\nint either;\n#endif\n",
        "n.hip": "#if defined(__HIP_PLATFORM_NVIDIA__)\nint nv_side;\n#elif defined(__HIP_DEVICE_COMPILE__)\nint device_side;\n#else\nint host_side;\n#endif\n#if 0\n#elif defined(__CUDA_ARCH__)\nint arch_side;\n#endif\n#ifdef NOPE\n#ifdef __CUDA_ARCH__\nint deep;\n#else\nint deeper;\n#endif\n#elif defined(__CUDA_ARCH__)\nint arch_too;\n#endif\n",
        "calls.cpp": "struct Shape {\n};\nstruct Circle : public Shape {\n};\nstruct Square : Shape {\n};\nint leaf(int n) {\n    return n;\n}\nint middle(int n) {\n    return leaf(n) + leaf(1);\n}\nint top() {\n    return middle(2);\n}\n",
        "ring.cpp": "struct Ring {\n    void push(int v);\n    int pop();\n};\nvoid Ring::push(int v) {\n}\nint Ring::pop() {\n    return 0;\n}\nint drain(Ring& r) {\n    return r.pop();\n}\n",
        "notes.txt": "plain words\n",
        "ind.cpp": "int f() {\n  int k;\n  FMTOPTS\n}\n",
        "imp.cpp": "// IMPORTS\nint i;\n",
        "two.cpp": "int twice(int);\nint twice(double);\nint x = twice(1);\n",
        "r.cpp": "void DECL();\nint main() { NOVIABLE(1); }\n",
        "fmt.hpp": "int format_record(int n);\n",
        "fmt.cpp": "int format_record(int n) {\n    return n;\n}\n",
        "lib/sink.cpp": "int n = format_record(2);\n",
        "Makefile": 'twice:\n\t@echo "a.cpp:1:17: error: the same one, found by the build"\n\t@echo "a.cpp:2:1: error: one only the build found"\n\t@exit 2\n',
    }
    for rel, text in files.items():
        t.write("proj/" + rel, text)
    return P


def run(t, script, file=None, init="init", env=None):
    """The last line the script prints, and apart the last of the lines that
    say what was done ("blit: ..."). (Each run waits for the folder's task
    look blit makes as it starts, as a person would see it done: the Run
    button names the Makefile's first task. What it says of the project's
    missing compile_commands.json is a message of its own beside the others,
    said once a worker has looked for one: at any time, so left out.)"""
    P = fresh(t)
    out = t.once("workdir:%s;buildsettle;frame;lspsettle;%s" % (P, script), file or P + "/a.cpp", size="1400x800", env=dict(env or {}, BLIT_INIT=t.path(init + ".lua")))
    got = [l for l in out if not l.startswith("blit: ")]
    said = [l for l in out if l.startswith("blit: ") and "clangd guesses its flags" not in l]
    return (got[-1] if got else ""), (said[-1] if said else "")


def got(t, script, file=None, init="init"):
    return run(t, script, file, init)[0]


def read(path):
    with open(path) as f:
        return f.read()


def right(n):
    return ";".join(["key:Right"] * n)


def test_several_servers_at_once(t):
    # Several servers at once: each language's, each tab's file open on it.
    setup(t)
    P = t.path("proj")
    # (diagwait: on a loaded machine its problems may come after lspsettle's 150 ms of none)
    t.check("a server for the file in front", got(t, "diagwait;lspdump"), "fakec proj 1 | a.cpp+ | front followed 3")
    t.check("C++ and Python together: two servers, every tab's file open", got(t, "open:%s/b.py;open:%s/c.cpp;lspsettle;lspdump" % (P, P)), "fakec proj 2; fakepy proj 1 | a.cpp+ b.py+ c.cpp+ | front followed 2")
    # (The server stops 150 ms after its last tab closed, a timer: waited for, however slow the machine is.)
    t.check("the last Python tab closed: its server stops a while after", got(t, "lspidle:150;open:%s/b.py;open:%s/c.cpp;lspsettle;open:%s/b.py;key:cmd+W;lspgone:fakepy;lspdump" % (P, P, P)), "fakec proj 2 | a.cpp+ c.cpp+ | front followed 2")
    t.check("a tab closed: its file is closed on its server, which stays for the others", got(t, "open:%s/b.py;open:%s/c.cpp;lspsettle;open:%s/a.cpp;key:cmd+W;lspwait;lspdump" % (P, P, P)), "fakec proj 1; fakepy proj 1 | b.py+ c.cpp+ | front followed 2")


def test_problems_of_several_lines_as_a_tab(t):
    # Each line of a message is a row of its own, so that Enter and dd below
    # it are on what they show.
    setup(t)
    P = t.path("proj")
    tab = "diagwait;command:Open the problems as a tab;settle;"
    shown = got(t, tab + "resultsdump", init="vim")
    t.check("a message's second line under its first", "|     \u21b3 error: found ERROR|       second line|" in shown, True)
    below = tab + "vim:/WARN shared<CR>;"
    t.check("Enter on the line below: that one, in its file", got(t, below + "key:Return;vimdump", init="vim").split(" | ")[2:], ["3:1", "WARN shared  "])
    left = got(t, below + "key:d;key:d;resultsdump", init="vim")
    t.check("dd there: that one dropped, the first kept", ("found WARN" in left, "found ERROR" in left), (False, True))


def test_the_projects_environment(t):
    # What a login shell in the project's folder sets (its .blit/env
    # sourced here; direnv and mise the same way where installed): the
    # project's servers are looked for on its PATH and started with it, and
    # run.json's $NAME are its variables.
    setup(t)
    P = fresh(t)
    fake = os.path.join(os.path.dirname(t.binary), "blit_fakelsp")
    t.write("proj/.blit/env", 'export BLIT_PROJ_VAR=from-env\nexport PATH="$PWD/tools:$PATH"\n')
    t.write("proj/tools/projlsp", '#!/bin/sh\nexec "%s" --name c "$@"\n' % fake, 0o755)
    t.write("proj/.blit/run.json", '{ "configurations": [ { "name": "show", "program": "/bin/echo", "args": ["$BLIT_PROJ_VAR", "${BLIT_PROJ_VAR}x", "$NOT_SET_HERE"] },'
            ' { "name": "shell", "program": "/bin/sh", "args": ["-c", "echo got $$BLIT_PROJ_VAR"] } ] }\n')
    t.write("projenv.lua", BASE + 'blit.opt.lsp.servers.projc = { command = { "projlsp" }, languages = { "cpp" }, roots = { ".root" } }\nblit.opt.lsp.servers.clangd = { enabled = false }\n')
    env = {"BLIT_INIT": t.path("projenv.lua"), "SHELL": "/bin/sh", "BLIT_PROGRAM_DIRS": ""}
    out = [l for l in t.once("workdir:%s;projenvdump:%s" % (P, P), P + "/a.cpp", size="1400x800", env=env) if not l.startswith("blit: ")]
    got_ = out[-1].split(" | ") if out else []
    t.check("its .blit/env's variables", [v for v in got_ if v.startswith("BLIT_PROJ_VAR=")], ["BLIT_PROJ_VAR=from-env"])
    t.check("and its PATH, the project's tools first", any(v.startswith("PATH=%s/tools:" % P) for v in got_), True)
    out = [l for l in t.once("workdir:%s;buildsettle;frame;lspsettle;diagwait;lspdump" % P, P + "/a.cpp", size="1400x800", env=env) if not l.startswith("blit: ")]
    t.check("a server only on the project's PATH: found there, and started", out[-1] if out else "", "projc proj 1 | a.cpp+ | front followed 3")
    out = [l for l in t.once("workdir:%s;buildsettle;projenvdump:%s;buildrun:show;buildwait;builddump:text" % (P, P), P + "/a.cpp", size="1400x800", env=env) if not l.startswith("blit: ")]
    t.check("run.json's $NAME and ${NAME}: the project's; one not set, left as written", (out[-1] if out else "").strip("|").split("|")[0], "from-env from-envx $NOT_SET_HERE")
    out = [l for l in t.once("workdir:%s;buildsettle;projenvdump:%s;buildrun:shell;buildwait;builddump:text" % (P, P), P + "/a.cpp", size="1400x800", env=env) if not l.startswith("blit: ")]
    t.check("what a terminal runs has the project's variables (its shell's $NAME, not run.json's)", (out[-1] if out else "").strip("|").split("|")[0], "got from-env")
    # Its .blit/env changed while blit runs: asked again (the one before meanwhile).
    edit = "lua:local f = io.open('%s/.blit/env', 'w') f:write('export BLIT_PROJ_VAR=changed\\n') f:close()" % P
    out = [l for l in t.once("workdir:%s;projenvdump:%s;%s;projenvdump:%s" % (P, P, edit, P), P + "/a.cpp", size="1400x800", env=env) if not l.startswith("blit: ")]
    t.check("its file changed: asked again", [[v for v in l.split(" | ") if v.startswith("BLIT_PROJ_VAR=")] for l in out[-2:]], [["BLIT_PROJ_VAR=from-env"], ["BLIT_PROJ_VAR=changed"]])


def test_docked_outline_not_answered(t):
    # The docked Outline asked of a slow server, and the server restarted,
    # another file shown or the window hidden before the answer: asked
    # again, not waited for without end.
    setup(t)
    P = t.path("proj")
    slow = lambda script, init="slow.lua": [l for l in t.once(script + ";outlinewait;frame;right:?", P + "/a.cpp", size="1400x800", env={"BLIT_INIT": t.path(init)}) if l.startswith(("right:", "outlinewait"))]
    fresh(t)
    want = slow("lspsettle;right:outline")
    t.check("its symbols", len(want) and want[0].startswith("right: outline (") and "outlinewait: still waiting" not in want, True)
    t.check("the server restarted before the answer", slow("lspsettle;right:outline;frame;command:Restart the language server;frame;frame;lspsettle"), want)
    t.check("another file and back before the answer", slow("lspsettle;right:outline;frame;frame;open:%s/c.cpp;frame;frame;open:%s/a.cpp;frame" % (P, P)), want)
    t.check("hidden and shown before the answer", slow("lspsettle;right:outline;frame;frame;right:outline;frame;right:outline;frame"), want)
    # With no syntax tree there is nothing to show while the server is away.
    with open(t.path("slow.lua"), encoding="utf-8") as f:
        t.write("slowplain.lua", f.read() + "blit.opt.syntax.enabled = false\n")
    t.check("restarted, with no syntax tree", slow("lspsettle;right:outline;frame;command:Restart the language server;frame;frame;lspsettle", "slowplain.lua"), want)


def test_the_projects_environment_late(t):
    # An environment that could not be read is asked for again by itself; a
    # server started before a slow one came starts again with it.
    setup(t)
    P = fresh(t)
    fake = os.path.join(os.path.dirname(t.binary), "blit_fakelsp")
    # (Asked again, it comes only once the first server has written that it
    # started: on a busy machine that one's shell could get to it last.)
    t.write("proj/.blit/env", 'if [ ! -e "$HOME/asked" ]; then : >"$HOME/asked"; exit 1; fi\n'
            'n=0; while [ ! -s "$HOME/started" ] && [ $n -lt 100 ]; do sleep 0.1; n=$((n + 1)); done\nexport BLIT_PROJ_VAR=second-time\n')
    t.write("bin/envlsp", '#!/bin/sh\necho "started with ${BLIT_PROJ_VAR:-nothing}" >>"$HOME/started"\nexec "%s" --name c "$@"\n' % fake, 0o755)
    t.write("envlate.lua", BASE + 'blit.opt.lsp.servers.envc = { command = { "%s" }, languages = { "cpp" }, roots = { ".root" } }\nblit.opt.lsp.servers.clangd = { enabled = false }\n' % t.path("bin/envlsp"))
    env = {"BLIT_INIT": t.path("envlate.lua"), "SHELL": "/bin/sh", "BLIT_ENV_RETRY_MS": "300", "HOME": t.path("home")}
    os.makedirs(t.path("home"), exist_ok=True)
    started = lambda: open(t.path("home/started")).read().split("\n")[:-1] if os.path.exists(t.path("home/started")) else []
    b = t.blit(P + "/a.cpp", size="1400x800", env=env)
    b("workdir:%s;frame;lspsettle" % P)
    for _ in range(100):
        b("frame;lspsettle")
        if len(started()) > 1:
            break
        time.sleep(0.1)
    b("diagwait")
    t.check("failed once: asked again, the server started without it started again with it", started(), ["started with nothing", "started with second-time"])
    t.check("and works", b.last("lspdump"), "envc proj 1 | a.cpp+ | front followed 3")
    b.close()


ADD_FW = "panel;lua:blit.run('Add a folder beside the project\u2026');text:fw;key:Return;key:Return;treewait;frame"


def test_each_folders_own_servers(t):
    # A folder added beside the first in the session: its files have the
    # servers its own .blit/init.lua sets up (over init.lua's), the first
    # folder's files the settings'; its init.lua edited, they start again
    # with it; one folder alone is as it was.
    setup(t)
    P = fresh(t)
    fake = os.path.join(os.path.dirname(t.binary), "blit_fakelsp")
    t.write("fw/.root", "")
    t.write("fw/main.cpp", "int fw = 1; // WARN\n")
    own = 'blit.opt.lsp.servers.fakec = { enabled = false }\nblit.opt.lsp.servers.fakefw = { command = { "%s", "--name", "fw" }, languages = { "cpp" }, roots = { ".root" } }\nblit.keys["Show Build"] = "<C-S-y>"\n' % fake
    t.write("fw/.blit/init.lua", own)
    F = t.path("fw")
    script = ADD_FW + ";open:%s/main.cpp;diagwait;open:%s/a.cpp;diagwait;lspdump" % (F, P)
    t.check("each folder's file on its folder's own server", got(t, script), "fakec proj 1; fakefw fw 1 | a.cpp+ main.cpp+ | front followed 3")
    # Its init.lua changed while blit runs (fakec back, under another name for its server): its servers again, with it.
    edit = "lua:local f = io.open('%s/.blit/init.lua', 'w') f:write('blit.opt.lsp.servers.fakec = { command = { \"%s\", \"--name\", \"c\" }, languages = { \"cpp\" }, roots = { \".root\" } }\\nblit.opt.lsp.servers.clangd = { enabled = false }\\n') f:close()" % (F, fake)
    script = ADD_FW + ";open:%s/main.cpp;lspdumpwait:fakefw;%s;open:%s/a.cpp;key:cmd+W;open:%s/main.cpp;diagwait;lspdump" % (F, edit, P, F)
    t.check("its init.lua edited: its file on the servers it sets up now", got(t, script).split(" | ")[0], "fakec fw 1")
    t.check("one folder alone: init.lua's servers, the folder's own file not read", got(t, "open:%s/main.cpp;diagwait;lspdump" % F, file=P + "/a.cpp").split(" | ")[0], "fakec fw 1; fakec proj 1")


def test_servers_beside(t):
    # A server with roles opens the file too, beside its own server; the
    # problems of both, each server's replacing only its own.
    setup(t)
    P = t.path("proj")
    t.check("the file on both servers: its problems from each", got(t, "diagwait;lspdump", init="beside"), "fakec proj 1; fakelint proj 1 | a.cpp+ | front followed 6")
    t.check("the status bar names both", "fakec + fakelint" in got(t, "diagwait;frame;statusdump", init="beside"), True)
    t.check("the Problems tab: both servers' problems in the file", got(t, "diagwait;problemsdump", init="beside"),
            "button: ▶ make | file 6 | file a.cpp | >H 1 text:46aa6896d35a2ff7 | H 1 text:46aa6896d35a2ff7 | E 1 found ERROR | E 1 found ERROR | W 3 found WARN | W 3 found WARN")
    t.check("an edit: each server's problems for the new text, the others' kept", got(t, "diagwait;key:Down;key:Down;key:Home;text:ERROR ;diagwait;lspdump", init="beside"), "fakec proj 1; fakelint proj 1 | a.cpp+ | front followed 8")
    t.check("the tab closed: closed on both", got(t, "diagwait;open:%s/c.cpp;diagwait;open:%s/a.cpp;key:cmd+W;lspwait;lspdump" % (P, P), init="beside"), "fakec proj 1; fakelint proj 1 | c.cpp+ | front followed 4")
    t.check("a server with roles and none for everything: the file's own", got(t, "diagwait;lspdump", init="lintonly"), "fakelint proj 1 | a.cpp+ | front followed 3")


def test_formatting_and_actions_by_role(t):
    # A server beside the file's own with formatting formats it; the actions
    # are both servers', each resolved and run by its own.
    setup(t)
    g, said = run(t, "diagwait;key:alt+shift+F;lspwait;lsptext", init="besideroles")
    t.check("formatted by the server beside it, which is for formatting", g, "int shared = 1; // ERROR / call(1, 2, 3); // lint / WARN shared // lint / ")
    t.check("the actions of both, fixes first, of equals the file's own server's", got(t, "diagwait;key:Down;key:Down;key:alt+Return;lspwait;finddump", init="besideroles"),
            "pick [] 8 : >Replace WARN with NOTE (c) Replace WARN with NOTE (lint) Make it capitals (c) Add a comment above (c) Make it capitals (lint) Add a comment above (lint)")
    t.check("Vim's gra lists the actions too (Neovim's key)", got(t, "diagwait;text:j;text:j;text:g;text:r;text:a;lspwait;finddump", init="vim"), "pick [] 4 : >Replace WARN with NOTE Make it capitals Add a comment above Not now (it never is)")
    t.check("one from the server beside it, filled in when chosen: by that server", got(t, "diagwait;key:Down;key:Down;key:End;key:Left;key:Left;key:Left;key:Left;key:alt+Return;lspwait;text:capitals lint;key:Return;lspwait;lsptext", init="besideroles"), "int shared = 1; // ERROR / call(1,   2, 3);    / WARN SHARED_lint   / ")
    g, said = run(t, "diagwait;key:Down;key:Down;key:alt+Return;lspwait;key:Down;key:Down;key:Down;key:Down;key:Down;key:Return;lspwait;lsptext", init="besideroles")
    t.check("a command from the server beside it: run by it, its edit asked for by it", g, "int shared = 1; // ERROR / call(1,   2, 3);    / // lint / WARN shared   / ")
    g, said = run(t, "diagwait;key:alt+shift+F;lspwait;lsptext", init="besidenofmt")
    t.check("the file's own server cannot format and the one beside it is not for formatting: none", g + " / " + said, "int shared = 1; // ERROR / call(1,   2, 3);    / WARN shared   /  / blit: fakec does not format")


def test_navigation_by_role(t):
    # Questions the file's own server cannot answer go to a server beside it
    # for navigation; to none that is not for it.
    setup(t)
    P = t.path("proj")
    e = P + "/e.cpp"
    t.check("hover: from the server beside it", got(t, "diagwait;key:Down;key:End;key:Left;key:Left;key:cmd+I;lspwait;frame;hoverdump:text", e, init="besidenav"), "int one /  / About one: see the docs. (nav)")
    t.check("a definition: from it", got(t, "diagwait;key:Down;key:End;key:Left;key:Left;key:F12;lspwait;statusdump", e, init="besidenav"), "e.cpp | Ln 1, Col 5 Spaces: 4 LF C++ · fakec + fakenav")
    t.check("the outline: from it (the server's, its functions' parentheses)", got(t, "diagwait;command:Show the file's outline;lspwait;finddump", P + "/src/app.cpp", init="besidenav"),
            "pick [] 3 : >Widget  · struct   draw()  · method total()  · function")
    t.check("a server beside it not for navigation: not asked", got(t, "diagwait;key:Down;key:End;key:Left;key:Left;key:F12;lspwait;statusdump", e, init="besidenone"), "e.cpp | Ln 2, Col 13 Spaces: 4 LF C++ · fakec + fakenav")
    t.grammar("cpp")  # (last: the syntax tree's outline)
    t.check("with none for navigation: the syntax tree's", got(t, "diagwait;command:Show the file's outline;lspwait;finddump", P + "/src/app.cpp", init="besidenone"),
            "pick [] 3 : >Widget  · struct   draw  · method total  · function")


def test_completion_without_a_server(t):
    # Where no server completes a file: its words (the nearest first, and
    # the other open files' of its language) and one's own snippets, from
    # the third letter typed in code (Tcl here: no server), on Ctrl+Space in
    # prose too.
    setup(t)
    P = fresh(t)
    t.write("words.lua", BASE + 'blit.snippet("planet", "planet(${1:name})$0", {desc = "a planet"})\n')
    t.write("nowords.lua", BASE + "blit.opt.editor.word_completion = false\n")
    t.write("proj/w.tcl", "plain words and planks\nwordy\n")
    t.write("proj/x.tcl", "plaintive\n")
    t.write("proj/w.txt", "plain words and planks\n")
    w = P + "/w.tcl"
    def comp(script, init="words", file=w):
        out = t.once("workdir:%s;frame;%s" % (P, script), file, size="1400x800", env={"BLIT_INIT": t.path(init + ".lua")})
        return [l for l in out if not l.startswith("blit: ")][-1] if out else ""
    t.check("three letters typed: the words that match, the nearest first, a snippet", comp("key:%s;text:pla;frame;compdump" % TEXT_END), "plain | planet  a planet | planks")
    t.check("the list drawn, though no server is open", comp("key:%s;text:pla;frame;popupsdump" % TEXT_END) != "popups 0", True)
    t.check("Tab: the word put in", comp("key:%s;text:pla;frame;key:Tab;lsptext" % TEXT_END), "plain words and planks / wordy / plain")
    t.check("Return: a new line, the file's own words offered as one types left", comp("key:%s;text:pla;frame;key:Return;lsptext" % TEXT_END), "plain words and planks / wordy / pla / ")
    t.check("Return after going to one in the list: that one", comp("key:%s;text:pla;frame;key:Down;key:Up;key:Return;lsptext" % TEXT_END), "plain words and planks / wordy / plain")
    t.check("the snippet: put in with its stops", comp("key:%s;text:plan;frame;key:Return;text:mars;key:Tab;text:!;lsptext" % TEXT_END), "plain words and planks / wordy / planet(mars)!")
    t.check("Ctrl+Space with one letter", comp("key:%s;text:w;key:ctrl+space;frame;compdump" % TEXT_END), "wordy | words")
    t.check("the other open files' words, with their names", comp("open:%s/x.tcl;open:%s;key:%s;text:pla;frame;compdump" % (P, w, TEXT_END)), "plain | planet  a planet | planks | plaintive  x.tcl")
    t.check("prose: not while typing", comp("key:%s;text:pla;frame;compdump" % TEXT_END, file=P + "/w.txt"), "no completions")
    t.check("prose: on Ctrl+Space", comp("key:%s;text:pla;key:ctrl+space;frame;compdump" % TEXT_END, file=P + "/w.txt"), "plain | planet  a planet | planks")
    t.check("two letters: nothing yet", comp("key:%s;text:pl;frame;compdump" % TEXT_END), "no completions")
    t.check("editor.word_completion off: none", comp("key:%s;text:pla;frame;compdump" % TEXT_END, init="nowords"), "no completions")


def test_postfix_templates(t):
    # expr.if, expr.ret and the like (src/editor/postfix.cpp; each template
    # is in tests/postfix_test.cpp): in the list with the server's, or with
    # the file's words where none completes; put round the expression, and
    # taken back, in one step; the server's own of the same name listed once.
    setup(t)
    fake = os.path.join(os.path.dirname(t.binary), "blit_fakelsp")
    t.write("post.lua", one("fakec", fake, "--postfix"))
    none = BASE + "blit.opt.lsp.enabled = false\n"
    t.write("none.lua", none)
    t.write("off.lua", none + "blit.opt.editor.postfix_completion = false\n")
    t.write("nonevim.lua", none.replace("modal = false", "modal = true"))
    t.write("mine.lua", none + 'blit.postfix("twice", "2 * $OPERAND", {lang = {"cpp", "lua"}, desc = "doubled"})\nblit.postfix("ret", "co_return $EXPR;", {lang = "cpp", takes = "statement"})\n')
    P = fresh(t)

    def after(typed, script, init="none", name="p.cpp", start="", show="lsptext"):
        fresh(t)
        f = t.write("proj/" + name, start)
        settle = "buildsettle;lspsettle;" if init == "post" else ""
        typed = "text:%s;" % typed if typed else ""
        out = t.once("workdir:%s;%sframe;key:%s;%sframe;%s;%s" % (P, settle, TEXT_END, typed, script, show), f, size="1400x800", env={"BLIT_INIT": t.path(init + ".lua")})
        return [l for l in out if not l.startswith("blit: ")][-1] if out else ""

    rows = after("a.b(1)", "text:.;lspwait;frame", "post", show="compdump").split(" || ")[0].split(" | ")
    t.check("with a server: its own first, then blit's", rows[-4:],
            ["ref  &expr", "move  std::move(expr)", "cast  static_cast<T>(expr)", "par  (expr)"])
    names = [r.split("  ")[0] for r in rows]
    t.check("a template the server has: listed once, its own", [r for r in rows if r.startswith("if ") or r == "if"], ["if  server's if"])
    t.check("a method of a template's name: both", [r for r in rows if r.split("  ")[0] == "not"], ["not  bool not()", "not  !expr"])
    t.check("the server's other names are one's own names", ("return" in names, "ret" in names), (True, True))
    t.check("one taken, with a server", after("a.b(1).whi", "lspwait;frame;key:Tab;text:x", "post"), "while (a.b(1)) { /     x / }")
    t.check("no server: from the first letter after the dot", after("a.b(1).i", "", show="compdump").split(" || ")[0], "if  if (expr) {} | ifn  if (!expr) {} | while  while (expr) {} | switch  switch (expr) {} | print  std::println(\"{}\", expr); | fori  for (size_t i = 0; i < expr; ++i) {}")
    t.check("what it makes, beside the list", after("a.b(1).ret", "", show="compdump"), "ret  return expr; || return a.b(1);")
    t.check("a call chain, by Return once its name is typed", after("a.b(1).if", "key:Return;text:go()"), "if (a.b(1)) { /     go() / }")
    t.check("brackets", after("(a == b).ifn", "key:Return;text:go()"), "if (!(a == b)) { /     go() / }")
    t.check("one undo takes it back", after("a.b(1).if", "key:Return;key:cmd+z"), "a.b(1).if")
    t.check("a stop filled in, then the next", after("a.b(1).for", "key:Return;text:item;key:Tab;text:go(item)"), "for (const auto& item : a.b(1)) { /     go(item) / }")
    t.check("with Vim: u takes back the line's insert", after("", "text:A.if;frame;key:Return;text:x;key:Escape;text:u", "nonevim", start="a.b(1)"), "a.b(1)")
    t.check("Return in the middle of a name: a new line", after("x = p.n", "key:Return"), "x = p.n / ")
    t.check("Tab takes it", after("x = p.n", "key:Tab"), "x = !p")
    t.check("a ; after it is not doubled", after("", "key:Left;text:.ret;frame;key:Return", start="a.b(1);"), "return a.b(1);")
    t.check("indented, over lines", after(".ret", "key:Return", start="    a\n        .b()\n        "), "    return a /         .b();")
    t.check("Python", after("(a or b).if", "key:Return;text:go()", name="p.py"), "if a or b: /     go()")
    t.check("TypeScript", after("a.b(1).log", "key:Return", name="p.ts"), "console.log(a.b(1));")
    t.check("Rust", after("a.b(1)?.match", "key:Return", name="p.rs"), "match a.b(1)? { /     _ => , / }")
    t.check("a member the file has first, by its name", after("q.", "text:len;frame", name="p.py", start="p.len = 1\n", show="compdump").split(" || ")[0], "len | len  len(expr)")
    t.check("off by its setting", after("a.b(1).re", "", "off", show="compdump"), "no completions")
    t.check("in a comment: none", after("// a.re", "", show="compdump"), "no completions")
    t.check("one's own, from init.lua", after("(a + b).tw", "key:Tab", "mine"), "2 * (a + b)")
    t.check("one's own for a language blit has none for", after("f(1).tw", "key:Tab", "mine", name="p.lua"), "2 * f(1)")
    t.check("one's own in place of blit's", after("a.ret", "key:Return", "mine"), "co_return a;")


def test_the_status_bar(t):
    # The status bar: the server of the tab in front, and its problems.
    setup(t)
    P = t.path("proj")
    t.check("the status bar names the tab's server, and counts its problems", got(t, "frame;statusdump"), "a.cpp | × 1 ▲ 1 Ln 1, Col 1 Spaces: 4 LF C++ · fakec")
    t.check("a tab on no server: none named", got(t, "open:%s/notes.txt;lspsettle;frame;statusdump" % P), "notes.txt | Ln 1, Col 1 Spaces: 4 LF Plain text")
    t.check("and back: its server and its problems at once", got(t, "open:%s/notes.txt;lspsettle;open:%s/a.cpp;frame;statusdump" % (P, P)), "a.cpp | × 1 ▲ 1 Ln 1, Col 1 Spaces: 4 LF C++ · fakec")
    t.check("a problem both the build and the server found: counted once", got(t, "buildrun:make twice;buildwait;lspsettle;frame;statusdump"), "a.cpp | × 2 ▲ 1 Ln 1, Col 1 Spaces: 4 LF C++ · fakec")
    # (In the bar's one progress, after its symbol: the font's ⟳, or another.)
    busy = re.sub(r"^(a\.cpp \| )\S+ ", r"\1@ ", got(t, "diagwait;frame;statusdump", init="indexlong"))
    t.check("clangd indexing: how far it has got, in the bar's progress", busy, "a.cpp | @ clangd: indexing 1/2 × 1 ▲ 1 Ln 1, Col 1 Spaces: 4 LF C++ · clangd")
    t.check("and nothing once it has finished", got(t, "lspwait:indexed;frame;statusdump", init="index0"), "a.cpp | × 1 ▲ 1 Ln 1, Col 1 Spaces: 4 LF C++ · clangd")


def test_a_large_file(t):
    # A file with a line past editor.long_line (minified code) gets no server
    # until "Use the language server and soft wrap in this large file".
    setup(t)

    def status(script):
        P = fresh(t)
        t.write("proj/min.cpp", "int m = 1; " * 1200 + "\n")
        out = t.once("workdir:%s;frame;lspsettle;%s;frame;statusdump" % (P, script), P + "/min.cpp", size="1400x800", env={"BLIT_INIT": t.path("init.lua")})
        return [l for l in out if not l.startswith("blit: ")][-1]

    t.check("a minified file: no server", status("frame"), "min.cpp | Ln 1, Col 1 Spaces: 4 LF C++")
    t.check("allowed: its server", status("command:Use the language server and soft wrap in this large file;frame;lspsettle"), "min.cpp | Ln 1, Col 1 Spaces: 4 LF C++ · fakec")


def test_problems_for_the_whole_project(t):
    # Problems for the whole project, by file; F8 walks them across files.
    setup(t)
    P = t.path("proj")
    # (lspsettle is 150 ms with no new problems: a server slow to send its
    # first ones, on a loaded machine, is waited for by its file's.)
    opened = "open:%s/b.py;open:%s/c.cpp;lspsettle;problemswait:file b.py;problemswait:file c.cpp;" % (P, P)
    t.check("the Problems tab: every open file's problems, by file", got(t, opened + "problemsdump"), "button: ▶ make | file 7 | file a.cpp | >H 1 text:46aa6896d35a2ff7 | E 1 found ERROR | W 3 found WARN | file b.py | H 1 text:3c0b00648b72acf9 | H 1 found HINT | file c.cpp | H 1 text:23d998acb00f2736 | W 1 found WARN")
    t.check("F8 goes to the next problem in the file", got(t, opened + "open:%s/a.cpp;key:F8;key:F8;problemsdump" % P), "button: ▶ make | file 7 | file a.cpp | H 1 text:46aa6896d35a2ff7 | E 1 found ERROR | >W 3 found WARN | file b.py | H 1 text:3c0b00648b72acf9 | H 1 found HINT | file c.cpp | H 1 text:23d998acb00f2736 | W 1 found WARN")
    t.check("and on into the next file's", got(t, opened + "open:%s/a.cpp;key:F8;key:F8;key:F8;dump" % P), ">[a.cpp b.py* c.cpp]")
    t.check("Shift+F8 goes back, round the start into the last file", got(t, opened + "open:%s/a.cpp;key:shift+F8;dump" % P), ">[a.cpp b.py c.cpp*]")
    t.check("a server that reports the whole project's problems: files that are not open too", got(t, "problemswait:file c.cpp (not open);problemsdump", init="pull"), "button: ▶ make | file 5 | file a.cpp | >H 1 text:46aa6896d35a2ff7 | E 1 found ERROR | W 3 found WARN | file c.cpp (not open) | H 1 text:23d998acb00f2736 | W 1 found WARN")
    t.check("F8 opens a file that is not open, at its problem", got(t, "problemswait:file c.cpp (not open);key:F8;key:F8;key:F8;key:F8;dump", init="pull"), ">[a.cpp c.cpp*]")
    # What a server relates to a problem (clangd's relatedInformation: the
    # candidate a call did not match): under it, as a build problem's notes.
    r = P + "/r.cpp"
    t.check("a problem with related places: a triangle, shut", got(t, "diagwait;key:cmd+shift+m;key:Down;problemsdump", r), "button: ▶ make | file 2 | file r.cpp | H 1 text:4406ec36b4e58055 | >▸E 2 No matching function for call to 'g'")
    t.check("opened: its related place, further in", got(t, "diagwait;key:cmd+shift+m;key:Down;key:Right;key:Down;problemsdump", r), "button: ▶ make | file 2 | file r.cpp | H 1 text:4406ec36b4e58055 | ▾E 2 No matching function for call to 'g' | >  1:6 Candidate function not viable: requires 0 arguments, but 1 was provided")
    t.check("Enter on it: there", got(t, "diagwait;key:cmd+shift+m;key:Down;key:Right;key:Down;key:Return;frame;statusdump", r), "r.cpp | × 1 ▲ 0 Ln 1, Col 6 Spaces: 4 LF C++ · fakec")
    g = got(t, "diagwait;key:Down;key:Home;%s;key:cmd+I;lspwait;frame;hoverdump:text" % right(14), r)
    t.check("and in the hover, under its message (as clangd puts it in the message to a client that does not take them)", g.split(" /  / int NOVIABLE")[0], "error: No matching function for call to 'g' / r.cpp:1:6: Candidate function not viable: requires 0 arguments, but 1 was provided / clang ovl_no_viable_function_in_call")


def test_problems_filtered_and_copied(t):
    # What the Problems tab leaves out, F8 too, and a problem copied.
    setup(t)
    P = fresh(t)
    b = t.blit(P + "/a.cpp", size="1400x800", env={"BLIT_INIT": t.path("init.lua")})
    b("workdir:%s;buildsettle;frame;open:%s/b.py;open:%s/c.cpp;lspsettle;problemswait:file b.py;problemswait:file c.cpp;open:%s/a.cpp;key:cmd+shift+m;frame" % (P, P, P, P))
    shown = lambda script: b.last(script + ";frame;problemsdump").split(" | ", 1)[1]
    clip = lambda script: b.last(script + ";frame;lua:print((blit.clipboard_history()[1]:gsub('\\n', '/')))").removeprefix("blit: ").split(" ")
    front = lambda script: re.search(r"[^ [\]]+(?=\*)", b.last(script + ";frame;dump")).group(0)
    copy = "key:%s+C" % ("cmd" if t.mac else "ctrl")
    t.check("copied: its place, and all it says", " ".join(clip("key:Home;key:Down;" + copy)).split(" found")[0], "a.cpp:1:20:")
    t.check("errors and warnings: the hints hidden, the one picked still", shown("command:Show fewer kinds of problems"), "file 3 | filter: errors and warnings, hides 4 | file a.cpp | >E 1 found ERROR | W 3 found WARN | file c.cpp | W 1 found WARN")
    t.check("its rule too", shown("command:Hide the problem's rule"), "file 2 | filter: errors and warnings, F1 hidden, hides 5 | file a.cpp | >W 3 found WARN | file c.cpp | W 1 found WARN")
    t.check("F8 goes on past them", (front("key:Escape;key:F8;key:F8"), front("key:F8")), ("c.cpp", "a.cpp"))
    t.check("only the file in front's", shown("command:Show only this file's problems, or every file's"), "file 1 | filter: errors and warnings, this file, F1 hidden, hides 6 | file a.cpp | >W 3 found WARN")
    t.check("another in front: its own", shown("open:%s/c.cpp" % P), "file 1 | filter: errors and warnings, this file, F1 hidden, hides 6 | file c.cpp | >W 1 found WARN")
    t.check("with none left: the rows say so, and F8", (shown("open:%s/b.py" % P), any("4 hidden" in l or "7 hidden" in l for l in b("key:F8;frame"))), ("file 0 | filter: errors and warnings, this file, F1 hidden, hides 7", True))
    t.check("all again", shown("command:Show every problem again").count("filter"), 0)
    menu = b.last("open:%s/a.cpp;key:cmd+shift+m;key:Home;key:Down;key:shift+F10;frame;contextdump" % P)
    t.check("the menu", menu, "menu problems: >Copy the message | Hide F1 | - | Show errors only | Show errors and warnings | Show this file's only")
    t.check("a rule hidden, and shown again from it", ("F1 hidden" in shown("contextpick:Hide F1"), "filter" in shown("key:shift+F10;frame;contextpick:Show F1 again")), (True, False))
    t.check("from the text: the one on the cursor's line", clip("key:Escape;key:%s;key:Down;key:Down;command:Copy the problem's message" % ("cmd+Up" if t.mac else "ctrl+Home"))[0], "a.cpp:3:1:")


def test_problems_from_a_file_with_none(t):
    # F8 in a file with no problems goes on from its place among the files:
    # into the one after it, or with Shift the one before.
    setup(t)
    P = t.path("proj")
    t.write("proj/b.txt", "nothing\n")
    go = "open:%s/b.py;open:%s/c.cpp;lspsettle;problemswait:file b.py;problemswait:file c.cpp;open:%s/b.txt;frame;" % (P, P, P)
    front = lambda script: re.search(r"[^ [\]]+(?=\*)", got(t, go + script + ";dump")).group(0)
    t.check("F8: the next file's", front("key:F8"), "c.cpp")
    t.check("Shift+F8: the file before's", front("key:shift+F8"), "b.py")


def test_the_same_problem_twice(t):
    # Two problems that say the same are two: opening one's related places
    # leaves the other's shut.
    setup(t)
    P = fresh(t)
    r = t.write("proj/twice.cpp", "void DECL();\nint f() { return NOVIABLE(1); }\nint main() { return NOVIABLE(2); }\n")
    out = t.once("workdir:%s;buildsettle;frame;lspsettle;problemswait:file twice.cpp;key:cmd+shift+m;key:Down;key:Right;problemsdump" % P, r, size="1400x800", env={"BLIT_INIT": t.path("init.lua")})
    rows = out[-1] if out else ""
    t.check("one open, one shut", (rows.count("\u25be"), rows.count("\u25b8")), (1, 1))


def test_places_in_files_not_open(t):
    # Where another file's server says a thing is, counted as that server
    # counts (here in UTF-16; the server of the file in front in UTF-8): a
    # symbol, a problem and the place a problem names, past letters of more
    # than a byte, in a file that is not open.
    setup(t)
    fake = os.path.join(os.path.dirname(t.binary), "blit_fakelsp")
    t.write("mixed.lua", one("fakec", fake, "--workspace") + 'blit.opt.lsp.servers.fakepy = { command = { "%s", "--name", "py", "--utf8" }, languages = { "python" }, roots = { ".root" } }\n' % fake)

    def there(script):
        P = fresh(t)
        t.write("proj/u.cpp", "/* éé */ void DECL();\n/* éé */ NOVIABLE(1); // WARN\n")
        out = t.once("workdir:%s;buildsettle;open:%s/a.cpp;lspsettle;problemswait:file u.cpp (not open);open:%s/b.py;lspsettle;%s;vimdump" % (P, P, P, script), P + "/b.py", size="1400x800", env={"BLIT_INIT": t.path("mixed.lua")})
        return [l for l in out if not l.startswith("blit: ")][-1]

    t.check("a symbol: at its name", there("key:cmd+alt+P;frame;text:wide;frame;lspwait;frame;key:Return"), "NORMAL |  | 1:16 | /* éé */ int wide(int n) {")
    down = "key:cmd+shift+m;%s" % ";".join(["key:Down"] * 20)
    t.check("the last problem of the project", there(down + ";key:Return;frame"), "NORMAL |  | 2:28 | /* éé */ NOVIABLE(1); // WARN")
    t.check("the place one names", there(down + ";key:Up;key:Right;key:Down;key:Return;frame"), "NORMAL |  | 1:17 | /* éé */ void DECL();")


def test_find_references(t):
    # Find references: a list like Search in files; Enter goes there; F4 steps on.
    setup(t)
    refs = right(5) + ";key:shift+F12;lspwait"
    t.check("Shift+F12 lists the references: file, line, text, under a heading for each kind (written, called, read)", got(t, refs + ";finddump"), "pick [] 6 : Writes (2) >a.cpp:1  int shared = 1; // ERROR b.py:1  shared = 2  # HINT Reads (2) a.cpp:3  WARN shared   d.cpp:1  shared in d, not open")
    t.check("Enter goes to the one chosen (Down passes over a heading)", got(t, refs + ";key:Down;key:Down;key:Return;vimdump"), "NORMAL |  | 3:6 | WARN shared  ")
    t.check("F4 goes to the next", got(t, refs + ";key:Return;key:F4;vimdump"), "NORMAL |  | 3:6 | WARN shared  ")
    g, said = run(t, refs + ";key:Return;key:F4;key:F4;key:F4;dump")
    t.check("on into other files, open or not", g + " / " + said, ">[a.cpp b.py d.cpp*] / blit: Reference 4 of 4")
    g, said = run(t, refs + ";key:Return;key:F4;key:F4;key:F4;key:F4;key:shift+F4;dump")
    t.check("round the end, and Shift+F4 back", g + " / " + said, ">[a.cpp b.py d.cpp*] / blit: Reference 4 of 4")
    g, said = run(t, refs + ";key:Return;key:cmd+P;frame;key:Escape;key:F4;dump")
    search_keys = "⇧⌘F" if sys.platform == "darwin" else "Ctrl+Shift+F"  # (as the bottom line writes Search in files' keys: symbols on a Mac)
    t.check("another list made since: F4 is Search in files' again", g + " / " + said, ">[a.cpp*] / blit: No search in files yet: %s" % search_keys)
    t.check("Vim's grr lists them too (Neovim's key)", got(t, "text:w;text:g;text:r;text:r;lspwait;finddump", init="vim"), "pick [] 6 : Writes (2) >a.cpp:1  int shared = 1; // ERROR b.py:1  shared = 2  # HINT Reads (2) a.cpp:3  WARN shared   d.cpp:1  shared in d, not open")
    t.check("clangd before its index is built: its answer said to be the open files' only", got(t, refs + ";findheading", init="clangd"), "References (4, open files only)")
    t.check("and with its index off", got(t, refs + ";findheading", init="indexoff"), "References (4, open files only)")
    t.check("once it is built, not", got(t, refs + ";findheading", init="index0"), "References (4)")
    g, said = run(t, "key:Down;key:End;key:shift+F12;lspwait;finddump")
    t.check("nothing there: it says so", g + " / " + said, "closed / blit: No references found")


def test_where_else_a_name_leads(t):
    # Where else a name leads: one answer is gone to, several are listed.
    setup(t)
    P = t.path("proj")
    e = P + "/e.cpp"
    t.check("Cmd+F12 goes to the one implementation", got(t, right(5) + ";key:cmd+F12;lspwait;vimdump"), "NORMAL |  | 3:6 | WARN shared  ")
    t.check("several are listed: file, line, text", got(t, right(5) + ";key:cmd+F12;lspwait;finddump", e), "pick [] 2 : >e.cpp:2  int two = one; e.cpp:3  int three = one + two;")
    t.check("Enter goes to the one chosen", got(t, right(5) + ";key:cmd+F12;lspwait;key:Down;key:Return;vimdump", e), "NORMAL |  | 3:13 | int three = one + two;")
    t.check("Cmd+Shift+F12, the type definition (a Location, not a list)", got(t, right(5) + ";key:cmd+shift+F12;lspwait;vimdump", e), "NORMAL |  | 3:13 | int three = one + two;")
    t.check("Vim's gD, the declaration", got(t, "text:G;text:w;text:w;text:w;text:gD;lspwait;vimdump", e, init="vim"), "NORMAL |  | 1:5 | int one = 1;")
    t.check("gy, the type definition", got(t, "text:w;text:gy;lspwait;vimdump", e, init="vim"), "NORMAL |  | 3:13 | int three = one + two;")
    t.check("gd is still the definition", got(t, "text:G;text:w;text:w;text:w;text:gd;lspwait;vimdump", e, init="vim"), "NORMAL |  | 1:5 | int one = 1;")
    t.check("a definition out of view is shown a third of the way down, not on the last row", got(t, "text:G;text:w;text:w;text:w;text:gd;lspwait;vimdump;rowsdump:1", P + "/long.cpp", init="vim"), "rows | int l144 = 144;")
    g, said = run(t, "key:Down;key:End;key:cmd+F12;lspwait;finddump")
    t.check("nothing there: it says so", g + " / " + said, "closed / blit: No implementation found")


def test_the_header_or_source(t):
    # The header for a source and the other way round: beside it, then up the
    # folders; clangd, which knows from what includes what, asked first.
    setup(t)
    P = t.path("proj")
    t.check("Option+F12 finds the header up the folders", got(t, "key:alt+F12;lspwait;dump", P + "/src/app.cpp"), ">[app.cpp app.hpp*]")
    t.check("and back, to the tab it came from", got(t, "key:alt+F12;lspwait;key:alt+F12;lspwait;dump", P + "/src/app.cpp"), ">[app.cpp* app.hpp]")
    t.check("one beside it first", got(t, "key:alt+F12;lspwait;vimdump", P + "/src/util.cpp"), "NORMAL |  | 1:1 | // beside")
    t.check("clangd's answer where there is one", got(t, "key:alt+F12;lspwait;vimdump", P + "/src/util.cpp", init="clangd"), "NORMAL |  | 1:1 | // included")
    # (Looked for in the whole project, on a worker: settle waits for it.)
    g, said = run(t, "key:alt+F12;lspwait;settle;frame;dump", P + "/e.cpp")
    t.check("none: it says so", g + " / " + said, ">[e.cpp*] / blit: No header or source found for e.cpp")
    # A template's body in a file of its own (.tpp, .tcc, .ipp): C++, and its
    # header's other half; one far from its file is found in the project.
    fresh(t)
    t.write("proj/vec.tpp", "int body;\n")
    t.write("proj/vec.cpp", "int made;\n")
    t.write("proj/deep/in/here/far.hpp", "// far\n")
    t.write("proj/src/far.cpp", "int far;\n")

    def other(name, then):
        return [l for l in t.once("workdir:%s;frame;lspsettle;key:alt+F12;lspwait;settle;frame;%s" % (P, then), P + "/" + name, size="1400x800", env={"BLIT_INIT": t.path("init.lua")}) if not l.startswith("blit: ")][-1]

    t.check("a .tpp from its source", other("vec.cpp", "dump"), ">[vec.cpp vec.tpp*]")
    t.check("and the source from it, C++ as its header is", other("vec.tpp", "statusdump"), "vec.cpp | Ln 1, Col 1 Spaces: 4 LF C++ \u00b7 fakec")
    t.check("a header anywhere else in the project", other("src/far.cpp", "vimdump"), "NORMAL |  | 1:1 | // far")


def test_outline_and_symbols(t):
    # The file's outline, and the project's symbols as they are typed.
    setup(t)
    app = t.path("proj/src/app.cpp")
    t.check("Cmd+Option+O lists the file's symbols, nested", got(t, "key:cmd+alt+O;lspwait;finddump", app), "pick [] 3 : >Widget  · struct   draw()  · method total()  · function")
    t.check("typing narrows them; Enter goes there", got(t, "key:cmd+alt+O;lspwait;text:dr;key:Return;vimdump", app), "NORMAL |  | 3:10 |     void draw() {")
    t.check("Escape leaves the cursor where it was", got(t, ";".join(["key:Down"] * 6) + ";key:cmd+alt+O;lspwait;key:Up;key:Up;frame;key:Escape;vimdump", app), "NORMAL |  | 7:1 |     return n;")
    t.check("Vim's gO", got(t, "text:gO;lspwait;finddump", app, init="vim"), "pick [] 3 : >Widget  · struct   draw()  · method total()  · function")
    def kinds(s):  # (the footer, which names the key for leaving dependencies out as the platform writes it)
        return re.sub(r" \(fn: type: [^)]*symbols\)", "", s)

    t.check("Cmd+Option+P asks the server as it is typed", kinds(got(t, "key:cmd+alt+P;frame;text:tot;frame;lspwait;frame;finddump", app)), "pick [tot] 1 : >total  · function  · src/app.cpp:6")
    t.check("Enter goes there", got(t, "key:cmd+alt+P;frame;text:tot;frame;lspwait;frame;key:Return;vimdump", app), "NORMAL |  | 6:5 | int total(int n) {")
    t.check("in a file not open, past letters UTF-16 counts otherwise: to its name", got(t, "key:cmd+alt+P;frame;text:wide;frame;lspwait;frame;key:Return;vimdump", app), "NORMAL |  | 1:16 | /* éé */ int wide(int n) {")
    t.check(
        "a kind and a colon first: only that kind",
        kinds(got(t, "key:cmd+alt+P;frame;text:type: ;frame;lspwait;frame;finddump", app)),
        "pick [type: ] 5 : >Widget  · struct  · src/app.cpp:1 Shape  · struct  · calls.cpp:1 Circle  · struct  · calls.cpp:3 Square  · struct  · calls.cpp:5 Ring  · struct  · ring.cpp:1",
    )
    t.check(
        "fn:",
        kinds(got(t, "key:cmd+alt+P;frame;text:fn:t;frame;lspwait;frame;finddump", app)),
        "pick [fn:t] 3 : >total  · function  · src/app.cpp:6 top  · function  · calls.cpp:13 format_record  · function  · fmt.cpp:1",
    )
    t.check("the footer says so", "narrow by kind" in got(t, "key:cmd+alt+P;frame;text:tot;frame;lspwait;frame;finddump", app), True)
    t.check("Search everywhere has them too", " : Symbols: >draw (method in Widget  · src/app.cpp:3)" in got(t, "key:cmd+K;frame;text:draw;frame;lspwait;frame;finddump", app), True)
    # From Go to file: @ the file's, # the project's, what was typed kept; without the sigil, files again.
    at = got(t, "key:cmd+P;frame;text:@dr;frame;lspwait;frame;finddump", app)
    t.check("Go to file, @: the file's symbols (%s)" % at, "draw()" in at and "total" not in at.split(" : ", 1)[-1], True)
    t.check("Enter goes there", got(t, "key:cmd+P;frame;text:@dr;frame;lspwait;frame;key:Return;vimdump", app), "NORMAL |  | 3:10 |     void draw() {")
    of = got(t, "key:cmd+P;frame;text:#tot;frame;lspwait;frame;finddump", app)
    t.check("#: the project's (%s)" % of, "total" in of and "src/app.cpp:6" in of, True)
    back = got(t, "key:cmd+P;frame;text:@;frame;lspwait;frame;key:Backspace;text:app;findwait;frame;finddump", app)
    t.check("the sigil taken away: files (%s)" % back, back.startswith("names [app]"), True)
    ev = got(t, "key:cmd+K;frame;text:@dr;frame;lspwait;frame;finddump", app)
    t.check("from Search everywhere too (%s)" % ev, "draw()" in ev, True)
    t.check("and goes to one", got(t, "key:cmd+K;frame;text:draw;frame;lspwait;frame;key:Return;vimdump", app), "NORMAL |  | 3:10 |     void draw() {")


def test_search_everywhere_turned_as_symbols_come(t):
    # Search everywhere's list turned by the wheel while the server's
    # symbols are on their way (a slow server's, as clangd's in a big
    # project): it stays turned as they come, not back at the top.
    setup(t)
    P = fresh(t)
    out = t.once(
        "workdir:%s;buildsettle;frame;lspsettle;key:cmd+K;frame;text:t;findwait;frame;frame;wheel:-2;findscroll;lspwait;frame;frame;finddump;findscroll" % P,
        P + "/src/app.cpp",
        size="1400x420",
        env={"BLIT_INIT": t.path("slow.lua")},
    )
    tops = [l for l in out if l.startswith("top ")]
    dump = [l for l in out if l.startswith("everywhere ")]
    t.check("the symbols came after the wheel (%s)" % (dump[-1] if dump else "none"), bool(dump) and "Symbols:" in dump[-1], True)
    t.check("the list stays turned (%s)" % " / ".join(tops), len(tops) == 2 and int(tops[0].split()[1]) > 1 and tops[1].split()[1] == tops[0].split()[1], True)


def test_hierarchies(t):
    # Call and type hierarchies, a level at a time: the first level opened,
    # Right opens a row's, Left closes it (or goes up), Enter goes there.
    setup(t)
    calls = t.path("proj/calls.cpp")
    on_middle = ";".join(["key:Down"] * 9) + ";" + right(5)
    t.check("the calls to a function", got(t, on_middle + ";command:Show the calls to this function;hierdump", calls), "▾ middle()  · function  · calls.cpp:10 |   ▸ top()  · function  · calls.cpp:14")
    t.check("Right: the calls to a caller (none)", got(t, on_middle + ";command:Show the calls to this function;hierdump;key:Down;key:Right;hierdump", calls), "▾ middle()  · function  · calls.cpp:10 |   ▾ top()  · function  · calls.cpp:14")
    t.check("the calls from it, each where it is", got(t, on_middle + ";command:Show the calls from this function;hierdump", calls), "▾ middle()  · function  · calls.cpp:10 |   ▸ leaf()  · function  · calls.cpp:7 |   ▸ leaf()  · function  · calls.cpp:7")
    t.check("Left: a level closed", got(t, on_middle + ";command:Show the calls from this function;hierdump;key:Left;frame;hierdump", calls), "▸ middle()  · function  · calls.cpp:10")
    t.check("Enter: to where it calls", got(t, on_middle + ";command:Show the calls to this function;hierdump;key:Down;key:Return;vimdump", calls), "NORMAL |  | 14:12 |     return middle(2);")
    t.check("a type's subtypes", got(t, right(8) + ";command:Show the subtypes of this type;hierdump", calls), "▾ Shape  · struct  · calls.cpp:1 |   ▸ Circle  · struct  · calls.cpp:3 |   ▸ Square  · struct  · calls.cpp:5")
    t.check("and supertypes", got(t, "key:Down;key:Down;" + right(8) + ";command:Show the supertypes of this type;hierdump", calls), "▾ Circle  · struct  · calls.cpp:3 |   ▸ Shape  · struct  · calls.cpp:1")


def test_peek(t):
    # Peek: the definition in a box under the line, with the keyboard; Esc
    # closes it and gives the keyboard back; what is typed there is the file's.
    setup(t)
    e = t.path("proj/e.cpp")
    t.check("a peek: the definition, in a box inside the split, with the keyboard", got(t, "vim:3G;vim:fw;command:Peek the definition;peekdump", e), "e.cpp:2 | int two = one; | keyboard | inside | under 3")
    t.check("Esc: gone, the keyboard back where it was", got(t, "vim:3G;vim:fw;command:Peek the definition;peekdump;key:Escape;peekdump;vimdump", e), "NORMAL |  | 3:20 | int three = one + two;")
    t.check("typed in the box: the file's", got(t, "vim:3G;vim:fw;command:Peek the definition;peekdump;vim:A // seen<Esc>;key:Escape;vim:2G;vimdump", e), "NORMAL |  | 2:22 | int two = one; // seen")
    lines = "vim:3G;vim:fw;command:Peek the definition;peekdump;vim:O// zero<Esc>;vim:O// less<Esc>;peekdump"
    t.check("lines added above, in the box: it stays under the line it was asked from", got(t, lines, e), "e.cpp:2 | // less | keyboard | inside | under 5")
    t.check("and taken out again", got(t, lines + ";vim:2dd;peekdump", e), "e.cpp:2 | int two = one; | keyboard | inside | under 3")


def test_reference_counts(t):
    # How many references each definition on show has, after its line; a
    # click on one lists them.
    t.grammar("cpp")
    setup(t)
    app = t.path("proj/src/app.cpp")
    t.check("each definition's references, counted", got(t, "lensdump", app), "1: 2 references | 3: 1 reference | 6: 1 reference")
    t.check("a member defined outside its class: its own count, not the class's", got(t, "lensdump", t.path("proj/ring.cpp")), "1: 4 references | 5: 2 references | 7: 3 references | 10: 1 reference")
    t.check("lsp.reference_counts = false: none", got(t, "lensdump", app, init="nolens"), "no counts")
    t.check("clangd before its index is built: none (they would count the open files only)", got(t, "lensdump", app, init="indexlong"), "no counts")
    t.check("once it is built: counted", got(t, "lensdump", app, init="index0"), "1: 2 references | 3: 1 reference | 6: 1 reference")


def test_the_other_uses_of_a_name(t):
    # The other uses of the name under the cursor, a moment after it stops.
    setup(t)
    P = t.path("proj")
    e = P + "/e.cpp"
    uses = right(5) + ";frame;lspwait;frame"
    t.check("the name's uses in the file, marked", got(t, uses + ";usesdump", e), "uses: 1:5-8 2:11-14 3:13-16")
    t.check("with the cursor just after it too", got(t, right(7) + ";frame;lspwait;frame;usesdump", e), "uses: 1:5-8 2:11-14 3:13-16")
    t.check("gone when the cursor leaves the name", got(t, uses + ";key:Right;key:Right;key:Right;frame;usesdump", e), "uses: none")
    t.check("and with a selection", got(t, uses + ";key:shift+Right;frame;usesdump", e), "uses: none")
    t.check("none for a name used once", got(t, "key:Down;key:Down;" + right(6) + ";frame;lspwait;frame;usesdump", P + "/h.cpp"), "uses: none")
    t.check("none with lsp.highlight_uses off", got(t, uses + ";usesdump", e, init="nouses"), "uses: none")


def test_rename(t):
    # Rename: where the name is, the new name in the box, what it changes, then the change.
    setup(t)
    P = t.path("proj")
    on = right(5)
    t.check("F2 asks for the new name, starting from the old", got(t, on + ";key:F2;lspwait;finddump"), "input [shared] 0 :")
    t.check("Vim's grn too (Neovim's key, for a desktop that keeps F2)", got(t, "text:w;text:g;text:r;text:n;lspwait;finddump", init="vim"), "input [shared] 0 :")
    common = on + ";key:F2;lspwait;key:ctrl+U;text:common;key:Return;lspwait"
    t.check("then shows what it would change, file by file", got(t, common + ";finddump"), "pick [] (on a file: its changes first) 4 : >Rename to common: 4 edits in 3 files a.cpp  2 edits b.py  1 edit d.cpp  1 edit")
    t.check("clangd before its index is built: said to be the open files' only", got(t, common + ";finddump", init="clangd"), "pick [] (on a file: its changes first) 4 : >Rename to common: 4 edits in 3 files (open files only) a.cpp  2 edits b.py  1 edit d.cpp  1 edit")
    fmt = P + "/fmt.cpp"
    g, said = run(t, on + ";key:F2;lspwait;finddump", fmt, init="clangd")
    t.check("and a name declared in a file that is not open: not renamed, and why", g + " / " + said, "closed / blit: Cannot rename: it is declared in fmt.hpp, which is not open, and clangd's index is not built yet")
    g, said = run(t, on + ";key:F2;lspwait;finddump", fmt, init="indexoff")
    t.check("the same with the index off", g + " / " + said, "closed / blit: Cannot rename: it is declared in fmt.hpp, which is not open, and clangd's background index is off")
    g, said = run(t, "open:%s/fmt.hpp;open:%s/fmt.cpp;lspsettle;%s;key:F2;lspwait;finddump" % (P, P, on), fmt, init="clangd")
    t.check("with that file open: declared in a header, which files not open may use, not renamed", g + " / " + said, "closed / blit: Cannot rename: it is declared in fmt.hpp, a header that files not open may use, and clangd's index is not built yet")
    t.check("and with the index built, renamed everywhere", got(t, on + ";key:F2;lspwait;key:ctrl+U;text:fmt_record;key:Return;lspwait;finddump", fmt, init="index0"), "pick [] (on a file: its changes first) 3 : >Rename to fmt_record: 2 edits in 2 files fmt.cpp  1 edit fmt.hpp  1 edit")
    # Declared in an open header, called in an open file, defined in one that
    # is not open: clangd with its index off gives the header's declaration as
    # the definition (it cannot see the other); while it indexes, the file
    # that defines it.
    sink = P + "/lib/sink.cpp"
    on_sink = on + ";" + right(3)
    g, said = run(t, "open:%s/fmt.hpp;open:%s;lspsettle;%s;key:F2;lspwait;finddump" % (P, sink, on_sink), sink, init="defsoff")
    t.check("defined in a file that is not open, and only a header's declaration known: not renamed", g + " / " + said, "closed / blit: Cannot rename: it is declared in fmt.hpp, a header that files not open may use, and clangd's background index is off")
    g, said = run(t, on + ";key:F2;lspwait;finddump", P + "/fmt.hpp", init="defsoff")
    t.check("the same from the header's declaration, with the header alone open", g + " / " + said, "closed / blit: Cannot rename: it is declared in fmt.hpp, a header that files not open may use, and clangd's background index is off")
    g, said = run(t, "open:%s/fmt.hpp;open:%s;lspsettle;%s;key:F2;lspwait;finddump" % (P, sink, on_sink), sink, init="defsindex")
    t.check("the index part built: still a header's name, not renamed", g + " / " + said, "closed / blit: Cannot rename: it is declared in fmt.hpp, a header that files not open may use, and clangd's index is not built yet")
    g, said = run(t, "open:%s/fmt.hpp;open:%s/fmt.cpp;open:%s;lspsettle;%s;key:F2;lspwait;finddump" % (P, P, sink, on_sink), sink, init="defsoff")
    g += " / " + said + " / " + (read(P + "/fmt.cpp") + read(sink)).replace("\n", "|")
    t.check("with every file that uses it open too: still a header's name, not renamed", g, "closed / blit: Cannot rename: it is declared in fmt.hpp, a header that files not open may use, and clangd's background index is off / int format_record(int n) {|    return n;|}|int n = format_record(2);|")
    g, said = run(t, common + ";key:Return;lspwait", init="clangd")
    t.check("a name no header has, renamed, and said to be the open files' only", said + " / " + read(P + "/a.cpp").split("\n")[0], "blit: Renamed: 4 edits in 3 files (open files only) / int common = 1; // ERROR")
    g, said = run(t, common + ";key:Return;lsptext")
    g += " / " + said + " / " + read(P + "/d.cpp").rstrip("\n") + " / " + read(P + "/a.cpp").split("\n")[0]
    t.check("Enter renames: the open file through its tab (and saves it), the other on disk", g, "int common = 1; // ERROR / call(1,   2, 3);    / WARN common   /  / blit: Renamed: 4 edits in 3 files / common in d, not open / int common = 1; // ERROR")
    g, said = run(t, "key:Down;key:Down;key:End;text:z;key:Up;key:Up;key:Home;" + common + ";key:Return;lsptext")
    g += " / " + said + " / " + read(P + "/a.cpp").split("\n")[0]
    t.check("an open file with changes of its own: changed, not saved, and said", g, "int common = 1; // ERROR / call(1,   2, 3);    / WARN common  z /  / blit: Renamed: 4 edits in 3 files; a.cpp changed, not saved (it has changes of its own) / int shared = 1; // ERROR")
    t.check("one undo takes it back in the open file", got(t, common + ";key:Return;key:cmd+Z;lsptext"), "int shared = 1; // ERROR / call(1,   2, 3);    / WARN shared   / ")
    g, said = run(t, common + ";lua:blit.insert('x');key:Return;lsptext")
    g += " / " + said + " / " + read(P + "/d.cpp").rstrip("\n")
    t.check("typed in while what it changes is on show: Enter makes none of it", g, "int sxhared = 1; // ERROR / call(1,   2, 3);    / WARN shared   /  / blit: Nothing changed: the text changed meanwhile / shared in d, not open")
    g, said = run(t, right(20) + ";key:F2;lspwait;finddump")
    t.check("a name the server will not rename: it says why", g + " / " + said, "closed / blit: Cannot rename: ERROR cannot be renamed")
    g, said = run(t, on + ";key:F2;lspwait;key:ctrl+U;text:common;key:Return;key:Home;text:xx;lspwait;lsptext", init="late")
    t.check("typed in while a slow server renames: its edits, about the old text, are not made", g + " / " + said, "xxint shared = 1; // ERROR / call(1,   2, 3);    / WARN shared   /  / blit: Cannot rename: the text changed meanwhile")


def test_rename_with_its_file(t):
    # A rename that renames the file too (a resource operation, as a Java
    # class's): the edits and the move all or none, one change to files
    # that "Undo the last change to files" takes back whole, after a
    # restart too (src/app/applsp.cpp, appfiletx.cpp).
    setup(t)
    P = t.path("proj")
    kept = {"BLIT_STATE_DB": t.path("state/state.db")}
    common = right(5) + ";key:F2;lspwait;key:ctrl+U;text:common;key:Return;lspwait"
    g, said = run(t, common + ";key:Return;lspwait;settle", init="renamefile", env=kept)
    t.check("renamed, the file too", (said, os.path.exists(P + "/a.cpp"), read(P + "/common.cpp").split("\n")[0], read(P + "/d.cpp")),
            ("blit: Renamed: 4 edits in 3 files, 1 file renamed", False, "int common = 1; // ERROR", "common in d, not open\n"))
    t.once("frame;command:Undo the last change to files;frame", P + "/c.cpp", env=dict(kept, BLIT_INIT=t.path("renamefile.lua")))
    t.check("undone whole after a restart", (os.path.exists(P + "/common.cpp"), read(P + "/a.cpp").split("\n")[0], read(P + "/d.cpp")),
            (False, "int shared = 1; // ERROR", "shared in d, not open\n"))
    # The file's new name taken already: none of it done.
    fresh(t)
    t.write("proj/common.cpp", "in the way\n")
    t.once("workdir:%s;frame;lspsettle;%s;key:Return;lspwait;settle" % (P, common), P + "/a.cpp", size="1400x800", env=dict(kept, BLIT_INIT=t.path("renamefile.lua")))
    t.check("its new name taken: nothing renamed", (read(P + "/a.cpp").split("\n")[0], read(P + "/d.cpp"), read(P + "/common.cpp")),
            ("int shared = 1; // ERROR", "shared in d, not open\n", "in the way\n"))


# (The text's end: Cmd+Down on a Mac, Ctrl+End elsewhere.)
TEXT_END = "cmd+Down" if sys.platform == "darwin" else "ctrl+End"


def test_several_definitions(t):
    # A name the server finds several definitions of: listed to choose from;
    # none: said, not nothing.
    setup(t)
    P = t.path("proj")
    t.check("several: listed", got(t, "diagwait;key:Down;key:Down;key:End;key:Left;key:Left;key:Left;key:Left;key:F12;lspwait;finddump", P + "/two.cpp"),
            "pick [] 3 : >two.cpp:1  int twice(int); two.cpp:2  int twice(double); two.cpp:3  int x = twice(1);")
    t.check("none: said", run(t, "diagwait;key:%s;key:F12;lspwait;frame" % TEXT_END)[1], "blit: No definition found")


def test_signature_help(t):
    # Signature help stays through an inner call's ")" and onto the next line
    # of an argument list; Option+Down goes to the next overload, which is
    # named back to the server as typing goes on.
    setup(t)
    typed = lambda w: ";".join("text:" + c for c in w)
    t.check("an inner call closed: still the outer one's, its second argument", got(t, "key:%s;%s;lspwait;%s;lspwait;sigdump" % (TEXT_END, typed("call("), typed("1,f(x)"))), "void call(int first, [const char* second], double third) 1/1")
    t.check("a new line in the arguments: still shown", got(t, "key:%s;%s;lspwait;%s;key:Return;lspwait;sigdump" % (TEXT_END, typed("call("), typed("1,"))), "void call(int first, [const char* second], double third) 1/1")
    out = t.once("workdir:%s;frame;lspsettle;key:%s;%s;lspwait;%s;lspwait;frame;sigdump:rows" % (t.path("proj"), TEXT_END, typed("call("), typed("1,")), t.path("proj/a.cpp"), size="480x700")
    t.check("wrapped in a narrow window: the argument marked in each row it is in", out[-1].split(" / Calls")[0], "void call(int first, [const char*] / [second], double third)")
    t.check("the call left: gone", got(t, "key:%s;%s;lspwait;key:End;lspwait;sigdump" % (TEXT_END, typed("call("))), "no signature")
    over = "key:%s;%s;lspwait;key:alt+Down;sigdump" % (TEXT_END, typed("over("))
    t.check("Option+Down: the next overload", got(t, over), "void over([int a], int b) 2/2")
    t.check("and kept as typing goes on", got(t, over + ";%s;lspwait;sigdump" % typed("1,")), "void over(int a, [int b]) 2/2")


def test_formatting_part_of_a_file(t):
    # A server that formats whole files only, asked for the lines selected:
    # of what it does, theirs. The lines changed since the last commit, of a
    # server's several edits. Several edits of one place, in their order.
    setup(t)
    P = t.path("proj")
    t.check("the lines selected, from a server that formats whole files", got(t, "key:Down;key:Down;key:shift+End;key:alt+shift+F;lspwait;lsptext", init="norange"), "int shared = 1; // ERROR / call(1,   2, 3);    / WARN shared / ")
    g, said = run(t, "key:shift+End;key:alt+shift+F;lspwait;lsptext", init="norange")
    t.check("lines it would not change: said, the others left", g + " / " + said, "int shared = 1; // ERROR / call(1,   2, 3);    / WARN shared   /  / blit: Nothing to format in the lines selected")
    t.check("and the whole file after it", got(t, "key:shift+End;key:alt+shift+F;lspwait;key:Right;key:alt+shift+F;lspwait;lsptext", init="norange"), "int shared = 1; // ERROR / call(1, 2, 3); / WARN shared / ")
    place = "text:FMTPLACE;key:Escape;key:Return;key:alt+shift+F;lspwait;lsptext"
    t.check("two put in and one replaced, at one place", got(t, place), "one two three / int shared = 1; // ERROR / call(1, 2, 3); / WARN shared / ")
    t.check("a completion's two lines at the top, in their order",
            got(t, "key:%s;text:// TWOLINES;key:Escape;key:Return;text:vec;key:ctrl+space;lspwait;frame;key:Return;lsptext" % TEXT_END).split(" / ")[:3], ["#include <vector>", "#include <array>", "int shared = 1; // ERROR"])

    t.tool("git")
    fake = os.path.join(os.path.dirname(t.binary), "blit_fakelsp")
    t.write("changed.lua", servers(fake).replace("blit.opt.git.enabled = false\n", "") + "blit.opt.editor.modal = false\n")
    fresh(t)
    t.write("proj/four.cpp", "a(1,  1);\nb(2,  2);\nc(3,  3);\nd(4,  4);\n")
    for args in (["init", "-q"], ["add", "."], ["-c", "user.name=t", "-c", "user.email=t@example.invalid", "-c", "commit.gpgsign=false", "commit", "-qm", "Four"]):
        subprocess.run(["git"] + args, cwd=P, check=True)
    out = t.once("workdir:%s;frame;gitwait;lspsettle;text:/;key:Down;key:Down;key:Home;text:/;frame;command:Format the lines changed since the last commit;lspwait;settle;frame;lsptext" % P,
                 P + "/four.cpp", size="1400x800", env={"BLIT_INIT": t.path("changed.lua")})
    t.check("the lines changed, of an answer of four edits", [l for l in out if not l.startswith("blit: ")][-1], "/a(1, 1); / b(2,  2); / /c(3, 3); / d(4,  4); / ")


def test_formatting_changed_lines_is_for_the_save(t):
    # format.changed_lines is of the formatting a save does: one that
    # had nothing to do leaves the next one asked for whole.
    t.tool("git")
    setup(t)
    P = fresh(t)
    t.write("proj/four.cpp", "a(1,  1);\nb(2,  2);\n")
    for args in (["init", "-q"], ["add", "."], ["-c", "user.name=t", "-c", "user.email=t@example.invalid", "-c", "commit.gpgsign=false", "commit", "-qm", "Four"]):
        subprocess.run(["git"] + args, cwd=P, check=True)
    out = t.once("workdir:%s;frame;gitwait;lspsettle;text:/;save;settle;frame;gitwait;key:alt+shift+F;lspwait;settle;frame;lsptext" % P, P + "/four.cpp", size="1400x800", env={"BLIT_INIT": t.path("changedonly.lua")})
    t.check("the whole file, asked for after a save that formatted nothing", [l for l in out if not l.startswith("blit: ")][-1], "/a(1, 1); / b(2, 2); / ")


def test_hover_far_along_a_line(t):
    # A hover thousands of characters along a line (a minified file's).
    setup(t)
    P = t.path("proj")
    fresh(t)
    t.write("proj/far.cpp", "int first = 1;" + " " * 6000 + "shared\n")
    out = t.once("workdir:%s;frame;lspsettle;key:End;key:Left;key:cmd+I;lspwait;frame;hoverdump:text" % P, P + "/far.cpp", size="1400x800", env={"BLIT_INIT": t.path("init.lua")})
    t.check("the word there", out[-1].split(" / ")[0], "int shared")


def test_a_list_scrolled_out_of_view(t):
    # The completions open and their line scrolled away: a click where they
    # were is a click in the text, not one of them taken.
    setup(t)
    P = t.path("proj")
    ask = "text:al;key:ctrl+space;lspwait;frame;"
    got_ = got(t, ask + "click:@2,2;release;lspwait;lsptext", P + "/long.cpp")
    t.check("a click on it: one taken", got_.startswith("alint l1"), False)
    got_ = got(t, ask + "pan:0,-4000;step:1000;frame;frame;click:@2,2;release;lspwait;lsptext", P + "/long.cpp")
    t.check("a click there with its line out of view: none", got_[:9], "alint l1 ")


def test_formatting_and_completion(t):
    # Formatting: the file, the lines selected, Vim's gq, and before a save.
    # A completion that is a snippet: put in with its tab stops, the first
    # (in three places) filled in at once, then the next, then where it ends.
    setup(t)
    P = t.path("proj")
    t.check("a snippet completed: its stops, the first in three places", got(t, "key:%s;text:for_l;key:ctrl+space;lspwait;key:Return;snippetdump" % TEXT_END), "[4:6-4:7,4:13-4:14,4:22-4:23] 4:17-4:18 4:26-4:26")
    t.check("filled in at each stop", got(t, "key:%s;text:for_l;key:ctrl+space;lspwait;key:Return;text:j;key:Tab;text:10;key:Tab;text:go();lsptext" % TEXT_END), "int shared = 1; // ERROR / call(1,   2, 3);    / WARN shared   / for (j = 0; j < 10; ++j) {go()}")
    # A snippet completed at a stop of another: filled in first; at its end
    # the outer one goes on from that stop (its next stop on Tab).
    nested = "key:%s;text:for_l;key:ctrl+space;lspwait;key:Return;key:Tab;text:for_l;key:ctrl+space;lspwait;key:Return;key:Tab;key:Tab" % TEXT_END
    t.check("a snippet in a snippet: done, the outer one at the stop it was put in", got(t, nested + ";snippetdump"), "4:6-4:7,4:13-4:14,4:47-4:48 [4:17-4:43] 4:51-4:51")
    t.check("and Tab on to the outer one's next", got(t, nested + ";key:Tab;text:X;lsptext"), "int shared = 1; // ERROR / call(1,   2, 3);    / WARN shared   / for (i = 0; i < for (i = 0; i < n; ++i) {}; ++i) {X}")
    # (A word typed whole, the list offering just it: Return is a new line,
    # not the word put in again with none, as `end` then `end` was `endend`.)
    t.check("(listed first, as typed, a longer one after)", got(t, "key:%s;text:beta;key:ctrl+space;lspwait;frame;compdump" % TEXT_END).split(" || ")[0], "beta  void beta() | betaMax  int betaMax(int)")
    t.check("Return on a completion that is what is typed: a new line", got(t, "key:%s;text:beta;key:ctrl+space;lspwait;frame;key:Return;text:x;lsptext" % TEXT_END), "int shared = 1; // ERROR / call(1,   2, 3);    / WARN shared   / beta / x")
    t.check("(Tab puts it in all the same)", got(t, "key:%s;text:beta;key:ctrl+space;lspwait;frame;key:Tab;text:x;lsptext" % TEXT_END), "int shared = 1; // ERROR / call(1,   2, 3);    / WARN shared   / betax")
    # Prefixes alike: in the server's order (its sortText ranks by scope and
    # use), not the shortest first.
    t.check("the server's order kept among matches alike (letters scattered after)", " | ".join(got(t, "key:%s;text:al;key:ctrl+space;lspwait;frame;compdump" % TEXT_END).split(" || ")[0].split(" | ")[:3]), "alpha  int | alphabet  std::string | alpine  const int")
    # An edit that goes on past the cursor (the closing quote of an #include):
    # what it covers goes too, not left after what it puts in.
    t.check("a completion's edit past the cursor: what it covers goes", got(t, 'key:%s;text:#include "al";key:Left;key:ctrl+space;lspwait;frame;key:Return;lsptext' % TEXT_END), 'int shared = 1; // ERROR / call(1,   2, 3);    / WARN shared   / #include "alpha"')
    # One name offered from two modules to import: each row says which.
    t.check("completions alike but for their module: the module beside each", got(t, "key:%s;text:kepler;key:ctrl+space;lspwait;compdump" % TEXT_END).split(" || ")[0], "kepler_dv  orbit.kepler · Auto-import | kepler_dv  orbit.other · Auto-import")
    # An item sent without its documentation: asked for when it is selected.
    t.check("an item's documentation asked of the server when it is selected", got(t, "key:%s;text:delt;key:ctrl+space;lspwait;frame;lspwait;frame;compdump" % TEXT_END), "delta  double || Asked for: delta.")
    g, said = run(t, "key:alt+shift+F;lspwait;lsptext")
    t.check("Option+Shift+F formats the file", g + " / " + said, "int shared = 1; // ERROR / call(1, 2, 3); / WARN shared /  / blit: Formatted")
    t.check("one undo takes it back", got(t, "key:alt+shift+F;lspwait;key:cmd+Z;lsptext"), "int shared = 1; // ERROR / call(1,   2, 3);    / WARN shared   / ")
    t.check("with a selection, its lines alone", got(t, "key:Down;key:Down;key:shift+End;key:alt+shift+F;lspwait;lsptext"), "int shared = 1; // ERROR / call(1,   2, 3);    / WARN shared / ")
    t.check("Vim's gqq formats the line", got(t, "text:j;text:g;text:q;text:q;lspwait;lsptext", init="vim"), "int shared = 1; // ERROR / call(1, 2, 3); / WARN shared   / ")
    t.check("and gq with a motion, the lines it covers", got(t, "text:g;text:q;text:G;lspwait;lsptext", init="vim"), "int shared = 1; // ERROR / call(1, 2, 3); / WARN shared / ")
    # The file's own indentation sent (a level 2 spaces wide, tabs drawn 4 wide), not the tab width.
    # Organize imports, by the command and before a save (lsp.code_actions_on_save).
    t.check("Organize imports: the server's action of that kind, made", got(t, "command:Organize imports;lspwait;lsptext", P + "/imp.cpp"), "// SORTED1 / int i; / ")
    g = got(t, "text:x;key:cmd+S;lspwait;lsptext", P + "/imp.cpp", init="saveactions") + " / " + read(P + "/imp.cpp").replace("\n", "|")
    t.check("and before a save, asked for as blit's own (triggerKind 2)", g, "x// SORTED2 / int i; /  / x// SORTED2|int i;|")
    t.check("formatted with the file's indentation, not the tab width", got(t, "key:alt+shift+F;lspwait;lsptext", P + "/ind.cpp"), "int f() { /   int k; /   FMTOPTS tabSize 2 spaces / } / ")
    g = got(t, "text:x;key:cmd+S;lspwait;lsptext", init="save") + " / " + read(P + "/a.cpp").replace("\n", "|")
    t.check("with lsp.format_on_save, a save formats first", g, "xint shared = 1; // ERROR / call(1, 2, 3); / WARN shared /  / xint shared = 1; // ERROR|call(1, 2, 3);|WARN shared|")
    # A definition in another file, asked for just before the save, comes
    # while the save waits for the formatting: the file asked for is saved.
    f = P + "/lib/sink.cpp"
    g = got(t, "open:%s;open:%s;lspsettle;key:End;text: // on   ;key:Home;%s;key:F12;key:cmd+S;lspwait;frame;dump" % (P + "/fmt.cpp", f, right(10)), f, init="definedsave")
    t.check("gone to a definition while it waits: the file that was saved is formatted and written, the other as it was",
            (g, read(f), read(P + "/fmt.cpp")), (">[sink.cpp* fmt.cpp]", "int n = format_record(2); // on\n", "int format_record(int n) {\n    return n;\n}\n"))


def test_errors_at_the_end_of_a_long_log(t):
    # "Show the files the language servers could not read": the last errors of
    # a server's log are what is asked for, however long the log.
    setup(t)
    P = fresh(t)
    t.env["BLIT_CACHE_DIR"] = t.path("cache")
    b = t.blit(P + "/a.cpp", size="1400x800")
    b("workdir:%s;buildsettle;frame;lspsettle" % P)
    logs = [os.path.join(d, f) for d, _, fs in os.walk(t.path("cache")) for f in fs if f == "fakec.log"]
    t.check("its log", len(logs), 1)
    with open(logs[0], "a") as f:
        f.write("E[00:00:01] an old one\n" + "I[00:00:02] indexing one more file of many\n" * 120000 + "E[00:00:03] Failed to compile late.cpp\n")
    text = b.last("command:Show the files the language servers could not read;frame;lsptext")
    t.check("the last error, not those of the log's first megabytes", ("late.cpp" in text, "an old one" in text), (True, False))
    b.close()


def test_completing_at_several_carets(t):
    # A completion taken with several carets: at each of them, what was
    # typed there replaced, an import's lines once, and one undo for it all.
    setup(t)
    below = "key:%s;key:Return;key:Up;command:Add a caret on the line below;" % TEXT_END
    head = "int shared = 1; // ERROR / call(1,   2, 3);    / WARN shared   / "
    take = "text:%s;key:ctrl+space;lspwait;frame;key:Return;"
    t.check("a word at both", got(t, below + take % "getv" + "text:();lsptext"), head + "getValue() / getValue()")
    t.check("one undo takes it back at both", got(t, below + take % "getv" + "key:cmd+Z;lsptext"), head + "getv / getv")
    t.check("a snippet: its first stop at each place of both", got(t, below + take % "for_l" + "text:j;lsptext"), head + "for (j = 0; j < n; ++j) {} / for (j = 0; j < n; ++j) {}")
    t.check("and Tab to the next, then the end", got(t, below + take % "for_l" + "text:j;key:Tab;text:10;key:Tab;text:go();lsptext"), head + "for (j = 0; j < 10; ++j) {go()} / for (j = 0; j < 10; ++j) {go()}")
    t.check("lines put in at the top: once, the carets still in place",
            got(t, "key:%s;text:// TWOLINES;key:Return;key:Return;key:Up;command:Add a caret on the line below;text:vec;key:ctrl+space;lspwait;frame;key:Return;text:<int>;lsptext" % TEXT_END),
            "#include <vector> / #include <array> / " + head + "// TWOLINES / vector<int> / vector<int>")
    t.check("a caret with other text by it: put in there, nothing taken out", got(t, "key:%s;text:al;key:Return;text:x;key:Up;key:End;command:Add a caret on the line below;key:ctrl+space;lspwait;frame;key:Return;lsptext" % TEXT_END), head + "alpha / xalpha")


def test_refactor_and_includes(t):
    # Of the actions here, only those of one sort: the refactorings (without
    # the fixes), or an #include added (none from this server).
    setup(t)
    t.check("Refactor…: the refactorings alone", got(t, "diagwait;key:Down;key:Down;command:Refactor…;lspwait;finddump"), "pick [] 3 : >Make it capitals Add a comment above Not now (it never is)")
    t.check("Add the missing #include: none here, and said so", run(t, "diagwait;key:Down;key:Down;command:Add the missing #include;lspwait")[1], "blit: No #include to add here (on a name the compiler does not know)")


def test_a_headers_context_told_to_clangd(t):
    # A header's context chosen (appclang.cpp): clangd told of the header's
    # command at once (didChangeConfiguration), and given it as it starts.
    setup(t)
    fake = os.path.join(os.path.dirname(t.binary), "blit_fakelsp")
    heard, started = t.path("heard.log"), t.path("started.log")
    t.write("heard.lua", one("clangd", fake, "--heard", heard, "--started", started))
    P = t.path("hdr")
    t.write("hdr/.root", "")
    t.write("hdr/h.h", "int from();\n")
    t.write("hdr/a.cpp", '#include "h.h"\n')
    t.write("hdr/b.cpp", '#include "h.h"\n')
    db = [{"directory": P, "file": P + "/" + f, "arguments": ["c++", "-DFROM_" + f[0].upper(), "-c", f]} for f in ("a.cpp", "b.cpp")]
    t.write("hdr/compile_commands.json", json.dumps(db))
    env = {"BLIT_INIT": t.path("heard.lua")}
    t.once("workdir:%s;frame;lspsettle;command:Choose the header's context…;settle;key:Down;key:Down;key:Return;settle;lspsettle" % P, P + "/h.h", env=env)
    said = read(heard) if os.path.exists(heard) else ""
    t.check("told at once: the header's command, from b.cpp's", ("compilationDatabaseChanges" in said, "-DFROM_B" in said, "c++-header" in said), (True, True, True))
    os.remove(started)
    t.once("workdir:%s;frame;lspsettle" % P, P + "/h.h", env=env)
    t.check("and given it as clangd starts", "-DFROM_B" in read(started), True)


def test_code_actions(t):
    # Code actions: a menu of what the server offers at the cursor.
    setup(t)
    t.check("Option+Enter lists the actions here, a fix first", got(t, "diagwait;key:Down;key:Down;key:alt+Return;lspwait;finddump"), "pick [] 4 : >Replace WARN with NOTE Make it capitals Add a comment above Not now (it never is)")
    t.check("a fix makes its edit", got(t, "diagwait;key:Down;key:Down;key:alt+Return;lspwait;key:Return;lsptext"), "int shared = 1; // ERROR / call(1,   2, 3);    / NOTE shared   / ")
    on_name = "diagwait;key:Down;key:Down;key:End;key:Left;key:Left;key:Left;key:Left"
    # (On a name, not on its line's problem: the problem's fix as well, as
    # its "(fix available)" says, then what can be done to the name.)
    t.check("on a name, beside its line's problem: its fix, then what can be done to the name", got(t, on_name + ";key:alt+Return;lspwait;finddump"), "pick [] 4 : >Replace WARN with NOTE Make it capitals Add a comment above Not now (it never is)")
    t.check("one the server fills in when chosen", got(t, on_name + ";key:alt+Return;lspwait;key:Down;key:Return;lspwait;lsptext"), "int shared = 1; // ERROR / call(1,   2, 3);    / WARN SHARED   / ")
    g, said = run(t, "diagwait;key:Down;key:Down;key:alt+Return;lspwait;key:Down;key:Down;key:Return;lspwait;lsptext")
    t.check("a command, whose edit the server asks for", g + " / " + said, "int shared = 1; // ERROR / call(1,   2, 3);    / // fake / WARN shared   /  / blit: Add a comment above")
    g, said = run(t, "diagwait;key:Down;key:Down;key:alt+Return;lspwait;key:Down;key:Down;key:Down;key:Return;lspwait;lsptext")
    t.check("one that cannot be used says why", g + " / " + said, "int shared = 1; // ERROR / call(1,   2, 3);    / WARN shared   /  / blit: Not now: it never is")
    t.check("typed in while a slow server finds them: none can be used, and each says why", got(t, "diagwait;key:Down;key:Down;key:alt+Return;key:End;text:z;lspwait;finddump", init="late"), "pick [] 4 : >Replace WARN with NOTE (the text changed meanwhile) Make it capitals (the text changed meanwhile) Add a comment above (the text changed meanwhile) Not now (it never is)")
    g, said = run(t, on_name + ";key:alt+Return;lspwait;key:Down;key:Return;key:Home;text:z;lspwait;lsptext", init="late")
    t.check("or while one is filled in: it is not made", g + " / " + said, "int shared = 1; // ERROR / call(1,   2, 3);    / zWARN shared   /  / blit: Make it capitals: the text changed meanwhile")


def test_actions_asked_while_others_are_awaited(t):
    # The actions asked for before the answer to Organize imports came: all
    # of them, not those of that kind (none).
    setup(t)
    out = run(t, "diagwait;key:Down;key:Down;command:Organize imports;key:alt+Return;lspwait;frame;finddump", init="late")
    t.check("the list, whole", out[0], "pick [] 4 : >Replace WARN with NOTE Make it capitals Add a comment above Not now (it never is)")


def test_a_fix_where_no_problem_is_reported(t):
    # A server that reports nothing, and has a fix: the line's sign once the
    # actions there were asked for.
    setup(t)
    marks = "key:alt+Return;lspwait;frame;key:Escape;frame;frame;linemarks"
    t.check("none before", got(t, "lspwait;frame;linemarks", init="unasked").split(" | signs")[1], "")
    t.check("the sign beside the line", got(t, "key:Down;" + marks, init="unasked").split(" | signs")[1], " 2")


def test_a_problem_that_ends_where_a_line_starts(t):
    # A whole line's problem, its end the next one's start: marked on its own
    # line alone, and said there alone.
    setup(t)
    fresh(t)
    P = t.path("proj")
    t.write("proj/whole.cpp", "int x;\nWHOLE line\nint y;\n")

    def marks(down):
        out = t.once("workdir:%s;frame;lspsettle;diagwait;%s;frame;linemarks" % (P, down), P + "/whole.cpp", size="1400x800", env={"BLIT_INIT": t.path("nouses.lua")})
        return out[-1].split(" | signs")[0].split(" | boxes ")

    on, after = marks("key:Down"), marks("key:Down;key:Down")
    t.check("on its line: marked and said", on[0], "marks 1:1-1=4 2:1-10=1 | notes 2:the whole line")
    t.check("on the next: neither", after[0], "marks 1:1-1=4 2:1-10=1 | notes")
    t.check("nor in a box under it", after[1:], on[1:])  # (as many boxes as with the note alone)


def test_code_actions_by_use(t):
    # The menu's order: a problem's fix first, then what is picked again and
    # again; why, under the list; and the server's own order with the setting off.
    setup(t)
    t.env["BLIT_STATE_DB"] = t.path("state/state.db")  # (kept from one run to the next)
    here = "diagwait;key:Down;key:Down;key:alt+Return;lspwait;"
    t.check("why the first is there", got(t, here + "findfoot").split(": ", 1)[-1], "its edit first \u00b7 fixes a problem here \u00b7 the language server's choice")
    for _ in range(3):
        got(t, here + "text:comment;key:Return;lspwait;lsptext")
    t.check("one picked three times goes above the others, not above the fix", got(t, here + "finddump"), "pick [] 4 : >Replace WARN with NOTE Add a comment above Make it capitals Not now (it never is)")
    t.check("and says so", got(t, here + "key:Down;findfoot").split(": ", 1)[-1], "its edit first \u00b7 used 3 times")
    t.check("what cannot be done now: last, and says so", got(t, here + "key:Up;findfoot"), "cannot be done now")
    t.write("fixed.lua", read(t.path("init.lua")) + "blit.opt.editor.likeliest_first = false\n")
    t.check("editor.likeliest_first off: the server's order", got(t, here + "finddump", init="fixed"), "pick [] 4 : >Replace WARN with NOTE Make it capitals Add a comment above Not now (it never is)")
    del t.env["BLIT_STATE_DB"]


def test_an_import_not_resolved(t):
    # A Python import the server could not resolve (pyright's
    # reportMissingImports): "Add the import's package to the project" among
    # the actions on its line, first, before the server's own.
    setup(t)
    P = fresh(t)
    t.write("proj/imp.py", "import os\nimport nosuchmod.sub\n")
    out = t.once("workdir:%s;buildsettle;frame;lspsettle;diagwait;key:Down;key:alt+Return;lspwait;finddump" % P, P + "/imp.py", size="1400x800", env={"BLIT_INIT": t.path("init.lua")})
    t.check("the package offered among the actions", [l for l in out if l.startswith("pick")][-1:], ["pick [] 4 : >Add the import's package to the project (nosuchmod) Make it capitals Add a comment above Not now (it never is)"])


def test_a_header_not_found(t):
    # A header clangd did not find, in a CMake project: "Add a library for it"
    # among the actions, first, which looks among vcpkg's ports by its folder.
    setup(t)
    P = fresh(t)
    t.write("proj/CMakeLists.txt", "project(p CXX)\n")
    t.write("proj/inc.cpp", "int a;\n#include <nosuchlib/core.h>\n")
    t.write("vcpkg/scripts/buildsystems/vcpkg.cmake", "")
    t.write("vcpkg/versions/baseline.json", '{"default": {"nosuchlib": {"baseline": "1.0"}, "zlib": {"baseline": "1.3.1"}}}\n')
    t.write("vcpkg/ports/nosuchlib/vcpkg.json", '{"name": "nosuchlib", "description": "Found"}\n')
    t.write("vcpkg/ports/zlib/vcpkg.json", '{"name": "zlib", "description": "Compression"}\n')
    out = t.once("workdir:%s;buildsettle;frame;lspsettle;diagwait;key:Down;key:alt+Return;lspwait;finddump;key:Return;settle;frame;finddump" % P, P + "/inc.cpp", size="1400x800", env={"BLIT_INIT": t.path("init.lua"), "VCPKG_ROOT": t.path("vcpkg")})
    picks = [l for l in out if l.startswith("pick")]
    t.check("the library offered among the actions", picks[:1], ["pick [] 3 : >Add a library for nosuchlib/core.h to the project… Add a comment above Not now (it never is)"])
    t.check("and looked for", picks[1:], ["pick [nosuchlib] 1 : >nosuchlib  1.0  \u2014 Found"])


LONG = "int y = 0; call(alpha, beta, gamma); then some more words to make this line long enough that it wraps a couple of times in a narrow view; call(1, 2, 3);"
DRAWN = "int y = 0; call(first: alpha, second: beta, third: gamma); then some more words to make this line long enough that it wraps a couple of times in a narrow view; call(first: 1, second: 2, third: 3);"


def wrapped(t, script, want="2"):
    """With soft wrap: a long line with hints, wrapped in a narrow window:
    that line's rows as drawn (the padding before each left out) joined by
    a space, "too wide" after them if any row holds more than the wrap's
    width, and then the wrap's rows (line@column)."""
    P = fresh(t)
    t.write("proj/wrap.cpp", "int x;\n%s\nauto width = p_size;\n" % LONG)
    out = [l for l in t.once("workdir:%s;frame;lspsettle;frame;lspwait;frame;command:Soft wrap (on or off);frame;%s;wrapdump;rowsdump:16" % (P, script), P + "/wrap.cpp", size="700x800", env={"BLIT_INIT": t.path("hints.lua")}) if not l.startswith("blit: ")][-2:]
    width, at, lines, rows, over = 0, "", [], [], False
    for l in out:
        if l.startswith("width "):
            width = int(re.match(r"[0-9]*", l.split()[1]).group(0) or 0)  # (awk's $2 + 0: "37," is 37)
            at = l[l.index("rows: ") + 6:]
            lines = [w.split("@")[0] for w in at.split()]
        if l.startswith("rows "):
            r = l.split(" |")
            for j in range(1, len(r)):
                if j - 1 < len(lines) and lines[j - 1] == want:
                    s = r[j].lstrip(" ")
                    rows.append(s)
                    over |= len(s) > width
    return " ".join(rows) + (" too wide" if over else ""), at


def test_hints_and_colours(t):
    # Inlay hints between the characters (off unless asked for), and the
    # servers' colours over tree-sitter's.
    setup(t)
    P = t.path("proj")
    h = P + "/h.cpp"
    t.check("inlay hints where the server puts them, and its colours", got(t, "frame;lspwait;frame;lspextras", h, init="hints"), "hints: 2:6[first: ] 2:9[second: ] 2:12[third: ] 3:11[: int] | colours: call=function p_size=variable.parameter Widget=type MAX_SIZE=function.macro")
    t.check("scrolled sideways into a hint: what is right of the edge of it, the text after it", got(t, "frame;lspwait;frame;key:Down;key:Down;col:7;rowsdump:3", h, init="hints"), "rows | |irst: 1, second: 2, third: 3); |idth = p_size;")
    t.check("and past it: the text moves on a column at a time, the hint's room kept", got(t, "frame;lspwait;frame;key:Down;key:Down;col:12;rowsdump:3", h, init="hints"), "rows | | 1, second: 2, third: 3); |= p_size;")
    t.check("none on the cursor's line", got(t, "key:Down;frame;lspwait;frame;lspextras", h, init="hints"), "hints: 3:11[: int] | colours: call=function p_size=variable.parameter Widget=type MAX_SIZE=function.macro")
    t.check("kept in step with an edit until asked again", got(t, "frame;lspwait;frame;key:Down;key:Down;key:End;text: + 1;frame;lspextras", h, init="hints"), "hints: 2:6[first: ] 2:9[second: ] 2:12[third: ] | colours: call=function p_size=variable.parameter Widget=type MAX_SIZE=function.macro")
    t.check("asked again, and answered with an error: the hints there stay", got(t, "frame;lspwait;frame;key:Down;key:Down;key:End;text: + 1;frame;lspwait;frame;lspextras", h, init="hintsonce"), "hints: 2:6[first: ] 2:9[second: ] 2:12[third: ] | colours: call=function p_size=variable.parameter Widget=type MAX_SIZE=function.macro")
    t.check("and asked again once the text stands still", got(t, "frame;lspwait;frame;key:Up;text:auto p_size = 1;key:Return;frame;lspwait;frame;lspextras", h, init="hints"), "hints: 1:12[: int] 3:6[first: ] 3:9[second: ] 3:12[third: ] 4:11[: int] | colours: p_size=variable.parameter call=function p_size=variable.parameter Widget=type MAX_SIZE=function.macro")


def test_hints_with_soft_wrap(t):
    # With soft wrap: each hint on the row its column is on, and the rows make
    # room for them, so that no text is lost.
    setup(t)
    g, rows = wrapped(t, "frame")
    t.check("soft wrap: each hint on its row, the rows making room (no text lost)", g, DRAWN)
    t.check("soft wrap with hints: the line wraps", "wraps" if "2@0 2@" in rows else "the line does not wrap: " + rows, "wraps")
    g, at = wrapped(t, "key:Down;frame")
    t.check("the cursor's line: no hints drawn, its rows as they were", g + " / " + at, LONG + " / " + rows)
    g, at = wrapped(t, "key:End;key:Return;text:int z;frame", "3")
    below = []
    for i, w in enumerate(rows.split()):
        l, c = w.split("@")
        below.append("%d@%s" % (int(l) + (int(l) >= 2), c) + (" 2@0" if i == 0 else ""))
    t.check("a line put in above: the hints move with their text, before they are asked for again", g + " / " + at, DRAWN + " / " + " ".join(below))
    # Hints come for the lines near the view only, so they give rows to some
    # lines and take them from others above it: the view stays on its line.
    # Many hinted lines, wrapped: the hints at the top come, the view goes far
    # down, and the row at its top (line@column) is the same before and after
    # the hints there come (and those at the top go).
    t.write("hintsnow.lua", read(t.path("hints.lua")) + "blit.opt.look.animations = false\n")
    P = fresh(t)
    t.write("proj/many.cpp", "int r = call(alpha, beta, gamma); and some words after it to wrap\n" * 400)
    # (The file opened by the script, as a shell suite's run of --script had
    # it opened at once: wrapped before its server is up, so that no hints
    # have come for it before.)
    out = t.once("workdir:%s;open:%s/many.cpp;frame;command:Soft wrap (on or off);frame;lspsettle;frame;lspwait;frame;line:1000;frame;wrapdump;lspsettle;frame;lspwait;frame;wrapdump" % (P, P), size="400x400", env={"BLIT_INIT": t.path("hintsnow.lua")})
    g = "".join(re.sub(r".*rows: ([0-9]*@[0-9]*).*", r"\1", l, count=1) + " " for l in out if l.startswith("width "))
    t.check("soft wrap: the hints near the view come after a scroll, and the view stays where it was", "kept" if g == "199@0 199@0 " else g, "kept")
    # The same where the row at the top is part of the way through its line
    # (the hints of the lines on show unwrapped come first, so the view goes
    # down to the middle of one): the hints for that line give it rows, and
    # the row at the top is still the same, not the one as far through its
    # rows. (It was: 197@26 then 197@20.)
    out = t.once("workdir:%s;frame;lspsettle;frame;lspwait;command:Soft wrap (on or off);frame;lspwait;frame;line:1000;frame;wrapdump;lspwait;frame;wrapdump" % P, P + "/many.cpp", size="400x400", env={"BLIT_INIT": t.path("hintsnow.lua")})
    tops = [re.sub(r".*rows: ([0-9]*@[0-9]*).*", r"\1", l, count=1) for l in out if l.startswith("width ")]
    g = " ".join(tops)
    if len(tops) == 2 and tops[0] == tops[1]:
        g = "kept" + ("" if tops[0].endswith("@0") else ", part of the way through its line")
    t.check("soft wrap: hints for the line at the top, from part of the way through it: the same row stays at the top", g, "kept, part of the way through its line")


def test_colours(t):
    setup(t)
    P = t.path("proj")
    h = P + "/h.cpp"
    t.check("no hints unless lsp.inlay_hints is on", got(t, "frame;lspwait;frame;lspextras", h), "hints: | colours: call=function p_size=variable.parameter Widget=type MAX_SIZE=function.macro")
    t.check("a theme's own colour for a kind of token", got(t, "frame;lspwait;frame;lspextras", h, init="themed"), "hints: | colours: call=function p_size=lsp.parameter Widget=type MAX_SIZE=function.macro")
    t.check("no colours of the server's with lsp.semantic_colors off", got(t, "frame;lspwait;frame;lspextras", h, init="plain"), "hints: | colours:")
    # The lines the preprocessor leaves out (clangd's comment tokens) are drawn
    # as comments, but for a HIP device branch's: clangd sees the host's side.
    t.check("lines left out drawn as comments, a HIP device branch's not", got(t, "frame;lspwait;frame;lspextras", P + "/k.hip"), "hints: | colours: int off = 1;=comment #elif 0=comment int neither;=comment __HIP_DEVICE_COMPILE__=function.macro __CUDA_ARCH__=function.macro FOO=function.macro __HIP_DEVICE_COMPILE__=function.macro")
    # clangd's run of lines left out goes on through an #elif or #else that
    # follows a branch not taken: each branch in the run is judged by its own
    # chain, so a device #elif after a skipped #if keeps its colours (but a
    # device conditional nested in a run is left out on either side).
    t.check("a HIP device #elif in the run of a branch not taken", got(t, "frame;lspwait;frame;lspextras", P + "/n.hip"), "hints: | colours: __HIP_PLATFORM_NVIDIA__=function.macro int nv_side;=comment NOPE=function.macro #ifdef __CUDA_ARCH__=comment int deep;=comment #else=comment int deeper;=comment #endif=comment")
    # A server that sends real comments as comment tokens: none of them is
    # under a directive, so none is walked back from to find one (which took
    # 16 s for this file's 10000 comments). (clock and within: the time is
    # what is tested.)
    t.write("many/.root", "")
    t.write("many/comments.cpp", "int a;\n// c\n" * 10000)
    t.check("comment tokens for 10000 comments: taken in at once", got(t, "clock;frame;lspwait;frame;within:3000", t.path("many/comments.cpp"), init="comments"), "within 3000 ms")
    # The servers' colours are the theme's of the appearance the window has,
    # whichever the system is in (a test build's BLIT_APPEARANCE pins it).
    t.env["BLIT_APPEARANCE"] = "light"
    t.check("the servers' colours in a light appearance: the light theme's", got(t, "frame;lspwait;frame;lspextras:colours", h), "hints: | colours: call=function#325cc0 p_size=variable.parameter#1a1a1c Widget=type#a87b00 MAX_SIZE=function.macro#325cc0")
    t.env["BLIT_APPEARANCE"] = "dark"
    t.check("the servers' colours in a dark appearance: the dark theme's", got(t, "frame;lspwait;frame;lspextras:colours", h), "hints: | colours: call=function#61afef p_size=variable.parameter#dbdedb Widget=type#e5c07b MAX_SIZE=function.macro#61afef")


def test_docs_tab(t):
    # The Docs tab: a second K on the place the hover is open for shows what
    # it says there, as Markdown made easier to read (emphasis's marks gone,
    # code as it is); gO its headings; man pages (the stand-ins' mandoc
    # Markdown, man's text) in it too, Ctrl-O and Ctrl-I between its pages,
    # K on name(3) the page named.
    setup(t)
    P = fresh(t)
    t.write("proj/k.cpp", "int width;\n")
    t.write("bin/man", '#!/bin/sh\n# (man -w: the page\'s file; else its text)\nif [ "$1" = -w ]; then shift; [ $# -gt 1 ] && shift; case "$1" in printf) echo "%s/pages/printf.3" ;; ls) echo "%s/pages/ls.1" ;; *) exit 1 ;; esac; exit 0; fi\nprintf \'LS(1)  General  LS(1)\\n\\nNAME\\n       ls - list\\n\\nOPTIONS\\n       -a, --all\\n              do not ignore entries starting\\n              with *.\\n\\nSEE ALSO\\n       printf(3)\\n\\nGNU coreutils 9.5     2024-03-01     LS(1)\\n\'\n' % (t.dir, t.dir), 0o755)
    t.write("bin/mandoc", '#!/bin/sh\ncat >/dev/null\nprintf \'PRINTF(3) - Library Functions Manual\\n\\n# NAME\\n\\n**printf** -\\nformatted\\n*output*\\n\\n\\\\[**-&#45;color**\\\\[**=**&zwnj;*when*]]&nbsp;&#x2014;\\n\\n# SEE ALSO\\n\\n**ls**(1)\\n\'\n', 0o755)
    t.write("pages/printf.3", "")
    t.write("pages/ls.1", "")
    env = {"PATH": t.path("bin") + ":/usr/bin:/bin"}

    def docs(script, init="vim", **kw):
        return [l for l in t.once("workdir:%s;buildsettle;frame;lspsettle;%s" % (P, script), P + "/k.cpp", size="1400x800", env=dict(env, BLIT_INIT=t.path(init + ".lua")), **kw) if not l.startswith("blit: ")]

    got = docs("vim:w;vim:K;lspwait;frame;vim:K;frame;tabsdump;vim:ggVG;frame;seldump")
    t.check("a second K: the hover in the Docs tab", got[-2] if len(got) > 1 else "", "Docs: width")
    t.check("its Markdown made easier to read: code as it is, emphasis's marks gone", got[-1] if got else "", "[```cpp / int width / ``` / --- / About width: see [the docs](http://example.com).]")
    got = docs("command:Open a man page\u2026;text:printf(3);key:Return;settle;frame;tabsdump;vim:ggVG;frame;seldump")
    t.check("a man page: mandoc's Markdown, a paragraph's lines joined, its entities the characters they are", got[-1] if got else "", "[PRINTF(3) - Library Functions Manual /  / # NAME /  / printf - formatted output /  / [--color[=when]] \u2014 /  / # SEE ALSO /  / ls(1)]")
    t.check("its tab", got[-2] if len(got) > 1 else "", "Docs: printf(3)")
    got = docs("command:Open a man page\u2026;text:printf(3);key:Return;settle;frame;vim:G;vim:K;settle;frame;tabsdump;key:ctrl+o;frame;tabsdump;key:ctrl+i;frame;tabsdump;key:ctrl+i;frame;tabsdump")
    t.check("K on ls(1) there: that page; Ctrl-O back, Ctrl-I forward (at the last, stays)", got[-4:], ["Docs: ls(1)", "Docs: printf(3)", "Docs: ls(1)", "Docs: ls(1)"])
    got = docs("command:Open a man page\u2026;text:printf(3);key:Return;settle;frame;vim:gO;frame;finddump")
    t.check("gO: its headings", got[-1] if got else "", "pick [] 2 : >NAME SEE ALSO")
    env["PATH"] = t.path("bin") + ":/usr/bin:/bin"
    # (from the machine the file in front is on: the stand-ins there too, through tests/fake-ssh.sh)
    t.write("home/.keep", "")
    got = [l for l in t.once("frame;remotewait;frame;command:Open a man page\u2026;text:printf(3);key:Return;settle;frame;tabsdump", "ssh://box" + P + "/k.cpp", size="1400x800",
                             env=dict(env, BLIT_INIT=t.path("vim.lua"), BLIT_SSH=os.path.join(t.here, "fake-ssh.sh"), BLIT_FAKE_HOME=t.path("home")))]
    t.check("a file on another machine: the page there", got[-1] if got else "", "Docs: printf(3)")
    t.write("bin/mandoc", "#!/bin/sh\ncat >/dev/null\n", 0o755)  # (a mandoc that makes nothing of it: man's text then)
    got = docs("command:Open a man page\u2026;text:ls;key:Return;settle;frame;vim:ggVG;frame;seldump")
    t.check("no mandoc: man's text in mandoc's form: its title, its sections headings, paragraphs under them (an option and what it does apart)", got[-1] if got else "", "[LS(1) - General /  / # NAME /  / ls - list /  / # OPTIONS /  / -a, --all /  / do not ignore entries starting with *. /  / # SEE ALSO /  / printf(3) /  / GNU coreutils 9.5 \u00b7 2024-03-01]")


def test_markdown_headings_and_matlab_help(t):
    # gO in Markdown: the headings the preview shows: underlined ones, none
    # of a fenced block (a ``` in a ~~~ one ends nothing), Enter at its
    # line. A MATLAB function's help: its comment's lines are its text,
    # though none is set in.
    setup(t)
    P = fresh(t)
    env = {"BLIT_INIT": t.path("vim2.lua"), "PATH": "/usr/bin:/bin"}
    t.write("vim2.lua", BASE + "blit.opt.editor.modal = true\nblit.opt.lsp.enabled = false\n")
    md = t.write("proj/a.md", "Title\n=====\n\n~~~\n```\n# not one\n~~~\n\n## Part ##\n\ntext\n\nUnder\n-----\n\n```sh\n# nor this\n```\n")
    out = t.once("workdir:%s;frame;vim:gO;frame;finddump;text:Part;frame;key:Return;frame;vim:yy;vim:p;vim:j;vim:gg;vim:V;vim:8j;vim:j;frame;seldump" % P, md, env=env)
    t.check("gO: the headings the preview shows", [l for l in out if l.startswith("pick")][:1], ["pick [] 3 : >Title   Part   Under"])
    t.check("the one chosen: at its line", "## Part ## / ## Part ##" in out[-1], True)
    t.write("proj/avg.m", "function y = avg(x)\n% AVG  The mean.\n% Returns the mean of x.\n% NaN where x is empty.\n%\n%   y = avg([1 2 3])\ny = sum(x) / numel(x);\nend\n")
    m = t.write("proj/use.m", "avg(1)\n")
    out = t.once("workdir:%s;frame;vim:K;settle;frame;tabsdump;vim:ggVG;frame;seldump" % P, m, env=env)
    t.check("a MATLAB function's help", out[-2:], ["Docs: avg", "[AVG - The mean. /  / Returns the mean of x. NaN where x is empty. /  / y = avg([1 2 3])]"])


def test_k_and_the_documentation(t):
    # K with no server to ask: the word's documentation by the file's
    # language: C's in the man pages' sections 3 and 2, a shell script's in
    # 1 and 8 (the page's title from the file found), Python's from pydoc.
    # "Search the documentation": the man pages there, one chosen opened.
    setup(t)
    P = fresh(t)
    t.write("bin/man", '#!/bin/sh\nif [ "$1" = -w ]; then shift; [ $# -gt 1 ] && shift; case "$1" in printf) echo "%s/mp/man3/printf.3" ;; ls) echo "%s/mp/man1/ls.1.gz" ;; *) exit 1 ;; esac; exit 0; fi\nprintf \'LS(1)  General  LS(1)\\n\\nNAME\\n       ls - list\\n\'\n' % (t.dir, t.dir), 0o755)
    t.write("bin/mandoc", "#!/bin/sh\ncat >/dev/null\n", 0o755)
    t.write("bin/manpath", "#!/bin/sh\necho %s/mp\n" % t.dir, 0o755)
    t.write("mp/man3/printf.3", "")
    t.write("mp/man1/ls.1.gz", "")
    t.write("mp/man1/printf.1", "")
    t.write("proj/a.c", 'int main(void) { printf("x"); }\n')
    t.write("proj/s.sh", "ls -l\n")
    t.write("proj/p.py", "import json\njson.dumps({})\n")
    # (The project's own documents, the files other tests here write among them: tests/drive/alldocs.py.)
    t.write("nolsp.lua", BASE + 'blit.opt.editor.modal = true\nblit.opt.lsp.enabled = false\nblit.opt.docs.search_without = { "project" }\n')
    env = {"PATH": t.path("bin") + ":/usr/bin:/bin", "BLIT_INIT": t.path("nolsp.lua")}

    def k(file, script):
        out = [l for l in t.once("workdir:%s;frame;%s;settle;frame;tabsdump" % (P, script), P + "/" + file, size="1400x800", env=env) if not l.startswith("blit: ")]
        return out[-1] if out else ""
    t.check("C: section 3's page", k("a.c", "vim:fp;vim:K"), "Docs: printf(3)")
    t.check("a shell script: section 1's", k("s.sh", "vim:K"), "Docs: ls(1)")
    t.check("Python: pydoc's, of the dotted name", k("p.py", "vim:2G;vim:K"), "Docs: json.dumps")
    out = [no_footer(l) for l in t.once("workdir:%s;frame;command:Search the documentation…;settle;frame;finddump;key:Return;settle;frame;tabsdump" % P, P + "/s.sh", size="1400x800", env=env) if not l.startswith("blit: ")]
    t.check("Search the documentation: each page there, one chosen opened", out[-2:], ["pick [] 3 : >ls(1) printf(1) printf(3)", "Docs: ls(1)"])
    t.write("mp/man1/4ccconv.1", "")
    out = [no_footer(l) for l in t.once("workdir:%s;frame;command:Search the documentation…;settle;frame;finddump" % P, P + "/a.c", size="1400x800", env=env) if l.startswith("pick")]
    t.check("from C: section 3 first, a name that is no word's last", out[-1:], ["pick [] 4 : >printf(3) ls(1) printf(1) 4ccconv(1)"])
    # The list is open at once, saying the pages are being read: keys typed
    # before they come are the search's, not Vim's in the file behind it.
    t.write("bin/manpath", "#!/bin/sh\nsleep 1\necho %s/mp\n" % t.dir, 0o755)
    out = [no_footer(l) for l in t.once("workdir:%s;frame;command:Search the documentation…;text:ls;frame;finddump;settle;frame;finddump;key:Return;settle;frame;tabsdump" % P, P + "/a.c", size="1400x800", env=env) if not l.startswith("blit: ")]
    t.check("typed while the pages are read: the search's", out[-3:], ["pick [ls] 0 :", "pick [ls] 1 : >ls(1)", "Docs: ls(1)"])


def no_footer(line):
    """The documentation's box without its footer (what each source has: tests/drive/alldocs.py)."""
    return re.sub(r" \((Alt|Option)\+.*?\) (?=\d+ :)", " ", line)


def test_the_html_reader(t):
    # A documentation page's HTML in the Docs tab, read with lexbor: its main
    # part (Sphinx's div.body; its sidebar, navigation, footer, scripts and
    # ¶ links left out), headings, code blocks with their language,
    # definitions, lists, a table, links made whole from its address; Enter
    # on a link: that page; a site that is not a documentation host's: not
    # fetched.
    setup(t)
    P = fresh(t)
    page = os.path.join(t.here, "docs", "sphinx.html")
    t.write("nolsp.lua", BASE + "blit.opt.editor.modal = true\nblit.opt.lsp.enabled = false\n")
    env = {"BLIT_INIT": t.path("nolsp.lua")}
    out = [l for l in t.once("workdir:%s;frame;command:Open documentation at an address…;text:file://%s;key:Return;settle;frame;tabsdump;vim:ggVG;frame;seldump" % (P, page), P + "/a.cpp", size="1400x900", env=env) if not l.startswith("blit: ")]
    t.check("its title", out[-2] if len(out) > 1 else "", "Docs: json — JSON encoder and decoder — Python 3.15 documentation")
    d = os.path.dirname(page)
    t.check("its main part as Markdown", out[-1] if out else "",
            "[# `json` — JSON encoder and decoder /  / Source code: [Lib/json/__init__.py](https://github.com/python/cpython/tree/3.15/Lib/json/__init__.py) /  / JSON is a lightweight data interchange format, a subset of JavaScript. /  / ```python3 / import json / json.dumps([1, 2]) / ``` /  / dumps(obj, *, indent=None) /  / Serialize obj to a JSON formatted [str](file://%s/sphinx.html#json-to-py-table). /  / - one item / - another, with `code` /  / | JSON | Python | / | --- | --- | / | object | dict | / | array \\| list | list | /  / See also [the other page](file://%s/other.html#part).]" % (d, d))
    out = [l for l in t.once("workdir:%s;frame;command:Open documentation at an address…;text:file://%s;key:Return;settle;frame;vim:/other page;key:Return;vim:n;key:Return;settle;frame;tabsdump;vim:ggVG;frame;seldump" % (P, page), P + "/a.cpp", size="1400x900", env=env) if not l.startswith("blit: ")]
    t.check("Enter on a link: its page (from the first's address)", out[-2:], ["Docs: The other page", "[## A part /  / Reached from the first.]"])
    out = t.once("workdir:%s;frame;command:Open documentation at an address…;text:https://example.com/x;key:Return;settle;frame" % P, P + "/a.cpp", size="1400x900", env=env)
    t.check("another site's: not fetched", [l for l in out if "example.com" in l][-1:], ["blit: example.com is not a documentation host (docs.hosts in Settings)"])
    # A link followed (gx, as from the Markdown preview or a PDF) to a
    # documentation host (here one served on this machine, docs.hosts naming
    # it): fetched into the Docs tab, and kept; another, or with Shift, the
    # browser's.
    import http.server
    import threading
    handler = lambda *a, **k: http.server.SimpleHTTPRequestHandler(*a, directory=os.path.join(t.here, "docs"), **k)
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), handler)
    server.RequestHandlerClass.log_message = lambda *a: None
    threading.Thread(target=server.serve_forever, daemon=True).start()
    try:
        port = server.server_address[1]
        t.write("hosts.lua", BASE + 'blit.opt.editor.modal = true\nblit.opt.lsp.enabled = false\nblit.opt.docs.hosts = { "127.0.0.1" }\n')
        t.write("proj/links.txt", "see http://127.0.0.1:%d/sphinx.html and https://example.com/x\n" % port)
        out = [l for l in t.once("workdir:%s;frame;vim:fh;vim:gx;settle;frame;tabsdump" % P, P + "/links.txt", size="1400x900", env={"BLIT_INIT": t.path("hosts.lua")}) if not l.startswith("blit: ")]
        t.check("gx on a documentation host's page: fetched into the Docs tab", out[-1] if out else "", "Docs: json — JSON encoder and decoder — Python 3.15 documentation")
        out = t.once("workdir:%s;frame;vim:$;vim:gx;settle;frame" % P, P + "/links.txt", size="1400x900", env={"BLIT_INIT": t.path("hosts.lua")})
        t.check("another site's: the browser's", [l for l in out if l.startswith("blit: opens")][-1:], ["blit: opens https://example.com/x"])
        # K on a Python name whose package's Sphinx documentation has an
        # inventory (docs.sphinx naming one, here): fetched, the name looked
        # up in it, its page in the Docs tab.
        import zlib
        os.makedirs(t.path("site"), exist_ok=True)
        body = "mypkg.thing py:function 1 api.html#$ -\nmypkg py:module 0 index.html#module-$ -\nA label std:label -1 x.html#a A label\n"
        with open(t.path("site/objects.inv"), "wb") as f:
            f.write(b"# Sphinx inventory version 2\n# Project: mypkg\n# Version: 1\n# The remainder of this file is compressed using zlib.\n" + zlib.compress(body.encode()))
        t.write("site/api.html", '<html><head><title>mypkg API</title></head><body><div class="body" role="main"><dl><dt id="mypkg.thing">mypkg.thing()</dt><dd><p>Does the thing.</p></dd></dl></div></body></html>')
        asked = []

        class Site(http.server.SimpleHTTPRequestHandler):
            def do_GET(self):
                asked.append(self.path)
                super().do_GET()

            def log_message(self, *a):
                pass

        site = http.server.ThreadingHTTPServer(("127.0.0.1", 0), lambda *a, **k: Site(*a, directory=t.path("site"), **k))
        threading.Thread(target=site.serve_forever, daemon=True).start()
        try:
            t.write("sphinx.lua", BASE + 'blit.opt.editor.modal = true\nblit.opt.lsp.enabled = false\nblit.opt.docs.sphinx = { "mypkg=http://127.0.0.1:%d/" }\n' % site.server_address[1])
            t.write("proj/use.py", "import mypkg\nmypkg.thing()\n")
            out = [l for l in t.once("workdir:%s;frame;vim:2G;vim:K;settle;frame;tabsdump;vim:ggVG;frame;seldump" % P, P + "/use.py", size="1400x900", env={"BLIT_INIT": t.path("sphinx.lua")}) if not l.startswith("blit: ")]
            t.check("K on a name its package's inventory has: its page", out[-2:], ["Docs: mypkg API", "[mypkg.thing() /  / Does the thing.]"])
            # The inventory kept is not one (a login page's, from before): fetched
            # again. One the site sends instead of it is not kept; what curl
            # said of one it could not have is said.
            env = {"BLIT_INIT": t.path("sphinx.lua")}
            kept = [os.path.join(at, f) for at, _, files in os.walk(t.dir) for f in files if f.endswith(".inv") and "site" not in at]
            t.check("(the inventory kept)", len(kept), 1)
            t.write(kept[0], "<html>Sign in</html>")
            script = "workdir:%s;frame;vim:2G;vim:K;settle;frame;settle;frame;tabsdump" % P
            out = [l for l in t.once(script, P + "/use.py", size="1400x900", env=env) if not l.startswith("blit: ")]
            t.check("a page kept in an inventory's place: fetched again", out[-1:], ["Docs: mypkg API"])
            os.remove(kept[0])
            real = open(t.path("site/objects.inv"), "rb").read()
            t.write("site/objects.inv", "<html>Sign in</html>")
            out = t.once(script, P + "/use.py", size="1400x900", env=env)
            t.check("another page sent in its place: said, not kept", [any("objects.inv: what it sent is not an inventory" in l for l in out), os.path.exists(kept[0])], [True, False])
            os.remove(t.path("site/objects.inv"))
            out = t.once(script, P + "/use.py", size="1400x900", env=env)
            t.check("none there: curl's reason", any("Cannot fetch " in l and "objects.inv: curl: (22)" in l and "404" in l for l in out), True)
            # K twice while it is being fetched: one fetch, and the name asked last.
            with open(t.path("site/objects.inv"), "wb") as f:
                f.write(real)
            del asked[:]
            out = [l for l in t.once("workdir:%s;frame;vim:2G;vim:K;vim:K;vim:K;settle;frame;settle;frame;tabsdump" % P, P + "/use.py", size="1400x900", env=env) if not l.startswith("blit: ")]
            t.check("asked again while it comes: fetched once", [sum("objects.inv" in p for p in asked), out[-1:]], [1, ["Docs: mypkg API"]])
            t.write("hosts2.lua", BASE + 'blit.opt.editor.modal = true\nblit.opt.lsp.enabled = false\nblit.opt.docs.hosts = { "127.0.0.1" }\n')
            out = t.once("workdir:%s;frame;command:Open documentation at an address\u2026;text:http://127.0.0.1:%d/gone.html;key:Return;settle;frame" % (P, site.server_address[1]), P + "/use.py", size="1400x900", env={"BLIT_INIT": t.path("hosts2.lua")})
            t.check("a page that is not there: curl's reason", any("gone.html: curl: (22)" in l and "404" in l for l in out), True)
        finally:
            site.shutdown()
    finally:
        server.shutdown()


def test_sphinx_names_of_c(t):
    # K on a C or C++ name: its page in the Sphinx documentation docs.sphinx
    # names, each looked in in turn (fetched once), before the man pages; a
    # site that does not answer is not asked again for the next name.
    import http.server
    import threading
    import zlib

    setup(t)
    P = fresh(t)
    for site, body in (("py", "mypkg.thing py:function 1 api.html#$ -\n"), ("uv", "uv_run c:function 1 loop.html#c.$ -\nfmt::print cpp:function 1 fmt.html#print -\nuv_run.mode c:functionParam 1 loop.html#c.uv_run -\n")):
        os.makedirs(t.path("site/" + site), exist_ok=True)
        with open(t.path("site/%s/objects.inv" % site), "wb") as f:
            f.write(b"# Sphinx inventory version 2\n# Project: x\n# Version: 1\n# The remainder of this file is compressed using zlib.\n" + zlib.compress(body.encode()))
    t.write("site/uv/loop.html", '<html><head><title>Event loop</title></head><body><div role="main"><p>Runs it.</p></div></body></html>')
    t.write("site/uv/fmt.html", '<html><head><title>Formatting</title></head><body><div role="main"><p>Prints.</p></div></body></html>')
    asked = []

    class Site(http.server.SimpleHTTPRequestHandler):
        def do_GET(self):
            asked.append(self.path)
            super().do_GET()

        def log_message(self, *a):
            pass

    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), lambda *a, **k: Site(*a, directory=t.path("site"), **k))
    threading.Thread(target=server.serve_forever, daemon=True).start()
    try:
        base = "http://127.0.0.1:%d/" % server.server_address[1]
        t.write("c.lua", BASE + 'blit.opt.editor.modal = true\nblit.opt.lsp.enabled = false\nblit.opt.docs.sphinx = { "gone=%sgone/", "mypkg=%spy/", "libuv=%suv/" }\n' % (base, base, base))
        t.write("bin/man", "#!/bin/sh\nprintf 'NOPE(3)\\n\\nits man page\\n'\n", 0o755)
        env = {"BLIT_INIT": t.path("c.lua"), "PATH": t.path("bin") + ":/usr/bin:/bin"}
        t.write("proj/u.c", "uv_run(loop);\nnope();\n")
        t.write("proj/u.cpp", "fmt::print(x);\n")
        k = "vim:K;settle;frame;settle;frame;settle;frame;settle;frame;tabsdump;"
        out = t.once("workdir:%s;frame;%scommand:Go to the split on the left;vim:2G;%s" % (P, k, k), P + "/u.c", size="1400x900", env=env)
        t.check("a C name: its page there; one no site has: its man page", [l for l in out if l.startswith("Docs: ")], ["Docs: Event loop", "Docs: nope"])
        t.check("each inventory fetched once, the missing one asked for once", sorted(p for p in asked if p.endswith(".inv")), ["/gone/objects.inv", "/py/objects.inv", "/uv/objects.inv"])
        t.check("the one that is not there: said", any("Cannot fetch %sgone/objects.inv" % base in l for l in out), True)
        out = t.once("workdir:%s;frame;%s" % (P, k), P + "/u.cpp", size="1400x900", env=env)
        t.check("a C++ name, scope and all", [l for l in out if l.startswith("Docs: ")], ["Docs: Formatting"])
    finally:
        server.shutdown()


def test_devdocs(t):
    # A DevDocs set, downloaded on request ("Download a DevDocs set…", from
    # a stand-in served here: docs.devdocs names it): then, with no network,
    # K in C++ finds a name in it, its page read from the set, a link in it
    # followed in the set, its entries in "Search the documentation".
    import http.server
    import threading
    setup(t)
    P = fresh(t)
    t.write("dd/docs.json", json.dumps([{"name": "Up", "slug": "../up", "db_size": 1}, {"name": "Dots", "slug": "..", "db_size": 1}, {"name": "C++", "slug": "cpp", "version": "", "db_size": 2000000}]))
    t.write("dd/cpp/index.json", json.dumps({"entries": [{"name": "std::vector", "path": "container/vector", "type": "Containers"}, {"name": "printf", "path": "io/c/fprintf", "type": "IO"}]}))
    t.write("dd/cpp/db.json", json.dumps({"container/vector": '<h1>std::vector</h1><p>A sequence. See <a href="../io/c/fprintf">printf</a>.</p>', "io/c/fprintf": "<h1>printf</h1><p>Prints.</p>"}))
    class Quiet(http.server.SimpleHTTPRequestHandler):
        def log_message(self, *a):
            pass
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), lambda *a, **k: Quiet(*a, directory=t.path("dd"), **k))
    threading.Thread(target=server.serve_forever, daemon=True).start()
    try:
        t.write("dd.lua", BASE + 'blit.opt.editor.modal = true\nblit.opt.lsp.enabled = false\nblit.opt.docs.devdocs = "http://127.0.0.1:%d"\n' % server.server_address[1])
        env = {"BLIT_INIT": t.path("dd.lua"), "PATH": "/usr/bin:/bin"}
        t.write("proj/v.cpp", "std::vector<int> v;\n")
        out = t.once("workdir:%s;frame;command:Download a DevDocs set…;settle;frame;finddump;key:Return;settle;frame" % P, P + "/v.cpp", size="1400x900", env=env)
        t.check("its sets listed, the one chosen downloaded", [l for l in out if l.startswith("pick ") or "downloaded:" in l][-2:], ["pick [] 1 : >C++  · 1.9 MB", "blit: DevDocs' C++ downloaded: 2 entries"])
    finally:
        server.shutdown()
    out = [l for l in t.once("workdir:%s;frame;vim:ff;vim:K;settle;frame;tabsdump;vim:ggVG;frame;seldump;key:Escape;vim:/printf;key:Return;key:Return;settle;frame;tabsdump" % P, P + "/v.cpp", size="1400x900", env=env) if not l.startswith("blit: ")]
    t.check("then, offline: K on std::vector, its page from the set; a link in it followed there", out[-3:], ["Docs: std::vector", "[# std::vector /  / A sequence. See [printf](devdocs://cpp/io/c/fprintf).]", "Docs: printf"])
    out = [no_footer(l) for l in t.once("workdir:%s;frame;command:Search the documentation…;settle;frame;text:vector;findwait;settle;frame;finddump" % P, P + "/v.cpp", size="1400x900", env=dict(env, PATH="/nonexistent")) if l.startswith("pick")]
    t.check("its entries searched with the man pages", out[-1:], ["pick [vector] 1 : >std::vector  · Containers"])


def test_a_tall_hover(t):
    # The hover is no taller than the room on the roomier side of its line: in
    # a short window the test server's thirty rows about "tall" are cut short
    # ("…"), and all of the box is on the window.
    setup(t)
    P = fresh(t)
    t.write("proj/tall.cpp", "".join(("int tall;" if i == 12 else "int tall_%d;" % i) + "\n" for i in range(1, 41)))
    out = t.once("workdir:%s;frame;lspsettle;%skey:Home;%s;key:cmd+I;lspwait;frame;hoverdump" % (P, "key:Down;" * 11, right(5)), P + "/tall.cpp", size="1200x500")
    g = out[-1] if out else ""
    f = g.split()

    def num(s):
        try:
            return float(s)
        except ValueError:
            return None

    if len(f) >= 8 and f[0] == "hover" and None not in (num(f[1]), num(f[3]), num(f[5]), num(f[7])) and num(f[1]) < 31 and num(f[3]) >= 0 and num(f[5]) <= num(f[7]):
        g = "cut, on the window"
    t.check("a tall hover in a short window: cut to the room there is", g, "cut, on the window")


def fake_pid(t, b):
    """The test server blit started."""
    ps = subprocess.run(["ps", "-A", "-o", "pid=,ppid=,command="], stdout=subprocess.PIPE, text=True).stdout
    for l in ps.splitlines():
        w = l.split(None, 2)
        if len(w) == 3 and w[1] == str(b.proc.pid) and "blit_fakelsp" in w[2]:
            return int(w[0])
    return None


def input_closed(pid):
    """Whether the process has closed its standard input."""
    if pid is None:
        return False
    if os.path.isdir("/proc/%d/fd" % pid):
        return not os.path.exists("/proc/%d/fd/0" % pid)
    r = subprocess.run(["lsof", "-a", "-p", str(pid), "-d", "0", "-F", "f"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
    return "f0" not in r.stdout.split()


def test_a_server_that_closes_its_input(t):
    # A server that closes its input and keeps its output open: its output is
    # waited for, with nothing spinning meanwhile.
    setup(t)
    P = fresh(t)
    b = t.blit(P + "/a.cpp", size="1400x800", env={"BLIT_INIT": t.path("closing.lua")})
    b("workdir:%s;buildsettle;frame;lspsettle" % P)
    pid = fake_pid(t, b)
    # (Until it has: it does once nothing has come for 200 ms.)
    drive.wait_for(lambda: input_closed(pid), seconds=10)
    t.check("a server's input closed, its output open: nothing spins", b.last("cpuquiet:1000"), "quiet")


def test_a_notebook(t):
    # A notebook: a cell's last expression is its value shown, not unused,
    # whatever the server (which sees the script of its cells) says.
    setup(t)
    P = fresh(t)
    t.write(
        "proj/n.ipynb",
        '{"cells": [{"cell_type": "code", "source": ["x = 1\\n", "UNUSED"], "metadata": {}, "outputs": [], "execution_count": null},\n'
        ' {"cell_type": "code", "source": ["UNUSED\\n", "y = 2"], "metadata": {}, "outputs": [], "execution_count": null},\n'
        ' {"cell_type": "code", "source": ["UNUSED  # shown\\n", "# a note"], "metadata": {}, "outputs": [], "execution_count": null}],\n'
        ' "metadata": {}, "nbformat": 4, "nbformat_minor": 5}\n',
    )
    out = t.once("workdir:%s;buildsettle;frame;lspsettle;problemswait:file n.ipynb;problemsdump" % P, P + "/n.ipynb", size="1400x800")
    g = re.sub(r" \| >H 1 text:[0-9a-f]*", "", out[-1] if out else "", count=1)
    t.check("a notebook: no unused value at a cell's end, but before it", g, "button: ▶ make | file 2 | file n.ipynb | W 6 Expression value is unused")


def test_no_server_installed(t):
    # A file whose language's servers are none of them installed: said, once,
    # when it is opened (not only when a key asks the server for something),
    # naming them and this machine; one server named alone.
    setup(t)
    P = fresh(t)
    none = "blit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.lsp.servers.clangd = { enabled = false }\n"
    for n in (1, 2, 3):
        none += 'blit.opt.lsp.servers.none%d = { command = { "blit-no-such-server-%d" }, languages = { "cpp" } }\n' % (n, n)
    t.write("none.lua", none)
    t.write("none1.lua", "".join(l + "\n" for l in none.splitlines() if not re.search(r"none[23]", l)))
    out = t.once("workdir:%s;frame;lspsettle;open:%s/c.cpp;frame;lspsettle" % (P, P), P + "/a.cpp", size="1400x800", env={"BLIT_INIT": t.path("none.lua")})
    said = [l for l in out if "No language server" in l]
    t.check("none installed: said once for the language", str(len(said)), "1")
    # (Each by the program it is run as, which is what is missing: not the entry's name.)
    t.check("and what", "\n".join(said), "blit: No language server for C++: none of blit-no-such-server-1, blit-no-such-server-2 or blit-no-such-server-3 is installed on %s (lsp.servers in Settings)" % t.machine)
    out = t.once("workdir:%s;frame;lspsettle" % P, P + "/a.cpp", size="1400x800", env={"BLIT_INIT": t.path("none1.lua")})
    t.check("one: named", "\n".join(l for l in out if "No language server" in l), "blit: No language server for C++: blit-no-such-server-1 is not installed on %s (lsp.servers in Settings)" % t.machine)


def test_restart_and_log(t):
    setup(t)
    fake = os.path.join(os.path.dirname(t.binary), "blit_fakelsp")
    t.init(one("clangd", fake, "--log"))  # (in clangd's place: the first server for C++)
    t.write(".root", "")
    t.write("a.cpp", "int main() {}\n")
    got = " ;; ".join(t.once("lspwait;frame;command:Show the language server's log;frame;tabsdump;lsptext", t.path("a.cpp"), env={"BLIT_CACHE_DIR": t.path("cache")}))
    t.check("its log: started where and when, what it printed for people, the messages it logged", ("clangd.log" in got) and ("fake: indexing 3 files" in got) and ("[info] fake: ready" in got), True)
    got = " ;; ".join(t.once("lspwait;frame;command:Restart the language server;frame;lspwait;frame;messagewait:Language servers started again;lspdump", t.path("a.cpp"), env={"BLIT_CACHE_DIR": t.path("cache")}))
    t.check("restarted: said, and the file on a server again", ("messagewait:" not in got), True)


def test_one_server_for_nested_projects(t):
    # A folder with its own marker inside a project a server already has
    # (a docs/requirements.txt, a vendored submodule): the file goes to that
    # server, not a second one.
    setup(t)
    fake = os.path.join(os.path.dirname(t.binary), "blit_fakelsp")
    t.init(one("fakec", fake))
    t.write("top/.root", "")
    t.write("top/a.cpp", "int a;\n")
    t.write("top/vendor/.root", "")
    t.write("top/vendor/v.cpp", "int v;\n")
    out = t.once("lspwait;frame;open:%s;lspwait;lspsettle;lspdump" % t.path("top/vendor/v.cpp"), t.path("top/a.cpp"))
    t.check("one server, both files on it", out[-1].split(" | ")[0], "fakec top 2")


def test_tagged_code(t):
    # Code a server tags as not needed is drawn faded (and not underlined),
    # deprecated code struck through; the rule's page is among the actions.
    setup(t)
    fake = os.path.join(os.path.dirname(t.binary), "blit_fakelsp")
    t.init(one("fakec", fake))
    t.write(".root", "")
    t.write("a.cpp", "int a; // NOTNEEDED\nOLDCALL();\n")
    out = t.once("lspwait;diagwait;frame;tagsdump;key:alt+Return;lspwait;frame;finddump", t.path("a.cpp"))
    got = " ;; ".join(out)
    t.check("faded and struck through", "1:10-19 faded 2:0-7 struck" in got, True)
    t.check("the rule's page offered", "Open the rule's documentation (F401)" in got, True)


def test_server_messages(t):
    # What a server says to the user: its errors and warnings shown, each
    # once; its notes only in its log; its question shown with its action,
    # the answer sent back.
    setup(t)
    fake = os.path.join(os.path.dirname(t.binary), "blit_fakelsp")
    t.init(one("fakec", fake, "--say"))
    t.write(".root", "")
    t.write("a.cpp", "int main() {}\n")
    out = t.once("lspwait;frame;messagewait:cannot load the workspace;messagewait:use the other settings;frame;toastdump;toastclick;messagewait:fake: chose Use them;frame", t.path("a.cpp"))
    got = " ;; ".join(out)
    t.check("an error and a question said", "messagewait:" not in got, True)
    toasts = [line for line in out if "[Use them]" in line]
    t.check("the error once, the note not at all", bool(toasts) and toasts[0].count("cannot load the workspace") == 1 and "a note for the log" not in got, True)


def test_a_server_that_crashes(t):
    # A server that stops by itself once up is said to have stopped and is
    # started again after a moment, the file on it again; one that keeps
    # stopping is held back (for its project), marked on the status bar,
    # and started again by hand, alone.
    setup(t)
    fake = os.path.join(os.path.dirname(t.binary), "blit_fakelsp")
    t.init(one("fakec", fake, "--crash-once", t.path("crashed")))
    t.write(".root", "")
    t.write("a.cpp", "int main() { WARN }\n")
    got = " ;; ".join(t.once("lspwait;frame;messagewait:fakec stopped;messagewait:starting it again;lspdumpwait:fakec;lspsettle;lspdump", t.path("a.cpp")))
    t.check("a crash: said, with how it ended", "fakec stopped (Aborted): starting it again" in got, True)
    t.check("and started again, the file on it", re.search(r"fakec \S+ 1 \| a\.cpp\+", got) is not None, True)
    t.init(one("fakec", fake, "--die-after", "3"))
    got = " ;; ".join(t.once("lspwait;frame;messagewait:not started again;frame;statusdump;lspdump;command:Restart this file's language server;messagewait:fakec started again;lspdumpwait:fakec", t.path("a.cpp")))
    t.check("stopping again and again: held back, said once", got.count("not started again for") == 1 and "5 times in 3 minutes" in got, True)
    t.check("and marked on the status bar", "\u00b7 fakec (stopped)" in got, True)
    t.check("restarted by hand: said", "messagewait:" not in got and "lspdumpwait:" not in got, True)


def test_a_server_stopped_by_hand(t):
    # Stopped from the list, a server stays so, for files opened later too,
    # until it is started again: from the list, the message or the status bar.
    setup(t)
    fake = os.path.join(os.path.dirname(t.binary), "blit_fakelsp")
    t.init(one("fakec", fake))
    t.write(".root", "")
    t.write("a.cpp", "int main() { WARN }\n")
    t.write("b.cpp", "int b;\n")
    choose = "command:Stop or start a language server\u2026;frame;finddump;key:Return;frame;"
    got = " ;; ".join(t.once("lspwait;frame;" + choose + "messagewait:fakec stopped for;statusdump;open:%s;frame;settle;frame;statusdump;" % t.path("b.cpp")
                             + "command:Show the language servers;frame;lua:print(blit.text());" + choose + "messagewait:fakec started again;lspdumpwait:fakec", t.path("a.cpp")))
    t.check("offered, and stopped", "Stop fakec (" in got and "until you start it again" in got, True)
    t.check("so said on the status bar, for a file opened later too", got.count("\u00b7 fakec (stopped)"), 2)
    t.check("in the servers' list", "stopped, until you start it again" in got, True)
    t.check("then offered to start, and started", "Start fakec (" in got and "messagewait:" not in got and "lspdumpwait:" not in got, True)


def test_watched_files(t):
    # A server that asks to hear of files changing on disk
    # (workspace/didChangeWatchedFiles) is told of those its patterns
    # match: made, changed, taken away, in a folder made and taken away.
    setup(t)
    fake = os.path.join(os.path.dirname(t.binary), "blit_fakelsp")
    log = t.path("heard.txt")
    t.init(one("clangd", fake, "--watch", log))
    t.write("w/.root", "")
    t.write("w/a.cpp", "int main() {}\n")
    W = t.path("w")
    # (Each change waited for in the server's log; one it should not hear
    # of is seen not to be by the next one's line coming first.)
    sh = lambda c, heard=None: "lua:os.execute('%s');watchwait" % c + (";filewait:%s|%s" % (log, heard) if heard else "")
    t.once(";".join(["workdir:%s" % W, "lspwait", "frame", "filewait:%s.registered|" % log,
                     sh("echo x > %s/conf.toml" % W, "1 conf.toml"), sh("echo yy >> %s/conf.toml" % W, "2 conf.toml"), sh("echo x > %s/other.txt" % W),
                     sh("mkdir %s/sub && echo k > %s/sub/keep.me && echo a > %s/sub/a.watched" % (W, W, W), "1 sub/keep.me"),
                     sh("echo b >> %s/sub/keep.me" % W) + ":2000", sh("rm -rf %s/sub" % W, "3 sub/keep.me"), "filewait:%s|3 sub/a.watched" % log]), W + "/a.cpp")
    heard = open(log).read().split("\n") if os.path.exists(log) else []
    t.check("made, changed, a folder's files made (keep.me: as it is made or taken away only), taken away with it", " | ".join(l for l in heard if l),
            "1 conf.toml | 2 conf.toml | 1 sub/a.watched | 1 sub/keep.me | 3 sub/a.watched | 3 sub/keep.me")


def test_code_lenses(t):
    # The server's code lenses after their lines, beside the counts: one
    # filled in as it comes into view; a click runs its command, by the
    # server where it runs it.
    setup(t)

    def lens(script, init="init"):
        P = fresh(t)
        t.write("proj/lens.cpp", "int x;\nLENS here\n")
        out = t.once("workdir:%s;buildsettle;frame;lspsettle;lspwait;frame;lspwait;frame;lensdump;%s" % (P, script), P + "/lens.cpp", size="1400x800", env={"BLIT_INIT": t.path(init + ".lua")})
        return [l for l in out if not l.startswith("blit: ")], [l for l in out if l.startswith("blit: ")]

    got_, _ = lens("frame")
    t.check("its lenses, one filled in when on show, VS Code's icon names left out", got_[-1] if got_ else "", "2: Comment above \u00b7 Show uses \u00b7 Client only")
    got_, _ = lens("lensclick:0;lspwait;frame;lsptext")
    t.check("a click on one the server runs: its command, and the edit it asks for", got_[-1] if got_ else "", "int x; / // fake / LENS here / ")
    _, said = lens("lensclick:2;frame")
    t.check("one only another editor runs: said", said[-1] if said else "", "blit: fake.client is a command of another editor's, which blit does not have")
    # On the cursor's line an error's message takes their place: a click there is no lens's.
    P = fresh(t)
    t.write("proj/lens.cpp", "int x;\nLENS ERROR\n")
    out = t.once("workdir:%s;buildsettle;frame;lspsettle;lspwait;frame;lspwait;frame;lensdump;key:Down;frame;linemarks;clickat:2,16;release;lspwait;frame;lsptext" % P, P + "/lens.cpp", size="1400x800", env={"BLIT_INIT": t.path("init.lua")})
    t.check("an error said in their place", [l for l in out if l.startswith("marks")][-1].split(" | notes ")[1].split(" | ")[0], "2:found ERROR")
    t.check("a click on it runs none of them", out[-1], "int x; / LENS ERROR / ")
    got_, _ = lens("frame", init="nocodelens")
    t.check("lsp.code_lenses = false: none", got_[-1] if got_ else "", "no counts")


def test_client_commands(t):
    # The commands slang-server's lenses name that the editor carries out
    # (a list to choose from, then the command it names run with the
    # choice; a place), and Run a language server command….
    setup(t)

    def lens(script, text="int x;\nPICK here\n"):
        P = fresh(t)
        t.write("proj/pick.cpp", text)
        out = t.once("workdir:%s;buildsettle;frame;lspsettle;lspwait;frame;lspwait;frame;lensdump;%s" % (P, script), P + "/pick.cpp", size="1400x800", env={"BLIT_INIT": t.path("init.lua")})
        return [l for l in out if not l.startswith("blit: ")], [l for l in out if l.startswith("blit: ")]

    got_, _ = lens("frame")
    t.check("the lenses", got_[-1] if got_ else "", "2: Pick one \u00b7 Where")
    got_, _ = lens("lensclick:0;frame;finddump")
    t.check("slang.quickPick: its items to choose from", got_[-1] if got_ else "", "pick [] 2 : >alpha  the first beta")
    got_, _ = lens("lensclick:0;frame;key:Down;key:Return;lspwait;frame;lsptext")
    t.check("one chosen: the command it names run with its value", got_[-1] if got_ else "", "// chose {\"n\":2} / int x; / PICK here / ")
    got_, _ = lens("lensclick:1;frame;statusdump")
    t.check("slang.showLocation: there", got_[-1] if got_ else "", "pick.cpp | Ln 1, Col 5 Spaces: 4 LF C++ \u00b7 fakec")
    got_, _ = lens("command:Run a language server command…;frame;finddump")
    t.check("Run a language server command…: the server's commands", got_[-1] if got_ else "", "pick [] 6 : >fake.comment fake.chosen fake.places fake.echo fake.show fake.louder")
    got_, _ = lens("command:Run a language server command…;text:fake.places;findwait;key:Return;frame;key:Return;lspwait;frame;finddump")
    t.check("one whose answer is places: to choose from", got_[-1] if got_ else "", "pick [] 2 : >pick.cpp:1  int x; pick.cpp:2  PICK here")
    _, said = lens("command:Run a language server command…;text:fake.echo;findwait;key:Return;frame;text:\"hi\", 3;key:Return;lspwait;frame")
    t.check("one whose answer is something else: said", said[-1] if said else "", "blit: fake.echo: [\"hi\",3]")
    got_, _ = lens("command:Run a language server command\u2026;text:fake.show;findwait;key:Return;frame;key:Return;lspwait;frame;statusdump")
    t.check("a server asking for a place to be shown (window/showDocument): there", got_[-1] if got_ else "", "pick.cpp | Ln 2, Col 3 Spaces: 4 LF C++ \u00b7 fakec")
    got_, _ = lens("command:Run a language server command\u2026;text:fake.show;findwait;key:Return;frame;key:Return;lspwait;frame;statusdump", text="int x;\n\u00e9PICK here\n")
    t.check("its column in UTF-16 units, as the server counts", got_[-1] if got_ else "", "pick.cpp | Ln 2, Col 3 Spaces: 4 LF C++ \u00b7 fakec")


def test_a_command_never_answered(t):
    # The server ends before it has answered a command: said, and the next one is run.
    setup(t)
    ask = "command:Run a language server command\u2026;text:fake.echo;findwait;key:Return;frame;text:1;key:Return;frame;"
    said = [l for l in t.once("workdir:%s;frame;lspsettle;%scommand:Restart the language server;frame;lspwait;frame;messagewait:stopped before it answered" % (fresh(t), ask), t.path("proj/a.cpp"), size="1400x800",
                              env={"BLIT_INIT": t.path("noanswer.lua")}) if "answered" in l]
    t.check("said", said, ["blit: fake.echo: fakec stopped before it answered"])


def test_slang_server_file_list(t):
    # slang-server is handed the project's file list once it is up
    # (slang.setBuildFile), as a flat .f in blit's cache.
    setup(t)
    fake = os.path.join(os.path.dirname(t.binary), "blit_fakelsp")
    P = fresh(t)
    t.write("proj/rtl/top.sv", "module top; endmodule\n")
    t.write("proj/files.f", "+define+WIDTH=4\n+incdir+rtl\nrtl/top.sv\n")
    log = t.path("commands.log")
    t.write("slang.lua", BASE + 'blit.opt.lsp.servers["slang-server"] = { command = { "%s", "--commands", "%s" }, roots = { ".root" } }\nblit.opt.lsp.servers.verible = { enabled = false }\n' % (fake, log))
    t.once("workdir:%s;frame;lspsettle;lspwait" % P, P + "/rtl/top.sv", size="1400x800", cwd=P, env={"BLIT_INIT": t.path("slang.lua"), "BLIT_CACHE_DIR": t.path("cache")})
    said = read(log) if os.path.exists(log) else ""
    m = re.match(r'slang.setBuildFile \["(.*)"\]', said)
    t.check("slang.setBuildFile with a list in blit's cache", bool(m) and m.group(1).startswith(t.path("cache")), True)
    t.check("the list flat: its defines, include folders and files", read(m.group(1)).replace(P, "@") if m else "", "+incdir+@/rtl\n+define+WIDTH=4\n@/rtl/top.sv\n")


def test_an_added_folders_own_file_list(t):
    # A folder added beside the first in the session: its Verilog server is
    # handed that folder's own file list, the first folder's server its.
    setup(t)
    fake = os.path.join(os.path.dirname(t.binary), "blit_fakelsp")
    P = fresh(t)
    t.write("proj/rtl/top.sv", "module top; endmodule\n")
    t.write("proj/files.f", "rtl/top.sv\n")
    t.write("fw/.root", "")
    t.write("fw/rtl/core.sv", "module core; endmodule\n")
    t.write("fw/files.f", "+define+FW=1\nrtl/core.sv\n")
    F = t.path("fw")
    log = t.path("commands.log")
    t.write("slang.lua", BASE + 'blit.opt.lsp.servers["slang-server"] = { command = { "%s", "--commands", "%s" }, roots = { ".root" } }\nblit.opt.lsp.servers.verible = { enabled = false }\n' % (fake, log))
    t.once("workdir:%s;frame;lspsettle;%s;open:%s/rtl/core.sv;lspsettle;lspdumpwait:slang-server fw;lspwait;open:%s/rtl/top.sv;lspsettle;lspwait" % (P, ADD_FW, F, P),
           P + "/rtl/top.sv", size="1400x800", cwd=P, env={"BLIT_INIT": t.path("slang.lua"), "BLIT_CACHE_DIR": t.path("cache")})
    lists = sorted(read(m).replace(t.dir, "~") for m in re.findall(r'slang.setBuildFile \["(.*)"\]', read(log) if os.path.exists(log) else ""))
    t.check("each folder's server its own folder's list", lists, ["+define+FW=1\n~/fw/rtl/core.sv\n", "~/proj/rtl/top.sv\n"])


def test_document_links(t):
    # gx on a server's document link: an address to the system's opener (a
    # test run says it), a file at the line it names, one filled in by
    # documentLink/resolve; with no link of the server's there, the
    # address or file name written there.
    setup(t)

    def link(script):
        P = fresh(t)
        t.write("proj/links.cpp", "// see https://example.com/doc and GO:target.cpp\nLATE here\nplain www.blit.dev/x, and notes.txt\n  x\n")
        t.write("proj/target.cpp", "one\ntwo three\n")
        out = t.once("workdir:%s;buildsettle;frame;lspsettle;%s" % (P, script), P + "/links.cpp", size="1400x800", env={"BLIT_INIT": t.path("vim.lua")})
        got_ = [l for l in out if not l.startswith("blit: ")]
        said = [l for l in out if l.startswith("blit: ")]
        return (got_[-1] if got_ else ""), (said[-1] if said else "")

    t.check("an address the server links: opened", link("text:fh;text:gx;lspwait;frame")[1], "blit: opens https://example.com/doc")
    t.check("a file the server links: at the line and column its target names", link("text:fG;text:gx;lspwait;frame;vimdump")[0], "NORMAL |  | 2:3 | two three")
    t.check("a link the server fills in when asked: opened once it has", link("text:j;text:gx;lspwait;lspwait;frame")[1], "blit: opens https://late.example/")
    t.check("no link of the server's: an address written there (its comma left out)", link("text:2j;text:fw;text:gx;lspwait;frame")[1], "blit: opens https://www.blit.dev/x")
    t.check("no link of the server's: a file's name, as gf takes it", link("text:2j;text:$;text:gx;lspwait;frame;vimdump")[0], "NORMAL |  | 1:1 | plain words")
    t.check("nothing there: said", link("text:3j;text:0;text:gx;lspwait;frame")[1], "blit: No link under the cursor")


def test_hip_without_rocm(t):
    """clangd where ROCm is not installed (a Mac whose HIP is built on
    another machine): told to read HIP without ROCm's headers and device
    libraries, with Blit's stand-in for <hip/hip_runtime.h> found instead;
    where it is installed, told nothing."""
    setup(t)
    fake = os.path.join(os.path.dirname(t.binary), "blit_fakelsp")
    started = t.path("started.txt")
    t.init(one("clangd", fake, "--started", started))
    t.write(".root", "")
    t.write("a.cpp", "int main() {}\n")
    t.write("rocm/lib/cmake/hip/hip-config.cmake", "")
    cache = t.path("cache")
    t.once("lspwait;frame", t.path("a.cpp"), env={"BLIT_CACHE_DIR": cache, "ROCM_PATH": t.path("rocm")})
    t.check("ROCm installed: no flags of Blit's", read(started).splitlines()[-1], "null")
    if any(os.path.isdir(os.path.join("/opt", d, "lib", "cmake")) for d in os.listdir("/opt") if d == "rocm" or d.startswith("rocm-")):
        t.skip("ROCm is installed in /opt here")
    t.once("lspwait;frame", t.path("a.cpp"), env={"BLIT_CACHE_DIR": cache, "ROCM_PATH": ""})
    stub = os.path.join(cache, "hip-stub")
    t.check("no ROCm: HIP's headers and device libraries left out, the stand-in's folder in", json.loads(read(started).splitlines()[-1]), {"fallbackFlags": ["-nogpuinc", "-nogpulib", "-isystem", stub]})
    t.check("the stand-in written there", read(os.path.join(stub, "hip", "hip_runtime.h")), read(os.path.join(t.here, "..", "src", "app", "hipstub", "hip", "hip_runtime.h")))
    t.check("and its _api header beside it", read(os.path.join(stub, "hip", "hip_runtime_api.h")), "#pragma once\n#include <hip/hip_runtime.h>\n")


def test_database_without_a_configuration(t):
    """clangd in a project with a compile_commands.json and no CMake
    configuration chosen (blit's own repository, built in build/ by a
    Homebrew GCC): --query-driver for its compilers, so that GCC's own
    headers are read; and where the commands name a macOS SDK's C headers
    as an include folder (clang would read them ahead of the C++ library's),
    a copy without them."""
    setup(t)
    fake = os.path.join(os.path.dirname(t.binary), "blit_fakelsp")
    started = t.path("started.txt")
    t.init(one("clangd", fake, "--started", started))
    # (The file opened once the folder is chosen: opened as blit starts,
    # clangd could start before the script chose the folder, with no
    # database to give it, as a slow machine's first frame had it.)
    W = t.path("gcc")
    sdk = "/Library/Developer/CommandLineTools/SDKs/MacOSX.sdk/usr/include"
    t.write("gcc/.root", "")
    t.write("gcc/a.cpp", "int main() {}\n")
    t.write("gcc/build/compile_commands.json", json.dumps([
        {"directory": W + "/build", "file": W + "/a.cpp", "command": "/opt/gcc/bin/g++-16 -I%s/inc -isystem %s -O2 -c %s/a.cpp" % (W, sdk, W)},
        {"directory": W + "/build", "file": W + "/b.c", "arguments": ["/usr/bin/cc", "-isystem", sdk, "-I" + sdk, "-c", W + "/b.c"]},
    ]))
    cache = t.path("cache")
    t.once("workdir:%s;open:%s/a.cpp;lspwait;frame" % (W, W), env={"BLIT_CACHE_DIR": cache})
    args = read(started).splitlines()[:-1]
    t.check("its compilers, for their own headers", [a for a in args if a.startswith("--query-driver")], ["--query-driver=/opt/gcc/bin/g++-16,/usr/bin/cc"])
    dirs = [a.split("=", 1)[1] for a in args if a.startswith("--compile-commands-dir=")]
    t.check("a copy of the database, in blit's cache", [d.startswith(cache) for d in dirs], [True])
    copy = json.loads(read(os.path.join(dirs[0], "compile_commands.json"))) if dirs else []
    t.check("without the SDK's C headers, the rest as it was",
            [c.get("command") or c.get("arguments") for c in copy],
            ["/opt/gcc/bin/g++-16 -I%s/inc -O2 -c %s/a.cpp" % (W, W), ["/usr/bin/cc", "-c", W + "/b.c"]])
    # (Commands clangd takes as they are: not given a database, it finds the folder's itself.)
    t.write("gcc/build/compile_commands.json", json.dumps([{"directory": W + "/build", "file": W + "/a.cpp", "command": "/opt/gcc/bin/g++-16 -O2 -c %s/a.cpp" % W}]))
    t.once("workdir:%s;open:%s/a.cpp;lspwait;frame" % (W, W), env={"BLIT_CACHE_DIR": cache})
    args = read(started).splitlines()[:-1]
    t.check("as they are: its compilers alone", [a for a in args if a.startswith(("--query-driver", "--compile-commands-dir"))], ["--query-driver=/opt/gcc/bin/g++-16"])
    # (A "compiler" that is an interpreter, which clangd's `-E -v -x c++ -`
    # would have run a file of the project's with: never one; and in a
    # folder not trusted, none of the database's at all: trust.hpp.)
    t.write("gcc/build/compile_commands.json", json.dumps([
        {"directory": W + "/build", "file": W + "/a.cpp", "command": "/opt/gcc/bin/g++-16 -O2 -c %s/a.cpp" % W},
        {"directory": W + "/build", "file": W + "/b.cpp", "command": "/usr/bin/python3 -c %s/b.cpp" % W}]))
    t.once("workdir:%s;open:%s/a.cpp;lspwait;frame" % (W, W), env={"BLIT_CACHE_DIR": cache})
    args = read(started).splitlines()[:-1]
    t.check("an interpreter named as the compiler: left out", [a for a in args if a.startswith("--query-driver")], ["--query-driver=/opt/gcc/bin/g++-16"])
    t.once("workdir:%s;open:%s/a.cpp;lspwait;frame" % (W, W), env={"BLIT_CACHE_DIR": cache, "BLIT_TRUST_PROJECTS": None})
    args = read(started).splitlines()[:-1]
    t.check("a folder not trusted: no compiler of its database's run", [a for a in args if a.startswith("--query-driver")], [])


def test_a_database_made(t):
    # "No compile_commands.json" said as a C++ file opens, then a build
    # writes one: the message is taken away (it is not true now), and
    # clangd starts again with it.
    setup(t)
    fake = os.path.join(os.path.dirname(t.binary), "blit_fakelsp")
    t.init(one("clangd", fake))
    W = t.path("cdb")
    t.write("cdb/.root", "")
    t.write("cdb/a.cpp", "int main() {}\n")
    db = '[{"directory": "%s", "file": "a.cpp", "command": "c++ -c a.cpp"}]' % W
    t.write("cdb.json", db)
    out = t.once("workdir:%s;lspwait;frame;settle;toastdump;lua:os.rename('%s', '%s/compile_commands.json');watchwait;frame;settle;toastdump" % (W, t.path("cdb.json"), W), W + "/a.cpp", size="1400x800")
    dumps = [l for l in out if not l.startswith("blit: ")]
    t.check("said, then taken away once there is one", [("No compile_commands.json for a.cpp" in d) for d in dumps[-2:]], [True, False])
    # (A compile_flags.txt, or a .clangd naming its database, as blit's own
    # templates write: clangd has its flags, and nothing is said.)
    for name, text in (("compile_flags.txt", "-std=c++20\n"), (".clangd", "CompileFlags:\n  CompilationDatabase: build/debug\n")):
        t.write("other/.root", "")
        t.write("other/src/b.cpp", "int main() {}\n")
        for gone in ("compile_flags.txt", ".clangd"):
            if os.path.exists(t.path("other/" + gone)):
                os.remove(t.path("other/" + gone))
        t.write("other/" + name, text)
        out = t.once("workdir:%s;open:%s;lspwait;frame;settle;toastdump" % (t.path("other"), t.path("other/src/b.cpp")), size="1400x800")
        t.check("a %s above: nothing said" % name, any("No compile_commands.json" in l for l in out), False)
    # A template's: configured after its folder was opened, the database
    # written in build/debug (the folder its .clangd names) is heard there,
    # and clangd starts again with it rather than keep the flags it guessed.
    P = t.path("made")
    t.write("made/.root", "")
    t.write("made/.clangd", "CompileFlags:\n  CompilationDatabase: build/debug\n")
    t.write("made/src/main.cpp", "int main() {}\n")
    t.write("made/build/debug/CMakeCache.txt", "")
    t.write("made.json", '[{"directory": "%s", "file": "src/main.cpp", "command": "c++ -std=c++23 -c src/main.cpp"}]' % P)
    out = t.once("workdir:%s;lspwait;frame;settle;lua:os.rename('%s', '%s/build/debug/compile_commands.json');messagewait:Language servers started again" % (P, t.path("made.json"), P), P + "/src/main.cpp", size="1400x800")
    t.check("a database written in build/debug once the folder is open: clangd started again", any(l.startswith("messagewait:") for l in out), False)


def fnv(text):
    h = 1469598103934665603
    for b in text.encode():
        h = ((h ^ b) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return "%016x" % h


def test_typed_many_at_once(t):
    # Text that comes several characters at once (an input method's, a
    # compose key's), brackets closed and stepped over in it: the server's
    # copy is the text's, as with one character at a time.
    setup(t)
    for init in ("init", "vim"):
        start = "text:o;" if init == "vim" else "key:%s;key:Return;" % TEXT_END
        script = start + "text:local t = { a = 1, b = { c = 2 } };key:Return;text:print(t.a, t.b.c);key:Return;text:f(\"x\", [1]);" + ("key:Escape;" if init == "vim" else "") + "diagwait;lsptext;problemsdump"
        g, _ = run(t, script, init=init)
        text = got(t, script.replace("problemsdump", ""), init=init).replace(" / ", "\n")
        t.check("%s: the server's copy is the text" % init, ("text:" + fnv(text)[:16]) in g, True)
