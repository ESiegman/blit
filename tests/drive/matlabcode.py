"""MATLAB files as they are written (src/app/appmatlabcode.cpp): what
MATLAB's checker says marked, its fixes made in one undo step, messages held
back; calls hinted and completed from arguments blocks, in functions,
classes and packages. No MATLAB runs: tests/fake-mlint.py stands in for the
checker's program, tests/fake-matlab-session.py for a MATLAB without one.
"""

import os
import re
import shutil

INIT = "blit.opt.git.enabled = false\nblit.opt.editor.restore = false\nblit.opt.lsp.enabled = false\nblit.opt.editor.modal = false\n"
ACTIONS = "command:Fixes and refactorings here (code actions)"
UNDO = "command:Undo"

DEMO = """function y = demo(x)
  y = 0
  if x == 1 | x == 2
    unused = 3;
  end
  z = x
  y = y + z;
end
"""


def setup(t, checker=True, init=INIT):
    """A MATLAB on the PATH, with or without the checker's program."""
    t.init(init)
    root = t.path("MATLAB/R2099a/bin")
    for d in (root, t.path("bin"), t.path("home"), t.path("tmp"), t.path("data")):
        os.makedirs(d, exist_ok=True)
    shutil.copy(os.path.join(t.here, "fake-matlab.sh"), root + "/matlab")
    os.chmod(root + "/matlab", 0o755)
    if not os.path.lexists(t.path("bin/matlab")):
        os.symlink(root + "/matlab", t.path("bin/matlab"))
    if checker:
        for arch in ("glnxa64", "maca64"):
            os.makedirs("%s/%s" % (root, arch), exist_ok=True)
            shutil.copy(os.path.join(t.here, "fake-mlint.py"), "%s/%s/mlint" % (root, arch))
            os.chmod("%s/%s/mlint" % (root, arch), 0o755)
    t.env.update({"HOME": t.path("home"), "XDG_DATA_HOME": t.path("data"), "TMPDIR": t.path("tmp"), "PATH": t.path("bin") + ":/usr/bin:/bin", "BLIT_PROGRAM_DIRS": "",
                  "FAKE_MATLAB_PY": os.path.join(t.here, "fake-matlab-session.py"), "FAKE_MLINT_LOG": t.path("mlint.log")})


def run(t, script, file, env=None):
    """Every line a blit printed for the script ("blit: " left off, the test's folder written @)."""
    return [re.sub(r"^blit: ", "", l.replace(os.path.realpath(t.dir), "@").replace(t.dir, "@")) for l in t.once(script, file, size="1400x800", env=env)]


def typed(text):
    """The script that types it, a key at a time."""
    return ";".join("text:" + c for c in text)


def down(n):
    return ";".join(["key:Down"] * n)


def test_messages_and_fixes(t):
    setup(t)
    f = t.write("p/demo.m", DEMO)
    got = run(t, "frame;checkcodedump", f)
    t.check("what the checker says of a file opened", got[-1], "checkcode: 2 NOPRT (fix); 3 OR2 (fix); 4 NASGU; 6 NOPRT (fix);")
    with open(t.path("mlint.log")) as log:
        t.check("the saved file given to it, not a copy", log.read().replace(os.path.realpath(t.dir), "@").replace(t.dir, "@"), "@/p/demo.m %d -id -severity -fix\n" % len(DEMO))
    got = run(t, "frame;checkcodedump;%s;%s;frame;finddump" % (down(1), ACTIONS), f)
    t.check("offered on the line", [w in got[-1] for w in ("Add a semicolon (NOPRT)", "Fix all 2 NOPRT in the file", "Hold back NOPRT on this line (%#ok)", "Hold back NOPRT in this file (%#ok)", "OR2")],
            [True, True, True, True, False])
    fixed = DEMO.replace("  y = 0\n", "  y = 0;\n")
    line = lambda s: " / ".join(s.split("\n"))
    got = run(t, "frame;checkcodedump;%s;%s;frame;key:Return;frame;lsptext;checkcodedump;%s;frame;lsptext;checkcodedump" % (down(1), ACTIONS, UNDO), f)
    t.check("one fix: made, checked again, undone in one step", got[-4:], [
        line(fixed), "checkcode: 3 OR2 (fix); 4 NASGU; 6 NOPRT (fix);", line(DEMO), "checkcode: 2 NOPRT (fix); 3 OR2 (fix); 4 NASGU; 6 NOPRT (fix);"])
    every = fixed.replace("x == 1 | x == 2", "x == 1 || x == 2").replace("  z = x\n", "  z = x;\n")
    got = run(t, "frame;checkcodedump;command:Make every fix MATLAB's checker has for the file;frame;lsptext;checkcodedump;%s;frame;lsptext" % UNDO, f)
    t.check("every fix at once, undone in one step", got[-3:], [line(every), "checkcode: 4 NASGU;", line(DEMO)])
    got = run(t, "frame;checkcodedump;%s;%s;frame;text:Fix all;key:Return;frame;lsptext;%s;frame;lsptext" % (down(1), ACTIONS, UNDO), f)
    t.check("one kind's fixes, undone in one step", got[-2:], [line(fixed.replace("  z = x\n", "  z = x;\n")), line(DEMO)])
    with open(f) as saved:
        t.check("nothing saved by itself", saved.read(), DEMO)


