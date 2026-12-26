"""A project's tasks: just's recipes and pixi's (stand-ins for both, which
print what they are run with), services that another task waits for (by a
port, by what they print, and one that never answers), a task run again
once for a burst of saves, and a clean environment, where what only the
shell provides is missing. No tool but sh, make, git and python3 is run.
"""

import json
import os
import re
import signal
import socket
import subprocess
import sys

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"


def setup(t):
    t.init(INIT)


def tools(t, *names):
    """Stand-ins that say what they were run with, first on the PATH."""
    for n in names:
        t.write("bin/" + n, '#!/bin/sh\nprintf "%s:" ' + n + '\nfor a in "$@"; do printf " <%s>" "$a"; done\necho\n', 0o755)
    t.env["PATH"] = t.path("bin") + ":" + t.env["PATH"]


def tidy(t, line):
    line = line.replace(t.dir, "~")
    line = re.sub(r"after [0-9.]+ (?:µs|ms|s)\]", "after T]", line)
    return re.sub(r"in [0-9.]+ (?:µs|ms|s)\]", "in T]", line)


def said(t, out):
    """The messages among the lines printed, tidied."""
    return " / ".join(tidy(t, l)[len("blit: ") :] for l in out if l.startswith("blit: "))


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def tasks(t, folder, *list_of):
    t.write(folder + "/.blit/tasks.json", json.dumps({"tasks": list(list_of)}))
    return t.path(folder)


def lines_of(path):
    try:
        with open(path) as f:
            return f.read().split()
    except FileNotFoundError:
        return []


# A service that takes a moment before it listens, and says so once it does.
SERVER = """import socket, sys, time
time.sleep(float(sys.argv[2]))
s = socket.socket()
s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.bind(("127.0.0.1", int(sys.argv[1])))
s.listen()
open("up", "w").write("up")
print("listening on", sys.argv[1], flush=True)
while True:
    s.accept()[0].close()
"""


def test_just(t):
    # A justfile's recipes on the Build tab, in its order, those of its
    # modules too; the private ones left out; one with a parameter to be
    # given asks for it.
    setup(t)
    tools(t, "just")
    t.write("j/justfile", "mod docs\n\ndefault: build\n\nbuild TARGET='all':\n    make {{TARGET}}\n\n_help:\n    true\n\ndeploy host *flags:\n    scp x {{host}}\n")
    t.write("j/docs.just", "serve:\n    true\n")
    J = t.path("j")
    b = t.blit()
    t.check("the recipes", b.last("workdir:%s;frame;builddump" % J), "just: docs::serve >default build deploy")
    t.check("one run", b.last("buildrun:build;buildwait;builddump:text").split("|[")[0], "|just: <build>")
    t.check("a module's", b.last("buildrun:docs::serve;buildwait;builddump:text").split("|[")[0], "|just: <docs::serve>")
    b("buildrun:deploy")
    t.check("one that takes parameters: asked for, given as the shell has them", b.last("text:box '-v -x';key:Return;buildwait;builddump:text").split("|[")[0], "|just: <deploy> <box> <-v -x>")


