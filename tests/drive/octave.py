"""GNU Octave in MATLAB's place, and what a MATLAB project needs, with
neither here: the Build tab's run, the command window, a script's sections
and the debugger by Octave where there is no MATLAB (tests/fake-octave.py
stands in for it), and by the pin; a script run in both, and what Octave
lacks; the project's products, installed and licensed or not; a start
timed; figures drawn while a program runs; a live script (.mlx) edited,
saved and made of a script. The last test is of a real Octave, where one
is installed.
"""

import glob
import json
import os
import re
import shutil
import zipfile

import drive

INIT = "blit.opt.git.enabled = false\nblit.opt.editor.restore = false\nblit.opt.lsp.enabled = false\nblit.opt.editor.modal = false\n"
FIX = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "matlab")
PNG = bytes.fromhex("89504e470d0a1a0a0000000d4948445200000001000000010806000000"
                    "1f15c4890000000d49444154789c63f8cfc0f01f0005000201e5274ade0000000049454e44ae426082")
SESSION = {"BLIT_MATLAB_SESSION": None, "BLIT_MATLAB_IDLE_MS": "300"}


def setup(t, octave=True, matlab=False):
    """init.lua's, a home of the test's own, and on PATH the stand-ins asked
    for; no MATLAB or Octave of this machine's is looked for (its programs'
    folders are none, and PATH has the few tools a run needs)."""
    t.init(INIT)
    for d in ("home", "bin", "p", "MATLAB/R2099a/bin"):
        os.makedirs(t.path(d), exist_ok=True)
    for tool in ("sh", "env", "python3", "cat", "sed", "grep", "cp", "mv", "date", "sleep", "touch", "rm", "ls", "uname", "stty", "head", "cc", "gcc", "as", "ld"):
        at = shutil.which(tool)
        if at and not os.path.lexists(t.path("bin/" + tool)):
            os.symlink(at, t.path("bin/" + tool))
    if octave:
        os.symlink(os.path.join(t.here, "fake-octave.py"), t.path("bin/octave"))
    if matlab:
        shutil.copy(os.path.join(t.here, "fake-matlab.sh"), t.path("MATLAB/R2099a/bin/matlab"))
        os.chmod(t.path("MATLAB/R2099a/bin/matlab"), 0o755)
        os.symlink(t.path("MATLAB/R2099a/bin/matlab"), t.path("bin/matlab"))
    t.env.update({"HOME": t.path("home"), "PATH": t.path("bin"), "BLIT_PROGRAM_DIRS": "", "FAKE_OCTAVE_LOG": t.path("octave.log"), "FAKE_MATLAB_LOG": t.path("matlab.log"),
                  "FAKE_MATLAB_PY": os.path.join(t.here, "fake-matlab-session.py"), "FAKE_OCTAVE_LACKS": "table=datatypes parfeval="})
    return t.path("p")


def said(t, script, *files, env=None, size="1400x800"):
    """Every line blit printed for the script (its folder written @, "blit: " left off)."""
    return [re.sub(r"^blit: ", "", l.replace(os.path.realpath(t.dir), "@").replace(t.dir, "@")) for l in t.once(script, *files, size=size, env=env)]


def text_of(path):
    try:
        with open(path, encoding="utf-8") as f:
            return f.read()
    except OSError:
        return ""


def test_a_run(t):
    # With no MATLAB here: Run the file is Octave's, in the file's folder,
    # with blit's helpers; what the file uses that Octave has not is said,
    # its error and warning are problems, and its figure in the Plots tab.
    P = setup(t)
    t.write("p/main.m", "T = table(1);\ny = lack(2);\nfunction r = lack(v)\n  warning('Slow.');\n  r = parfeval(v);\nend\n")
    t.write("p/main.octave", "warning: Slow.\nwarning: called from\n    lack at line 2 column 3\n    main at line 2 column 1\n\nerror: 'parfeval' undefined\nerror: called from\n    main>lack at line 5 column 3\n    main at line 2 column 1\n")
    t.write("p/main.octave.status", "1\n")
    got = said(t, "workdir:%s;frame;buildsettle;buildrun:Run the file;buildwait;problemsdump" % P, P + "/main.m")
    t.check("said that it is Octave's, and what it lacks", any(l.startswith("No MATLAB here: Octave runs it. Octave lacks ") and "table (line 1" in l for l in got), True)
    t.check("its error and its warning, at their lines", got[-1],
            "button: \u25b6 Run the file \u00b7 1 error | Run the file 2 \u00b7 failed (exit 1) | file main.m | >W 2:1 Slow. | E 5:3 'parfeval' undefined")
    log = text_of(t.path("octave.log")).splitlines()
    t.check("how it was run", [l.replace(os.path.realpath(t.dir), "@") for l in log], ["@/p|--no-gui --quiet --eval|main; if exist(\"blit_figures\", \"file\"), blit_figures, end"])
    t.write("p/waves.m", "plot(1:3)\n")
    with open(t.path("p/waves.png"), "wb") as f:
        f.write(PNG)
    got = said(t, "workdir:%s;frame;buildsettle;buildrun:Run the file;buildwait;plotswait:1;frame;plotsdump" % P, P + "/waves.m")
    t.check("its figure; nothing lacking", (got[-1], [l for l in got if "Octave runs it" in l]), ("1 plots >Figure 1: waves", ["No MATLAB here: Octave runs it"]))


