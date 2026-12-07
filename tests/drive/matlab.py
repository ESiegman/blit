"""MATLAB (milestone 25), with no MATLAB here: .m files told from
Objective-C's by their first line; gc's comments; the name in the status
bar; the outline and folds where the grammar is installed (blit
--install-grammar matlab); the language server's preset, told the MATLAB
found on PATH (a stand-in MATLAB/R2099a/bin/matlab); the Build tab's
MATLAB tasks; a run's errors and warnings as problems at the file and line
they name, and its figures in the Plots tab (tests/fake-matlab.sh stands
in for `matlab -batch`, as MATLAB would print and leave them); run.json's
"matlab" statement; a MAT-file's variables as a table (tests/matlab,
made by its make.py), opened into with Enter and left with Backspace; a
live script (.mlx) as its code, read only.
"""

import json
import os
import re
import shutil
import struct
import subprocess
import sys

import drive

OFF = "blit.opt.git.enabled = false\nblit.opt.editor.restore = false\n"
INIT = OFF + "blit.opt.lsp.enabled = false\nblit.opt.editor.modal = false\n"
FIX = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "matlab")

# A PNG of one red pixel (a figure MATLAB "exported").
PNG = bytes.fromhex("89504e470d0a1a0a0000000d4948445200000001000000010806000000"
                    "1f15c4890000000d49444154789c63f8cfc0f01f0005000201e5274ade0000000049454e44ae426082")

# What MATLAB (R2026b) prints of a run that warns, then fails in a
# package's function called from a function called from the script: each
# error between "{" and "}", each warning's line between "[" and "]", each
# of those followed by a backspace (for MATLAB's own window, to colour
# them); a caret under the code of each frame.
FAILED = (
    "[\bWarning: Solving slowly.]\b \n"
    "[\b> In solve (line 2)]\b \n"
    "[\bIn main (line 2)]\b \n"
    "{\bError using pkg.helper (line 2)\n"
    "Something went wrong in the helper.\n"
    "\n"
    "Error in solve (line 3)\n"
    "  y = pkg.helper(x);\n"
    "      ^^^^^^^^^^^^^\n"
    "Error in main (line 2)\n"
    "x = solve(2);\n"
    "    ^^^^^^^^\n"
    "}\b \n"
)

# A syntax error, as MATLAB prints it where the file's path is long: the
# "Error: File:" line wrapped, the path and its line and column each on
# their own (as it is from a test's folder).
BAD = (
    "{\bError: File:\n"
    "%s\n"
    "Line: 1 Column: 8\n"
    "Unexpected '2' in parentheses. When creating a matrix, use square brackets [].\n"
    "}\b \n"
)


def setup(t):
    """init.lua's, a scratch data folder (no grammars) and home, and a
    MATLAB on PATH: bin/matlab, a link to MATLAB/R2099a/bin/matlab (the
    stand-in), as a MATLAB installed puts one."""
    t.real_data = os.environ.get("XDG_DATA_HOME", "")
    t.init(INIT)
    for d in ("data", "home", "bin", "MATLAB/R2099a/bin"):
        os.makedirs(t.path(d), exist_ok=True)
    shutil.copy(os.path.join(t.here, "fake-matlab.sh"), t.path("MATLAB/R2099a/bin/matlab"))
    os.chmod(t.path("MATLAB/R2099a/bin/matlab"), 0o755)
    os.symlink(t.path("MATLAB/R2099a/bin/matlab"), t.path("bin/matlab"))
    t.env.update({"HOME": t.path("home"), "XDG_DATA_HOME": t.path("data"), "PATH": t.path("bin") + ":/usr/bin:/bin", "FAKE_MATLAB_LOG": t.path("matlab.log"),
                  "FAKE_MATLAB_PY": os.path.join(t.here, "fake-matlab-session.py")})


def project(t):
    """A MATLAB project: a script calling a function calling a package's,
    what MATLAB prints of its run (FAILED), a syntax error's script, and a
    script that draws a figure."""
    t.write("p/main.m", "% Solves it.\nx = solve(2);\n")
    t.write("p/solve.m", "function y = solve(x)\n  warning(\"solve:slow\", \"Solving slowly.\");\n  y = pkg.helper(x);\nend\n")
    t.write("p/+pkg/helper.m", "function y = helper(x)\n  error(\"Something went wrong in the helper.\");\nend\n")
    t.write("p/main.out", FAILED)
    t.write("p/main.status", "1\n")
    t.write("p/bad.m", "x = (1 2)\n")
    t.write("p/bad.out", BAD % t.path("p/bad.m"))
    t.write("p/bad.status", "1\n")
    t.write("p/waves.m", "x = linspace(0, 2*pi);\nplot(x, sin(x));\n")
    with open(t.path("p/waves.png"), "wb") as f:
        f.write(PNG)
    return t.path("p")


