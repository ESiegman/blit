"""MATLAB (milestone 25), with no MATLAB here: .m files told from
Objective-C's by their first line; gc's comments; the name in the status
bar; the outline and folds where the grammar is installed (blit
--install-grammar matlab); the language server's preset, told the MATLAB
found on PATH (a stand-in MATLAB/R2099a/bin/matlab); the Build tab's
MATLAB tasks; a run's errors and warnings as problems at the file and line
they name, and its figures in the Plots tab (tests/fake-matlab.sh stands
in for `matlab -batch`, replaying what MATLAB really printed and wrote:
tests/matlab/real); run.json's
"matlab" statement; a MAT-file's variables as a table (tests/matlab,
made by its make.py), opened into with Enter and left with Backspace; a
live script (.mlx) as its text, to edit (tests/drive/octave.py saves one).
"""

import json
import os
import re
import shlex
import shutil
import struct
import subprocess
import sys
import zipfile

import drive

OFF = "blit.opt.git.enabled = false\nblit.opt.editor.restore = false\n"
INIT = OFF + "blit.opt.lsp.enabled = false\nblit.opt.editor.modal = false\n"
FIX = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "matlab")

# A PNG of one red pixel (a figure MATLAB "exported").
PNG = bytes.fromhex("89504e470d0a1a0a0000000d4948445200000001000000010806000000"
                    "1f15c4890000000d49444154789c63f8cfc0f01f0005000201e5274ade0000000049454e44ae426082")

# What MATLAB really printed and wrote (tests/matlab/real, R2026b Update 1,
# captured on the owner's Mac; its folder written @P@, the test's put there).
REAL = os.path.join(FIX, "real")