def test_neither(t):
    # Neither is here: each feature says so, and the rest goes on.
    P = setup(t, octave=False)
    t.write("p/main.m", "x = 1;\n")
    got = said(t, "workdir:%s;frame;command:Open the MATLAB command window;frame;matlabconsole;key:cmd+w;frame;command:Run the MATLAB file in Octave too;frame;command:Show what slows MATLAB's startup;frame" % P, P + "/main.m")
    t.check("the command window", any("No MATLAB on this machine, and no Octave (blit looks" in l for l in got), True)
    t.check("a run in both; a start timed", [l for l in got if l in ("Neither MATLAB nor Octave on this machine", "No MATLAB on this machine, and no Octave")],
            ["Neither MATLAB nor Octave on this machine", "No MATLAB on this machine, and no Octave"])


def test_command_window(t):
    # The command window is Octave's: its title, a line's output, the
    # workspace; a function stopped in at an error shows debug>.
    P = setup(t)
    t.write("p/main.m", "x = 1;\n")
    got = said(t, "workdir:%s;frame;command:Open the MATLAB command window;matlabwait;matlabcmd:x = 1:3;matlabanswered;matlabconsole;matlabdump;command:MATLAB: stop on NaN or Inf;frame;"
                  "command:Show MATLAB's workspace;matlabanswered;tablewait;tabledump" % P, P + "/main.m", env=SESSION)
    t.check("a line run in it", [l for l in got if l.startswith(">> | ")][-1:], [">> | ~GNU Octave, @/bin/octave, as there is no MATLAB here | >> x = 1:3 | x = |  |      1     2     3 |  | > "])
    t.check("Octave's own, ready", "octave: ready" in got, True)
    t.check("what it has not is said", any(l.startswith("Octave has no stop at NaN or Inf") for l in got), True)
    t.check("its variables", got[-1].split(" | rows ")[-1].split(",")[:2], ["1:x", "1x3"])


def test_sections_drawn_live(t):
    # A section that draws in a loop: its figure is under it while it runs
    # (one picture, drawn again in its place), and the last at its end.
    P = setup(t)
    t.write("p/loop.m", "%% Draw\nplot([1 2], [1 2])\ndrawnow\nplot([1 2 3], [1 2 3])\npause(30)\n%% More\nplot([4 5], [1 2])\ndrawnow\ndisp(7)\n")
    lines = {"FAKE_MATLAB_LINES": t.path("lines.log")}
    got = said(t, "workdir:%s;frame;matlabwait;command:Run the MATLAB section;filewait:%s|pausing;plotswait:1;plotsdump;settle:300;frame;nbdump;command:Interrupt MATLAB;matlabanswered;frame;matlabdump" % (P, t.path("lines.log")),
               P + "/loop.m", env=dict(SESSION, **lines))
    t.check("in the Plots tab while it runs", any(l.startswith("1 plots >") for l in got), True)
    got = said(t, "workdir:%s;frame;matlabwait;key:G;key:%s;command:Run the MATLAB section;matlabanswered;settle;frame;nbdump" % (P, "cmd+Down" if t.mac else "cmd+End"), P + "/loop.m", env=dict(SESSION, **lines))
    t.check("one picture of it, not two", sum(l.count("[image/png]") for l in got[-1:]), 1)


