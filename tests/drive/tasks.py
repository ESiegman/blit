"""A folder's own tasks (.blit/tasks.json) in the Build tab: listed first,
with their kinds; the variables their commands name, quoted as each
place needs; long tasks in tabs of their own, which other runs leave
alone, asked about before anything ends them, with their time on the Run
button and their rows; Stop, which keeps the text and the problems;
BuildStart and BuildDone for init.lua; and the system's notification of
a task that ends behind another window, seen through a stand-in for the
program that hands it over.
"""

import os
import re
import subprocess

# The make task that writes compile_commands.json (compiledb, else Bear), on a make folder's row.
MAKE_DB = ("compile_commands.json: if command -v compiledb >/dev/null 2>&1; then compiledb -n make; "
           "elif command -v bear >/dev/null 2>&1; then bear -- make -B; "
           "else echo 'blit: neither compiledb nor bear is installed: either writes compile_commands.json from make' >&2; exit 127; fi")

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"


def setup(t):
    t.init(INIT)
    t.env["HOME"] = t.path("home")
    t.env["SHELL"] = "/bin/sh"  # (the tasks' commands run by the same shell everywhere)
    os.makedirs(t.path("home"), exist_ok=True)


def tidy(t, line):
    """A line with the folders made here written ~, a run's time T."""
    line = line.replace(t.dir, "~")
    line = re.sub(r"after [0-9.]+ (?:µs|ms|s)\]", "after T]", line)
    return re.sub(r"in [0-9.]+ (?:µs|ms|s)\]", "in T]", line)


def run(t, folder, script, init=None, env=None):
    """The last line the run printed (tidied). init, if given, is the
    init.lua (a path) for this run only."""
    e = dict(env or {})
    if init:
        e["BLIT_INIT"] = init
    out = t.once("workdir:%s;frame;%s" % (folder, script), size="1000x700", env=e)
    return tidy(t, out[-1]) if out else ""


def lines(t, folder, script, init=None, env=None):
    e = dict(env or {})
    if init:
        e["BLIT_INIT"] = init
    return t.once("workdir:%s;frame;%s" % (folder, script), size="1000x700", env=e)


def test_the_folders_tasks(t):
    # The folder's tasks: first, before its run configurations and what it
    # builds with; a kind on each row; init.lua sees them.
    setup(t)
    P = t.path("proj")
    os.makedirs(P + "/build")
    t.write("proj/Makefile", "all:\n\ttrue\n")
    t.write("proj/.blit/run.json", '{ "configurations": [ { "name": "hello", "program": "build/hello" } ] }\n')
    t.write(
        "proj/.blit/tasks.json",
        r"""{ "tasks": [
  { "label": "Flash", "command": "printf 'flashing %s\\n'", "args": ["the board"], "kind": "flash" },
  { "label": "Sim", "command": "printf 'simulating\\n'", "long": true, "kind": "simulation" },
  { "label": "Here", "command": "pwd", "cwd": "build", "env": { "WHO": "a b" } } ] }
""",
    )
    t.check("tasks.json's tasks first; the run configuration still the Run button's", run(t, P, "builddump"), "Tasks: Flash Sim Here | Run: >hello | Make: make make all compile_commands.json")
    got = run(
        t,
        P,
        "lua:local s = '' for _, t in ipairs(blit.build.tasks()) do if t.system == 'Tasks' then s = s .. t.name .. '=' .. t.kind .. '/' .. tostring(t.long) .. '/' .. t.cmd .. ' ' end end print(s)",
    )
    t.check(
        "blit.build.tasks(): their kind, whether they are long, and their command (env, then each argument a word)",
        got,
        "blit: Flash=flash/false/printf 'flashing %s\\n' 'the board' Sim=simulation/true/printf 'simulating\\n' Here=/false/env 'WHO=a b' pwd ",
    )
    t.check(
        "a task's row: its kind, then its command",
        run(t, P, "buildpanel;builddump:rows"),
        "Flash: flash · printf 'flashing %s\\n' 'the board' | Sim: simulation · printf 'simulating\\n' | Here: env 'WHO=a b' pwd | hello: ~/proj/build/hello | make: make | make all: make all | " + MAKE_DB,
    )
    t.check(
        "and how its last run went, after its kind",
        run(t, P, "buildpanel;buildrun:Flash;buildwait;builddump:rows"),
        "Flash: flash · done | Sim: simulation · printf 'simulating\\n' | Here: env 'WHO=a b' pwd | hello: ~/proj/build/hello | make: make | make all: make all | " + MAKE_DB,
    )
    t.check("its arguments, each one word", run(t, P, "buildrun:Flash;buildwait;builddump:text"), "|flashing the board|[done in T]")
    t.check("in its folder", run(t, P, "buildrun:Here;buildwait;builddump:text"), "|~/proj/build|[done in T]")
    # (That list alone, as Zed has it, is read too.)
    t.write("bare/.blit/tasks.json", '[ { "label": "Only", "command": "true" } ]\n')
    t.check("a list alone: the tasks; with nothing else, the first is the Run button's", run(t, t.path("bare"), "builddump"), "Tasks: >Only")