def real(name, *swaps):
    """A capture's bytes as text, each (FROM, TO) of swaps put in."""
    with open(os.path.join(REAL, name), "rb") as f:
        text = f.read().decode()
    for a, b in swaps:
        text = text.replace(a, b)
    return text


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
    what MATLAB really printed of its run, syntax errors' scripts, and a
    script that draws a figure."""
    t.write("p/main.m", "% Solves it.\nx = solve(2);\n")
    t.write("p/solve.m", "function y = solve(x)\n  warning(\"solve:slow\", \"Solving slowly.\");\n  y = pkg.helper(x);\nend\n")
    t.write("p/+pkg/helper.m", "function y = helper(x)\n  error(\"Something went wrong in the helper.\");\nend\n")
    # (A run that warns, then fails in a package's function called from a
    # function called from the script; a syntax error whose place MATLAB
    # wraps over three lines, as it does for a long path, and one on one line.)
    t.write("p/main.out", real("main.out"))
    t.write("p/main.status", "1\n")
    t.write("p/bad.m", "x = (1 2)\n")
    t.write("p/bad.out", real("bad-longpath.out", ("@P@/a-folder-with-a-rather-long-name-to-make-the-path-wrap/another-long-folder-name-here/bad.m", t.path("p/bad.m"))))
    t.write("p/bad.status", "1\n")
    t.write("p/short.m", "x = (1 2)\n")
    t.write("p/short.out", real("bad.out", ("@P@/p/bad.m", t.path("p/short.m"))))
    t.write("p/short.status", "1\n")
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
    got = run(t, "workdir:%s;frame;buildsettle;buildrun:Run the file;buildwait;problemsdump" % P, P + "/short.m")
    t.check("a syntax error (its place on one line): its line and column", got,
            "button: ▶ Run the file · 1 error | Run the file 1 · failed (exit 1) | file short.m | >E 1:8 Unexpected '2' in parentheses. When creating a matrix, use square brackets [].")


def test_figures(t):
    # The figures a run leaves open: in the Plots tab (blit_figures, on
    # MATLABPATH, exports each into BLIT_PLOTS once the statement is done).
    setup(t)
    P = project(t)
    got = run(t, "workdir:%s;frame;buildsettle;buildrun:Run the file;buildwait;plotswait:1;frame;plotsdump" % P, P + "/waves.m")
    t.check("the run's figure, in the Plots tab", got, "1 plots >Figure 1: waves")
    helper = [os.path.join(r, f) for r, _, fs in os.walk(t.path("cache")) for f in fs if f == "blit_figures.m"]
    t.check("(blit_figures.m, written into blit's cache)", [h.replace(t.dir, "@") for h in helper], ["@/cache/matlab/blit_figures.m"])
    # Its picture saved: by its title, less what no file's name can hold.
    t.write("p/waves.title", "Speed (m/s): a\\b")
    run(t, "workdir:%s;frame;buildsettle;buildrun:Run the file;buildwait;plotswait:1;frame;command:Export the figure;frame;key:Return;frame" % P, P + "/waves.m")
    t.check("saved by a title with slashes", os.path.exists(t.path("p/Speed (m_s)_ a_b.png")), True)


def test_checks(t):
    """blit's own checks (appmatlabcheck.cpp), with no MATLAB: made as a file
    is opened, and again as it is saved; %#ok, the setting, and Objective-C
    let be."""
    setup(t)
    os.remove(t.path("bin/matlab"))
    init = t.write("nomatlab.lua", INIT + "blit.opt.matlab.session = false\n")
    t.write("q/grow.m", "function x = grow(n)\n  for k = 1:n\n    x(k) = k;\n  end\nend\n")
    t.write("q/loop.m", "% Octave's too.\nfor k = 1:9\n  hold on\nendfor\nparfor k = 1:2:n\n  disp(k)\nendparfor\n")
    t.write("q/objc.m", "#import <Foundation/Foundation.h>\nfor k = 1:n\nx(k) = k;\nend\n")
    grow = "Checks grow.m 1 | file @/q/grow.m | >W 3:5 x grows each time round the loop, and MATLAB may copy all of it to make room: give it its full size before the loop, such as zeros(1, n)"
    t.check("as it is opened", run(t, "frame;problemsdump", t.path("q/grow.m"), init=init).endswith(grow), True)
    t.check("a script's parfor", "W 5:12 parfor counts whole numbers one after another, and this goes by 2" in run(t, "frame;problemsdump", t.path("q/loop.m"), init=init), True)
    t.check("Objective-C's .m", "Checks" in run(t, "frame;problemsdump", t.path("q/objc.m"), init=init), False)
    off = t.write("off.lua", INIT + "blit.opt.matlab.session = false\nblit.opt.matlab.checks = false\n")
    t.check("blit.opt.matlab.checks = false", "Checks" in run(t, "frame;problemsdump", t.path("q/grow.m"), init=off), False)
    got = run(t, "frame;key:down;key:down;key:end;text: %#ok<AGROW>;frame;key:cmd+s;frame;problemsdump", t.path("q/grow.m"), init=init)
    t.check("accepted in the line, and saved: gone", ("Checks" in got, "%#ok<AGROW>" in open(t.path("q/grow.m")).read()), (False, True))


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
    kept = {"BLIT_MATLAB_SESSION": None, "BLIT_MATLAB_IDLE_MS": "300"}
    runs = [0]
    def go(script, *files, init=None, n=1):
        # (MATLAB held at its start until what waits for it does: let go
        # then, so that "starting" is what blit says before, however slow
        # this machine is to get there.)
        runs[0] += 1
        hold = t.path("hold-%d" % runs[0])
        let_go = "lua:os.execute('touch %s');" % hold
        script = script.replace("matlabwait", let_go + "matlabwait").replace("buildwait", let_go + "buildwait")
        e = dict(kept, FAKE_MATLAB_HOLD=hold, **({"BLIT_INIT": init} if init else {}))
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
    t.check("the last MATLAB file closed: gone a while after", go("workdir:%s;frame;matlabwait;matlabdump;key:cmd+w;frame;matlabwait:none;frame;matlabdump" % t.path("none"), t.path("q/a.m"), n=2),
            "matlab: ready ;; matlab: none")


# blit's own MATLAB, kept at its prompt (tests/fake-matlab-session.py stands
# in for it): what is asked of it, and what it says back, as blit shows it.
SESSION = {"BLIT_MATLAB_SESSION": None, "BLIT_MATLAB_IDLE_MS": "300"}


def session(t, script, *files, env=None):
    """Every line a blit printed for the script (its folder written @, "blit: " left off), MATLAB kept at its prompt."""
    e = dict(SESSION, **(env or {}))
    # (The command window's first line says whether MATLAB was still starting: a matter of time.)
    return [re.sub(r"^blit: ", "", l.replace(os.path.realpath(t.dir), "@").replace(t.dir, "@")).replace(" (starting: what is typed runs once it is ready)", "")
            for l in t.once(script, *files, size="1400x800", env=e)]


def test_command_window(t):
    # MATLAB's command window: a line typed runs at its prompt (its output,
    # an error's report, a figure's in the Plots tab); Ctrl+C interrupts
    # what runs; Up recalls only the lines that start with what was typed
    # (from the last), and the history is kept for the next blit.
    setup(t)
    P = project(t)
    got = session(t, "workdir:%s;frame;command:Open the MATLAB command window;matlabwait;matlabcmd:x = 1:5;matlabanswered;matlabcmd:plot(x, x);matlabanswered;"
                  "matlabcmd:error('bad');matlabanswered;matlabcmd:pause(20);filewait:%s|pausing;key:ctrl+c;matlabanswered;matlabcmd:plx = 2;matlabanswered;"
                  "plotswait:1;plotsdump;text:plo;key:Up;frame;matlabconsole;matlabdump" % (P, t.path("lines.log")), P + "/main.m",
                  env={"FAKE_MATLAB_LINES": t.path("lines.log")})
    t.check("what each line printed; the figure; the line typed recalled by its start", got[-3:], [
        "1 plots >Figure 1*",
        ">> | ~MATLAB R2099a, in @/MATLAB/R2099a | >> x = 1:5 | x = |  |      1     2     3     4     5 |  | "
        ">> plot(x, x) | ~(Figure 1: in the Plots tab) | >> error('bad') | !bad | >> pause(20) | Operation terminated by user during base |  | !Interrupted | "
        ">> plx = 2 | plx = |  |      2 |  | > plot(x, x)",
        "matlab: ready (blit's)"])
    got = session(t, "workdir:%s;frame;command:Open the MATLAB command window;key:Up;frame;matlabconsole;key:Up;key:Up;frame;matlabconsole" % P, P + "/main.m")
    t.check("the next blit: the lines typed before, the last first", [l.split(" | ")[-1] for l in got[-2:]], ["> plx = 2", "> error('bad')"])
    # (Opened while MATLAB starts, the first line says so, until it is ready.
    # Its start held until the console has been looked at: blit looks for
    # its ready as soon as it says anything, so one that starts at once is
    # ready by the first frame, as one that took a second was on a loaded
    # machine.)
    hold = t.path("hold-console")
    out = t.once("workdir:%s;frame;command:Open the MATLAB command window;frame;matlabconsole;lua:os.execute('touch %s');matlabwait;matlabcmd:y = 2;matlabanswered;frame;matlabconsole" % (P, hold), P + "/main.m", size="1400x800", env=dict(SESSION, FAKE_MATLAB_HOLD=hold))
    heads = [l.split(" | ")[1].replace(t.dir, "@") for l in out if l.startswith(">")][-2:]
    t.check("the first line: starting, then not once it is ready", heads, [
        "~MATLAB R2099a, in @/MATLAB/R2099a (starting: what is typed runs once it is ready)", "~MATLAB R2099a, in @/MATLAB/R2099a"])


def test_command_window_kept(t):
    # clc and what follows it on its line; output that comes while text above
    # is selected goes after it, the selection as it was; what it is to stop
    # on said again to a MATLAB started anew; and a Ctrl+C that ended MATLAB
    # is no reason to end the next one five seconds later.
    setup(t)
    P = project(t)
    t.write("p/inner.m", "function z = inner(a)\n  error('bad value %d', a);\nend\n")
    lines = t.path("lines.log")
    begun = "workdir:%s;frame;command:Open the MATLAB command window;matlabwait;" % P
    got = session(t, begun + "matlabcmd:x = 1;matlabanswered;matlabcmd:clc, y = 2;matlabanswered;matlabconsole;matlabcmd:clc;frame;matlabconsole;matlabcmd:clcx = 3;matlabanswered;matlabconsole", P + "/main.m")
    t.check("clc, and the rest; clc alone; a name that starts with it", got[-3:], [">> | y = |  |      2 |  | > ", ">> | > ", ">> | >> clcx = 3 | clcx = |  |      3 |  | > "])
    got = session(t, begun + "matlabcmd:x = 1:3;matlabanswered;matlabcmd:pause(1), late = 4;filewait:%s|pausing;frame;lua:blit.set_cursor(2, 1);key:shift+Down;frame;seldump;"
                  "matlabanswered;frame;seldump;dump;matlabconsole;docdump:12" % lines, P + "/main.m", env={"FAKE_MATLAB_LINES": lines})
    j = " / ".join(got)
    t.check("output under a selection: the selection as it was", [l for l in got if l.startswith("[>> x")], ["[>> x = 1:3 / ]"] * 2)
    t.check("the output in the tab, as the window has it", [l.strip() for l in got if l.strip()][-3:], ["late =", "4", ">>"])
    got = session(t, begun + "command:MATLAB: stop on errors;matlabanswered;command:Restart MATLAB;matlabwait;matlabanswered;matlabcmd:inner(1);matlabanswered;frame;matlabdump", P + "/main.m")
    t.check("started again: it still stops at an error", got[-1], "matlab: ready (blit's) K>> inner (line 2)")
    os.remove(lines)
    got = session(t, begun + "matlabcmd:pause(20);filewait:%s|pausing;key:ctrl+c;matlabwait:ended;matlabcmd:z = 5;matlabanswered;wait:6000;frame;matlabcmd:z;matlabanswered;matlabconsole" % lines, P + "/main.m",
                  env={"FAKE_MATLAB_LINES": lines, "FAKE_MATLAB_INT": "ends"})
    t.check("ended by Ctrl+C: the next one stays", (got[-1].count("its workspace is gone"), ">> z | ans = |  |      5 |  | > " in got[-1]), (1, True))


def test_sections_in_place(t):
    # A script's %% sections: Ctrl+Enter runs the one at the cursor in
    # blit's MATLAB, Shift+Enter runs it and goes to the next; what each
    # printed under it, a figure as its picture, an error as its report; and
    # the time each took.
    setup(t)
    P = project(t)
    t.write("p/sec.m", "%% First\nx = 1:3\n%% Second\nplot(x, x)\n%% Third\nerror('boom')\n")
    got = session(t, "workdir:%s;frame;matlabwait;key:ctrl+Return;matlabanswered;key:Down;key:Down;key:Down;key:shift+Return;matlabanswered;key:shift+Return;matlabanswered;"
                  "mdwait;imagewait;mdwait;nbdump;celldump" % P, P + "/sec.m")
    got = [re.sub(r"([135]): [0-9.]+ (?:\u00b5s|ms|s)(?= \|)", r"\1: TIME", l) for l in got]
    t.check("each section's outputs under it, with its time; the cursor in the last", got[-2:], ["1: TIME | 2:      1     2     3 | 3: TIME | 4: [image/png] | 5: TIME | 6: MATLAB: boom", "code:x = 1:3 | code:plot(x, x) | *code:error('boom')"])
    # The value at the cursor there is MATLAB's (no Python kernel is started for it).
    got = session(t, "workdir:%s;frame;matlabwait;key:ctrl+Return;matlabanswered;vim:2G0;command:Show the value at the cursor;matlabanswered;tablewait;tabledump;"
                  "key:cmd+w;frame;command:Show the array at the cursor as a picture;nbkernel" % P, P + "/sec.m")
    t.check("the value at the cursor, from MATLAB", [l for l in got if l.startswith("x 1x3")], ["x 1x3 double 3 rows 1 cols | cursor 1,1 | cols Value. | rows 1:1 2:2 3:3"])
    t.check("its picture: not MATLAB's; no Python started", (any(l.startswith("Not for MATLAB") for l in got), any("pid" in l for l in got)), (True, False))


def test_workspace(t):
    # MATLAB's workspace: each variable's name, size, class, and the least,
    # greatest and mean of its numbers; Enter opens one as a table (an N-D
    # array's slice, asked for; a struct's fields, each opening, Backspace
    # back).
    setup(t)
    P = project(t)
    got = session(t, "workdir:%s;frame;matlabwait;matlabcmd:z = zeros(2,3,4);matlabcmd:s.a = 1;matlabcmd:s.b.c = 2;matlabcmd:v = [3 1 2];matlabanswered;"
                  "command:Show MATLAB's workspace;matlabanswered;tablewait;tabledump;key:Return;frame;finddump;text::,:,2;key:Return;matlabanswered;tablewait;tabledump;"
                  "key:cmd+w;frame;tablewait;key:Down;key:Return;matlabanswered;tablewait;tabledump;key:Down;key:Return;tablewait;tabledump;key:BackSpace;tablewait;tabledump" % P, P + "/main.m")
    got = [l for l in got if not l.startswith("Asking")]
    t.check("the variables; a slice asked for; its table; a struct's fields; one in it; back", got[-6:], [
        "Workspace (3) 3 rows 7 cols ',' | cursor 1,1 | cols NameT SizeT ClassT Min# Max# Mean# ValueT | rows 1:z,2x3x4,double,0,0,0, 2:s,1x1,struct,,,,a, b 3:v,1x3,double,1,3,2,[3 1 2]",
        "input [:,:,1] 0 :",
        "z(:,:,2) 2x3 double 2 rows 3 cols | cursor 1,1 | cols 1. 2. 3. | rows 1:0,0,0 2:0,0,0",
        "s 1x1 struct 2 rows 4 cols | cursor 1,1 | cols NameT ClassT SizeT ValueT | rows 1:a,double,1x1,1 2:b,struct,1x1,fields: c",
        "s 1x1 struct 1 rows 4 cols mat | cursor 1,1 | cols NameT ClassT SizeT ValueT | rows 1:c,double,1x1,2",
        "s 1x1 struct 2 rows 4 cols | cursor 2,1 | cols NameT ClassT SizeT ValueT | rows 1:a,double,1x1,1 2:b,struct,1x1,fields: c"])


def test_path_and_shadows(t):
    # MATLAB's path as a table (each folder's whose: added, the project's);
    # a folder added; the path saved in the project's startup.m (run when
    # blit's MATLAB starts there); the project's functions that shadow
    # others of the same name (which -all).
    setup(t)
    P = project(t)
    t.write("p/plot.m", "function plot(x)\nend\n")
    os.makedirs(t.path("p/lib"), exist_ok=True)
    os.makedirs(t.path("extra"), exist_ok=True)
    got = session(t, "workdir:%s;frame;matlabwait;matlabcmd:addpath('%s');matlabcmd:addpath('%s');matlabanswered;command:Show MATLAB's path;matlabanswered;tablewait;tabledump;"
                  "command:Save MATLAB's path in the project's startup.m;command:Find the project's functions that shadow MATLAB's;matlabanswered;tablewait;tabledump" % (P, t.path("extra"), t.path("p/lib")), P + "/main.m")
    got = [l for l in got if not l.startswith("Asking")]
    t.check("the path, whose each is; the functions that shadow others", got[-4:], [
        "MATLAB path (4) 4 rows 2 cols ',' | cursor 1,1 | cols FolderT WhoseT | rows 1:@/p/lib,the project's 2:@/extra,added 3:/MATLAB/toolbox/matlab/general, 4:/MATLAB/toolbox/matlab/graphics,",
        "The path saved in startup.m (2 changes from MATLAB's own)",
        "1 of the project's functions shadows another of the same name",
        "Shadowing (1) 1 rows 3 cols ',' | cursor 1,1 | cols FileT NameT ShadowsT | rows 1:@/p/plot.m,plot,/MATLAB/toolbox/matlab/plot.m"])
    t.check("startup.m: the folders added", open(t.path("p/startup.m")).read().replace(t.dir, "@"),
            "% blit: the path, as blit's path editor saved it (\\ m p)\naddpath('@/extra');\naddpath(fullfile(fileparts(mfilename('fullpath')), 'lib'));\n% blit: end\n")


def test_stopped_at_an_error(t):
    # Stop on errors (dbstop if error): a command that fails in a function
    # stops MATLAB there, at K>>; the file opened at the line; commands run
    # in that frame, dbup's frame after it; dbquit back to >>.
    setup(t)
    P = project(t)
    t.write("p/dbg.m", "function y = dbg(x)\n  a = x * 2;\n  y = inner(a);\nend\n")
    t.write("p/inner.m", "function z = inner(a)\n  b = a + 1;\n  error('bad value %d', b);\nend\n")
    got = session(t, "workdir:%s;frame;command:Open the MATLAB command window;matlabwait;command:MATLAB: stop on errors;matlabanswered;matlabcmd:dbg(1);matlabanswered;frame;matlabdump;"
                  "matlabcmd:b;matlabanswered;matlabcmd:dbup;matlabanswered;matlabcmd:a;matlabanswered;matlabcmd:dbquit;matlabanswered;matlabdump;matlabconsole;dump" % P, P + "/main.m")
    t.check("stopped in inner at its line; its b, dbg's a; back at >>", got[-5:], [
        "MATLAB stops at an error (dbstop if error)",
        "matlab: ready (blit's) K>> inner (line 3)",
        "matlab: ready (blit's)",
        ">> | ~MATLAB R2099a, in @/MATLAB/R2099a | >> dbg(1) | Error using inner (line 3) | bad value 3 |  | "
        "~Stopped in inner (line 3): dbstep, dbcont, dbquit; dbup and dbdown choose the frame commands run in | K>> b | ans = |  |      3 |  | K>> dbup | In workspace belonging to dbg. | "
        "~Stopped in dbg (line 3): dbstep, dbcont, dbquit; dbup and dbdown choose the frame commands run in | K>> a | ans = |  |      2 |  | K>> dbquit | > ",
        "V([main.m inner.m dbg.m*] / >[MATLAB*]@16)0.70"])


def test_error_places_and_tab(t):
    # In the command window: Enter on a line of an error's report that names a
    # place goes there; Tab completes a variable's, a function's or a field's
    # name, as far as those there are are alike, else from a list.
    setup(t)
    P = project(t)
    t.write("p/dbg.m", "function y = dbg(x)\n  a = x * 2;\n  y = inner(a);\nend\n")
    t.write("p/inner.m", "function z = inner(a)\n  b = a + 1;\n  error('bad value %d', b);\nend\n")
    o = "workdir:%s;frame;command:Open the MATLAB command window;matlabwait;" % P
    fails = o + "matlabcmd:dbg(1);matlabanswered;frame;"
    got = session(t, fails + "matlabconsole;" + "key:shift+up;" * 2 + "key:Return;frame;dump;docdump:9", P + "/main.m")
    t.check("the report, its callers in it", got[0], ">> | ~MATLAB R2099a, in @/MATLAB/R2099a | >> dbg(1) | !Error using inner (line 3) | !bad value 3 | ! | !Error in dbg (line 3) | !    y = inner(a); | > ")
    t.check("Enter on its caller's line: the file there, beside the window", got[1:], ["V(>[main.m dbg.m*] / [MATLAB*]@3)0.70", "", "  function y = dbg(x)", "    a = x * 2;", "> |  y = inner(a);", "  end", "  "])
    tab = o + "matlabcmd:speed = struct('left', 1, 'lower', 2), spare = 3;matlabanswered;"
    for what, typed, want in (
        ("a function of the project's", "inn", "inner"),
        ("a variable among others: as far as they are alike", "x = sp", "x = sp"),
        ("a field", "x = speed.le", "x = speed.left"),
        ("in the middle of a line", "disp(spa", "disp(spare"),
    ):
        got = session(t, tab + "text:%s;key:Tab;matlabanswered;frame;matlabconsole" % typed, P + "/main.m")
        t.check("Tab: " + what, got[-1].rsplit(" | > ", 1)[-1], want)
    got = session(t, tab + "text:sp;key:Tab;matlabanswered;frame;finddump;key:Down;key:Return;frame;matlabconsole", P + "/main.m")
    t.check("several: one of them chosen", [got[-2], got[-1].rsplit(" | > ", 1)[-1]], ["pick [] 2 : >spare speed", "speed"])
    got = session(t, tab + "text:zzz;key:Tab;matlabanswered;frame;toastdump;matlabconsole", P + "/main.m")
    t.check("none: said", ["No name goes on from zzz" in "".join(got), got[-1].rsplit(" | > ", 1)[-1]], [True, "zzz"])


def mine(line):
    """A picker's line without this machine's own MATLABs and Octave (those not in the test's folder)."""
    if not line.startswith("pick [] "):
        return line
    theirs = re.findall(r" R\d{4}[ab]  /(?:Applications|usr/local/MATLAB|opt/MATLAB)/\S+", line) + re.findall(r" Octave  /\S+  \(in MATLAB's place\)", line)
    for x in theirs:
        line = line.replace(x, "")
    n = int(line.split()[2]) - len(theirs)
    return re.sub(r"^pick \[\] \d+", "pick [] %d" % n, line)


def test_another_project(t):
    # Another project opened while MATLAB is at its prompt: the next command
    # runs in that one's folder, with its startup.m run first.
    setup(t)
    P = project(t)
    t.write("other/one.m", "x = 1;\n")
    t.write("other/startup.m", "fromstartup = 7;\n")
    got = session(t, "workdir:%s;frame;command:Open the MATLAB command window;matlabwait;matlabcmd:pwd;matlabanswered;workdir:%s;frame;matlabcmd:pwd;matlabanswered;matlabcmd:fromstartup;matlabanswered;"
                  "matlabcmd:cd('%s');matlabanswered;matlabcmd:pwd;matlabanswered;frame;matlabconsole" % (P, t.path("other"), P), P + "/main.m")[-1]
    asked = [s.strip() for s in re.split(r">> pwd", got)]
    t.check("in the first project's folder, then in the other's", ["@/p" in asked[1].split(">>")[0], "@/other" in asked[2].split(">>")[0]], [True, True])
    t.check("the other's startup.m run", re.search(r">> fromstartup \|[^>]*7", got) is not None, True)
    t.check("a folder gone to by hand is kept", "@/p" in asked[3], True)


def test_a_run_killed(t):
    # A run in the MATLAB kept running, killed outright: what says that
    # MATLAB is taken goes with it, so that what is asked next is answered.
    setup(t)
    P = project(t)
    shutil.copy(t.path("p/waves.png"), t.path("p/waves.live.png"))  # (it draws, then waits for waves.go)
    b = t.blit(P + "/main.m", size="1400x800", env=dict(SESSION, BLIT_MATLAB_IDLE_MS="60000"))
    try:
        b("workdir:%s;frame;matlabwait" % P)
        d = [os.path.join(r, n) for r, ds, _ in os.walk(t.dir) for n in ds if n.startswith("session-")][0]
        os.makedirs(t.path("plots"), exist_ok=True)
        run = subprocess.Popen(["sh", os.path.join(os.path.dirname(d), "blit_matlab_run.sh"), d, t.path("bin/matlab"), "-batch", "blit_figures start; waves"],
                               cwd=P, env=dict(os.environ, **{k: v for k, v in t.env.items() if v is not None}, BLIT_PLOTS=t.path("plots")), stdout=subprocess.DEVNULL)
        held = os.path.join(d, "busy", "pid")
        drive.wait_for(lambda: os.listdir(t.path("plots")) and os.path.exists(held))
        with open(held) as f:
            t.check("a run says which it is", f.read().strip(), str(run.pid))
        b("command:Open the MATLAB command window;matlabcmd:x = 3;wait:1200;frame")
        t.check("while it runs, what is asked waits", (os.path.exists(held), "x = " in b("matlabconsole")[-1].split(">> x = 3")[-1]), (True, False))
        run.kill()
        run.wait()
        b("matlabanswered")
        t.check("killed: MATLAB interrupted as its Stop does, its marker cleared, and what was asked runs", ("x = |  |      3" in b("frame;matlabconsole")[-1], os.path.exists(held), [n for n in os.listdir(d) if n.startswith("run-%d.o" % run.pid)]), (True, False, []))
    finally:
        b.close()


def test_code_into_a_firmware(t):
    # MATLAB Coder's C copied into a firmware project: added to the target
    # its CMakeLists.txt makes, asked which when it makes several; one that
    # makes none is left as it was, and it says so.
    setup(t)
    P = project(t)
    t.write("p/fir.m", "function y = fir(x)\n%#codegen\n  y = x;\nend\n")
    b = t.blit(P + "/fir.m", size="1400x800", env=dict(SESSION, BLIT_MATLAB_IDLE_MS="60000"))
    try:
        b("workdir:%s;frame;matlabwait;command:Generate C from the MATLAB function (MATLAB Coder)…;key:Return;key:Down;key:Return;matlabanswered;frame" % P)
        def copied(name, cmake, said, more=""):
            t.write(name + "/CMakeLists.txt", cmake)
            out = b("toastclick;frame;key:ctrl+U;text:%s/;findwait;key:Return;frame;%smessagewait:%s;toastdump" % (t.path(name), more, said))
            b("open:%s/fir.m;frame;command:Generate C from the MATLAB function (MATLAB Coder)…;key:Return;key:Down;key:Return;matlabanswered;frame" % P)
            with open(t.path(name + "/CMakeLists.txt")) as f:
                return out[-1], f.read()
        said, text = copied("fw", "project(blinky)\nadd_executable(blinky.elf main.c)\n", "to blinky.elf")
        t.check("the target it makes, by its name", ("added them to blinky.elf" in said, "target_sources(blinky.elf PRIVATE ${FIR_CODER_SOURCES})" in text, sorted(os.listdir(t.path("fw/fir_coder")))), (True, True, ["fir.c", "fir.h"]))
        idf = "cmake_minimum_required(VERSION 3.16)\ninclude($ENV{IDF_PATH}/tools/cmake/project.cmake)\nproject(hello)\n"
        said, text = copied("idf", idf, "makes no target")
        t.check("none: left as it was, and said", ("makes no target" in said, text == idf), (True, True))
        b("toastclick;open:%s/fir.m;frame;command:Generate C from the MATLAB function (MATLAB Coder)…;key:Return;key:Return;matlabanswered;frame" % P)
        t.check("each kind in a folder of its own", [os.path.exists(t.path("p/codegen/%s/fir/fir.c" % k)) for k in ("ert", "lib")], [True, True])
        b("key:Escape;open:%s/fir.m;frame;command:Generate C from the MATLAB function (MATLAB Coder)…;key:Return;key:Down;key:Return;matlabanswered;frame" % P)
        said, text = copied("two", "add_executable(app a.c)\nadd_executable(boot b.c)\n", "to boot", "messagewait:Generated;key:Down;key:Return;frame;")
        t.check("several: the one chosen", "target_sources(boot PRIVATE" in text, True)
    finally:
        b.close()


def test_release_pinned(t):
    # The MATLABs installed (the PATH's, ~/MATLAB's), to choose the
    # project's from: pinned in its .blit/init.lua, and MATLAB started
    # again with it.
    setup(t)
    P = project(t)
    os.makedirs(t.path("home/MATLAB/R2098b/bin"), exist_ok=True)
    shutil.copy(os.path.join(t.here, "fake-matlab.sh"), t.path("home/MATLAB/R2098b/bin/matlab"))
    os.chmod(t.path("home/MATLAB/R2098b/bin/matlab"), 0o755)
    got = session(t, "workdir:%s;frame;command:Choose the project's MATLAB;frame;finddump;key:Down;key:Return;frame;matlabwait;matlabdump" % P, P + "/main.m")
    # (not this machine's own MATLABs, in /Applications or /usr/local/MATLAB,
    # which come after the test's: older releases than R2098b)
    got = [mine(l) for l in got]
    t.check("those found, the newest first; the one chosen pinned", got[-3:], [
        "pick [] 3 : >R2099a  @/MATLAB/R2099a  (the PATH's) R2098b  @/home/MATLAB/R2098b Unpin: the PATH's MATLAB, else the newest, else Octave",
        "MATLAB R2098b for the project (in .blit/init.lua)",
        "matlab: ready"])
    t.check("in the project's settings", open(t.path("p/.blit/init.lua")).read(), "blit.opt.matlab.release = \"R2098b\"\n")


def drawn_axes(b):
    """The figure's axes (plotsaxes), once drawn: its picture comes from
    MATLAB after the figure, and until then they are at 0,0,0,0, where a
    click or a wheel misses them."""
    axes = [b.last("plotsaxes")]

    def drawn():
        axes[0] = b.last("frame;plotsaxes")
        return " at 0,0,0,0 " not in axes[0]

    if " at 0,0,0,0 " in axes[0]:
        drive.wait_for(drawn, seconds=30)
    return axes[0]


def test_session_figures(t):
    # A figure drawn in blit's MATLAB: in the Plots tab, live: the wheel
    # zooms it (MATLAB draws it again at the new limits), two clicks go home; and
    # exported as MATLAB draws it, at a preset's size.
    setup(t)
    P = project(t)
    b = t.blit(P + "/main.m", size="1400x800", env=dict(SESSION))
    try:
        b("workdir:%s;frame;matlabwait;matlabcmd:plot([0 10], [0 100]);matlabanswered;plotswait:1;frame;frame" % P)
        axes = drawn_axes(b)
        m = re.match(r"axes 0 at (\d+),(\d+),(\d+),(\d+) x 0\.\.10 y 0\.\.100$", axes)
        t.check("its axes, where drawn, and their limits", (bool(m), axes if not m else ""), (True, ""))
        if m:
            x0, y0, x1, y1 = (int(g) for g in m.groups())
            got = b.last("mouse:%d,%d;wheel:1;settle;frame;plotsaxes" % ((x0 + x1) // 2, (y0 + y1) // 2))
            for _ in range(50):
                if "x 0..10 " not in got:
                    break
                got = b.last("wait:100;frame;plotsaxes")  # (kept: a poll, MATLAB drawing it again in its own time)
            t.check("the wheel: drawn again by MATLAB, closer", "x 0..10 " not in got, True)
            got = b.last("click:%d,%d,2;settle;frame;plotsaxes" % ((x0 + x1) // 2, (y0 + y1) // 2))
            for _ in range(50):
                if "x 0..10 " in got:
                    break
                got = b.last("wait:100;frame;plotsaxes")  # (kept: a poll, MATLAB drawing it again in its own time)
            t.check("two clicks: home", got.split(" at ")[1].split(" ", 1)[1].split(" ;")[0], "x 0..10 y 0..100")
        t.check("(and no failure said for figures that were drawn)", [l for _, a in b.transcript for l in a.get("out", []) if "did not draw" in l], [])
        b("command:Export the figure;frame;key:Return;frame;key:Return;matlabanswered")
        t.check("exported: MATLAB's PNG, as the preset's size", open(t.path("p/Figure 1.png"), "rb").read()[16:24] if os.path.exists(t.path("p/Figure 1.png")) else b"",
                struct.pack(">II", 800, 600))
        b("toastclick;frame;command:Open the MATLAB command window;frame;matlabcmd:figure;matlabcmd:plot([0 1], [0 1]);matlabcmd:title('Speed (m/s)');matlabanswered;plotswait:2;frame;frame")
        # (Its name comes with the figure drawn again, once its title is set.)
        drive.wait_for(lambda: "Speed (m/s)" in b.last("frame;plotsdump"))
        b("command:Export the figure;frame;key:Return;frame;key:Return;matlabanswered")
        t.check("one whose title no file can have", os.path.exists(t.path("p/Speed (m_s).png")), True)
    finally:
        b.close()


def test_on_another_machine(t):
    # A project on another machine, whose answers take a while: its MATLAB
    # runs there, asked and heard without the window waiting for it: a line's
    # output, an error's report, and a figure drawn there, in the Plots tab
    # here. Closed while it starts: at once.
    setup(t)
    P = project(t)
    there = "ssh://box" + P
    slow = {"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.path("home"), "BLIT_FAKE_SLOW": "0.2", "SHELL": "/bin/sh"}
    got = session(t, "workdir:%s;remotewait;frame;command:Open the MATLAB command window;matlabwait;matlabanswered;clock;matlabcmd:x = 1:5;frame;within:150;matlabanswered;"
                  "matlabcmd:plot(x, x);matlabanswered;matlabcmd:error('bad');matlabanswered;plotswait:1;plotsdump;matlabconsole;matlabdump" % there, there + "/main.m", env=slow)
    t.check("asked without waiting", [l for l in got if l.startswith(("within", "took"))], ["within 150 ms"])
    t.check("what each line printed, and the figure", [got[-3].rstrip("*"), got[-2].split(" | ", 2)[2]] if len(got) > 2 and got[-2].count(" | ") > 1 else got[-3:], [
        "1 plots >Figure 1",
        ">> x = 1:5 | x = |  |      1     2     3     4     5 |  | >> plot(x, x) | ~(Figure 1: in the Plots tab) | >> error('bad') | !bad | > "])
    got = session(t, "workdir:%s;remotewait;frame;command:Open the MATLAB command window;frame;clock;key:cmd+w;key:cmd+w;frame;within:300" % there, there + "/main.m",
                  env=dict(slow, FAKE_MATLAB_HOLD=t.path("never")))
    t.check("closed while it starts: at once", got[-1:], ["within 300 ms"])


def test_data_tips(t):
    # A figure's data in the Plots tab (what its axes draw, NAME.data): a
    # click by a point says its data tip, after the figure's title; a
    # Shift-drag brushes the points in its rectangle into the workspace of
    # the MATLAB that drew it, as `brushed`.
    setup(t)
    P = project(t)
    b = t.blit(P + "/main.m", size="1400x800", env=dict(SESSION))
    try:
        b("workdir:%s;frame;command:Open the MATLAB command window;matlabwait;matlabcmd:plot([0 5 10], [0 50 100]);matlabanswered;plotswait:1;frame;frame" % P)
        axes = drawn_axes(b)
        m = re.match(r"axes 0 at (\d+),(\d+),(\d+),(\d+) x 0\.\.10 y 0\.\.100$", axes)
        t.check("its axes", (bool(m), axes if not m else ""), (True, ""))
        if m:
            x0, y0, x1, y1 = (int(g) for g in m.groups())
            cx, cy = (x0 + x1) // 2, (y0 + y1) // 2
            t.check("a click by the middle point: its data tip", b.last("click:%d,%d;release;frame" % (cx + 3, cy - 2)), "blit: Line 1: x=5, y=50 (point 2)")
            t.check("a click far from any: none", b.last("click:%d,%d;release;frame;plotsdump" % (x0 + (x1 - x0) // 4, y0 + (y1 - y0) // 4)).startswith("1 plots"), True)
            got = b.last("click:%d,%d,1,shift;drag:%d,%d;drag:%d,%d;release;matlabanswered" % (x0 + 2, y0 + 2, cx, cy, cx + 8, cy + 8))
            t.check("Shift-dragged over it: brushed into MATLAB's workspace", got, "blit: 1 point brushed: in MATLAB's workspace as brushed (x and y a row each)")
            got = b.last("matlabcmd:disp(brushed);matlabanswered;matlabconsole")
            t.check("there", got.split(" | ")[-4:], [">> disp(brushed)", "     5    50", "", "> "])
    finally:
        b.close()


def test_publish_import_and_viewers(t):
    # A script with %% sections published by MATLAB (publish) as HTML; a
    # live script imported as a .m (its sections, its text as comments); a
    # system's step, Bode and pole-zero plots, MATLAB drawing each.
    setup(t)
    P = project(t)
    t.write("p/sec.m", "%% First\nx = 1:3\n%% Second\nplot(x, x)\n")
    os.makedirs(t.path("p/live"), exist_ok=True)
    shutil.copy(os.path.join(FIX, "waves.mlx"), t.path("p/live/waves.mlx"))
    got = session(t, "workdir:%s;frame;matlabwait;command:Publish the MATLAB script as HTML;matlabanswered;settle;frame" % P, P + "/sec.m")
    t.check("published", got[-1], "Published: @/p/html/sec.html")
    t.check("its sections", open(t.path("p/html/sec.html")).read(), "<html><body><h2>First</h2><h2>Second</h2></body></html>\n")
    got = session(t, "workdir:%s;frame;command:Import the live script as a .m;frame;dump" % P, P + "/live/waves.mlx")
    t.check("the live script, as a .m beside it", (got[-1], os.path.exists(t.path("p/live/waves.m"))), (">[waves.mlx waves.m*]", True))
    t.check("its sections, its text as comments", open(t.path("p/live/waves.m")).read() if os.path.exists(t.path("p/live/waves.m")) else "",
            "%% Waves\n% A sine, plotted & saved.\nx = linspace(0, 2*pi, 100);\nif x(1) < 1 && true\n    plot(x, sin(x));\nend\n%% Next\ndisp(\"done\")\n")
    got = session(t, "workdir:%s;frame;matlabwait;matlabcmd:G = tf(1, [1 1]);matlabanswered;command:Plot a system's step;matlabanswered;frame;finddump;key:Return;matlabanswered;plotswait:3;plotsdump" % P, P + "/main.m")
    # (The systems are picked from the workspace MATLAB is asked for: its
    # answer waited for before the picker is looked at.)
    t.check("the systems in the workspace; each plot", got[-2:], ["pick [] 1 : >G  1x1 tf", "3 plots G: step response* G: Bode* >G: poles and zeros*"])


def test_toolbox_and_what_it_needs(t):
    # "Package the MATLAB toolbox (.mltbx)": the project packaged by MATLAB
    # (the stand-in zips it), its version from Contents.m, hidden files and
    # release/ left out; "Show what the MATLAB function needs": the files it
    # calls and the toolboxes, MATLAB's own answer.
    setup(t)
    P = project(t)
    t.write("p/Contents.m", "% P  The lab's code\n% Version 1.3 (R2026b) 09-Dec-2026\n")
    t.write("p/filt.m", "function y = filt(x)\n  y = filter(fir1(8, 0.2), 1, x);\nend\n")
    t.write("p/run_it.m", "y = filt(solve(1));\n")
    t.write("p/.hidden/x.m", "x = 1;\n")
    got = session(t, "workdir:%s;frame;matlabwait;command:Package the MATLAB toolbox (.mltbx);matlabanswered;settle;frame;docdump:30" % P, P + "/main.m")
    j = " / ".join(got)
    t.check("packaged, said", "Packaged p.mltbx" in j, True)
    t.check("its page: name, version, where", "Toolbox p 1.3.0" in j and "release/p.mltbx" in j, True)
    names = zipfile.ZipFile(t.path("p/release/p.mltbx")).namelist() if os.path.exists(t.path("p/release/p.mltbx")) else []
    t.check("its files, not the hidden ones", ("fsroot/filt.m" in names, "fsroot/.hidden/x.m" in names), (True, False))
    got = session(t, "workdir:%s;frame;matlabwait;command:Show what the MATLAB function needs (files and toolboxes);matlabanswered;settle;frame;docdump:30" % P, P + "/run_it.m")
    j = " / ".join(got)
    t.check("said", "run_it.m needs 2 other files and 1 toolbox" in j or "run_it.m needs 3 other files and 1 toolbox" in j, True)
    t.check("the page: the toolbox, the project's files", "Signal Processing Toolbox" in j and "filt.m" in j and "solve.m" in j, True)
    got = session(t, "workdir:%s;frame;matlabwait;text:x;command:Show what the MATLAB function needs (files and toolboxes);frame;toastdump" % P, P + "/run_it.m")
    t.check("not saved: asked to be", "Save the file first: MATLAB reads it to say what it needs" in got[-1], True)


def slx(t, name, parts):
    """A Simulink model: a zip of XML parts."""
    os.makedirs(os.path.dirname(t.path(name)), exist_ok=True)
    with zipfile.ZipFile(t.path(name), "w") as z:
        for part, text in parts.items():
            z.writestr(part, text)
# The MATLAB jobs tab's rows (its keys' two lines left off), without the times, which are now's.
def jobs_tab(line):
    line = re.sub(r"\|MATLAB is running [^|]*", "", line)
    line = re.sub(r"(\w{3} [ \d]\d, |\d{4}-\d\d-\d\d|)\d\d:\d\d  +|\d{4}-\d\d-\d\d  +", "", line)
    return re.sub(r"  +(-|[\d:]+\d)(?=\|)", "", line).split("||")[1:]


def jobs_project(t):
    P = project(t)
    t.write("p/solve.m", "function y = solve(x)\n  y = inner(x);\n  function v = inner(k), v = k(4); end\nend\n")
    t.write("p/+pkg/helper.m", "function y = helper(x)\n  y = cost(x);\nend\n")
    t.write("p/old/helper.m", "function y = helper(x)\n  y = 1;\nend\n")
    env = {"FAKE_MATLAB_PARALLEL": os.path.join(FIX, "parallel"), "FAKE_MATLAB_LINES": t.path("jobs.log"), "FAKE_MATLAB_JOBS_END": t.path("jobs-end")}
    return P, env


def test_batch_jobs(t):
    # "Show MATLAB's parallel pool and batch jobs": this machine's profile's
    # jobs, a failed task opened at its line, a job's log and its results;
    # one that ends while the tab is open said, with the toolbox it wanted.
    setup(t)
    P, env = jobs_project(t)
    open_tab = "workdir:%s;frame;matlabwait;command:Show MATLAB's parallel pool and batch jobs;matlabanswered;frame;" % P
    got = session(t, open_tab + "embdump:matlabjobs;key:Down;key:Down;key:Return;settle;frame;docdump:0", P + "/main.m", env=env)
    t.check("no pool; the jobs, the newest first", jobs_tab(got[0] + "|"), [
        "Pool   none running", "Batch jobs   Processes, MATLAB's default profile, on MATLAB's own machine (they end with MATLAB)|"
        "  3  stats  running|  2  solve  failed|      task 1  solve.m:3  Index exceeds the number of array elements. Index must not exceed 3.|  1  sweep  finished|"])
    t.check("the failed task's line", got[-2:], ["", "> |  function v = inner(k), v = k(4); end"])
    got = session(t, open_tab + "key:Down;key:c;matlabanswered;frame;docdump:30;key:cmd+w;frame;key:o;matlabanswered;tablewait;tabledump", P + "/main.m", env=env)
    t.check("what it printed, and its error", "\n".join(got).count("Error using inner (line 3)") > 0, True)
    t.check("its results, as MATLAB's file of them", "out1" in got[-1], True)
    got = session(t, open_tab + "lua:io.open('%s', 'w'):close();key:r;matlabanswered;frame;toastdump;embdump:matlabjobs" % t.path("jobs-end"), P + "/main.m", env=env)
    t.check("one ended: said, with what it needed", any("Batch job 3 (stats) failed: 'fitlm' requires Statistics and Machine Learning Toolbox." in l for l in got), True)
    t.check("and in the tab", "stats.m:2  'fitlm' requires" in got[-1], True)


def test_batch_job_sent(t):
    # The file in front sent: a script, then a function with its inputs and
    # a pool of its own, to the profile chosen; cancelled, run again, deleted.
    setup(t)
    P, env = jobs_project(t)
    send = "command:Send the MATLAB file as a batch job;matlabanswered;frame;"
    got = session(t, "workdir:%s;frame;matlabwait;%skey:Return;frame;key:Return;matlabanswered;frame;embdump:matlabjobs;key:x;matlabanswered;frame;embdump:matlabjobs;"
                  "key:Return;frame;finddump;text:Run it;key:Return;matlabanswered;frame;embdump:matlabjobs;key:d;matlabanswered;frame;embdump:matlabjobs" % (P, send), P + "/main.m", env=env)
    tabs = [l for l in got if l.startswith("emb: Enter: a failed")]
    t.check("sent, and in the tab", "|  4  main   running" in tabs[0], True)
    t.check("cancelled", "|  4  main   failed" in tabs[1] and "The job was cancelled by user" in tabs[1], True)
    t.check("which is said once", [l for l in got if "Batch job 4" in l], ["Batch job 4 is cancelled", "Batch job 4 runs again as job 5"])
    t.check("run again as another", "|  5  main   running" in tabs[2], True)
    t.check("that one deleted", "|  5  " in tabs[3], False)
    t.write("jobs.log", "")
    session(t, "workdir:%s;frame;matlabwait;%skey:Down;key:Return;frame;key:BackSpace;text:4;key:Return;frame;key:Return;matlabanswered;frame" % (P, send), P + "/+pkg/helper.m", env=env)
    with open(t.path("jobs.log")) as f:
        lines = [l for l in f.read().split("\n") if l.startswith("batch")]
    t.check("a package's function, its inputs and its pool", lines, ["batch pkg.helper | Lab cluster | 4 | 1 | {0}"])


def test_parallel_pool(t):
    # A pool started with the workers asked for and stopped; each worker's
    # load read from the machine; a cluster's profile, whose failed task's
    # file is found in the project though it ran elsewhere.
    setup(t)
    P, env = jobs_project(t)
    got = session(t, "workdir:%s;frame;matlabwait;command:Show MATLAB's parallel pool and batch jobs;matlabanswered;frame;key:s;matlabanswered;frame;key:Return;frame;text:3;key:Return;"
                  "matlabanswered;embwait:matlabjobs=MB;embdump:matlabjobs;key:s;matlabanswered;embwait:matlabjobs=none running;embdump:matlabjobs" % P, P + "/main.m", env=env)
    tabs = [l for l in got if l.startswith("emb: Enter: a failed")]
    t.check("three workers, each with its load", len(re.findall(r"\|  \d   bench  \d+ +\d+% +\d+ MB  \w+", tabs[0])), 3)
    t.check("the pool said", "Pool   Processes, 3 workers, idle, stops after 30 minutes without work" in tabs[0], True)
    t.check("stopped", "Pool   none running" in tabs[-1], True)
    got = session(t, "workdir:%s;frame;matlabwait;command:Show MATLAB's parallel pool and batch jobs;matlabanswered;frame;key:p;frame;finddump;key:Down;key:Return;matlabanswered;frame;"
                  "embdump:matlabjobs;key:Down;key:Down;key:Down;key:Down;key:Down;key:Return;settle;frame;docdump:0" % P, P + "/main.m", env=env)
    tab = [l for l in got if l.startswith("emb: Enter: a failed")][-1]
    t.check("a cluster's jobs", "Batch jobs   Lab cluster|" in tab and "40 of 40 tasks done, 22 failed" in tab, True)
    t.check("its failed task's line, in the project's package", got[-1], "> |  y = cost(x);")


def test_no_parallel_toolbox(t):
    # A MATLAB without Parallel Computing Toolbox: named, and offered.
    setup(t)
    P = project(t)
    got = session(t, "workdir:%s;frame;matlabwait;command:Show MATLAB's parallel pool and batch jobs;matlabanswered;frame;embdump:matlabjobs;command:Start or stop MATLAB's parallel pool;matlabanswered;frame;toastdump" % P, P + "/main.m")
    t.check("the toolbox named", "Pools and batch jobs take Parallel Computing Toolbox, which this MATLAB does not have" in got[0], True)
    t.check("and on the command", any("Parallel Computing Toolbox is not installed in this MATLAB" in l for l in got[1:]), True)


def test_simulink_model(t):
    # "Show the Simulink model": an .slx (made here as Simulink lays one
    # out) read without Simulink: its systems drawn, its blocks' parameters.
    setup(t)
    P = project(t)
    slx(t, "p/plant.slx", {
        "simulink/blockdiagram.xml": '<ModelInformation><Model Name="plant"><P Name="Solver">ode45</P></Model></ModelInformation>',
        "simulink/systems/system_root.xml": '<System><Block BlockType="Sin" Name="Sine Wave" SID="1"><P Name="Amplitude">2</P></Block>'
                   '<Block BlockType="SubSystem" Name="Controller" SID="3"><System Ref="system_3"/></Block><Block BlockType="Scope" Name="Scope" SID="2"/>'
                   '<Line><P Name="Src">1#out:1</P><Branch><P Name="Dst">3#in:1</P></Branch><Branch><P Name="Dst">2#in:1</P></Branch></Line></System>',
        "simulink/systems/system_3.xml": '<System><Block BlockType="Gain" Name="Kp" SID="5"><P Name="Gain">0.5</P></Block></System>'})
    got = run(t, "workdir:%s;frame;command:Show the Simulink model;settle;frame;diagramwait;diagramtab;key:Tab;key:Return;frame;diagramwait;diagramtab" % P, P + "/main.m", n=80)
    t.check("a diagram tab: the model's first system, a block's parameters", "tab Simulink: plant" in got and "diagram 1 of 2 plant" in got and "Sine Wave: Sin \u00b7 Amplitude = 2" in got, True)
    t.check("Enter on the subsystem: into its system", "diagram 2 of 2 plant/Controller" in got and "Kp: Gain \u00b7 Gain = 0.5" in got, True)
    # One on another machine: Simulink, which runs on this one, is not asked
    # to run a file that is not here.
    t.env.update({"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.path("home"), "SHELL": "/bin/sh"})
    far = "plant.slx is on another machine, and Simulink runs on this one: open a copy of it here"
    got = run(t, "remotewait;frame;command:Run the Simulink model (sim);frame;command:Compare fixed point with floating point\u2026;key:Return;settle;frame", "ssh://box" + P + "/plant.slx", n=80)
    t.check("on another machine: said, run or run twice, and MATLAB not asked", (got.count(far), "sim(" in "".join(logged(t) or [])), (2, False))


# What Embedded Coder and HDL Coder write above the code of each block, for
# generated(t)'s model.
PLANT_C = """/*
 * File: plant.c
 *
 * Code generated for Simulink model 'plant'.
 */
#include "plant.h"

/* Model step function */
void plant_step(void)
{
  int16_T rtb_Kp;

  /* Gain: '<S1>/Kp' incorporates:
   *  Inport: '<Root>/In1'
   */
  rtb_Kp = (int16_T)((plant_ConstP.Kp_Gain * plant_U.In1) >> 15);

  /* Sum: '<S1>/Sum' */
  plant_B.Sum = (int16_T)(rtb_Kp + plant_B.Leak);

  /* UnitDelay: '<S1>/Unit Delay' */
  plant_Y.Out1 = plant_DW.UnitDelay_DSTATE;
}

/*-
 * '<Root>' : 'plant'
 * '<S1>'   : 'plant/Controller'
 */
"""
PLANT_VHDL = """-- -------------------------------------------------------------
-- File Name: hdlsrc/plant/Controller.vhd
-- Generated by MATLAB 26.2, Simulink HDL Coder 26.2
-- Module: Controller
-- Source Path: plant/Controller
-- -------------------------------------------------------------
LIBRARY IEEE;
USE IEEE.std_logic_1164.ALL;
USE IEEE.numeric_std.ALL;

ARCHITECTURE rtl OF Controller IS
BEGIN
  -- <S1>/Kp
  Kp_mul_temp <= to_signed(16#4000#, 16) * u_signed;
  Kp_out1 <= Kp_mul_temp(30 DOWNTO 15);

  -- <S1>/Sum
  Sum_out1 <= Kp_out1 + Leak_out1;

END rtl;
"""


def generated(t):
    """A model of two sample times whose controller has a loop with no delay
    in it, and the C and the VHDL generated from it."""
    P = t.path("m")
    block = lambda kind, name, sid, **p: '<Block BlockType="%s" Name="%s" SID="%d">%s</Block>' % (kind, name, sid, "".join('<P Name="%s">%s</P>' % kv for kv in p.items()))
    line = lambda a, *to: '<Line><P Name="Src">%s</P>%s</Line>' % (a, "".join('<Branch><P Name="Dst">%s</P></Branch>' % b for b in to))
    slx(t, "m/plant.slx", {
        "simulink/blockdiagram.xml": '<ModelInformation><Model Name="plant"><P Name="Solver">FixedStepDiscrete</P></Model></ModelInformation>',
        "simulink/systems/system_root.xml": "<System>" + block("Inport", "In1", 1, SampleTime="0.001") + '<Block BlockType="SubSystem" Name="Controller" SID="3"><System Ref="system_3"/></Block>'
        + block("Outport", "Out1", 2) + line("1#out:1", "3#in:1") + line("3#out:1", "2#in:1") + "</System>",
        "simulink/systems/system_3.xml": "<System>" + block("Inport", "u", 4) + block("Gain", "Kp", 5, Gain="0.5") + block("Sum", "Sum", 6) + block("Gain", "Leak", 7, Gain="0.9")
        + block("UnitDelay", "Unit&#10;Delay", 8, SampleTime="0.01") + block("Outport", "y", 9)
        + line("4#out:1", "5#in:1") + line("5#out:1", "6#in:1") + line("6#out:1", "7#in:1", "8#in:1") + line("7#out:1", "6#in:2") + line("8#out:1", "9#in:1") + "</System>"})
    t.write("m/plant_ert_rtw/plant.c", PLANT_C)
    t.write("m/hdlsrc/plant/Controller.vhd", PLANT_VHDL)
    return P


def test_model_marked(t):
    # The model's sample times and its algebraic loop on its diagram, and
    # which generated lines each block has.
    setup(t)
    P = generated(t)
    got = run(t, "workdir:%s;frame;command:Show the Simulink model;settle;frame;diagramwait;diagramtab;key:];frame;diagramwait;diagramtab" % P, n=80)
    t.check("a block's sample time", "In1: Inport \u00b7 0.001 s" in got, True)
    t.check("a slower part", "Unit Delay: UnitDelay \u00b7 0.01 s" in got, True)
    t.check("the loop, by its blocks", "Sum: Sum \u00b7 0.001 s \u00b7 in an algebraic loop" in got and "Leak: Gain \u00b7 Gain = 0.9 \u00b7 0.001 s \u00b7 in an algebraic loop" in got, True)
    t.check("said under the diagram's name", "Algebraic loop: Sum \u2192 Leak \u2192 Sum" in got, True)
    t.check("its generated lines", "(2 generated, first Controller.vhd:13-15)" in got, True)


GO = "command:Go to the generated code;settle;frame;diagramwait;settle;frame;"
AT = "lua:print(blit.info(0).name .. ' ' .. (blit.cursor()));"


def test_model_and_its_code(t):
    # A block to the line generated from it and back, in C and in HDL.
    setup(t)
    P = generated(t)
    at = lambda file, line: run(t, "workdir:%s;frame;lua:blit.set_cursor(%d, 0);frame;%sdiagramtab" % (P, line, GO), P + "/" + file, n=80)
    chosen = lambda got: " | ".join(re.findall(r"> (\S+: [^\u00b7(]*)", got)).strip()
    c, v = at("plant_ert_rtw/plant.c", 16), at("hdlsrc/plant/Controller.vhd", 18)
    t.check("a line of C: its block chosen in the model", chosen(c), "b5: Kp: Gain")
    t.check("a line of VHDL: its block", chosen(v), "b6: Sum: Sum")
    back = lambda file, line, keys: run(t, "workdir:%s;frame;lua:blit.set_cursor(%d, 0);frame;%s%s%s" % (P, line, GO, keys, AT), P + "/" + file)
    t.check("and back, to either: the VHDL first", back("plant_ert_rtw/plant.c", 16, "command:Go to the generated code;settle;frame;key:Return;settle;frame;"), "Controller.vhd 13")
    t.check("the C", back("plant_ert_rtw/plant.c", 16, "key:Return;settle;frame;key:Down;key:Return;settle;frame;"), "plant.c 13")
    t.check("a block with one: straight there", back("plant_ert_rtw/plant.c", 22, "key:Return;settle;frame;"), "plant.c 21")


def test_function_and_its_code(t):
    # A MATLAB function's line to the C and the Verilog made from it, and
    # back; another language's generator, that says it otherwise.
    setup(t)
    P = t.path("f")
    t.write("f/fir.m", "function y = fir(x)\n  a = x * 2;\n  y = a + 1;\nend\n")
    t.write("f/codegen/lib/fir/fir.c", "/*\n * File: fir.c\n *\n * MATLAB Coder version : 26.2\n */\ndouble fir(double x)\n{\n  double a;\n  /* 'fir:2' a = x * 2; */\n  a = x * 2.0;\n  /* 'fir:3' y = a + 1; */\n  return a + 1.0;\n}\n")
    t.write("f/codegen/fir/hdlsrc/fir_fixpt.v", "// Generated by MATLAB 26.2, MATLAB Coder 26.2 and HDL Coder 26.2\nmodule fir_fixpt(input [7:0] x, output [9:0] y);\n  wire [8:0] a;\n  //'fir:2' a = x * 2;\n  assign a = {x, 1'b0};\n  //'fir:3' y = a + 1;\n  assign y = a + 1;\nendmodule\n")
    t.write("f/src/Fir.scala", "class Fir extends Module {\n  val r = RegNext(io.x)\n}\n")
    t.write("f/out/Fir.sv", "// Generated by CIRCT firtool-1.62.0\nmodule Fir(input clock, input [7:0] io_x, output [7:0] io_y);\n  reg [7:0] r;\t// @[src/Fir.scala:2:18]\n  always @(posedge clock)\n    r <= io_x;\t// @[src/Fir.scala:2:18]\n  assign io_y = r;\nendmodule\n")
    at = lambda file, line, more="": run(t, "workdir:%s;frame;lua:blit.set_cursor(%d, 0);frame;%s%s%s" % (P, line, GO, more, AT), P + "/" + file)
    t.check("the Verilog", at("fir.m", 3, "text:.v;key:Return;settle;frame;"), "fir_fixpt.v 6")
    t.check("the C", at("fir.m", 2, "text:fir.c;key:Return;settle;frame;"), "fir.c 9")
    t.check("back from the C", at("codegen/lib/fir/fir.c", 12), "fir.m 3")
    t.check("back from the Verilog", at("codegen/fir/hdlsrc/fir_fixpt.v", 5), "fir.m 2")
    t.check("a Chisel module's: there", at("src/Fir.scala", 2, "key:Return;settle;frame;"), "Fir.sv 3")
    t.check("and back", at("out/Fir.sv", 5), "Fir.scala 2")


def test_fixed_against_floating(t):
    # The model run twice by MATLAB (the stand-in's plant.fixfloat.json),
    # each signal's drift on its block; two tables of signals; no MATLAB run
    # of a model it cannot load.
    setup(t)
    P = generated(t)
    n = 200
    times = [k * 0.001 for k in range(n)]
    ramp = [0.004 * k for k in range(n)]
    def signal(sid, off):
        return {"sid": str(sid), "port": 1, "name": "", "type": "sfix16_En10", "step": 2.0 ** -10, "lo": -32.0, "hi": 32 - 2.0 ** -10,
                "t": times, "fixed": [round(x * 1024) / 1024 + (off * (k - 60) / 1024 if k > 60 else 0) for k, x in enumerate(ramp)], "ft": times, "float": ramp}
    t.write("m/plant.fixfloat.json", json.dumps([signal(5, 0), signal(6, 1), signal(8, 1)]))
    ask = "command:Compare fixed point with floating point;frame;"
    got = " ;; ".join(session(t, "workdir:%s;frame;matlabwait;%skey:Return;matlabanswered;settle;frame;key:Return;settle;frame;diagramwait;toastdump;diagramtab;key:];frame;diagramwait;diagramtab" % (P, ask), P + "/plant.slx", t.write("m/a.m", "x = 1;\n")))
    t.check("the first signal that drifts, and from when", re.findall(r"\d of \d signals too far apart, first [^,]*, which drifts from [\d.]+ s", got)[:1], ["2 of 3 signals too far apart, first plant/Controller/Sum, which drifts from 0.062 s"])
    t.check("each block's own: goes into its plot", "Kp: Gain" in got and "agrees" in got and "drifts from 0.062 s" in got, True)
    t.write("m/fixed.csv", "time,Kp,Sum\n" + "".join("%g,%g,%g\n" % (a, round(x * 1024) / 1024, round(x * 16) / 16) for a, x in zip(times, ramp)))
    t.write("m/float.csv", "time,Kp,Sum\n" + "".join("%g,%g,%g\n" % (a, x, x) for a, x in zip(times, ramp)))
    tables = ask + "key:Down;key:Return;frame;text:%s;key:Return;settle;frame;text:%s;key:Return;settle;frame;key:cmd+a;text:0.01;key:Return;settle;frame;diagramwait;toastdump;diagramtab" % ("fixed.csv", "float.csv")
    got = run(t, "workdir:%s;frame;%s" % (P, tables), n=80)
    t.check("two tables, on the model they name the blocks of", "1 of 2 signals too far apart, first Sum" in got and "tab Simulink: plant" in got, True)
    os.remove(P + "/plant.slx")
    got = run(t, "workdir:%s;frame;%s" % (P, tables), n=80)
    t.check("with no model: a page of their own", "1 of 2 signals too far apart, first Sum" in got and "tab Fixed against floating point" in got, True)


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




def test_debug_console_stops(t):
    # A line of the debug console that reaches a breakpoint: MATLAB stops in
    # it, and the line is answered then, saying so; the frames are those of
    # where it stopped, and going on ends the line, back where it was.
    setup(t)
    P = project(t)
    t.write("p/dbg.m", "function y = dbg(x)\n  a = x * 2;\n  y = a;\nend\n")
    t.write("p/other.m", "function z = other(a)\n  b = a + 1;\n  z = b;\nend\n")
    t.write("p/.blit/run.json", '{ "configurations": [ { "name": "solve it", "matlab": "dbg(1);" } ] }\n')
    got = [re.sub(r"^blit: ", "", l) for l in t.once("workdir:%s;frame;buildsettle;open:%s/other.m;break:2;open:%s/dbg.m;break:3;command:Start or continue debugging;debugwait:stopped;frame;debugdump;"
                                                       "key:cmd+alt+y;text:other(5);key:Return;debugwait:answers;debugwait:stopped;frame;debugdump;docdump:12" % (P, P, P), P + "/main.m", size="1400x800")]
    dumps = [l for l in got if l.startswith("stopped (")]
    t.check("stopped in dbg, then in other", [re.sub(r"; output: .*", "", l) for l in dumps], ["stopped (breakpoint); stack: dbg@3; vars: x=1 a=2", "stopped (breakpoint); stack: other@2 dbg@3; vars: a=5"])
    t.check("the line answered", any("stopped in it" in l for l in got), True)


def test_failure_values(t):
    # A failed comparison's values (v in the Tests tab): Actual and
    # Expected, and the differences matlab.unittest's failure table lists.
    setup(t)
    P = project(t)
    # (matlab.unittest's JUnit report of a function test whose verifyEqual failed, as MATLAB wrote it.)
    t.write("p/tests/testMain.m", "function tests = testMain\n  tests = functiontests(localfunctions);\nend\n\nfunction testValues(tc)\n  verifyEqual(tc, [1 5 3], [1 3 3])\nend\n")
    t.write("p/tests/junit.xml", real("test-fail.junit.xml", ("@P@/p-fn", os.path.realpath(P))))
    got = run(t, "workdir:%s;frame;buildsettle;command:Run the tests;testdump;command:Show Tests;frame;key:v;frame;dump" % P, P + "/main.m", n=2)
    t.check("failed; v: its values, in a tab", (got.split(" ;; ")[0], "testMain.testValues.txt" in got), ("MATLAB in tests: xtestMain.testValues", True))
    f = t.path("cache/matlab/failures/testMain.testValues.txt")
    text = open(f).read() if os.path.exists(f) else ""
    t.check("the differences, then Actual and Expected", text.split("What matlab.unittest said")[0],
            "testMain.testValues\n\nDifferences (1)\n  index   actual   expected   difference\n  2       5        3          2\n\n"
            "Actual\n     1     5     3\n\nExpected\n     1     3     3\n\n")


def test_a_test_that_errored(t):
    # A test that did not run to completion (a script test calling
    # verifyEqual, which only a function test's tc has): matlab.unittest's
    # JUnit report, as MATLAB wrote it, has it as an <error>, not a
    # <failure>: failed all the same.
    setup(t)
    P = project(t)
    t.write("p/tests/testMain.m", "% A test.\nverifyEqual([1 5 3], [1 3 3])\n")
    t.write("p/tests/junit.xml", real("test-error.junit.xml"))
    got = run(t, "workdir:%s;frame;buildsettle;command:Run the tests;testdump;command:Show Tests;frame;key:v;frame;dump" % P, P + "/main.m", n=2)
    t.check("errored: failed; v: what MATLAB said of it, in a tab (no values to compare)", got.split(" ;; ")[:2],
            ["MATLAB in tests: xtestMain", "V(>[main.m Failure: testMain*] / [testMain*])0.70"])


COBERTURA = """<?xml version="1.0" encoding="UTF-8" standalone="no" ?>
<coverage branch-rate="NaN" branches-covered="NaN" branches-valid="NaN" complexity="NaN" line-rate="0.5" lines-covered="2" lines-valid="4" timestamp="1796737160.3783" version="">
  <sources>
    <source>%s/</source>
  </sources>
  <packages>
    <package branch-rate="NaN" complexity="NaN" line-rate="0.5" name="">
      <classes>
        <class branch-rate="NaN" complexity="NaN" filename="solve.m" line-rate="0.66667" name="solve">
          <methods/>
          <lines>
            <line hits="1" number="2"/>
            <line hits="0" number="3"/>
          </lines>
        </class>
        <class branch-rate="NaN" complexity="NaN" filename="main.m" line-rate="1" name="main">
          <methods/>
          <lines>
            <line hits="1" number="2"/>
          </lines>
        </class>
        <class branch-rate="NaN" complexity="NaN" filename="tests/testMain.m" line-rate="0" name="testMain">
          <methods/>
          <lines>
            <line hits="0" number="2"/>
          </lines>
        </class>
      </classes>
    </package>
  </packages>
</coverage>
"""


def test_coverage(t):
    # Run the tests with coverage: matlab.unittest's CodeCoveragePlugin
    # over the code (the folder above tests/), as Cobertura's XML (as
    # MATLAB R2026b writes it), its lines in the gutters as a run's with
    # coverage are; the test files, which it counts, left out.
    setup(t)
    P = project(t)
    t.write("p/tests/testMain.m", "% A test.\nassert(solve(1) == 1)\n")
    t.write("p/tests/junit.xml", '<?xml version="1.0"?><testsuites><testsuite name="testMain"><testcase classname="testMain" name="testMain" time="0.1"/></testsuite></testsuites>\n')
    t.write("p/tests/cobertura.xml", COBERTURA % P)
    got = run(t, "workdir:%s;frame;buildsettle;command:Run the tests with coverage;testdump;coveragedump" % P, P + "/solve.m", n=2)
    t.check("the test passed; solve.m's lines ran and missed, each file's share", got, "MATLAB in tests: +testMain ;; here: ran 2, missed 3 | files: main.m=100% solve.m=50%")
    said = [l for l in open(t.path("matlab.log")).read().split("\n") if "CoberturaFormat(" in l] if os.path.exists(t.path("matlab.log")) else []
    t.check("the plugin: the folder above tests/", bool(said) and "CodeCoveragePlugin.forFolder(c, 'IncludingSubfolders', true" in said[0] and "if any(strcmpi(f, {'tests', 'test'})), c = p; end" in said[0], True)


MEX_C = """#include "mex.h"

int twice_calls;

void mexFunction(int nlhs, mxArray* plhs[], int nrhs, const mxArray* prhs[]) {
    int k = 21;
    k = k * 2;
    twice_calls += k;
}
"""


def test_mex_there(t):
    # On another machine: the MEX sources among the others found by one
    # question, an odd name and all, not by reading each file there.
    setup(t)
    there = "ssh://box" + t.path("p")
    t.write("p/two's.c", MEX_C)
    t.write("p/src/twice.cpp", MEX_C)
    for i in range(5):
        t.write("p/src/plain%d.cpp" % i, "int plain%d() { return %d; }\n" % (i, i))
    got = session(t, "workdir:%s;remotewait;frame;buildsettle;lua:for _, k in ipairs(blit.build.tasks()) do if k.name == 'Build the MEX files' then print(k.cmd) end end" % there,
                  env={"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.path("home"), "SHELL": "/bin/sh"})
    t.check("both, and no other", shlex.split(got[-1])[-1] if got else got, "mex -g -outdir '.' 'two''s.c'; mex -g -outdir 'src' 'src/twice.cpp'")


def test_mex(t):
    # A MEX function's C: the Build tab's tasks build it with mex -g; "Debug
    # the MEX file in MATLAB" builds it in the command window's MATLAB and
    # attaches the native debugger to that MATLAB, where a breakpoint in
    # the C stops it as the command window calls the function. (The
    # stand-in MATLAB is a Python process: the MEX file a library it loads.)
    if not shutil.which("cc") or not (shutil.which("gdb") or shutil.which("lldb-dap")):
        t.skip("no cc, or no gdb or lldb-dap")
    # (Attaching, as debug.py's test_attaching: not where Linux lets a
    # debugger attach only to what it started, Yama's ptrace_scope above 0,
    # unless the tests are root.)
    try:
        with open("/proc/sys/kernel/yama/ptrace_scope") as f:
            scope = f.read().strip()
    except OSError:
        scope = "0"
    if scope != "0" and os.getuid() != 0:
        t.skip("Yama's ptrace_scope is %s" % scope)
    setup(t)
    P = project(t)
    t.write("p/twice.c", MEX_C)
    tasks = "lua:for _, k in ipairs(blit.build.tasks()) do if k.system == 'MATLAB' and k.name:find('MEX') then print(k.name .. ' = ' .. k.cmd) end end"
    t.check("its tasks", run(t, "workdir:%s;frame;buildsettle;%s" % (P, tasks), n=2),
            "Build the MEX files = matlab -batch 'mex -g -outdir '\\''.'\\'' '\\''twice.c'\\''' ;; "
            "Build the MEX file = cd ${fileDirname} && matlab -batch 'mex -g -outdir '\\''.'\\'' '\\''${fileBasename}'\\'''")
    got = session(t, "workdir:%s;frame;open:%s/twice.c;break:7;command:Debug the MEX file in MATLAB;matlabanswered;debugoutwait:running;debugwait:answers;"
                  "matlabcmd:twice;debugwait:stopped;debugdump;key:F5;matlabanswered;matlabcmd:disp(7);matlabanswered;matlabconsole" % (P, P), P + "/main.m")
    stop = next((l for l in got if l.startswith("stopped")), "")
    pid = got[1].split("process ")[-1].split(")")[0] if len(got) > 1 else ""
    t.check("built with -g in MATLAB, attached; stopped in the C as MATLAB called it, its variables read; on, MATLAB at its prompt again",
            (got[:2], stop.split(" ")[:4], "k=21" in stop, got[-1].split(" | ")[2:]),
            (["Building twice with mex -g in MATLAB…", "The native debugger is attached to MATLAB (process %s): call twice in the command window, and its breakpoints stop there" % pid],
             ["stopped", "(breakpoint);", "stack:", "mexFunction@7"], True,
             [">> clear mex; mex -g -outdir '@/p' '@/p/twice.c'; addpath('@/p')", "Building with 'gcc'.", "MEX completed successfully.", ">> twice", ">> disp(7)", "7", "> "]))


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
    # (What blit_profile really wrote of it: the functions in MATLAB's order, the script last.)
    t.write("p/orbit.profile.json", real("orbit.profile.json", ("@P@/p", os.path.realpath(P))))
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
    t.check("MATLAB 7.3's: read as HDF5 is (Python's h5py; not a MAT-file the MAT reader refused)", (got.startswith("new.mat"), "not a MAT-file" in got), (True, False))


def test_live_script(t):
    # A live script: its code and text as MATLAB's plain-text live code.
    t.init(INIT)
    shutil.copy(os.path.join(FIX, "waves.mlx"), t.path("waves.mlx"))
    got = run(t, "frame;lua:print(table.concat(blit.lines(0, 1, 8), ' / '));lua:print(blit.info(0).language);text:zz;lua:print(blit.lines(0, 1, 1)[1])", t.path("waves.mlx"), n=3)
    t.check("its code and its text; MATLAB; typed into", got,
            "%[text] # Waves / %[text] A sine, **plotted** & saved. / x = linspace(0, 2*pi, 100); / if x(1) < 1 && true /     plot(x, sin(x)); / end / %[text] ## Next / disp(\"done\") ;; matlab ;; zz%[text] # Waves")
    # Saved as MATLAB's plain-text live script (a .m), to edit as text.
    got = run(t, "frame;command:Save the live script as plain text (.m)…;key:Return;frame;lua:print(table.concat(blit.lines(0, 1, 14), ' / '))", t.path("waves.mlx"))
    t.check("as a plain-text live script", got.split(" ;; ")[-1],
            "%[text] # Waves / %[text] A sine, **plotted** & saved. / x = linspace(0, 2*pi, 100); / if x(1) < 1 && true /     plot(x, sin(x)); / end / %[text] ## Next / disp(\"done\") /  / "
            "%[appendix]{\"version\":\"1.0\"} / %--- / %[metadata:view] / %   data: {\"layout\":\"inline\"} / %---")
    t.check("written as wavesLive.m", os.path.exists(t.path("wavesLive.m")), True)
    # Its name taken: asked about as every save is, and back with one undo.
    for command, name in (("Save the live script as plain text (.m)\u2026;key:Return", "wavesLive.m"), ("Import the live script as a .m", "waves.m")):
        t.write(name, "% mine\n")
        got = t.once("frame;answer:no;command:%s;settle;frame;asked" % command, t.path("waves.mlx"))
        t.check(name + " is taken: asked, and left", (got[-1], open(t.path(name)).read()), (name + " is there already, and blit has no record of writing it. Write over it?", "% mine\n"))
        t.once("frame;command:%s;settle;frame;command:Undo the last change to files;settle;frame" % command, t.path("waves.mlx"))
        t.check(name + ": written, and back with one undo", open(t.path(name)).read(), "% mine\n")
    # An App Designer app: its classdef, shown read-only the same way.
    with zipfile.ZipFile(t.path("app1.mlapp"), "w") as z:
        z.writestr("[Content_Types].xml", "<Types/>")
        z.writestr("matlab/document.xml", '<?xml version="1.0" encoding="UTF-8"?><w:document xmlns:w="http://schemas.openxmlformats.org/wordprocessingml/2006/main"><w:body><w:p><w:pPr><w:pStyle w:val="code"/></w:pPr>'
                   '<w:r><w:t><![CDATA[classdef app1 < matlab.apps.AppBase\n    properties (Access = public)\n        UIFigure  matlab.ui.Figure\n    end\nend]]></w:t></w:r></w:p></w:body></w:document>')
    got = run(t, "frame;lua:print(table.concat(blit.lines(0, 1, 5), ' / '));lua:print(blit.info(0).language)", t.path("app1.mlapp"), n=2)
    t.check("an app's code", got, "classdef app1 < matlab.apps.AppBase /     properties (Access = public) /         UIFigure  matlab.ui.Figure /     end / end ;; matlab")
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



def test_mat_objects(t):
    # MATLAB's newer objects, in a file MATLAB R2026b wrote (save -v7; its
    # own text for each in objects_expected.txt): each read from the file's
    # subsystem and shown as MATLAB shows it. A string in quotes, a missing
    # one <missing>; a datetime in its format (none: the date alone when
    # every one is at midnight), in its time zone; a categorical's category,
    # <undefined> for none; a duration's digits; a table's variables as its
    # columns, its row names first; each inside a struct and a cell too.
    t.init(INIT)
    shutil.copy(os.path.join(FIX, "objects_v7.mat"), t.path("objects_v7.mat"))
    p = t.path("objects_v7.mat")
    rows = lambda got: got.split(" | rows ")[-1]
    got = " ;; ".join(t.once("tablewait;frame;tabledump;key:shift+G;key:k;key:k;key:k;key:k;key:k;key:k;key:k;frame;tabledump;key:shift+G;frame;tabledump", p, size="1400x330"))
    t.check("listed: each with MATLAB's class, its size and its value", " ;; ".join(rows(l) for l in got.split(" ;; ")),
            '1:s1,string,1x1,"hello" 2:s2,string,2x2,2x2 string 3:s0,string,0x3,0x3 string 4:d1,datetime,1x1,15-Mar-2024 13:45:30 5:d2,datetime,2x2,2x2 datetime ;; '
            "6:d3,datetime,1x1,30-Jun-2021 12:00:00 7:d4,datetime,1x1,02/01/2024 8:c1,categorical,1x4,[red green red blue] 9:c2,categorical,4x1,[lo; hi; mid; <undefined>] 10:t1,table,3x5,variables: n, s, c, d, cel ;; "
            "9:c2,categorical,4x1,[lo; hi; mid; <undefined>] 10:t1,table,3x5,variables: n, s, c, d, cel 11:du,duration,1x1,01:30:15 12:st,struct,1x1,fields: name, when 13:ce,cell,1x3,1x3 cell")
    opened = lambda k: rows(table(t, "tablewait;" + "key:j;" * k + "key:Return;tablewait;frame;tabledump", p).split(" ;; ")[-1])
    t.check("a string array: its rows and columns", opened(1), '1:"a","bc" 2:<missing>,"déjà"')
    t.check("a datetime array: NaT for none", opened(4), "1:01-Jan-2020 00:00:00,NaT 2:30-Jun-2021 00:00:00,31-Dec-1999 23:59:59")
    t.check("a categorical's, a row as a column", opened(7), "1:red 2:green 3:red 4:blue")
    t.check("a table: its rows, its variables", opened(9), "1:r1,1,\"x\",a,01-Jan-2024,{'p'} 2:r2,2,\"y\",b,02-Jan-2024,{'q'} 3:r3,3,\"z\",a,03-Jan-2024,{'r'}")
    t.check("in a struct", opened(11), '1:name,string,1x1,"inside" 2:when,datetime,1x1,01-Jan-2000')
    t.check("in a cell", opened(12), '1:{1,1},string,1x1,"cellstr" 2:{1,2},datetime,1x1,03-Feb-2001 3:{1,3},categorical,1x1,k')