def test_drawn_while_a_run_goes(t):
    # MATLAB's run from the Build tab: its figure in the Plots tab before
    # the program has ended (it waits for the test's word to go on).
    P = setup(t, octave=False, matlab=True)
    t.write("p/slow.m", "for k = 1:9, plot(1:k), drawnow, end\n")
    for name in ("slow.live.png", "slow.png"):
        with open(t.path("p/" + name), "wb") as f:
            f.write(PNG)
    b = t.blit(P + "/slow.m", size="1400x800")
    plots = [b.last("workdir:%s;frame;buildsettle;buildrun:Run the file;plotswait:1;frame;plotsdump" % P)]
    t.write("p/slow.go", "")
    b("buildwait;settle")
    # (The picture drawn again is noticed by its folder's watch: a Mac's says so a moment later.)
    drive.wait_for(lambda: "so far" not in b.last("frame;plotsdump"), 10 * t.slowdown)
    plots.append(b.last("frame;plotsdump"))
    t.check("while it runs, then at its end", plots, ["1 plots >Figure 1: slow so far", "1 plots >Figure 1: slow"])


def test_the_pin(t):
    # Both here: MATLAB's, until the project asks for Octave.
    P = setup(t, matlab=True)
    t.write("p/main.m", "x = 1;\n")
    t.write("p/main.out", "")
    go = "workdir:%s;frame;buildsettle;buildrun:Run the file;buildwait" % P
    said(t, go, P + "/main.m")
    t.check("MATLAB's", (bool(text_of(t.path("matlab.log"))), text_of(t.path("octave.log"))), (True, ""))
    os.remove(t.path("matlab.log"))
    init = t.write("pin.lua", INIT + 'blit.opt.matlab.release = "octave"\n')
    got = said(t, go, P + "/main.m", env={"BLIT_INIT": init})
    t.check("pinned: Octave's", (text_of(t.path("matlab.log")), bool(text_of(t.path("octave.log"))), any(l.startswith("Octave runs it") for l in got)), ("", True, True))
    got = said(t, "workdir:%s;frame;command:Choose the project's MATLAB\u2026;frame;finddump" % P, P + "/main.m")
    t.check("in the list to choose from", ("R2099a" in got[-1], "Octave  @/bin/octave" in got[-1]), (True, True))


def test_run_in_both(t):
    # The script in both, one after the other: how each ended, what they
    # printed that differs, and what Octave lacks, by Octave's own word.
    P = setup(t, matlab=True)
    t.write("p/main.m", "T = table(1);\nx = pi\ns = \"a\" + \"b\"\n")
    t.write("p/main.out", "\nx =\n\n    3.1416\n\ns = \n\n    \"ab\"\n")
    t.write("p/main.octave", "error: 'table' undefined\n")
    t.write("p/main.octave.status", "1\n")
    got = said(t, "workdir:%s;frame;command:Run the MATLAB file in Octave too;settle;frame;mdwait;docdump:400" % P, P + "/main.m")
    md = " / ".join(got)
    t.check("said", any(l.startswith("main.m did not run to its end in Octave. Octave lacks table (line 1, its datatypes package)") for l in got), True)
    t.check("the page", [w for w in ("MATLAB and Octave", "ran to its end", "an error (status 1)", "`table`", "pkg install -forge datatypes", "What they printed", "`x =`") if w not in md], [])
    # (Octave alone: what it lacks all the same.)
    os.remove(t.path("bin/matlab"))
    os.remove(t.path("p/main.octave.status"))
    got = said(t, "workdir:%s;frame;command:Run the MATLAB file in Octave too;settle;frame;mdwait;docdump:400" % P, P + "/main.m")
    t.check("no MATLAB: Octave's side alone", (any(l.startswith("main.m ran in Octave. Octave lacks table") for l in got), "not run: it is not on this machine" in " / ".join(got)), (True, True))