def test_a_file_that_is_wrong(t):
    # A file that is wrong says so, as run.json does.
    setup(t)
    B = t.path("bad")

    def said(text):
        t.write("bad/.blit/tasks.json", text)
        out = [l for l in lines(t, B, "builddump") if l.startswith("blit: ")]
        return out[-1] if out else ""

    t.check("not JSON: where", said('{ "tasks": [ \n'), "blit: .blit/tasks.json is not JSON (at line 2, column 1)")
    t.check("no list", said('{ "jobs": [] }\n'), 'blit: .blit/tasks.json has no "tasks" list')
    t.check("a task without its command", said('{ "tasks": [ { "label": "x" } ] }\n'), 'blit: .blit/tasks.json: a task needs a "label" and a "command"')
    t.check(
        "a kind that is none of them",
        said('{ "tasks": [ { "label": "x", "command": "true", "kind": "bake" } ] }\n'),
        'blit: .blit/tasks.json: x\'s kind is one of "flash", "program", "synthesis", "simulation", "gpu-profile"',
    )


def test_variables(t):
    # Variables: the file in front (a name with a space, quotes and a $ in
    # it), its cursor's line and word, what is selected, the folder; each put
    # in as the place it is in needs: bare, in '...', in "...", or as an
    # argument of the list.
    setup(t)
    V = t.path("vars")
    F = t.write("vars/src/it's a \"q\" $x.c", "int a;\nint counter = 0;\n")
    t.write(
        "vars/.blit/tasks.json",
        r"""{ "tasks": [
  { "label": "Bare", "command": "printf '<%s>\\n' ${file} x${line}y" },
  { "label": "Single", "command": "printf '<%s>\\n' 'in ${file} quotes'" },
  { "label": "Double", "command": "printf '<%s>\\n' \"in ${file} quotes\"" },
  { "label": "Args", "command": "printf '<%s>\\n'", "args": ["${fileDirname}", "${fileBasename}", "${fileBasenameNoExtension}", "${line}:${word}", "${workdir}"] },
  { "label": "Picked", "command": "printf '<%s>\\n' \"${selection}\" ${selection}" },
  { "label": "Left", "command": "printf '<%s>\\n' \\${file} \"${HOME}\" ${nothing}" } ] }
""",
    )
    here = "open:%s;key:Down;key:Right;key:Right;key:Right;key:Right" % F
    Fs = "~/vars/src/it's a \"q\" $x.c"  # (as the run prints it, the folder written ~)
    t.check("bare: one word, whatever is in it", run(t, V, here + ";buildrun:Bare;buildwait;builddump:text"), "|<%s>|<x2y>|[done in T]" % Fs)
    t.check("in single quotes", run(t, V, here + ";buildrun:Single;buildwait;builddump:text"), "|<in %s quotes>|[done in T]" % Fs)
    t.check("in double quotes", run(t, V, here + ";buildrun:Double;buildwait;builddump:text"), "|<in %s quotes>|[done in T]" % Fs)
    t.check(
        "in the arguments; its folder, name and name without the extension; the line and the word at the cursor; the folder",
        run(t, V, here + ";buildrun:Args;buildwait;builddump:text"),
        "|<~/vars/src>|<it's a \"q\" $x.c>|<it's a \"q\" $x>|<2:counter>|<~/vars>|[done in T]",
    )
    t.check("what is selected", run(t, V, here + ";key:shift+End;buildrun:Picked;buildwait;builddump:text"), "|<counter = 0;>|<counter = 0;>|[done in T]")
    t.check("nothing selected: empty, still a word", run(t, V, here + ";buildrun:Picked;buildwait;builddump:text"), "|<>|<>|[done in T]")
    t.check("\\${file}, and names that are not blit's, left for the shell", run(t, V, here + ";buildrun:Left;buildwait;builddump:text"), "|<${file}>|<~/home>|[done in T]")


