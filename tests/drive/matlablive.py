"""Live values in MATLAB and Octave (src/app/appprojmatlab.cpp): a script's
lines, or a function's on its example, with their values beside them, run
again as typing pauses. A stand-in for MATLAB (tests/fake-matlab-live.py, and
fake-matlab-session.py for the command window's), and Octave itself where it
is installed; that neither can change a file or the workspace, and that a
slow run is stopped."""
import os
import re
import shutil
import time

from matlab import INIT, SESSION, setup as matlab_setup

SHOW = "command:Show live values beside the MATLAB code"
LOOP = "n = 4;\nfor k = 1:n\n  s = k * 2;\nend\nx = 1:100;\n"
FIT = "function [t, n] = fit(xs)\n% example: fit([1 2 3])\nt = 0;\nfor x = xs\n  t = t + x;\nend\nn = 3;\nend\n"


def setup(t):
    matlab_setup(t)
    t.env["BLIT_PROGRAM_DIRS"] = ""  # (no MATLAB of the machine's)


def with_octave(t):
    """Octave alone on the PATH, or the test skipped."""
    setup(t)
    program = shutil.which("octave-cli")
    if not program:
        t.skip("no Octave here")
    os.remove(t.path("bin/matlab"))


def shown(t, script, *files, env=None):
    """Each projdump's line, the test's folder written @."""
    out = t.once(script, *files, size="1400x800", env=dict(SESSION, **(env or {})))
    return [re.sub(r"^blit: ", "", l).replace(os.path.realpath(t.dir), "@").replace(t.dir, "@") for l in out if re.match(r"^(blit: )?(\d+: |off$|on$)", l)]


def test_a_script(t):
    # Beside each line what it set, a column for each pass of a loop, an
    # array by its size and range; typed in, run again; off.
    setup(t)
    f = t.write("p/main.m", LOOP)
    got = shown(t, "open:%s;%s;projdump;vim:gg$i0<Esc>;projdump;%s;projdump" % (f, SHOW, SHOW))
    t.check("values, typed, off", got, [
        "1: n=4 | 2: k=1 │ k=2 │ k=3 │ k=4 | 3: s=2 │ s=4 │ s=6 │ s=8 | 5: x=1x100 double 1..100",
        "1: n=40 | 2: k=1 │ k=2 │ k=3 │ k=4 │ k=5 │ k=6 │ k=7 │ k=8 │ +32 more | 3: s=2 │ s=4 │ s=6 │ s=8 │ s=10 │ s=12 │ s=14 │ s=16 │ +32 more | 5: x=1x100 double 1..100",
        "off"])
    # (An error at its line, what was set before it kept.)
    g = t.write("p/bad.m", "a = 2;\nerror('bad');\nb = 3;\n")
    t.check("an error", shown(t, "open:%s;%s;projdump" % (g, SHOW)), ["1: a=2 | 2: x bad"])
    c = t.write("p/Shape.m", "classdef Shape\nend\n")
    t.check("a class is not run", shown(t, "open:%s;%s;projdump" % (c, SHOW)), ["off"])
    t.init(INIT.replace("modal = false", "modal = true"))
    t.check("the menu's keys", shown(t, "open:%s;frame;text:\\\\;frame;text:m;frame;text:v;frame;projdump" % g), ["1: a=2 | 2: x bad"])


def test_a_function(t):
    # A function on the example in its comment; one without asks for it, and
    # keeps it.
    setup(t)
    f = t.write("p/fit.m", FIT)
    t.check("what it is given, sets and gives back", shown(t, "open:%s;vim:3G;%s;projdump" % (f, SHOW)),
            ["1: xs=[1 2 3] ↦ t=6, n=3 | 3: t=0 | 4: x=1 │ x=2 │ x=3 | 5: t=1 │ t=3 │ t=6 | 7: n=3"])
    g = t.write("p/half.m", "function h = half(n)\nh = n / 2;\nend\n")
    got = shown(t, "workdir:%s;open:%s;vim:2G;%s;frame;key:ctrl+a;text:half(42);key:Return;projdump" % (t.path("p"), g, SHOW))
    kept = t.path("p/.blit/examples.json")
    t.check("an example asked for, and kept", (got, open(kept).read().strip() if os.path.exists(kept) else ""), (["1: n=42 ↦ h=21 | 2: h=21"], '{"half.m:half":"half(42)"}'))