def test_held_back_and_as_typed(t):
    setup(t)
    f = t.write("p/demo.m", DEMO)
    got = run(t, "frame;checkcodedump;%s;%s;frame;text:this line;key:Return;frame;checkcodedump;lsptext" % (down(3), ACTIONS), f)
    t.check("held back on a line", (got[-2], "unused = 3; %#ok<NASGU> /" in got[-1]), ("checkcode: 2 NOPRT (fix); 3 OR2 (fix); 6 NOPRT (fix);", True))
    got = run(t, "frame;checkcodedump;%s;%s;frame;text:this file;key:Return;frame;checkcodedump;lsptext" % (down(1), ACTIONS), f)
    t.check("held back in the file", (got[-2], "y = 0 %#ok<*NOPRT> /" in got[-1]), ("checkcode: 3 OR2 (fix); 4 NASGU;", True))
    os.remove(t.path("mlint.log"))
    got = run(t, "frame;checkcodedump;%s;key:End;text:);frame;checkcodedump;key:BackSpace;frame;checkcodedump" % down(1), f)
    t.check("as it is typed: a mistake, and gone again", [g for g in got if g.startswith("checkcode:")][1:], [
        "checkcode: 2 NOPAR; 3 OR2 (fix); 4 NASGU; 6 NOPRT (fix);", "checkcode: 2 NOPRT (fix); 3 OR2 (fix); 4 NASGU; 6 NOPRT (fix);"])
    with open(t.path("mlint.log")) as log:
        files = [l.split(" ")[0] for l in log.read().splitlines()]
    t.check("what is not saved: a copy of the same name, gone after", ({os.path.basename(x) for x in files}, files[1] != files[0], os.listdir(t.path("tmp"))), ({"demo.m"}, True, []))
    off = t.write("off.lua", INIT + "blit.opt.matlab.checkcode = false\n")
    t.check("blit.opt.matlab.checkcode = false: not by itself", run(t, "frame;checkcodedump", f, env={"BLIT_INIT": off})[-1], "checkcode: not checked")


def test_problems_tab(t):
    setup(t)
    f = t.write("p/demo.m", DEMO)
    got = run(t, "workdir:%s;frame;command:Check the MATLAB file (checkcode);checkcodedump;messagewait:MATLAB's checker;frame;buildproblemsdump" % t.path("p"), f)
    t.check("in the Problems tab", [("%d:" % n in got[-1], c in got[-1]) for n, c in ((2, "NOPRT"), (3, "OR2"), (4, "NASGU"))], [(True, True)] * 3)
    got = run(t, "frame;command:Check the MATLAB file (checkcode);checkcodedump;frame;%s;command:Apply the compiler's fix;frame;lsptext;checkcodedump;frame;buildproblemsdump" % down(1), f)
    t.check("a fix made from there, and the list follows", (" y = 0; /" in got[-3], "NOPRT (fix)" in got[-2], got[-1].count("NOPRT")), (True, True, 1))
    got = run(t, "frame;command:Check the MATLAB file (checkcode);messagewait:no licence", f, env={"FAKE_MLINT_FAILS": "mlint: no licence"})
    t.check("one that fails is not a clean file", ("messagewait: no" in "".join(got)), False)