def long_tasks(t):
    """The folder of long tasks (and Talk, which prints an error and waits)."""
    setup(t)
    t.write("long/Makefile", "all:\n\t@echo built\n")
    t.write(
        "long/.blit/tasks.json",
        r"""{ "tasks": [
  { "label": "Sim", "command": "printf 'simulating\\n'; sleep 30", "long": true, "kind": "simulation" },
  { "label": "Talk", "command": "printf 'src/a.c:1:5: error: boom\\n'; sleep 30" },
  { "label": "Quick", "command": "printf 'quick\\n'", "long": true } ] }
""",
    )
    t.write("long/src/a.c", "int a;\n")
    return t.path("long")


def test_long_tasks(t):
    # Long tasks: a tab of their own, which another run leaves alone; asked
    # about before anything ends them once they have run more than 10 s; their
    # time on the Run button and their rows.
    L = long_tasks(t)
    # (Its time as long as make took to start and end: a second or two on a busy machine.)
    t.check("a long task left running while another task runs (and ends)", re.sub(r"running 0:0[0-9]\]", "running 0:0S]", run(t, L, "buildrun:Sim;buildrun:make;buildwait;builddump")), "Tasks: Sim Talk Quick | Make: >make make all compile_commands.json (last: 0) [Sim: running 0:0S]")
    got = run(t, L, "buildrun:Sim;buildrun:make;buildwait;buildrun:make all;buildwait;dump")
    if re.search(r"Sim.*make all", got):
        got = "both tabs"
    t.check("its tab beside the other runs' terminal, which the next run used again", got, "both tabs")
    t.check("run again within 10 s: not asked", run(t, L, "buildrun:Sim;buildrun:Sim;asked"), "nothing asked")
    t.check("run again after more than 10 s: asked first", run(t, L, "buildrun:Sim;buildolder:72;buildrun:Sim;asked"), "Sim has been running for 1:12. End it and run it again?")
    t.check("Stop after more than 10 s: asked first", run(t, L, "buildrun:Sim;buildolder:72;keyof:Stop the build;asked"), "Sim has been running for 1:12. Stop it?")
    t.check("quitting: asked, as for any program still running", run(t, L, "buildrun:Sim;buildrun:make;buildwait;quit;asked"), "1 program is still running in a terminal. Quit and end it?")
    t.check("its time on the Run button", run(t, L, "buildrun:Sim;buildolder:72;problemsdump"), "button: ■ Stop Sim 1:12 | file 0")
    t.check(
        "and on its row (over an hour: hours too)",
        run(t, L, "buildpanel;buildrun:Sim;buildolder:3725;builddump:rows"),
        "Sim: simulation · running… 1:02:05 | Talk: printf 'src/a.c:1:5: error: boom\\n'; sleep 30 | Quick: printf 'quick\\n' | make: make | make all: make all | " + MAKE_DB,
    )
    t.check(
        "its row with its time while another run is the last",
        run(t, L, "buildpanel;buildrun:Sim;buildolder:65;buildrun:make;buildwait;builddump:rows"),
        "Sim: simulation · running… 1:05 | Talk: printf 'src/a.c:1:5: error: boom\\n'; sleep 30 | Quick: printf 'quick\\n' | make: done | make all: make all | " + MAKE_DB,
    )
    got = run(t, L, "buildrun:Sim;frame;tickdump")
    if re.fullmatch(r"[0-9]+", got) and int(got) <= 1001:
        got = "within a second"
    t.check("drawn again within a second while it runs and blit is in front", got, "within a second")
    t.check("behind another window: nothing ticks", run(t, L, "buildrun:Sim;frame;blur;tickdump"), "-1")
    got = run(t, L, "buildrun:Sim;frame;blur;focus;tickdump")
    if re.match(r"[0-9]", got):
        got = "ticks"
    t.check("in front again: it does", got, "ticks")
    t.check("no long task: nothing ticks", run(t, L, "buildrun:make;buildwait;frame;tickdump"), "-1")
    t.check("a long task that ends: its tab stays, saying how", run(t, L, "buildrun:Quick;buildwait;builddump"), "Tasks: Sim Talk >Quick | Make: make make all compile_commands.json (last: 0) [Quick: ended 0]")