def test_what_the_project_needs(t):
    # Its products: by MATLAB's word (which are installed, which have a
    # licence), and with no MATLAB by blit's own list.
    P = setup(t, matlab=True)
    t.write("p/main.m", "[b, a] = butter(4, 0.2);\nm = fitlm(1:3, 4:6);\n")
    t.write("p/lib/more.m", "function y = more(x)\ny = filtfilt(1, 2, x);\nend\n")
    go = "workdir:%s;frame;matlabwait;command:Show the toolboxes and licences the project needs;settle;matlabanswered;settle;frame;mdwait;docdump:400" % P
    got = said(t, go, P + "/main.m", env=dict(SESSION, FAKE_MATLAB_HAS="Signal Processing Toolbox!"))
    t.check("said", any(l == "p needs 2 toolboxes, 2 of them not installed or not licensed here" for l in got), True)
    md = " / ".join(got)
    t.check("the page", [w for w in ("Signal Processing Toolbox", "**none**", "Statistics and Machine Learning Toolbox", "**no**", "butter", "lib/more.m", "signal 1.4.6") if w not in md], [])
    os.remove(t.path("bin/matlab"))
    got = said(t, go, P + "/main.m", env=SESSION)
    t.check("no MATLAB: by blit's list", (any(l == "p needs 2 toolboxes" for l in got), "MATLAB was not asked" in " / ".join(got)), (True, True))


def test_a_start_timed(t):
    # MATLAB's start: its own steps, the user's startup.m line by line, a
    # folder gone from the path, a licence server; and Octave's.
    P = setup(t, matlab=True)
    t.write("p/main.m", "x = 1;\n")
    t.write("start/start.json", json.dumps({"engine": "MATLAB", "version": "R2099a", "total": 21.5, "files": [
        {"path": "/home/me/Documents/MATLAB/startup.m", "seconds": 6.5, "error": "", "lines": [{"line": 3, "seconds": 6.1, "code": "addpath(genpath('/net/tools'))"}]}],
        "folders": 210, "slow": [{"path": "/net/tools/big", "seconds": 1.5}], "missing": ["/home/me/gone"], "prefs": "/home/me/.matlab/R2099a", "prefs_seconds": 0.01,
        "license": ["27000@licences"], "inuse": ["matlab"], "products": 3}))
    t.write("start/start.timing", "    MATLAB Startup Performance Metrics (In Seconds)\n\ntotal   item     gap      description\n 0.85   0.85    0.00   MATLAB script\n10.83   9.98    0.00   Startup File\n")
    go = "workdir:%s;frame;command:Show what slows MATLAB's startup;settle;frame;" % P
    got = said(t, go + "mdwait;docdump:400", P + "/main.m", env={"FAKE_MATLAB_START_DIR": t.path("start")})
    t.check("said", any(l.startswith("MATLAB starts in 21.5 s: ") and l.endswith(" things to look at") for l in got), True)
    t.check("MATLAB's own steps, their file in the home folder gone", ("Startup File" in " / ".join(got), [f for f in os.listdir(t.env.get("HOME") or os.path.expanduser("~")) if f.startswith("timing_log.")]), (True, []))
    t.check("the page", [w for w in ("startup.m", "genpath", "/net/tools/big", "/home/me/gone", "27000@licences") if w not in " / ".join(got)], [])
    os.remove(t.path("bin/matlab"))
    got = said(t, go + "mdwait;docdump:400", P + "/main.m")
    t.check("Octave's, with the user's files and without", (any(l.startswith("Octave starts in 2.5 s: ") for l in got), ".octaverc" in " / ".join(got)), (True, True))


DEBUG = ("workdir:%s;frame;buildsettle;open:%s/twice.m;break:2;debugpanel;frame;command:Start or continue debugging;debugwait:stopped;frame;debugdump;command:Step over;debugwait:stopped;frame;debugdump;"
         "command:Start or continue debugging;debugwait:idle;frame;debugdump")


def debugged(t, P):
    """A run configuration's program debugged by the Octave on PATH: stopped at twice.m's line 2, stepped, run to its end."""
    t.write("p/twice.m", "function y = twice(x)\n  z = 2 * x;\n  y = z + 1;\nend\n")
    t.write("p/main.m", "a = 4;\nb = twice(a);\ndisp(b)\n")
    t.write("p/.blit/run.json", '{ "configurations": [ { "name": "main", "matlab": "main" } ] }\n')
    return said(t, DEBUG % (P, P), P + "/main.m")[-4:]


def test_debugged_in_octave(t):
    # Debugging with no MATLAB: Octave's debugger, stopped at a breakpoint
    # (its own lines on the stop left out of the output), and a step.
    P = setup(t)
    t.env["FAKE_MATLAB_LINES"] = t.path("lines.log")
    got = debugged(t, P)
    t.check("stopped, stepped, ended", got, [
        "Octave debugs main, stopping at 1 breakpoint: its stack, variables and stepping in the Debug tab",
        "stopped (breakpoint); stack: twice@2 main@2; vars: x=4", "stopped (step); stack: twice@3 main@2; vars: x=4 z=8", "idle; output: 9 | [exited with code 0]"])
    lines = text_of(t.path("lines.log")).replace(os.path.realpath(t.dir), "@")
    t.check("the breakpoint, by blit_session's own verb", "line blit_session('dbstop', '@/p/twice.m', '2', '');" in lines, True)