def test_the_workspace(t):
    # The command window's variables are there to read; what the code sets
    # is not set there. A line typed there runs the code again.
    setup(t)
    f = t.write("p/use.m", "y = gain * 2;\ngain = 100;\n")
    got = t.once("workdir:%s;open:%s;frame;command:Open the MATLAB command window;matlabwait;matlabcmd:gain = 21;matlabanswered;open:%s;%s;projdump;"
                 "command:Open the MATLAB command window;matlabcmd:gain;matlabanswered;frame;matlabconsole;matlabcmd:gain = 5;matlabanswered;open:%s;frame;projdump" % (t.path("p"), f, f, SHOW, f),
                 size="1400x800", env=SESSION)
    values = [re.sub(r"^blit: ", "", l) for l in got if re.match(r"^(blit: )?1: ", l)]
    console = next((l for l in got if ">> gain | " in l), "")
    t.check("the workspace read, and again when it changed", values, ["1: y=42 | 2: gain=100", "1: y=10 | 2: gain=100"])
    t.check("and not changed", re.search(r">> gain \| \w+ = \| +\| +(\d+)", console).group(1) if console else got, "21")


def test_no_file_changed(t):
    # A file the code would write is refused by the system: nothing made.
    setup(t)
    f = t.write("p/w.m", "a = 1;\nsave('made.mat');\n")
    got = shown(t, "open:%s;%s;projdump" % (f, SHOW))
    t.check("said on its line, none made", (got, os.path.exists(t.path("p/made.mat"))), (["1: a=1 | 2: x Unable to write file made.mat: permission denied."], False))


def test_stopped_when_slow(t):
    # A loop with no end, by the copy itself; a call that never returns, by
    # Ctrl+C; one that does not heed that, by ending its MATLAB. The code put
    # right runs again after each.
    setup(t)
    f = t.write("p/slow.m", "a = 1;\nwhile a > 0\n  a = a + 1;\nend\n")
    script = "open:%s;%s;projdump;vim:%s;projdump"
    got = shown(t, script % (f, SHOW, "2Gd2j"))
    t.check("a loop with no end", ("stopped: it had run for a second" in got[0], got[1:]), (True, ["1: a=1"]))
    for ignore in (None, "1"):
        g = t.write("p/wait.m", "a = 1;\npause(30);\nb = 2;\n")
        start = time.monotonic()
        got = shown(t, script % (g, SHOW, "2Gdd"), env={"FAKE_MATLAB_LIVE_IGNORE": ignore} if ignore else None)
        t.check("a call that never returns%s" % (", Ctrl+C not heeded" if ignore else ""), got, ["1: a=1 | 2: x stopped: it had run for a second", "1: a=1 | 2: b=2"])
        t.check("in time", time.monotonic() - start < 25, True)


def test_neither_installed(t):
    # Said by name; the rest of blit goes on.
    setup(t)
    os.remove(t.path("bin/matlab"))
    t.env["PATH"] = t.path("bin")
    f = t.write("p/main.m", LOOP)
    got = shown(t, "open:%s;%s;projdump;%s;projdump" % (f, SHOW, SHOW))
    t.check("named", got, ["1: x MATLAB or Octave runs this, and neither is installed here", "off"])


def test_in_octave(t):
    # The same, in Octave itself: a script and its functions, one on its
    # example, a file refused, a loop with no end.
    with_octave(t)
    f = t.write("p/main.m", LOOP + "y = twice(x(3));\nfunction r = twice(a)\n  r = 2 * a;\nend\n")
    t.check("a script", shown(t, "open:%s;%s;projdump" % (f, SHOW)),
            ["1: n=4 | 2: k=1 │ k=2 │ k=3 │ k=4 | 3: s=2 │ s=4 │ s=6 │ s=8 | 5: x=1x100 double 1..100 | 6: y=6 | 7: a=3 | 8: r=6"])
    f = t.write("p/fit.m", FIT)
    t.check("a function", shown(t, "open:%s;vim:3G;%s;projdump" % (f, SHOW)),
            ["1: xs=[1 2 3] ↦ t=6, n=3 | 3: t=0 | 4: x=1 │ x=2 │ x=3 | 5: t=1 │ t=3 │ t=6 | 7: n=3"])
    f = t.write("p/w.m", "a = fopen('made.txt', 'w');\nwhile true, end\n")
    t.check("no file made, stopped", (shown(t, "open:%s;%s;projdump" % (f, SHOW)), os.path.exists(t.path("p/made.txt"))), (["1: a=-1 | 2: x stopped: it had run for a second"], False))