def test_stop(t):
    # Stop: the program ends, its tab stays with what it wrote (saying it was
    # stopped), and so do its problems; it is no failure. (Talk's error line
    # waited for before Stop: it is what the run keeps.)
    L = long_tasks(t)
    talked = "buildrun:Talk;buildtextwait:boom;keyof:Stop the build;buildwait"
    t.check("Stop keeps the text, and says so", run(t, L, talked + ";builddump:text"), "|src/a.c:1:5: error: boom|[stopped after T]")
    t.check("and the problems", run(t, L, talked + ";problemsdump"), "button: ▶ Talk · 1 error | Talk 1 · stopped | file src/a.c | >E 1:5 boom")
    got = run(t, L, talked + ";builddump")
    if re.search(r"\(last: .*\) \(stopped\)$", got):
        got = "stopped"
    t.check("the run: stopped", got, "stopped")
    t.check(
        "its row says so",
        run(t, L, "buildpanel;" + talked + ";builddump:rows"),
        "Sim: simulation · printf 'simulating\\n'; sleep 30 | Talk: stopped | Quick: printf 'quick\\n' | make: make | make all: make all | " + MAKE_DB,
    )
    t.check(
        "a long task stopped within 10 s: not asked, its tab kept",
        run(t, L, "buildrun:Sim;buildtextwait:simulating;keyof:Stop the build;buildwait;builddump"),
        "Tasks: >Sim Talk Quick | Make: make make all compile_commands.json (last: 130) (stopped) [Sim: stopped]",
    )


def test_the_problems_tab_by_run(t):
    # The Problems tab lists each open run's problems under a heading of its
    # own (its name, how many, how it goes), the runs in the order they came: a
    # long task's stay while another task runs. Its group goes when its tab is
    # closed; run again, its new problems take its place. One that failed with
    # none says so in its place. F8 goes through them all, in that order.
    setup(t)
    G = t.path("groups")
    t.write("groups/a.c", "int a;\n")
    t.write("groups/tb.sv", "module tb;\nendmodule\n")
    t.write("groups/Makefile", 'all:\n\t@echo "a.c:1:5: error: boom"; exit 1\n')
    # (Each run of Sim says which it is; a line after its error lets it be
    # taken, not held for lines that may join it.)
    t.write(
        "groups/sim.sh",
        r"""n=$(cat runs 2>/dev/null || echo 0)
n=$((n + 1))
echo $n >runs
printf 'tb.sv:%s:1: error: sim run %s\nsimulating\n' $n $n
sleep 30
""",
    )
    t.write(
        "groups/.blit/tasks.json",
        """{ "tasks": [
  { "label": "Sim", "command": "sh sim.sh", "long": true, "kind": "simulation" },
  { "label": "Lint", "command": "exit 3", "long": true } ] }
""",
    )

    def groups(script):
        if os.path.exists(t.path("groups/runs")):
            os.remove(t.path("groups/runs"))
        return run(t, G, script)

    sim1 = "buildrun:Sim;problemswait:sim run 1;buildrun:make;buildwait"  # (Sim's error taken before make runs)
    t.check(
        "a long task's problems stay while another task runs, each run's under its heading",
        groups(sim1 + ";problemsdump"),
        "button: ▶ make · 1 error | Sim 1 · running… | file tb.sv | >E 1:1 sim run 1 |  | make 1 · failed (exit 2) | file a.c | E 1:5 boom",
    )
    t.check(
        "run again: its new problems in its place",
        groups(sim1 + ";buildrun:Sim;problemswait:sim run 2;problemsdump"),
        "button: ■ Stop Sim 0:00 · 1 error | Sim 1 · running… | file tb.sv | >E 2:1 sim run 2 |  | make 1 · failed (exit 2) | file a.c | E 1:5 boom",
    )
    # (A tab closed is forgotten as it closes: settle takes in whatever follows.)
    t.check(
        "a run's tab closed: its problems go with it",
        groups(sim1 + ";command:Go to the split below;command:Close the tab;settle;problemsdump"),
        "button: ▶ make | Sim 1 · running… | file tb.sv | >E 1:1 sim run 1",
    )
    t.check(
        "one that failed with none: why, under its heading",
        groups("buildrun:Lint;buildwait;" + sim1 + ";problemsdump"),
        "button: ▶ make · 1 error | Lint · failed (exit 3) | no problem found in its output |  | Sim 1 · running… | file tb.sv | >E 1:1 sim run 1 |  | make 1 · failed (exit 2) | file a.c | E 1:5 boom",
    )
    if os.path.exists(t.path("groups/runs")):
        os.remove(t.path("groups/runs"))
    got = "".join(l + "/" for l in lines(t, G, sim1 + ";key:F8;key:F8;key:F8;key:shift+F8") if "Problem " in l)
    t.check(
        "F8 and Shift+F8 go through every run's, in their order",
        got,
        "blit: Problem 1 of 2: sim run 1/blit: Problem 2 of 2: boom/blit: Problem 1 of 2: sim run 1/blit: Problem 2 of 2: boom/",
    )
    # (Sim still running: the bar's progress says so, after its symbol, the font's ⟳ or another.)
    t.check("the status bar counts them all", re.sub(r"^(untitled \| )\S+ ", r"\1@ ", groups(sim1 + ";frame;statusdump")), "untitled | @ Sim × 2 ▲ 0 Ln 1, Col 1 Spaces: 4 LF Plain text")