def test_said_once(t):
    """What blit's own checks (appmatlabcheck.cpp) and MATLAB's checker both
    find on a line: MATLAB's message alone, with its fix."""
    setup(t)
    f = t.write("p/both.m", """function y = both(x)
  y = [];
  for k = 1:numel(x)
    y(end+1) = x(k);
  end
  y = y + sum(x(find(x > 3)));
  parfor k = 1:2:9
    disp(k);
  end
end
""")
    ids = lambda said: re.findall(r":(\d+):\d+ \[(\w+)\]", said)
    both, own = [("4", "AGROW"), ("6", "FNDSB")], [("7", "parfor")]
    got = run(t, "frame;checkcodedump;frame;buildproblemsdump;command:Check the MATLAB file (checkcode);checkcodedump;frame;buildproblemsdump", f)
    t.check("marked by MATLAB's", got[0], "checkcode: 4 AGROW; 6 FNDSB (fix);")
    t.check("so blit's own not in the Problems tab, the rest of them there", ids(got[1]), own)
    t.check("each once there, MATLAB's asked for", sorted(ids(got[-1])), both + own)
    got = run(t, "frame;checkcodedump;%s;%s;frame;key:Return;frame;key:cmd+s;frame;checkcodedump;frame;buildproblemsdump" % (down(5), ACTIONS), f)
    t.check("one fixed, and saved: said by neither", (got[-2], ids(got[-1]), "sum(x(x > 3))" in open(f).read()), ("checkcode: 4 AGROW;", own, True))
    t.write("p/both.m", open(f).read().replace("sum(x(x > 3))", "sum(x(find(x > 3)))"))
    off = t.write("off.lua", INIT + "blit.opt.matlab.checkcode = false\n")
    t.check("MATLAB's not asked: blit's own", ids(run(t, "frame;buildproblemsdump", f, env={"BLIT_INIT": off})[-1]), both + own)
    # (Its language server's message counts as MATLAB's too.)
    fake = os.path.join(os.path.dirname(t.binary), "blit_fakelsp")
    t.write("bin/matlab-language-server", '#!/bin/sh\nexec "%s" --name m\n' % fake, 0o755)
    on = t.write("on.lua", INIT.replace("lsp.enabled = false", "lsp.enabled = true"))
    look = "workdir:%s;frame;lspsettle;diagwait;frame;frame;" % t.path("p")
    got = run(t, look + "checkcodedump;frame;buildproblemsdump", f, env={"BLIT_INIT": on})
    t.check("a language server's: the growing left to it", ids(got[-1]), both[1:] + own)
    # (The checker, begun as the file opened, may end only once the server has spoken: that is still what counts.)
    go = t.path("go")
    got = run(t, look + "lua:io.open('%s', 'w'):close();checkcodedump;frame;buildproblemsdump" % go, f, env={"BLIT_INIT": on, "FAKE_MLINT_HOLD": go})
    t.check("the checker's, late: not in the server's place", ("left to the language server" in got[-2], ids(got[-1])), (True, both[1:] + own))
    got = run(t, look + "command:Check the MATLAB file (checkcode);checkcodedump;frame;buildproblemsdump", f, env={"BLIT_INIT": on})
    t.check("the checker asked too: each once", sorted(ids(got[-1])), both + own)


def test_through_matlab(t):
    # A MATLAB with no checker's program: asked at its prompt, only when the user asks.
    setup(t, checker=False)
    f = t.write("p/demo.m", DEMO.replace("x == 1", "x == 'a'"))
    env = {"BLIT_MATLAB_SESSION": None, "BLIT_MATLAB_IDLE_MS": "300"}
    t.check("not by itself", run(t, "frame;checkcodedump", f, env=env)[-1], "checkcode: not checked")
    got = run(t, "frame;checkcodedump;command:Check the MATLAB file (checkcode);checkcodedump;%s;%s;frame;key:Return;frame;lsptext" % (down(2), ACTIONS), f, env=env)
    t.check("the MATLAB kept at its prompt says the same", (got[-2], "if x == 'a' || x == 2 /" in got[-1]), ("checkcode: 2 NOPRT (fix); 3 OR2 (fix); 4 NASGU; 6 NOPRT (fix);", True))
    os.remove(t.path("bin/matlab"))
    got = run(t, "frame;command:Check the MATLAB file (checkcode);messagewait:MATLAB is not installed here", f)
    t.check("no MATLAB: said", "messagewait: no" in "".join(got), False)


def library(t):
    """A function, a package's, a class and one of a package, each with arguments blocks."""
    t.write("p/resize.m", """function out = resize(im, scale, opts)
    % RESIZE  Scale a picture.
    arguments
        im (:,:) double
        scale (1,1) double {mustBePositive} = 2   % how much larger
        opts.Mode (1,1) string {mustBeMember(opts.Mode, ["fast", "good"])} = "fast"
        opts.Clip logical = true
    end
    out = im * scale;
end
""")
    t.write("p/+geo/+plot/mark.m", "function mark(x, style)\narguments\n x double\n style string {mustBeMember(style, [\"dot\", \"cross\"])} = \"dot\"\nend\nend\n")
    t.write("p/lib/Shape.m", """classdef Shape < handle
    methods
        function obj = Shape(width, opts)
            arguments
                width (1,1) double   % in millimetres
                opts.Unit string {mustBeMember(opts.Unit, ["mm", "in"])} = "mm"
            end
        end
        function a = area(obj, how)
            arguments
                obj
                how string {mustBeMember(how, ["exact", "rough"])} = "exact"
            end
        end
    end
end
""")
    t.write("p/+geo/@Tank/Tank.m", "classdef Tank\n methods\n  function t = Tank(size)\n   arguments\n    size double\n   end\n  end\n end\nend\n")
    t.write("p/+geo/@Tank/fill.m", "function fill(t, level)\narguments\n t\n level string {mustBeMember(level, [\"half\", \"full\"])}\nend\nend\n")