def test_pixi(t):
    # pixi's tasks, by its manifest or pyproject.toml; one that only some
    # environments have is run in it, or asks which.
    setup(t)
    tools(t, "pixi")
    t.write(
        "p/pixi.toml",
        '[workspace]\nname = "p"\n[tasks]\nbuild = "make"\ntest = { cmd = "pytest", depends-on = ["build"] }\n_in = "true"\n'
        '[feature.lint.tasks]\nlint = "ruff check"\n[feature.py.tasks]\nunit = "pytest"\n[environments]\nlint = ["lint"]\npy311 = ["py"]\npy312 = ["py"]\n',
    )
    b = t.blit()
    t.check("the tasks", b.last("workdir:%s;frame;builddump" % t.path("p")), "pixi: >build test lint unit")
    t.check("one run", b.last("buildrun:test;buildwait;builddump:text").split("|[")[0], "|pixi: <run> <test>")
    t.check("one of an environment", b.last("buildrun:lint;buildwait;builddump:text").split("|[")[0], "|pixi: <run> <-e> <lint> <lint>")
    b("buildrun:unit")
    t.check("one of two: which is asked", b.last("text:py312;key:Return;buildwait;builddump:text").split("|[")[0], "|pixi: <run> <-e> <py312> <unit>")
    t.write("q/pyproject.toml", "[project]\nname = 'q'\n[tool.pixi.tasks]\nserve = 'true'\n")
    t.check("pyproject.toml", "pixi: " in b.last("workdir:%s;frame;builddump" % t.path("q")) and "serve" in b.last("builddump"), True)
    t.write("bad/pixi.toml", "[tasks]\nbuild = \n")
    out = b("workdir:%s;frame;buildrun:pixi's tasks" % t.path("bad"))
    t.check("one that does not read says where", said(t, out), "pixi.toml is not TOML (at line 2)")


def test_a_tool_that_is_not_there(t):
    # The recipes are listed without just, and running one says what is missing.
    setup(t)
    t.write("j/justfile", "build:\n    true\n")
    t.write("j/Makefile", "all:\n\t@echo made\n")
    # (Neither: a PATH with a name of its own for it, as this machine may have the real one.)
    os.makedirs(t.path("few"), exist_ok=True)
    for d in ("/usr/bin", "/bin"):
        for n in ("sh", "echo", "make", "env", "sleep", "cat", "uname", "rm", "printf", "true", "tr", "sed", "ls"):
            if os.path.exists(d + "/" + n) and not os.path.lexists(t.path("few", n)):
                os.symlink(d + "/" + n, t.path("few", n))
    b = t.blit(env={"PATH": t.path("few")})
    b("workdir:%s;frame;buildrun:build;buildwait" % t.path("j"))
    t.check("said on its row", "just is not installed" in b.last("buildpanel;builddump:rows"), True)
    t.check("and the rest goes on", b.last("buildrun:make;buildwait;builddump:text").split("|[")[0], "|made")


def service_folder(t, port, wait="0.6", ready=None):
    t.write("s/server.py", SERVER)
    return tasks(
        t,
        "s",
        {"label": "Gen", "command": "echo gen >> order"},
        {"label": "Server", "command": "exec '%s' server.py %d %s" % (sys.executable, port, wait), "service": True, "needs": ["Gen"], "ready": ready or {"port": port}},
        {"label": "Test", "command": "echo test >> order; cat up", "needs": ["Gen", "Server"]},
        {"label": "Dies", "command": "echo no config; exit 3", "service": True, "ready": {"port": port}},
        {"label": "After dies", "command": "echo ran >> after", "needs": ["Dies"]},
        {"label": "Mute", "command": "sleep 60", "service": True, "ready": {"port": port, "timeout": 1}},
        {"label": "After mute", "command": "echo ran >> after", "needs": ["Mute"]},
    )


def test_a_task_waits_until_its_service_answers(t):
    setup(t)
    port = free_port()
    S = service_folder(t, port)
    b = t.blit()
    b("workdir:%s;frame;buildpanel;buildrun:Test" % S)
    t.check("the service is started first, and waited for", b.last("builddump:services"), "[Server: starting]")
    row = [r for r in b.last("builddump:rows").split(" | ") if r.startswith(("Server", "Test"))]
    row = [re.sub(r"0:0[0-9]", "0:0S", r) for r in row]
    t.check("their rows say so", " | ".join(row), "Server: service · starting… 0:0S | Test: waits for Server")
    t.check("not run before it answers", os.path.exists(t.path("s/up")) or "test" not in lines_of(t.path("s/order")), True)
    # (It prints what the server wrote once it listened: it was run after that.)
    t.check("run once it answers", b.last("buildwait;builddump:text").split("|[")[0], "|up")
    t.check("what both need was run once, before it", " ".join(lines_of(t.path("s/order"))), "gen test")
    t.check("the service goes on", b.last("builddump:services"), "[Server: ready]")
    b("buildrun:Test;buildwait")
    t.check("and is not started again for the next", " ".join(lines_of(t.path("s/order"))), "gen test gen test")
    b("command:Stop a running task…")
    for _ in range(50):  # (Python takes a moment to end)
        got = b.last("wait:100;builddump:services")
        if got != "[Server: ready]":
            break
    t.check("stopped, without a question", got, "[Server: stopped]")