def test_build_start_and_done(t):
    # BuildStart and BuildDone: the task's name (as the pattern is matched
    # against), kind and command; how it went, its problems and whether it was
    # stopped.
    L = long_tasks(t)
    events = t.write(
        "events.lua",
        """blit.opt.lsp.enabled = false
blit.opt.git.enabled = false
blit.on("BuildStart", function(e) print("start " .. e.match .. " " .. e.data.name .. " [" .. e.data.kind .. "] " .. e.data.command) end)
blit.on("BuildDone", { pattern = "T*" }, function(e)
  local d = e.data
  print("done " .. d.name .. " [" .. d.kind .. "] " .. d.status .. " " .. d.errors .. " " .. d.warnings .. " " .. tostring(d.stopped) .. " " .. type(d.seconds))
end)
""",
    )
    t.check("BuildStart", run(t, L, "buildrun:Sim", init=events), "blit: start Sim Sim [simulation] printf 'simulating\\n'; sleep 30")
    got = run(t, L, "buildrun:Talk;buildtextwait:boom;keyof:Stop the build;buildwait", init=events)
    if re.fullmatch(r"blit: done Talk \[\] .* 1 0 true number", got):
        got = "stopped, 1 error"
    t.check("BuildDone: the status, errors, warnings, stopped", got, "stopped, 1 error")
    # Its tab closed while it runs: it is hung up on with the tab, so it ends
    # then, stopped, with no exit status (-1); and the Run button runs again,
    # not left on a Stop with nothing to stop. (The error it printed is still
    # held for lines that may join it when the tab goes: not counted.)
    closed = "buildrun:Talk;buildtextwait:boom;command:Go to the split below;command:Close the tab;settle"
    got = run(t, L, closed, init=events)
    if got == "blit: done Talk [] -1 0 0 true number":
        got = "stopped, no status"
    t.check("BuildDone: its tab closed while it runs", got, "stopped, no status")
    t.check("its tab closed while it runs: the Run button runs again", run(t, L, closed + ";progressdump"), "button: ▶ Talk | row: ")
    t.check("BuildDone for another name: not this pattern's", run(t, L, "buildrun:Quick;buildwait", init=events), "blit: start Quick Quick [] printf 'quick\\n'")
    t.write("t2/.blit/tasks.json", '{ "tasks": [ { "label": "Tfail", "command": "printf \\"x.c:2:1: warning: w\\\\n\\"; exit 3", "kind": "program" } ] }\n')
    t.write("t2/x.c", "a\nb\n")
    t.check("a task that fails", run(t, t.path("t2"), "buildrun:Tfail;buildwait", init=events), "blit: done Tfail [program] 3 0 1 false number")


def stub(path, said):
    with open(path, "w") as f:
        f.write('#!/bin/sh\nfor a in "$@"; do printf "%%s|" "$a"; done >>"%s"\nprintf "\\n" >>"%s"\n' % (said, said))
    os.chmod(path, 0o755)


def stub_gdbus(path, said):
    # (gdbus's stand-in refuses, as gdbus does, an argument after the method
    # that starts with "-": it takes it for an option and sends nothing.)
    with open(path, "w") as f:
        f.write(
            """#!/bin/sh
m=
for a in "$@"; do
    [ -n "$m" ] && case "$a" in -*) echo "gdbus: unknown option $a" >>"%(said)s"; exit 1 ;; esac
    [ "$a" = --method ] && m=1
done
for a in "$@"; do printf "%%s|" "$a"; done >>"%(said)s"
printf "\\n" >>"%(said)s"
"""
            % {"said": said}
        )
    os.chmod(path, 0o755)