def test_hints(t):
    setup(t)
    library(t)
    P = t.path("p")
    one = lambda text, before="": run(t, "workdir:%s;frame;checkcodedump;key:End;%s;frame;sigdump" % (P, typed(text)), t.write("p/main.m", before))[-1]
    t.check("a function's", one("y = resize("), "out = resize([im], [scale], Mode=, Clip=) 1/1")
    t.check("the argument typed", one("y = resize(1, "), "out = resize(im, [[scale]], Mode=, Clip=) 1/1")
    t.check("by name", one("y = resize(1, 2, Clip="), "out = resize(im, [scale], Mode=, [Clip=]) 1/1")
    t.check("a package's", one("geo.plot.mark("), "mark([x], [style]) 1/1")
    t.check("a class's constructor", one("s = Shape("), "obj = Shape([width], Unit=) 1/1")
    t.check("an object's method", one("a = s.area(", "s = Shape(3); "), "a = area([[how]]) 1/1")
    t.check("a method of a class folder in a package", one("t.fill(", "t = geo.Tank(1); "), "fill([level]) 1/1")
    t.check("none of the project's", one("y = zeros("), "no signature")
    got = run(t, "workdir:%s;frame;checkcodedump;key:End;text:y = resize(1);frame;sigdump;key:Left;key:Left;key:ctrl+shift+space;frame;sigdump;key:Escape;frame;sigdump" % P, t.write("p/main.m", ""))
    t.check("gone past the call; asked for in it; shut with Escape", got[-3:], ["no signature", "out = resize([im], [scale], Mode=, Clip=) 1/1", "no signature"])
    got = run(t, "workdir:%s;frame;checkcodedump;mouse:@0,6;wait:900;frame;hoverdump:text" % P, t.write("p/main.m", "y = resize(1);"))
    t.check("with the mouse on its name", [w in got[-1] for w in ("resize", "scale", "Mode")], [True] * 3)
    # (A function as it is being written, not saved yet.)
    got = run(t, "workdir:%s;frame;checkcodedump;key:End;text:q(;frame;sigdump" % P, t.write("p/two.m", "\n\nfunction q(n)\narguments\n n string {mustBeMember(n, [\"a\", \"b\"])}\nend\nend\n"))
    t.check("one of the file's own", got[-1], "q([n]) 1/1")


def test_completion(t):
    setup(t)
    library(t)
    P = t.path("p")

    def one(text, before="", then=""):
        got = run(t, "workdir:%s;frame;checkcodedump;key:End;%s;frame;compdump%s" % (P, typed(text), then), t.write("p/main.m", before))
        return got[-1 if not then else -2:]

    t.check("a value, as its quote is typed", one('geo.plot.mark(1, "')[0], "dot  style, the default | cross  style")
    got = one('geo.plot.mark(1, "c', then=";key:Down;key:Up;key:Return;frame;lsptext")
    t.check("taken, its quotes closed once", got, ["cross  style", 'geo.plot.mark(1, "cross")'])
    got = one("y = resize(1, 2, M", then=";key:Down;key:Up;key:Return;frame;compdump")
    t.check("a name, then its values", got, ['Mode=  string = "fast"', "fast  Mode, the default | good  Mode"])
    t.check("a class's", one("s = Shape(1, U")[0], 'Unit=  string = "mm"')
    t.check("an object's method's", one('s.area("r', "s = Shape(3); ")[0], "rough  how")
    t.check("a class folder's", one("t.fill('", "t = geo.Tank(1); ")[0], "half  level | full  level")
    got = run(t, "workdir:%s;frame;checkcodedump;key:End;%s;key:ctrl+space;frame;compdump" % (P, typed("y = resize(1, ")), t.write("p/main.m", ""))
    t.check("asked for: the names, before they are begun", got[-1], 'Mode=  string = "fast" | Clip=  logical = true')