def test_on_another_machine(t):
    # A project's folder on a machine with Octave and no MATLAB: the command
    # window's prompt is Octave's there, with blit's helpers put there; and
    # a run's `matlab -batch` is Octave's too.
    setup(t)
    there = t.path("there")
    t.write("there/work/main.m", "x = 1;\n")
    t.write("there/.profile", "PATH=%s:/usr/bin:/bin; export PATH\n" % t.path("bin"))
    t.env["PATH"] += ":/usr/bin:/bin"
    t.env.update({"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": there, "FAKE_OCTAVE_PY": os.path.join(t.here, "fake-octave.py")})
    # (A Mac may have a MATLAB of its own in /Applications, which goes first: Octave asked for there.)
    pin = "lua:blit.opt.matlab.release = 'octave';frame;" if t.mac and glob.glob("/Applications/MATLAB_*") else ""
    got = said(t, "remotewait;%sworkdir:ssh://box%s/work;frame;remotewait;command:Open the MATLAB command window;matlabwait;matlabcmd:y = 1:3;matlabanswered;matlabconsole;matlabdump" % (pin, there),
               "ssh://box" + there + "/work/main.m", env=SESSION)
    t.check("Octave's prompt there", ("octave: ready" in got, any(">> y = 1:3 | y = |  |      1     2     3 |" in l for l in got)), (True, True))
    t.check("named", [l for l in got if "~Octave on box" in l or "~MATLAB on box" in l][-1:] != [], True)


def test_which_matlab_there(t):
    # The MATLABs of a project's machine: the newest, in a folder of the
    # home's too; the one pinned once the project pins it; and a look for
    # them that failed is no "none": said, and looked for again when asked.
    setup(t, octave=False)
    there = t.path("there")
    t.write("there/work/main.m", "x = 1;\n")
    for release in ("R2098b", "R2099a"):
        t.write("there/.local/MATLAB/%s/bin/matlab" % release, '#!/bin/sh\necho %s >>%s\nexec sh %s "$@"\n' % (release, t.path("ran.log"), os.path.join(t.here, "fake-matlab.sh")))
        os.chmod(t.path("there/.local/MATLAB/%s/bin/matlab" % release), 0o755)
    t.write("farbin/sh", '#!/bin/sh\ncase "$2" in *blit-looked*) [ -e %s ] && exit 1 ;; esac\nexec /bin/sh "$@"\n' % t.path("lost"))
    os.chmod(t.path("farbin/sh"), 0o755)
    t.write("there/.profile", "PATH=%s:/usr/bin:/bin; export PATH\n" % t.path("farbin"))
    t.env["PATH"] += ":/usr/bin:/bin"
    t.env.update({"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": there})
    begun = "remotewait;workdir:ssh://box%s/work;frame;remotewait;command:Open the MATLAB command window;matlabwait;" % there
    main = "ssh://box" + there + "/work/main.m"
    said(t, begun + "matlabcmd:y = 1;matlabanswered;lua:blit.opt.matlab.release = 'R2098b';frame;matlabcmd:y = 2;matlabwait;matlabanswered", main, env=SESSION)
    t.check("the newest, then the one pinned", text_of(t.path("ran.log")).split(), ["R2099a", "R2098b"])
    t.write("lost", "")
    got = said(t, begun + "matlabanswered;wait:500;frame;matlabconsole;lua:os.remove('%s');matlabcmd:y = 3;matlabwait;matlabanswered;matlabconsole" % t.path("lost"), main, env=SESSION)
    t.check("a look that failed; the next finds it", ("it did not answer" in got[-1], "No MATLAB on" in got[-1], "y = |  |      3 |" in got[-1]), (True, False, True))