def test_a_service_known_by_what_it_prints(t):
    setup(t)
    port = free_port()
    S = service_folder(t, port, ready={"output": "listening on [0-9]+"})
    b = t.blit()
    t.check("waited for", b.last("workdir:%s;frame;buildrun:Test;buildwait;builddump:text" % S).split("|[")[0], "|up")


def test_a_service_already_there(t):
    # One started by hand answers on its port: used, not started a second time.
    setup(t)
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        s.listen()
        port = s.getsockname()[1]
        S = service_folder(t, port)
        t.write("s/up", "by hand")
        b = t.blit()
        out = b("workdir:%s;frame;buildrun:Test;buildwait" % S)
        t.check("said", "Port %d already answers: Server was not started" % port in said(t, out), True)
        t.check("and the task run", b.last("builddump:text").split("|[")[0], "|by hand")
        t.check("no second one", b.last("builddump:services"), "no services")


def test_a_service_that_does_not_answer(t):
    setup(t)
    port = free_port()
    S = service_folder(t, port)
    b = t.blit()
    out = b("workdir:%s;frame;buildrun:After dies;buildwait" % S)
    t.check("one that ends: said, with why", said(t, out).split(" / ")[-1], "Dies ended (exit 3) before it was ready: After dies did not start")
    out = b("buildrun:After mute;messagewait:After mute did not start")
    t.check("one that says nothing in its time", said(t, out).split(" / ")[-1], "Mute was not ready within 1 s (waited for port %d): After mute did not start" % port)
    out = b("buildrun:Server")
    t.check("neither task ran", os.path.exists(t.path("s/after")), False)
    tasks(t, "round", {"label": "A", "command": "true", "needs": ["B"]}, {"label": "B", "command": "true", "needs": ["A"]}, {"label": "C", "command": "true", "needs": ["Nowhere"]})
    out = b("workdir:%s;frame;buildrun:A" % t.path("round"))
    t.check("a round", said(t, out).split(" / ")[-1], "A needs itself: A needs B needs A")
    out = b("buildrun:C")
    t.check("a task there is not", said(t, out).split(" / ")[-1], "No task called Nowhere to run before C")


def test_another_editors_background_task(t):
    # VS Code's: isBackground, its problem matcher's endsPattern, and a list
    # in dependsOn, all of it.
    setup(t)
    port = free_port()
    t.write("v/server.py", SERVER)
    t.write(
        "v/.vscode/tasks.json",
        json.dumps(
            {
                "version": "2.0.0",
                "tasks": [
                    {"label": "gen", "type": "shell", "command": "echo gen > made"},
                    {
                        "label": "serve",
                        "type": "shell",
                        "command": "exec '%s' server.py %d 0.4" % (sys.executable, port),
                        "isBackground": True,
                        "problemMatcher": {"pattern": {"regexp": "^x$"}, "background": {"activeOnStart": True, "beginsPattern": "starting", "endsPattern": "listening on"}},
                    },
                    {"label": "check", "type": "shell", "command": "cat made up", "dependsOn": ["gen", "serve"]},
                    {"label": "all", "dependsOrder": "sequence", "dependsOn": ["gen", {"type": "shell", "task": "more"}]},
                    {"label": "more", "type": "shell", "command": "cat made && echo more"},
                    {"label": "theirs", "dependsOn": [{"type": "npm", "script": "build"}, "gen"]},
                ],
            }
        ),
    )
    b = t.blit()
    t.check("both run first, the server waited for", b.last("workdir:%s;frame;buildrun:check;buildwait;builddump:text" % t.path("v")).split("|[")[0], "|gen|up")
    t.check("one with no command of its own: those it names", b.last("buildrun:all;buildwait;builddump:text").split("|[")[0], "|gen|more")
    t.check("one of theirs is an extension's: said", said(t, b("buildrun:theirs")).split(" / ")[-1], "one of the tasks it depends on is an extension's (npm), which blit cannot run")