def run(t, script, file=None, init=None, size="1400x800", n=1):
    """The last line the run printed (the last n, joined by " ;; "), the
    test's folder written @ and "blit: " left off."""
    e = {"BLIT_INIT": init} if init else None
    out = [re.sub(r"^blit: ", "", l.replace(os.path.realpath(t.dir), "@").replace(t.dir, "@")) for l in t.once(script, *([file] if file else []), size=size, env=e)]
    return " ;; ".join(out[-n:]) if out else ""


def language(t, file):
    return run(t, "frame;lua:print('[' .. (blit.info(0).language or '') .. ']')", file)


def logged(t):
    """What the stand-in was asked to run: its folder, its statement, MATLABPATH's first."""
    try:
        with open(t.path("matlab.log")) as f:
            lines = f.read().splitlines()
    except OSError:
        return "nothing"
    out = []
    for l in lines:
        where, statement, path = l.split("|", 2)
        out.append("%s | %s | %s" % (where.replace(os.path.realpath(t.dir), "@"), statement, path.split(":")[0].replace(os.path.realpath(t.dir), "@").replace(t.dir, "@")))
    return " ;; ".join(out)


def test_which_language(t):
    setup(t)
    files = {
        "script.m": "% A script.\nx = 1;\n",
        "fn.m": "function y = f(x)\n  y = x;\nend\n",
        "cls.m": "classdef Shape < handle\nend\n",
        "bare.m": "x = [1 2 3];\n",
        "objc.m": "#import <Foundation/Foundation.h>\n",
        "iface.m": "@interface Foo : NSObject\n@end\n",
        "cmain.m": "int main() {}\n",
        "line.m": "// a comment\n",
        "empty.m": "",
    }
    got = ""
    for name, text in files.items():
        got += " %s%s" % (name, language(t, t.write("w/" + name, text)))
    t.check(".m: MATLAB's, or Objective-C's (C to blit) by its first line", got,
            " script.m[matlab] fn.m[matlab] cls.m[matlab] bare.m[matlab] objc.m[c] iface.m[c] cmain.m[c] line.m[c] empty.m[matlab]")
    line = run(t, "frame;statusdump", t.path("w/script.m"))
    t.check("its name in the status bar", line[line.rfind(" LF ") + 4:] if " LF " in line else line, "MATLAB (no colours)")
    modal = t.write("modal.lua", INIT.replace("modal = false", "modal = true"))
    got = run(t, "text:j;text:g;text:c;text:c;vimdump", t.path("w/script.m"), modal)
    t.check("gc: %", got[got.rfind(" | ") + 3:], "% x = 1;")