def test_a_live_script_written_back(t):
    # A live script edited as text and saved: the .mlx's own document, with
    # only the line changed in it; saved unchanged, the same one.
    setup(t, octave=False)
    P = t.path("p")
    shutil.copy(os.path.join(FIX, "waves.mlx"), P + "/waves.mlx")
    def parts():
        with zipfile.ZipFile(P + "/waves.mlx") as z:
            return {n: z.read(n) for n in z.namelist()}
    was = parts()
    got = said(t, "workdir:%s;frame;lua:print(table.concat(blit.lines(0, 1, 8), ' / '));lua:print(blit.info(0).language);key:End;text:!;key:cmd+s;settle;frame;lua:print(blit.info(0).modified)" % P, P + "/waves.mlx")
    t.check("its text, MATLAB's plain-text live code", got[-3:-1], ["%[text] # Waves / %[text] A sine, **plotted** & saved. / x = linspace(0, 2*pi, 100); / if x(1) < 1 && true /     plot(x, sin(x)); / end / %[text] ## Next / disp(\"done\")", "matlab"])
    now = parts()
    t.check("saved: the heading changed, and nothing else", (now["matlab/document.xml"].replace(b"Waves!", b"Waves") == was["matlab/document.xml"], now["matlab/document.xml"] != was["matlab/document.xml"],
                                                               {n: v for n, v in now.items() if n != "matlab/document.xml"} == {n: v for n, v in was.items() if n != "matlab/document.xml"}), (True, True, True))
    said(t, "workdir:%s;frame;key:End;key:Backspace;key:cmd+s;settle;frame" % P, P + "/waves.mlx")
    t.check("and back: the same document", parts() == was, True)
    # A script made one, and a plain-text live script put back into its .mlx.
    t.write("p/plain.m", "%% Title here\n% Some text.\nx = 1;\n")
    got = said(t, "workdir:%s;frame;command:Save the script as a live script (.mlx)\u2026;key:Return;settle;frame;lua:print(table.concat(blit.lines(0, 1, 3), ' / '))" % P, P + "/plain.m")
    t.check("a script made one, and opened", got[-1], "%[text] # Title here / %[text] Some text. / x = 1;")
    with zipfile.ZipFile(P + "/plain.mlx") as z:
        t.check("a whole package", [n for n in ("[Content_Types].xml", "_rels/.rels", "matlab/document.xml") if n not in z.namelist()], [])


def test_a_real_octave(t):
    # A real one, where it is installed: a script's own function after its
    # code, an error at its line, a figure drawn while it runs.
    real = shutil.which("octave-cli", path="/usr/bin:/usr/local/bin:/opt/homebrew/bin") or shutil.which("octave", path="/usr/bin:/usr/local/bin:/opt/homebrew/bin")
    if not real:
        t.skip("Octave is not installed")
    P = setup(t, octave=False)
    os.symlink(real, t.path("bin/octave"))
    t.env["PATH"] += ":/usr/bin:/bin"
    t.write("p/main.m", "r = area_of(2);\nfprintf('area %.4f\\n', r)\ny = contains(\"a word\", \"word\");\nfunction a = area_of(r)\n  a = pi * r^2;\nend\n")
    got = said(t, "workdir:%s;frame;command:Run the MATLAB file in Octave too;settle;frame;mdwait;docdump:400" % P, P + "/main.m")
    t.check("run, and what it lacks", [w for w in ("area 12.5664", "an error (status 1)") if w not in " / ".join(got)], [])
    got = said(t, "workdir:%s;frame;command:Open the MATLAB command window;matlabwait;matlabcmd:x = 1:3;matlabanswered;matlabdump;command:Show MATLAB's workspace;matlabanswered;tablewait;tabledump" % P, P + "/main.m", env=SESSION)
    t.check("its workspace", got[-1].split(" | rows ")[-1].split(",")[:3], ["1:x", "1x3", "double"])
    t.write("p/parts.m", "%% One\nfprintf('%d\\n', half(8))\n%% Two\nz = 1;\nfunction r = half(v)\n  r = v / 2;\nend\n")
    got = said(t, "workdir:%s;frame;matlabwait;command:Run the MATLAB section;matlabanswered;settle;frame;nbdump" % P, P + "/parts.m", env=SESSION)
    # (What the section took is shown on its first line.)
    t.check("a section that calls a function of the script's end", re.sub(r"^1: [\d.]+ (µs|ms|s) \| ", "", got[-1]), "2: 4")
    got = debugged(t, P)
    t.check("debugged", [re.sub(r"output:.*", "", l) for l in got[1:]], ["stopped (breakpoint); stack: twice@2 main@2; vars: x=4", "stopped (step); stack: twice@3 main@2; vars: x=4 z=8", "idle; "])