def test_the_notification(t):
    # The notification: handed to the system only when blit is behind another
    # window (and not for a run stopped from blit), with the program found on
    # PATH: a stand-in that writes down its words.
    setup(t)
    N = t.path("notify")
    os.makedirs(t.path("stub"))
    os.makedirs(t.path("stub2"))
    t.write(
        "notify/.blit/tasks.json",
        r"""{ "tasks": [
  { "label": "It's flashed", "command": "printf 'x.c:1:1: error: e\\n'; exit 2", "kind": "flash" },
  { "label": "Fine", "command": "true" } ] }
""",
    )
    t.write("notify/x.c", "a\n")
    said = t.path("said")
    if t.mac:
        stub(t.path("stub/osascript"), said)
    else:
        stub_gdbus(t.path("stub/gdbus"), said)
        stub(t.path("stub2/notify-send"), said)

    def heard(path, script, init=None):
        """What the stand-in was given (once notifywait has seen it end), a line each after "/"; or nothing."""
        if os.path.exists(said):
            os.remove(said)
        lines(t, N, script + ";notifywait", init=init, env={"PATH": path})
        if not os.path.exists(said):
            return "nothing"
        with open(said) as f:
            return "".join(re.sub(r"[0-9][0-9.]* (?:µs|ms|s)\b", "T", l, count=1) + "/" for l in f.read().split("\n")[:-1])

    if t.mac:
        said_failed = "-e|on run argv|-e|display notification (item 2 of argv) with title (item 1 of argv)|-e|end run|It's flashed|Failed with exit code 2 after T · 1 error|/"
        said_done = "-e|on run argv|-e|display notification (item 2 of argv) with title (item 1 of argv)|-e|end run|Fine|Done in T|/"
    else:
        said_failed = "call|--session|--dest|org.freedesktop.Notifications|--object-path|/org/freedesktop/Notifications|--method|org.freedesktop.Notifications.Notify|'blit'|0|'blit'|'It\\'s flashed'|'Failed with exit code 2 after T · 1 error'|['default', 'Show']|{}|int32 -1|/"
        said_done = "call|--session|--dest|org.freedesktop.Notifications|--object-path|/org/freedesktop/Notifications|--method|org.freedesktop.Notifications.Notify|'blit'|0|'blit'|'Fine'|'Done in T'|['default', 'Show']|{}|int32 -1|/"
    stubs = t.path("stub")
    t.check("a task that ends behind another window: the system told", heard(stubs, "blur;buildrun:It's flashed;buildwait"), said_failed)
    t.check("one that went well", heard(stubs, "blur;buildrun:Fine;buildwait"), said_done)
    t.check("in front: nothing", heard(stubs, "buildrun:Fine;buildwait"), "nothing")
    t.check("in front again: nothing", heard(stubs, "blur;focus;buildrun:Fine;buildwait"), "nothing")
    quiet = t.write("quiet.lua", "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.build.notify = false\n")
    t.check("build.notify off: nothing", heard(stubs, "blur;buildrun:Fine;buildwait", init=quiet), "nothing")
    if not t.mac:
        t.check("no gdbus: notify-send", heard(t.path("stub2"), "blur;buildrun:Fine;buildwait"), "--app-name=blit|--icon=blit|--|Fine|Done in T|/")
        # gdbus there, and failing (no session bus, or nothing on it that shows them): notify-send too.
        os.makedirs(t.path("stub3"))
        t.write("stub3/gdbus", "#!/bin/sh\nexit 1\n", 0o755)
        stub(t.path("stub3/notify-send"), said)
        t.check("gdbus failing: notify-send", heard(t.path("stub3"), "blur;buildrun:Fine;buildwait"), "--app-name=blit|--icon=blit|--|Fine|Done in T|/")
    # None of them installed: said in the window, once, naming the one it would
    # use and this machine.
    tool = "osascript" if t.mac else "notify-send"
    bare = t.path("bare")
    subprocess.run(["sh", "-c", '. "$1/without.sh" && without "$2" osascript gdbus notify-send', "sh", t.here, bare], check=True)
    out = lines(t, N, "blur;buildrun:Fine;buildwait;buildrun:Fine;buildwait;notifywait", env={"PATH": bare})
    got = "/".join(l for l in out if "no system notification" in l)
    t.check("none to tell the system with: said, once", got, "blit: %s is not installed on %s: no system notification when a run ends (build.notify in Settings)" % (tool, t.machine))