def test_run_again_once_for_a_burst(t):
    setup(t)
    W = tasks(
        t,
        "w",
        {"label": "Count", "command": "echo run >> runs", "watch": ["src/**/*.{c,h}", "!src/gen/"]},
    )
    for i in range(5):
        t.write("w/src/deep/f%d.c" % i, "int a;\n")
    b = t.blit()
    b("workdir:%s;frame;command:Rerun a task when files change…;text:Count;key:Return" % W)
    out = b("key:Return;rerunwait:0")
    t.check("the task's own globs are offered, and taken with Enter", said(t, out), "Count is run again as src/**/*.{c,h} !src/gen/ change")
    t.check("nothing run yet", lines_of(t.path("w/runs")), [])
    # (blit held while they are written: a busy machine could spread five
    # saves past the time blit waits for the next one, and let it see a file
    # emptied and not written yet, which is a change.)
    def written(*files):
        b.proc.send_signal(signal.SIGSTOP)
        try:
            for name, text in files:
                t.write(name, text)
        finally:
            b.proc.send_signal(signal.SIGCONT)

    written(*(("w/src/deep/f%d.c" % i, "int b;\n") for i in range(5)))
    b("rerunwait:1;wait:900")
    t.check("five saves in a burst: run once", lines_of(t.path("w/runs")), ["run"])
    written(("w/src/gen/x.c", "int c;\n"), ("w/notes.txt", "x"), ("w/src/deep/f1.c", "int b;\n"))
    b("wait:900")
    t.check("not for a file left out, another, or one written as it was", lines_of(t.path("w/runs")), ["run"])
    t.write("w/src/new.h", "int d;\n")
    b("rerunwait:2;wait:500")
    t.check("a new file: run again, once", lines_of(t.path("w/runs")), ["run", "run"])
    row = [r for r in b.last("buildpanel;builddump:rows").split(" | ") if r.startswith("Count")]
    t.check("its row says what it is run for", row, ["Count: reruns on src/**/*.{c,h} !src/gen/ · done"])
    t.check("ended by its command", said(t, b("command:Stop rerunning a task when files change…")), "Count is not run again any more")
    t.write("w/src/new.h", "int e;\n")
    b("wait:900")
    t.check("and it is not", lines_of(t.path("w/runs")), ["run", "run"])


def test_a_task_that_sets_itself_off(t):
    # A task that changes a file it is watched by, each time to something
    # new: stopped after a few runs, and said.
    setup(t)
    W = tasks(t, "w", {"label": "Loop", "command": "echo x >> own.txt"})
    t.write("w/own.txt", "")
    b = t.blit()
    b("workdir:%s;frame;command:Rerun a task when files change…;text:Loop;key:Return;key:ctrl+A;text:*.txt;key:Return;rerunwait:0" % W)
    t.write("w/own.txt", "start\n")
    out = b("messagewait:it is not any more;wait:900")
    t.check("said", "Loop changes the files it is run again for (own.txt): it is not any more" in said(t, out), True)
    t.check("no longer watched", b.last("builddump:watches"), "no watches")
    t.check("after few runs", len(lines_of(t.path("w/own.txt"))) < 9, True)