def test_server(t):
    # matlab-language-server, the first on PATH: the preset for .m files,
    # and told the MATLAB on PATH as MATLAB.installPath, its usage data
    # off (a stand-in for it, the test server asking for those).
    setup(t)
    fake = os.path.join(os.path.dirname(t.binary), "blit_fakelsp")
    if not os.access(fake, os.X_OK):
        raise AssertionError("no %s" % fake)
    t.write("bin/matlab-language-server", '#!/bin/sh\nexec "%s" --section MATLAB.installPath --section MATLAB.telemetry --configured "%s" --name m\n' % (fake, t.path("configured")), 0o755)
    P = project(t)
    t.write("p/buildfile.m", "function plan = buildfile\nplan = buildplan(localfunctions);\nend\n")
    on = t.write("on.lua", OFF + "blit.opt.editor.modal = false\n")
    info = subprocess.run([t.binary, "--info", P + "/main.m"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, env=dict(t.env, BLIT_INIT=on), text=True).stdout
    t.check("the preset", "".join(re.sub(r"  \(.*", "", l[len(re.match(r"lsp +", l).group(0)):]) for l in info.split("\n") if re.match(r"lsp +", l)), "matlab-language-server")
    b = t.blit(P + "/main.m", size="1400x800", env={"BLIT_INIT": on})
    b("workdir:%s;frame;lspsettle;lspwait" % P)
    drive.wait_for(lambda: os.path.exists(t.path("configured")) and len(open(t.path("configured")).read().splitlines()) >= 2)
    said = open(t.path("configured")).read() if os.path.exists(t.path("configured")) else ""
    t.check("told the MATLAB found, and no usage data", " ;; ".join(said.replace(os.path.realpath(t.dir), "@").splitlines()[:2]),
            'MATLAB.installPath = "@/MATLAB/R2099a" ;; MATLAB.telemetry = false')
    b.close()


def test_settings_as_a_table(t):
    # The manual's settings, as a Lua user writes them: a table, not JSON.
    setup(t)
    fake = os.path.join(os.path.dirname(t.binary), "blit_fakelsp")
    t.write("bin/matlab-language-server", '#!/bin/sh\nexec "%s" --section MATLAB.indexWorkspace --section MATLAB.telemetry --configured "%s" --name m\n' % (fake, t.path("configured")), 0o755)
    P = project(t)
    on = t.write("on.lua", OFF + "blit.opt.editor.modal = false\n"
                 'blit.opt.lsp.servers["matlab-language-server"] = { settings = { MATLAB = { indexWorkspace = true } } }\n')
    b = t.blit(P + "/main.m", size="1400x800", env={"BLIT_INIT": on})
    b("workdir:%s;frame;lspsettle;lspwait" % P)
    drive.wait_for(lambda: os.path.exists(t.path("configured")) and len(open(t.path("configured")).read().splitlines()) >= 2)
    said = open(t.path("configured")).read() if os.path.exists(t.path("configured")) else ""
    t.check("the table's setting, and the preset's beside it", " ;; ".join(said.splitlines()[:2]), "MATLAB.indexWorkspace = true ;; MATLAB.telemetry = false")
    b.close()


def test_one_server_for_a_project(t):
    # A MATLAB each (1.5 GB, a licence's seat): one server for the project,
    # whatever folder a file is in: a package's, a subfolder of tests, with
    # nothing marking the project (no buildfile, no .git) but the folder
    # worked in. And the MATLAB its server started (a stand-in that ignores
    # SIGTERM, as one did) does not outlive blit.
    setup(t)
    fake = os.path.join(os.path.dirname(t.binary), "blit_fakelsp")
    os.symlink(shutil.which("sleep") or "/bin/sleep", t.path("MATLAB_fake"))  # (a copy of a system program is not run on a Mac)
    # (In a session of its own, as MATLAB is: what ends blit's group does not end it.)
    detach = "import os, signal, sys; os.setsid(); signal.signal(signal.SIGTERM, signal.SIG_IGN); os.execv(sys.argv[1], sys.argv[1:])"
    t.write("bin/matlab-language-server", "#!/bin/sh\n\"%s\" -c '%s' \"%s\" 300 &\necho $! >> \"%s\"\nexec \"%s\" --name m\n" % (sys.executable, detach, t.path("MATLAB_fake"), t.path("pids"), fake), 0o755)
    P = project(t)
    t.write("p/tests/tMain.m", "% A test.\nassert(true)\n")
    on = t.write("on.lua", OFF + "blit.opt.editor.modal = false\n")
    b = t.blit(P + "/main.m", size="1400x800", env={"BLIT_INIT": on})
    got = b("workdir:%s;frame;lspsettle;lspwait;open:%s/tests/tMain.m;lspwait;open:%s/+pkg/helper.m;lspwait;lspdump" % (P, P, P))
    t.check("one server, at the folder worked in", [l.split(" |")[0] for l in got if "matlab-language-server" in l][-1:], ["matlab-language-server p 3"])
    b.close()
    pids = [int(p) for p in open(t.path("pids")).read().split()] if os.path.exists(t.path("pids")) else []
    t.check("one MATLAB started", len(pids), 1)

    def alive():
        out = []
        for pid in pids:
            try:
                os.kill(pid, 0)
                out.append(pid)
            except OSError:
                pass
        return out

    drive.wait_for(lambda: not alive(), seconds=12)
    t.check("and it is gone after blit, though it ignored SIGTERM", alive(), [])


def test_tasks(t):
    # The Build tab's MATLAB tasks: a folder of scripts runs the file in
    # front; one with a buildfile builds with buildtool and tests; a
    # folder of Objective-C's .m files has none.
    setup(t)
    P = project(t)
    t.write("b/buildfile.m", "function plan = buildfile\nplan = buildplan(localfunctions);\nend\n")
    t.write("b/tests/tAdd.m", "% A test.\nassert(1 + 1 == 2)\n")
    t.write("o/main.m", "#import <Foundation/Foundation.h>\nint main() { return 0; }\n")
    tasks = "lua:for _, k in ipairs(blit.build.tasks()) do if k.system == 'MATLAB' then print(k.name .. ' = ' .. k.cmd) end end"
    t.check("scripts: Run the file", run(t, "workdir:%s;frame;buildsettle;builddump" % P), "MATLAB: >Run the file")
    t.check("a buildfile: buildtool, the file, the tests", run(t, "workdir:%s;frame;buildsettle;builddump" % t.path("b")), "MATLAB: >Build Run the file Test")
    t.check("their commands", run(t, "workdir:%s;frame;buildsettle;%s" % (t.path("b"), tasks), n=3),
            "Build = matlab -batch buildtool ;; Run the file = cd ${fileDirname} && matlab -batch '${fileBasenameNoExtension}; if exist(\"blit_figures\", \"file\"), blit_figures, end' ;; Test = matlab -batch 'r = runtests('\\''IncludeSubfolders'\\'', true); assert(~isempty(r), '\\''No tests ran: runtests found none (test*.m, *Test.m)'\\''); assertSuccess(r)'")
    t.check("Objective-C's .m files: none", run(t, "workdir:%s;frame;buildsettle;builddump" % t.path("o")), "nothing")


def test_problems(t):
    # A run's warnings and errors at the file and line they name: the
    # warning at its first frame, the error where it was raised (a
    # package's function, +pkg/helper.m); a syntax error at its column.
    setup(t)
    P = project(t)
    got = run(t, "workdir:%s;frame;buildsettle;buildrun:Run the file;buildwait;problemsdump" % P, P + "/main.m")
    t.check("a warning, and an error in a package's function", got,
            "button: ▶ Run the file · 1 error | Run the file 2 · failed (exit 1) | file solve.m | >W 2 Solving slowly. | file +pkg/helper.m | E 2 Something went wrong in the helper.")
    t.check("run in the file's folder, the figures sent after it, blit's helper on MATLABPATH", logged(t), "@/p | main; if exist(\"blit_figures\", \"file\"), blit_figures, end | @/cache/matlab")
    got = run(t, "workdir:%s;frame;buildsettle;buildrun:Run the file;buildwait;problemsdump" % P, P + "/bad.m")
    t.check("a syntax error (its place wrapped over lines): its line and column", got,
            "button: ▶ Run the file · 1 error | Run the file 1 · failed (exit 1) | file bad.m | >E 1:8 Unexpected '2' in parentheses. When creating a matrix, use square brackets [].")


def test_figures(t):
    # The figures a run leaves open: in the Plots tab (blit_figures, on
    # MATLABPATH, exports each into BLIT_PLOTS once the statement is done).
    setup(t)
    P = project(t)
    got = run(t, "workdir:%s;frame;buildsettle;buildrun:Run the file;buildwait;plotswait:1;frame;plotsdump" % P, P + "/waves.m")
    t.check("the run's figure, in the Plots tab", got, "1 plots >Figure 1: waves")
    helper = [os.path.join(r, f) for r, _, fs in os.walk(t.path("cache")) for f in fs if f == "blit_figures.m"]
    t.check("(blit_figures.m, written into blit's cache)", [h.replace(t.dir, "@") for h in helper], ["@/cache/matlab/blit_figures.m"])


def test_kept_running(t):
    # MATLAB kept running for the runs while a MATLAB file or project is
    # open (MATLAB takes its time to start): started in the background, and
    # a run of `matlab -batch` run in it once it is ready (or waited for while
    # it starts), as it would be in a MATLAB of its own; none where nothing
    # of MATLAB's is open, or when blit.opt.matlab.session is false; gone a
    # while (BLIT_MATLAB_IDLE_MS) after the last MATLAB file is closed.
    setup(t)
    P = project(t)
    os.makedirs(t.path("none"), exist_ok=True)
    kept = {"BLIT_MATLAB_SESSION": None, "BLIT_MATLAB_IDLE_MS": "300", "FAKE_MATLAB_START": "3"}
    def go(script, *files, init=None, n=1):
        e = dict(kept, **({"BLIT_INIT": init} if init else {}))
        out = [re.sub(r"^blit: ", "", l.replace(os.path.realpath(t.dir), "@").replace(t.dir, "@")) for l in t.once(script, *files, size="1400x800", env=e)]
        return " ;; ".join(out[-n:])
    t.check("a MATLAB file open: started, then ready; the run's problems as a MATLAB of its own would have them",
            go("workdir:%s;frame;matlabdump;matlabwait;matlabdump;buildsettle;buildrun:Run the file;buildwait;problemsdump" % P, P + "/main.m", n=3),
            "matlab: starting ;; matlab: ready ;; button: ▶ Run the file · 1 error | Run the file 2 · failed (exit 1) | file solve.m | >W 2 Solving slowly. | file +pkg/helper.m | E 2 Something went wrong in the helper.")
    t.check("run in it, in the file's folder", logged(t), "kept @/p | main; if exist(\"blit_figures\", \"file\"), blit_figures, end | @/cache/matlab")
    os.remove(t.path("matlab.log"))
    got = go("workdir:%s;frame;buildsettle;buildrun:Run the file;buildwait;plotswait:1;frame;plotsdump" % P, P + "/waves.m")
    t.check("a run while it starts: waits for it; its figures in the Plots tab", (got, logged(t).split(" | ")[0]), ("1 plots >Figure 1: waves", "kept @/p"))
    t.check("the folder a MATLAB project, no file open: kept running too", go("workdir:%s;frame;buildsettle;frame;matlabdump" % P), "matlab: starting")
    t.check("nothing of MATLAB's open: none", go("workdir:%s;frame;buildsettle;frame;matlabdump" % t.path("none")), "matlab: none")
    off = t.write("off.lua", INIT + "blit.opt.matlab.session = false\n")
    t.check("blit.opt.matlab.session = false: none", go("workdir:%s;frame;matlabdump" % P, P + "/main.m", init=off), "matlab: none (wanted)")
    t.write("q/a.m", "x = 1;\n")
    t.check("the last MATLAB file closed: gone a while after", go("workdir:%s;frame;matlabwait;matlabdump;key:cmd+w;frame;wait:600;frame;matlabdump" % t.path("none"), t.path("q/a.m"), n=2),
            "matlab: ready ;; matlab: none")


def test_run_configuration(t):
    # run.json's "matlab": the statement, run by the MATLAB found, its
    # figures sent after it.
    setup(t)
    P = project(t)
    t.write("p/.blit/run.json", '{ "configurations": [ { "name": "solve it", "matlab": "main;" }, { "name": "with args", "matlab": "waves", "args": ["-nojvm"] } ] }\n')
    t.check("before the folder's own tasks", run(t, "workdir:%s;frame;buildsettle;builddump" % P), "Run: >solve it with args | MATLAB: Run the file")
    run(t, "workdir:%s;frame;buildsettle;buildrun;buildwait;buildrun:with args;buildwait" % P)
    t.check("each run: the statement, the figures after it", logged(t), "@/p | main; if exist(\"blit_figures\", \"file\"), blit_figures, end | @/cache/matlab ;; @/p | waves; if exist(\"blit_figures\", \"file\"), blit_figures, end | @/cache/matlab")
    t.check("Debug and Profile: MATLAB, -batch and the statement", run(t, "workdir:%s;frame;buildsettle;buildrun:with args;buildwait;runconfdump" % P).split(" | ")[1],
            "debug: matlab -batch 'waves; if exist(\"blit_figures\", \"file\"), blit_figures, end' -nojvm in p")


def test_debugged_by_matlab(t):
    # F5 on a MATLAB run configuration: MATLAB's own debugger in the Debug
    # tab, through blit's adapter (blit --matlab-dap) and a MATLAB of its
    # own at its prompt: the breakpoints in .m files set by dbstop, the
    # exceptions chosen by dbstop if (errors by default), then the
    # statement. Stopped: dbstack's frames, the frame's workspace (another
    # frame's after dbup), dbstep, and dbcont to the error it stops at; the
    # run's end once it is back at >>.
    setup(t)
    P = project(t)
    t.write("p/dbg.m", "function y = dbg(x)\n  a = x * 2;\n  y = inner(a);\nend\n")
    t.write("p/inner.m", "function z = inner(a)\n  b = a + 1;\n  error('bad value %d', b);\nend\n")
    t.write("p/.blit/run.json", '{ "configurations": [ { "name": "solve it", "matlab": "dbg(1);" } ] }\n')
    env = {"FAKE_MATLAB_LINES": t.path("lines.log")}
    got = [l for l in t.once("workdir:%s;frame;buildsettle;open:%s/inner.m;break:2;debugpanel;frame;debugrows:Configuration:2;command:Start or continue debugging;debugwait:stopped;frame;debugdump;"
                             "debugpick:stack:2;debugwait:answers;frame;debugrows:Variables:4;command:Step over;debugwait:stopped;frame;debugdump;"
                             "command:Start or continue debugging;debugwait:stopped;frame;debugdump;command:Start or continue debugging;debugwait:idle;frame;debugdump" % (P, P),
                             P + "/main.m", size="1400x800", env=env)]
    t.check("the Debug tab: MATLAB's debugger; stopped at the breakpoint; the caller's frame; a step; the error; the end", [re.sub(r"^blit: ", "", l) for l in got[-8:]], [
        "Configuration | solve it (run.json) · MATLAB's",
        "MATLAB debugs solve it, stopping at 1 breakpoint: its stack, variables and stepping in the Debug tab",
        "stopped (breakpoint); stack: inner@2 dbg@3; vars: a=2; output: 2   b = a + 1;",
        "Variables | ▾ Workspace | x = 1  (double) | a = 2  (double)",
        "stopped (step); stack: inner@3 dbg@3; vars: a=2 b=3; output: 2   b = a + 1; | 3   error('bad value %d', b);",
        "stopped (exception: Error using inner (line 3)",
        "bad value 3); stack: inner@3 dbg@3; vars: a=2 b=3; output: 3   error('bad value %d', b); | Error using inner (line 3) | bad value 3 | ",
        "idle; output:  | Error using inner (line 3) | bad value 3 | [exited with code 1]"])
    lines = [l[5:].replace(os.path.realpath(t.dir), "@").replace(t.dir, "@") for l in open(t.path("lines.log")).read().splitlines()] if os.path.exists(t.path("lines.log")) else []
    t.check("what MATLAB was told: the breakpoints, the exceptions, the statement, then each step", [l for l in lines if not l.startswith("blit_session('ask'")], [
        "dbclear('in', '@/p/inner.m');", "dbstop('in', '@/p/inner.m', 'at', '2');",
        "dbstop if error", "dbclear if caught error", "dbclear if warning", "dbclear if naninf",
        "eval(blit_session('eval', 'run')); blit_session('done', 0);", "dbup", "dbstep", "dbcont", "dbcont", "exit"])


def test_profiled_by_matlab(t):
    # Record on a MATLAB run configuration: MATLAB's own profiler around the
    # statement, not a native one's on its launcher; what it timed (as
    # blit_profile writes profile('info'): the stand-in's orbit.profile.json)
    # as a profile: the call tree, each function's own time, each line's.
    setup(t)
    P = project(t)
    t.write("p/orbit.m", "x = stats(3);\n")
    t.write("p/stats.m", "function y = stats(n)\n  y = 0;\n  for k = 1:n, y = y + window(k); end\nend\n")
    t.write("p/window.m", "function w = window(k)\n  w = sum(1:k);\nend\n")
    real = os.path.realpath(P)
    t.write("p/orbit.profile.json", json.dumps({"blit_matlab_profile": 1, "functions": [
        {"name": "orbit", "file": real + "/orbit.m", "type": "M-script", "total": 1.0, "calls": 1, "children": [[2, 0.9]], "parents": [], "lines": [[1, 1, 1.0]]},
        {"name": "stats", "file": real + "/stats.m", "type": "M-function", "total": 0.9, "calls": 1, "children": [[3, 0.6]], "parents": [1], "lines": [[2, 1, 0.01], [3, 1, 0.89]]},
        {"name": "window", "file": real + "/window.m", "type": "M-function", "total": 0.6, "calls": 3, "children": [], "parents": [2], "lines": [[2, 3, 0.6]]},
    ]}))
    t.write("p/.blit/run.json", '{ "configurations": [ { "name": "orbit", "matlab": "orbit" } ] }\n')
    got = run(t, "workdir:%s;frame;buildsettle;buildrun;buildwait;profpanel;frame;profrecord;profwait;frame;profdump;open:%s/stats.m;frame;frame;profdump" % (P, P), n=2)
    t.check("MATLAB's profile: the functions, and stats' lines", got,
            "1 profiles; orbit by MATLAB's profiler, 1 thread, over 10%: orbit@orbit.m stats@stats.m window@window.m; tab: zoom all ;; "
            "1 profiles; orbit by MATLAB's profiler, 1 thread, over 10%: orbit@orbit.m stats@stats.m window@window.m; times on lines 1F 2Lx1 3Lx1")
    t.check("run under the profiler, written by blit_profile", logged(t).split(" ;; ")[-1].replace(os.path.realpath(t.dir), "@").split("blit_profile(")[0],
            "@/p | profile on; orbit; profile off; ")


def table(t, script, path):
    return " ;; ".join(l for l in t.once(script, path, size="1400x700") if not l.startswith("["))


def test_mat_file(t):
    # A MAT-file's variables, each a row: its class, size and a glance at
    # its value; Enter opens one into a table of its own, Backspace goes
    # back. Compressed (MATLAB 7's save) and not (5's) read the same.
    t.init(INIT)
    for f in ("data.mat", "plain.mat"):
        shutil.copy(os.path.join(FIX, f), t.path(f))
    d = t.path("data.mat")
    top = ("data.mat 11 rows 4 cols mat | cursor 1,1 | cols NameT ClassT SizeT ValueT | rows 1:a,double,2x3,2x3 double 2:v,int32,1x5,[1 2 3 4 5] "
           "3:name,char,1x11,'hello wörld' 4:flag,logical,1x2,[true false] 5:z,double complex,1x2,[1 + 2i 3 - 4i]")
    t.check("the variables", table(t, "tablewait;frame;tabledump", d), top)
    t.check("the same uncompressed", table(t, "tablewait;frame;tabledump", t.path("plain.mat")), top.replace("data.mat", "plain.mat"))
    t.check("Enter on a matrix: its rows and columns", table(t, "tablewait;key:Return;tablewait;frame;tabledump;tabledump:opened", d),
            "data.mat 2 rows 3 cols mat | cursor 1,1 | cols 1. 2. 3. | rows 1:1.5,2,3 2:4,5,6 ;; opened: into a")
    t.check("a row vector: down a column", table(t, "tablewait;key:j;key:Return;tablewait;frame;tabledump", d).split(" | rows")[0],
            "data.mat 5 rows 1 cols mat | cursor 1,1 | cols Value#")
    t.check("N-D: its pages side by side (a double's columns, whole numbers or not)", table(t, "tablewait;key:7;key:shift+G;key:Return;tablewait;frame;tabledump", d),
            "data.mat 2 rows 4 cols mat | cursor 1,1 | cols (:,:,1) 1. 2. (:,:,2) 1. 2. | rows 1:0,2,1,3 2:4,6,5,7")
    got = table(t, "tablewait;key:8;key:shift+G;key:Return;tablewait;frame;tabledump;key:shift+G;key:Return;tablewait;frame;tabledump;tabledump:opened;key:BackSpace;frame;tabledump:opened;key:BackSpace;frame;tabledump:opened;tabledump", d)
    t.check("a struct: its fields; one in it; Backspace back up each", " ;; ".join(l.split(" | cols")[0] if l.startswith("data.mat") and "cursor" in l else l for l in got.split(" ;; ")),
            "data.mat 3 rows 4 cols mat | cursor 1,1 ;; data.mat 1 rows 4 cols mat | cursor 1,1 ;; opened: into s.inner ;; opened: back to s ;; opened: back to the top ;; data.mat 11 rows 4 cols mat | cursor 8,1")
    t.check("a scalar does not open", table(t, "tablewait;key:6;key:shift+G;key:Return;frame;tabledump:opened", d), "opened: nothing")
    t.write("text.mat", "not a MAT-file at all, just some words\n")
    t.check("not a MAT-file", table(t, "tablewait;frame;tabledump", t.path("text.mat")), "text.mat: not a MAT-file")
    # MATLAB 4's (save -v4): a matrix, text and a sparse matrix, little-endian.
    def v4(name, mopt, rows, cols, values, fmt="d"):
        n = name.encode() + b"\0"
        return struct.pack("<5i", mopt, rows, cols, 0, len(n)) + n + struct.pack("<%d%s" % (len(values), fmt), *values)
    with open(t.path("old.mat"), "wb") as f:
        f.write(v4("m", 0, 2, 2, [1, 3, 2, 4]) + v4("s", 1, 1, 2, [104, 105]) + v4("i", 20, 1, 3, [7, 8, 9], "i") +
                v4("sp", 2, 3, 3, [1, 3, 3, 2, 1, 4, 5.5, 6.5, 0]))
    t.check("MATLAB 4's: read too", table(t, "tablewait;frame;tabledump", t.path("old.mat")),
            "old.mat 4 rows 4 cols mat | cursor 1,1 | cols NameT ClassT SizeT ValueT | rows 1:m,double,2x2,2x2 double 2:s,char,1x2,'hi' 3:i,double,1x3,[7 8 9] 4:sp,sparse double,3x4,3x4 sparse double")
    t.check("its sparse matrix: rows, columns and values", table(t, "tablewait;key:4;key:shift+G;key:Return;tablewait;frame;tabledump", t.path("old.mat")),
            "old.mat 2 rows 3 cols mat | cursor 1,1 | cols Row# Column# Value. | rows 1:3,1,6.5 2:1,2,5.5")
    with open(t.path("new.mat"), "wb") as f:
        f.write(b"MATLAB 7.3 MAT-file, Platform: GLNXA64, Created on: Thu Dec  3 12:00:00 2026 HDF5 schema 1.00 .".ljust(116) + b"\0" * 12 + b"\0" * 384 + b"\x89HDF\r\n\x1a\n" + b"\0" * 400)
    got = table(t, "tablewait;frame;tabledump", t.path("new.mat"))
    t.check("MATLAB 7.3's: read as HDF5 is (Python's h5py; not a MAT-file the MAT reader refused)", (got.startswith("new.mat"), "MAT-file" in got), (True, False))


def test_live_script(t):
    # A live script: its code and text as a script (text as comments,
    # headings as sections), read only.
    t.init(INIT)
    shutil.copy(os.path.join(FIX, "waves.mlx"), t.path("waves.mlx"))
    got = run(t, "frame;lua:print(table.concat(blit.lines(0, 1, 8), ' / '));lua:print(blit.info(0).language);text:zz;lua:print(blit.lines(0, 1, 1)[1])", t.path("waves.mlx"), n=3)
    t.check("its code, its text as comments; MATLAB; typing changes nothing", got,
            "%% Waves / % A sine, plotted & saved. / x = linspace(0, 2*pi, 100); / if x(1) < 1 && true /     plot(x, sin(x)); / end / %% Next / disp(\"done\") ;; matlab ;; %% Waves")
    t.write("broken.mlx", "not a zip\n")
    t.check("one that cannot be read: said in its place", run(t, "frame;lua:print(blit.lines(0, 1, 1)[1])", t.path("broken.mlx")).split(":")[0], "% This live script could not be read")


def test_outline_and_folds(t):
    # With the grammar installed: functions, a class and its methods in
    # the outline; blocks fold.
    installed = subprocess.run([t.binary, "--grammars"], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=dict(t.env), text=True).stdout
    if not re.search(r"^ *matlab +installed", installed, re.M):
        t.skip("the matlab grammar is not installed (blit --install-grammar matlab)")
    t.init(INIT)
    t.write("p/Shape.m", "classdef Shape < handle\n    properties\n        w = 1;\n    end\n    methods\n        function a = area(obj)\n            a = obj.w;\n        end\n    end\nend\n")
    t.write("p/tools.m", "function tools()\n    helper(1);\nend\n\nfunction y = helper(x)\n    % Twice.\n    y = 2 * x;\nend\n")
    P = t.path("p")
    t.check("a class and its method", run(t, "workdir:%s;frame;key:cmd+alt+O;frame;finddump" % P, P + "/Shape.m"), "pick [] 2 : >Shape  · class   area  · method")
    t.check("functions", run(t, "workdir:%s;frame;key:cmd+alt+O;frame;finddump" % P, P + "/tools.m"), "pick [] 2 : >tools  · function helper  · function")
    t.check("every block folds", run(t, "workdir:%s;frame;command:Fold every block;frame;folddump" % P, P + "/Shape.m"), "folds 1-9 2-3 5-8 6-7 | rows 1 10 11")