def git(t, folder, *args):
    env = dict(t.env, GIT_CONFIG_GLOBAL="/dev/null", GIT_CONFIG_SYSTEM="/dev/null")
    subprocess.run(["git", "-C", t.path(folder), "-c", "user.name=t", "-c", "user.email=t@example.invalid", *args], check=True, env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def test_a_clean_environment(t):
    # What the shell was hiding: a program only in its PATH, a variable only
    # exported there, a file git ignores. Each builds here and fails there.
    setup(t)
    t.write("mybin/gentool", "#!/bin/sh\necho generated\n", 0o755)
    os.makedirs(t.path("tmp"), exist_ok=True)
    t.env.update({"PATH": t.path("mybin") + ":" + t.env["PATH"], "MY_SDK": "/sdk", "TMPDIR": t.path("tmp")})
    C = tasks(
        t,
        "c",
        {"label": "Tool", "command": "gentool"},
        {"label": "Variable", "command": "make sdk"},
        {"label": "File", "command": "cat local.cfg"},
        {"label": "Fine", "command": "cat tracked.txt; pwd"},
        {"label": "Chain", "command": "cat made", "needs": ["Make it"]},
        {"label": "Make it", "command": "echo made > made"},
    )
    t.write("c/Makefile", 'sdk:\n\t@test -n "$(MY_SDK)" && echo sdk $(MY_SDK)\n')
    t.write("c/.gitignore", "local.cfg\n")
    t.write("c/local.cfg", "mine\n")
    t.write("c/tracked.txt", "old\n")
    git(t, "c", "init", "-q")
    git(t, "c", "add", "-A")
    git(t, "c", "commit", "-qm", "x")
    t.write("c/tracked.txt", "as it is now\n")
    b = t.blit()
    b("workdir:%s;frame" % C)
    clean = "command:Run a task in a clean environment…;text:%s;key:Return;buildwait"
    for name in ("Tool", "Variable", "File"):
        t.check(name + ": works from the shell", "(last: 0)" in b.last("buildrun:%s;buildwait;builddump" % name), True)
    t.check(
        "a program only the shell finds: the clean run fails, and says where it is",
        said(t, b(clean % "Tool")),
        "Tool fails in a clean environment: gentool is in ~/mybin, which only your shell puts on the PATH",
    )
    t.check("a variable only the shell has: named, with the line that uses it", said(t, b(clean % "Variable")).startswith("Variable fails in a clean environment: MY_SDK is set only in your shell, and Makefile:2 names it"), True)
    t.check("a file git ignores is not there", said(t, b(clean % "File")), "File fails in a clean environment: local.cfg is in your project, but git ignores it")
    t.check("what is in the project works, as it is now", said(t, b(clean % "Fine")), "Fine works in a clean environment")
    out = b.last("builddump:text")
    t.check("run in a copy", "|as it is now|" in out and t.path("c") not in out.split("|as it is now|")[1], True)
    t.check("the tasks it needs are run in the copy too", said(t, b(clean % "Chain")), "Chain works in a clean environment")
    t.check("and leave the project alone", os.path.exists(t.path("c/made")), False)
    t.check("the copies are gone", os.listdir(t.path("tmp")), [])
    # What the project says it needs is no longer hidden.
    with open(t.path("c/.blit/tasks.json")) as f:
        d = json.load(f)
    d["clean"] = {"path": [t.path("mybin")], "keep": ["MY_SDK"]}
    t.write("c/.blit/tasks.json", json.dumps(d))
    b("buildsettle")
    t.check("a folder it names", said(t, b("command:Look for build systems again;buildsettle;" + clean % "Tool")), "Tool works in a clean environment")
    t.check("a variable it keeps", said(t, b(clean % "Variable")), "Variable works in a clean environment")


def test_a_clean_build(t):
    # "Build in a clean environment": the Run button's build, here make, in a
    # folder with no git.
    setup(t)
    t.write("mybin/gentool", "#!/bin/sh\necho generated\n", 0o755)
    t.env.update({"PATH": t.path("mybin") + ":" + t.env["PATH"]})
    t.write("m/Makefile", "all: out.txt\nout.txt:\n\tgentool > out.txt\n")
    b = t.blit()
    b("workdir:%s;frame;buildrun:make;buildwait" % t.path("m"))
    t.check("built here", os.path.exists(t.path("m/out.txt")), True)
    os.remove(t.path("m/out.txt"))
    out = b("command:Build in a clean environment;buildwait")
    t.check("not there", said(t, out), "make fails in a clean environment: gentool is in ~/mybin, which only your shell puts on the PATH")


def test_a_run_configuration_and_its_service(t):
    # "needs" in .blit/run.json: the program is run, and debugged (here by
    # tests/fake_dap.cpp in lldb-dap's place), once its service answers.
    setup(t)
    port = free_port()
    S = service_folder(t, port)
    t.write("s/client", "#!/bin/sh\ncat up\n", 0o755)
    t.write("s/.blit/run.json", json.dumps({"configurations": [{"name": "client", "program": "client", "build": "Compile", "needs": ["Server"]}]}))
    with open(t.path("s/.blit/tasks.json")) as f:
        d = json.load(f)
    d["tasks"].append({"label": "Compile", "command": "echo compile >> order"})
    t.write("s/.blit/tasks.json", json.dumps(d))
    b = t.blit()
    t.check("run", b.last("workdir:%s;frame;buildrun:client;buildwait;builddump:text" % S).split("|[")[0], "|up")
    t.check("its build and what the service needs, each once", sorted(lines_of(t.path("s/order"))), ["compile", "gen"])
    b.close()
    dap = os.path.join(os.path.dirname(t.binary), "blit_fakedap")
    if not os.access(dap, os.X_OK):
        t.skip("no %s" % dap)
    for f in ("order", "up"):
        os.remove(t.path("s", f))
    t.write("fake/xcrun", '#!/bin/sh\ncase "$1" in --find) echo "%s" ;; lldb-dap) exec "%s" ;; *) exit 1 ;; esac\n' % (dap, dap), 0o755)
    t.write("fake/lldb-dap", '#!/bin/sh\nexec "%s"\n' % dap, 0o755)
    b = t.blit(t.path("s/server.py"), env={"PATH": t.path("fake") + ":" + t.env["PATH"]})
    out = b.last("workdir:%s;frame;buildsettle;key:F5;buildwait;debugwait:stopped;debugdump" % S)
    t.check("debugged", out.startswith("stopped"), True)
    t.check("once the service answered", os.path.exists(t.path("s/up")), True)
    t.check("and the build ran", sorted(lines_of(t.path("s/order"))), ["compile", "gen"])


def test_on_another_machine(t):
    # A folder there (tests/fake-ssh.sh in ssh's place): its service started
    # and asked there, its files watched there, and a clean run there.
    setup(t)
    os.makedirs(t.path("there"), exist_ok=True)
    t.write("home/.ssh/config", "Host box\n    HostName example.invalid\n")
    t.env.update({"HOME": t.path("home"), "BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.path("there")})
    tasks(
        t,
        "there/p",
        {"label": "Server", "command": "sleep 0.5; echo up > up; sleep 60", "ready": {"file": "up"}},
        {"label": "Test", "command": "cat up", "needs": ["Server"]},
        {"label": "Count", "command": "echo run >> runs"},
        {"label": "Clean", "command": "cat a.c; test ! -e a.o"},
    )
    t.write("there/p/a.c", "int a;\n")
    t.write("there/p/a.o", "built\n")
    b = t.blit()
    R = "ssh://box" + t.path("there/p")
    t.check("the service there is waited for", b.last("workdir:%s;remotewait;buildsettle;frame;buildrun:Test;buildwait;builddump:text" % R).split("|[")[0], "|up")
    b("command:Rerun a task when files change…;text:Count;key:Return;key:ctrl+A;text:*.c;key:Return;rerunwait:0")
    t.write("there/p/a.c", "int b;\n")
    b("rerunwait:1;wait:500")
    t.check("run again there", lines_of(t.path("there/p/runs")), ["run"])
    b("command:Stop rerunning a task when files change…")
    t.check("a clean run there", said(t, b("command:Run a task in a clean environment…;text:Clean;key:Return;buildwait")), "Clean works in a clean environment")
