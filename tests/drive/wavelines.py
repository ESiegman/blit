"""The wave tab's scripted and compared rows (src/editor/wavescript.cpp,
wavemodel.cpp, timinglog.cpp, waveline.cpp; src/app/appwavescript.cpp):
"Waves: translate with a script…" in Python and in Lua (one that fails, one
edited while its row is on show, one in a folder not trusted, a new one
made); a run against one kept or another tab's in a model's
place, lined up; "Waves: compare with a model…", a filter in fixed point against its
model in Python, in MATLAB (tests/fake-m.py stands in for it, and for
Octave) and as a file of numbers, with the error between them; "Waves:
mark timing violations from a log…", from four simulators' logs and from
what a run said as it ended; and all of them on another machine
(tests/fake-ssh.sh).

The dumps are written here (fir_vcd is a filter as its Verilog would run,
gates_vcd two flip-flops whose data moves too close to the clock), and so
are the logs, in each simulator's words (tests/timinglog has whole ones).
"""

import os
import re
import shutil
import sys

PLAIN = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
OPEN = "frame;wavewait;settle;"


def J(lines):
    return " ;; ".join(lines)


def row(lines, pat):
    return next((l for l in lines if re.search(r"^[ >] *" + pat, l)), "no row")


def notes(lines):
    return [l[6:] for l in lines if l.startswith("blit: ")]


def vcd(signals, changes):
    """A dump of tb's signals [(name, width)], changes [(ns, name, value or text of bits)]."""
    out = ["$timescale 1ns $end"]
    ids, scopes = {}, []
    for k, (path, width) in enumerate(signals):
        *into, name = path.split(".")
        while scopes != into[:len(scopes)]:
            scopes.pop()
            out.append("$upscope $end")
        for s in into[len(scopes):]:
            scopes.append(s)
            out.append("$scope module %s $end" % s)
        ids[path] = (chr(33 + k), width)
        out.append("$var wire %d %s %s%s $end" % (width, chr(33 + k), name, " [%d:0]" % (width - 1) if width > 1 else ""))
    out += ["$upscope $end"] * len(scopes) + ["$enddefinitions $end"]
    now = None
    for at, path, v in changes:
        if at != now:
            out.append("#%d" % at)
            now = at
        id_, width = ids[path]
        bits = v if isinstance(v, str) else format(v & ((1 << width) - 1), "b")
        out.append(bits + id_ if width == 1 else "b%s %s" % (bits, id_))
    return "\n".join(out) + "\n"


COEF = (4096, 8192, 8192, 4096)  # (Q1.15: 1/8, 1/4, 1/4, 1/8)


def fir_vcd(samples=64, wrong_at=None, late=0):
    """A filter of four taps in Q1.15, its input a slow triangle (from cycle `late` on) and its output registered twice."""
    ch, x, taps, pipe = [], 0, [0, 0, 0, 0], 0
    ch += [(0, "tb.clk", 0), (0, "tb.x", 0), (0, "tb.y", 0)]
    for n in range(samples):
        rise = 5 + 10 * n
        taps = [x] + taps[:3]
        y, pipe = pipe, sum(c * t for c, t in zip(COEF, taps)) >> 15
        if n == wrong_at:
            y += 1200
        x = 20001 - abs((n - late) % 32 - 16) * 2403 if n >= late else 0
        ch += [(rise, "tb.clk", 1), (rise + 1, "tb.x", x), (rise + 1, "tb.y", y), (rise + 5, "tb.clk", 0)]
    ch += [(10 * samples + 5, "tb.clk", 1), (10 * samples + 10, "tb.clk", 0)]
    return vcd([("tb.clk", 1), ("tb.x", 16), ("tb.y", 16)], ch)


MODEL = """def model(x):
    taps = [0.0] * 4
    out = []
    for v in x:
        taps = [v] + taps[:3]
        out.append(sum(c * t for c, t in zip((.125, .25, .25, .125), taps)))
    return out
"""

# (The same in MATLAB: tests/fake-m.py runs the lines that begin %py.)
MODEL_M = """function y = fir(x)
%py taps = [0.0] * 4
%py out = []
%py for v in x:
%py     taps = [v] + taps[:3]
%py     out.append(sum(c * t for c, t in zip((.125, .25, .25, .125), taps)))
y = filter([.125 .25 .25 .125], 1, x);
end
"""


def gates_vcd():
    """Two flip-flops of a netlist: one's data changes 3 ns before an edge, the other's 6 ns after one."""
    sig = [("tb.clk", 1)]
    for r in ("q_reg0", "q_reg1"):
        sig += [("tb.dut.%s.%s" % (r, p), 1) for p in ("D", "CK", "Q")]
    ch = [(0, s, 0) for s, _ in sig]
    for n in range(10):
        for at, v in ((50 + 100 * n, 1), (100 + 100 * n, 0)):
            ch += [(at, "tb.clk", v), (at, "tb.dut.q_reg0.CK", v), (at, "tb.dut.q_reg1.CK", v)]
    ch += [(247, "tb.dut.q_reg0.D", 1), (256, "tb.dut.q_reg0.Q", "x"), (456, "tb.dut.q_reg1.D", 1)]
    return vcd(sig, sorted(ch, key=lambda c: c[0]))


LOGS = {
    "questa": """# ** Error: cells.v(41): $setup( posedge D:247 ns, posedge CK:250 ns, 5 ns );
#    Time: 250 ns  Iteration: 1  Instance: /tb/dut/q_reg0
# ** Error: cells.v(42): $hold( posedge CK:450 ns, posedge D:456 ns, 8 ns );
#    Time: 456 ns  Iteration: 1  Instance: /tb/dut/q_reg1
""",
    "vcs": """"cells.v", 41: Timing violation in tb.dut.q_reg0
    $setup( posedge D:247, posedge CK:250, limit: 5 );
"cells.v", 42: Timing violation in tb.dut.q_reg1
    $hold( posedge CK:450, posedge D:456, limit: 8 );
""",
    "xcelium": """
Warning!  Timing violation
           $setup( posedge D:247 NS, posedge CK:250 NS, 5 : 5 NS );
            File: ./cells.v, line = 41
           Scope: tb.dut.q_reg0
            Time: 250 NS

Warning!  Timing violation
           $hold( posedge CK:450 NS, posedge D:456 NS, 8 : 8 NS );
            File: ./cells.v, line = 42
           Scope: tb.dut.q_reg1
            Time: 456 NS
""",
    "cvc": """**cells.v(41) WARN** now 250 [566] timing violation in tb.dut.q_reg0 (diff. 3)
 $setup((posedge D):247, (posedge CK):250, 5);
**cells.v(42) WARN** now 456 [566] timing violation in tb.dut.q_reg1 (diff. 6)
 $hold((posedge CK):450, (posedge D):456, 8);
""",
}


def fresh(t):
    """The project, trusted, with no view kept; its folder."""
    P = t.path("proj")
    shutil.rmtree(P, ignore_errors=True)
    shutil.rmtree(t.state(P, "waves"), ignore_errors=True)
    os.makedirs(P + "/.blit/translators")
    t.write("proj/fir.vcd", fir_vcd())
    t.write("proj/gates.vcd", gates_vcd())
    return P


def run(t, P, file, script, init="", **kw):
    t.write("init.lua", PLAIN + init)
    return [l.replace(t.dir, "~") for l in t.once("open:%s/%s;" % (P, file) + OPEN + script, P, size="1400x900", **kw) if not l.startswith("[")]


SETTLE = "settle;wavewait;settle;"


def pick(command, name, line=None):
    """The command, the choice `name` of its list, its line as offered (or `line`)."""
    return "command:Waves: %s…;findwait;text:%s;findwait;key:Return;%skey:Return;%s" % (command, name, "key:cmd+a;text:%s;" % line if line else "", SETTLE)


TO_Y = "key:Down;key:Down;"  # (the row of tb.y)
HALF = """def translate(value, signal):
    print("said to nobody")
    return "half %d of %s, %d bits" % (value // 2, signal.name, signal.width)
"""


def test_python(t):
    # A file of .blit/translators is listed by its name; the row it makes is put
    # under the signal's, and is there again when the dump is opened again.
    P = fresh(t)
    t.write("proj/.blit/translators/half.py", HALF)
    half = pick("translate with a script", "half")
    lines = run(t, P, "fir.vcd", TO_Y + half + "key:n;key:n;wavedump")
    t.check("the values as the script says them", row(lines, r"translated\."), ">translated.half:y = half 29459 of tb.y, 16 bits in accent")
    t.check("under the signal", [re.sub(r" = .*", "", l) for l in lines if re.match(r"^[ >]\w+\.", l)], [" tb.clk", " tb.x[15:0]", " tb.y[15:0]", ">translated.half:y"])
    t.check("what came of it", notes(lines), ["half translated 20 different values"])
    t.check("nothing left beside the script (no __pycache__)", sorted(os.listdir(P + "/.blit/translators")), ["half.py"])
    with open(t.wave_view(P, "fir.vcd")) as f:
        t.check("kept with the view, its signal written whole", "kept" if '"translate half sig=tb.y"' in f.read() else "not kept", "kept")
    lines = run(t, P, "fir.vcd", "key:n;key:n;wavedump")
    t.check("there again when the dump is opened again", row(lines, r"translated\."), " translated.half:y = half 29459 of tb.y, 16 bits in accent")
    lines = run(t, P, "fir.vcd", TO_Y + "key:Down;key:d;key:d;frame;wavedump")
    t.check("removed as any row is", row(lines, r"translated\."), "no row")


def test_edited_while_shown(t):
    # The script written again: asked again, with nothing pressed; broken,
    # its row says why, and mended, it is back.
    P = fresh(t)
    t.write("proj/.blit/translators/half.py", HALF)
    t.write("v2.py", "def half(v):\n    return v / 2\n")
    t.write("v3.py", "def half(v):\n    return v / \n")
    t.write("v4.py", "import enum\nclass State(enum.IntEnum):\n    IDLE = 0\n    RUN = 1\ndef half(v):\n    return State(v >> 1 & 1)\n")
    def put(name):
        return "lua:os.execute('cp %s %s/.blit/translators/half.py');focus;%swavedump;" % (t.path(name), P, SETTLE)
    lines = run(t, P, "fir.vcd", TO_Y + pick("translate with a script", "half") + "key:n;key:n;" + put("v2.py") + put("v3.py") + put("v4.py"))
    rows = [l for l in lines if "translated." in l]
    t.check("numbers, from a function of the file's name", rows[0], ">translated.half:y = 29459 in accent")
    t.check("an error in the script: said in the row", rows[1], ">translated.half:y = ! half.py:2: invalid syntax in accent")
    t.check("names of an enum", rows[2], ">translated.half:y = RUN in accent")
    t.check("and once in words", [n for n in notes(lines) if "syntax" in n], ["half: half.py:2: invalid syntax"])


def test_some_values_fail(t):
    # A script that fails on some values: those say so, the others are
    # shown, and the first error is said; one with no such function; an x.
    P = fresh(t)
    t.write("proj/tools/odd.py", "def far(v):\n    if v > 32767: raise ValueError('negative')\n    return hex(v)\ndef raw(v):\n    return str(v)\ntakes_x = False\n")
    lines = run(t, P, "fir.vcd", TO_Y + pick("translate with a script", "another", "translate tools/odd.py:far sig=tb.y") + "wavedump;key:n;wavedump")
    rows = [l for l in lines if "translated." in l]
    t.check("a value it failed on", rows[1], ">translated.far:y = !ValueError in accent")
    t.check("one it did not", rows[0], ">translated.far:y = 0x0 in accent")
    t.check("the first error, and how many", [re.sub(r"\d+ other", "N other", n) for n in notes(lines)], ["Some values were not translated: odd.py:2: ValueError: negative (and N other values)"])
    lines = run(t, P, "fir.vcd", TO_Y + pick("translate with a script", "another", "translate tools/odd.py:none sig=tb.y") + "wavedump")
    t.check("no such function", row(lines, r"translated\.none"), ">translated.none:y = ! odd.py has no function none in accent")
    lines = run(t, P, "gates.vcd", pick("translate with a script", "another", "translate tools/odd.py:raw sig=tb.dut.q_reg0.Q,tb.dut.q_reg0.D") + "wavedump;key:n;key:n;key:n;wavedump")
    t.check("two signals: a list; an x is not asked about", [l.strip("> ") for l in lines if "translated.raw" in l], ["translated.raw:Q = [0, 0] in accent", "translated.raw:Q = x in accent"])
    lines = run(t, P, "fir.vcd", TO_Y + pick("translate with a script", "another", "translate nosuch sig=tb.y") + "wavedump")
    t.check("no such translator", row(lines, r"translated\."), ">translated.nosuch:y = ! no translator nosuch (.blit/translators/nosuch.py, or blit.waves.translator in Lua) in accent")
    lines = run(t, P, "fir.vcd", TO_Y + pick("translate with a script", "another", "translate tools/odd.py:far sig=tb.gone") + "wavedump;finddump")
    t.check("a signal the dump has not: said, and no row", "(Not added" in lines[-1] and "tb.gone" in lines[-1] and not any(":gone" in l for l in lines if not l.startswith("input")), True)


def test_a_new_one(t):
    # "A new translator in Python…" writes one that works as it is.
    P = fresh(t)
    lines = run(t, P, "fir.vcd", TO_Y + "command:Waves: translate with a script…;findwait;text:new translator;findwait;key:Return;text:mine;key:Return;settle;key:Return;" + SETTLE + "key:n;key:n;wavedump")
    t.check("made", os.listdir(P + "/.blit/translators"), ["mine.py"])
    t.check("and in use", row(lines, r"translated\."), ">translated.mine:y = 58918 (top bit set) in accent")


LUA = """
blit.waves.translator("sign", function(v, s)
  if v == 0 then return nil end
  if v == 1 then error("one") end
  return v >= 1 << (s.width - 1) and "minus" or "plus"
end)
blit.waves.translator("level", function(v, s) return (v ~ 0x8000) - 0x8000 end)
blit.waves.translator("both", function(v, s) return type(v[1]) .. " " .. tostring(v[1]) .. " " .. s[2].name end, { x = true })
"""


def test_lua(t):
    # blit.waves.translator, from init.lua: text, numbers (a plot of them),
    # nothing, several signals, values with an x; taken away and given again.
    P = fresh(t)
    lines = run(t, P, "fir.vcd", TO_Y + pick("translate with a script", "sign") + "wavedump;key:n;key:n;wavedump", LUA)
    rows = [l for l in lines if "translated." in l]
    t.check("text", rows[1], ">translated.sign:y = plus in accent")
    t.check("nil: nothing", rows[0], ">translated.sign:y =  in accent")
    lines = run(t, P, "fir.vcd", TO_Y + pick("translate with a script", "level") + "key:a;settle;key:n;key:n;wavedump", LUA)
    t.check("numbers, and a plot of them", row(lines, r"translated\.level"), ">translated.level:y = 5088, a plot 4 rows tall from -12334 to 13498 in accent")
    lines = run(t, P, "gates.vcd", pick("translate with a script", "both", "translate both sig=tb.dut.q_reg0.Q,tb.dut.q_reg0.D") + "key:n;key:n;key:n;wavedump", LUA)
    t.check("a list of two signals, one of them x", row(lines, r"translated\."), ">  translated.both:Q = string x tb.dut.q_reg0.D in accent")
    lines = run(t, P, "gates.vcd", "key:n;lua:blit.waves.translator('both', function(v) return 'again' end, { x = true });" + SETTLE + "wavedump;lua:blit.waves.translator('both', false);" + SETTLE + "wavedump;lua:print(#blit.waves.translators());luawait", LUA)
    rows = [l for l in lines if "translated.both" in l]
    t.check("given again: its row asked again", rows[0].strip(), "translated.both:Q = again in accent")
    t.check("taken away", rows[1].strip(), "translated.both:Q = ! no translator both (.blit/translators/both.py, or blit.waves.translator in Lua) in accent")
    t.check("their names", [n for n in notes(lines) if n.isdigit()], ["2"])


def test_model_python(t):
    # The filter against its model in floating point: lined up (the design
    # is two samples behind it), drawn behind the signal's plot, the error
    # in a row of its own, the largest where the design is wrong.
    P = fresh(t)
    t.write("proj/models/fir.py", MODEL)
    line = "model models/fir.py in=tb.x out=tb.y clk=tb.clk format=Q1.15"
    compare = TO_Y + pick("compare with a model", "fir.py", line)
    lines = run(t, P, "fir.vcd", compare + "key:n;key:n;wavedump")
    t.check("right to the last bit", notes(lines), ["tb.y against fir.py: 63 samples, 2 samples behind it; largest error 2.67e-05 (0.875 LSB) at 86 ns, rms 1.731e-05, signal to error 82.8 dB"])
    t.check("the model behind the signal's plot", row(lines, r"tb\.y"), " tb.y[15:0] = -0.070373535156 fixed, a plot 4 rows tall from -0.376404 to 0.411953, models/fir.py behind it")
    t.check("its values", row(lines, r"model\.fir "), ">model.fir = -0.07036972045898438 in keyword")
    t.check("the error between them", re.sub(r" from .*? in", " in", row(lines, r"model\.fir_error")), " model.fir_error = -3.814697265625e-06, a plot 4 rows tall in error")
    t.write("proj/fir.vcd", fir_vcd(wrong_at=40))
    lines = run(t, P, "fir.vcd", "command:Waves: run the tab's scripts and models again;" + SETTLE)
    t.check("run again with a wrong sample: its size, and when", re.sub(r", rms.*", "", " ".join(notes(lines))), "tb.y against fir.py: 63 samples, 2 samples behind it; largest error 0.03659 (1199 LSB) at 406 ns")
    # The line offered: the inputs and the clock guessed.
    lines = run(t, fresh(t), "fir.vcd", TO_Y + "key:Down;" + pick("compare with a model", "another", None) + "wavedump")
    t.write("proj/models/fir.py", MODEL.replace("def model(x)", "def model(x, gain)"))
    lines = run(t, P, "fir.vcd", TO_Y + pick("compare with a model", "fir.py") + "wavedump")
    t.check("a model that fails: said in its row", row(lines, r"model\.fir "), ">model.fir = ! TypeError: model() missing 1 required positional argument: 'gain' in keyword")


def test_model_matlab(t):
    # In MATLAB, else in Octave; neither installed is said, and a script
    # that is no function; what MATLAB says of an error.
    P = fresh(t)
    t.write("proj/models/fir.m", MODEL_M)
    t.write("proj/models/notes.m", "x = 1;\n")
    t.write("proj/models/bad.m", "function y = bad(x)\ny = taps;\nend\n")
    line = "model models/%s.m in=tb.x out=tb.y clk=tb.clk format=Q1.15"
    # (A PATH of the test's own, and no other folder looked in: a real MATLAB
    # is never started.)
    env = {"BLIT_PROGRAM_DIRS": "", "FAKE_M_LOG": t.path("m.log"), "PATH": t.path("bin")}
    def compare(name):
        lines = run(t, P, "fir.vcd", TO_Y + pick("compare with a model", "fir.m", line % name) + "wavedump", env=env)
        shutil.rmtree(t.state(P, "waves"), ignore_errors=True)
        return lines
    t.check("neither here", row(compare("fir"), r"model\.fir "), ">model.fir = ! fir.m needs MATLAB or Octave, and neither is installed here in keyword")
    for program, option in (("octave-cli", "--eval"), ("matlab", "-batch")):
        # (a MATLAB in a release's folder, a link to it on the PATH)
        where = "MATLAB/R2099a/bin/matlab" if program == "matlab" else "bin/" + program
        if program == "matlab":
            os.symlink(t.path(where), t.path("bin/matlab"))
        t.write(where, '#!/bin/sh\nexec "%s" "%s" %s "$@"\n' % (sys.executable, os.path.join(t.here, "fake-m.py"), program), 0o755)
        lines = compare("fir")
        t.check("by " + program, re.sub(r" at .*", "", " ".join(notes(lines))), "tb.y against fir.m: 63 samples, 2 samples behind it; largest error 2.67e-05 (0.875 LSB)")
        with open(t.path("m.log")) as f:
            t.check("(run as it is run with no window)", f.read().split()[-1], option)
    t.check("no function", row(compare("notes"), r"model\.notes "), ">model.notes = ! notes.m is a script, not a function: the model has to be a function of its inputs in keyword")
    t.check("its error", row(compare("bad"), r"model\.bad "), ">model.bad = ! Unrecognized function or variable 'taps'. in keyword")


def test_model_numbers(t):
    # Numbers a model wrote before: as they are, or bits as $readmemh reads them.
    P = fresh(t)
    taps, out = [0] * 4, []
    for n in range(64):
        taps = [0 if n == 0 else 20001 - abs((n - 1) % 32 - 16) * 2403] + taps[:3]
        out.append(sum(c * x for c, x in zip(COEF, taps)) >> 15)
    t.write("proj/golden.txt", "# y\n" + "".join("%.15f\n" % (v / 32768) for v in out))
    t.write("proj/golden.hex", "".join("%04x\n" % (v & 0xffff) for v in out))
    for name in ("golden.txt", "golden.hex"):
        shutil.rmtree(t.state(P, "waves"), ignore_errors=True)
        lines = run(t, P, "fir.vcd", TO_Y + pick("compare with a model", name, "model %s out=tb.y clk=tb.clk format=Q1.15" % name))
        t.check(name, notes(lines), ["tb.y against %s: 63 samples, 2 samples behind it, no difference" % name])


RUN = "run kept out=tb.y clk=tb.clk format=Q1.15"


def rerun(t, P, name):
    """The dump on show written again, as a run done again writes it."""
    return "lua:os.execute('cp %s %s/fir.vcd');focus;" % (t.path(name), P) + SETTLE


def test_run_kept(t):
    # A run against the one kept: as before, each row is marked where its
    # values are not the same; asked within a tolerance, the two are lined
    # up (the new run five cycles behind), the kept run drawn behind the
    # signal's plot, the error in a row of its own. Run again, compared
    # again. With none kept the rows wait, and nothing pops up.
    P = fresh(t)
    t.write("late.vcd", fir_vcd(late=5))
    t.write("wrong.vcd", fir_vcd(late=5, wrong_at=40))
    lines = run(t, P, "fir.vcd", TO_Y + pick("compare with a model", "another", RUN) + "wavedump;command:Waves: keep this run to compare;" + SETTLE + "wavedump")
    t.check("none kept: said", notes(lines), ["Not compared: no run is kept to compare with", "Kept this run to compare"])
    t.check("the one kept this one: its row says so", [l for l in lines if "y_kept" in l][-1], ">compared.y_kept = ! the run kept is this one: run the design again in keyword")
    shutil.rmtree(t.state(P, "waves"), ignore_errors=True)
    keep = "command:Waves: keep this run to compare;frame;" + rerun(t, P, "late.vcd")
    lines = run(t, P, "fir.vcd", TO_Y + keep + "wavedump")
    t.check("exactly, unless asked: the row differs, and none is added", [row(lines, r"tb\.y").endswith(" differs"), row(lines, r"compared\.")], [True, "no row"])
    t.write("proj/fir.vcd", fir_vcd())
    line = pick("compare with a model", "the run kept", RUN + " tol=1")
    lines = run(t, P, "fir.vcd", TO_Y + keep + line + "wavedump;" + rerun(t, P, "wrong.vcd") + "wavedump;command:Waves: stop comparing;" + SETTLE + "wavedump")
    t.check("equal, once lined up", [n for n in notes(lines) if "against" in n], ["tb.y against the run kept: 60 samples, 5 samples behind it, no difference; none beyond 3.052e-05 (1 LSB)"])
    at = [i for i, l in enumerate(lines) if l.startswith("fir.vcd: read")]
    first, second, last = lines[at[0]:at[1]], lines[at[1]:at[2]], lines[at[2]:]
    t.check("the kept run behind the signal's plot", re.search(r"(?<=to 0\.411926, ).*", row(first, r"tb\.y")).group(0), "the run kept behind it differs")
    t.check("under the signal", [re.sub(r" = .*", "", l) for l in first if re.match(r"^[ >]\w+\.", l)], [" tb.clk", " tb.x[15:0]", " tb.y[15:0]", ">compared.y_kept", " compared.y_error"])
    t.check("the marks are exact still", "differs" in row(first, r"tb\.y"), True)
    t.check("the error is a plot", "a plot 4 rows tall" in row(first, r"compared\.y_error"), True)
    t.check("run again: compared again", re.search(r" to (0\.03\d+)", row(second, r"compared\.y_error")) is not None, True)
    t.check("stop comparing: the rows say so", row(last, r"compared\.y_kept"), " compared.y_kept = ! no run is kept to compare with in keyword")
    lines = run(t, P, "fir.vcd", "wavedump")
    t.check("opened again: they wait for a run", row(lines, r"compared\.y_kept"), " compared.y_kept = ! no run is kept to compare with in keyword")
    t.check("and nothing is said", notes(lines), [])


def test_run_in_another_tab(t):
    # Another tab's run in the kept one's place, its clock in other units; a
    # signal it has not got; the line offered, as it is.
    P = fresh(t)
    t.write("proj/late.vcd", fir_vcd(late=5).replace("$timescale 1ns", "$timescale 10ps"))
    t.write("proj/other.vcd", fir_vcd().replace(" y [", " z ["))
    def tab(name, line=None):
        script = "open:%s/fir.vcd;frame;wavewait;settle;command:Waves: compare with another wave tab…;findwait;key:Return;frame;" % P
        return run(t, P, name, script + TO_Y + pick("compare with a model", "the run kept", line) + "wavedump")
    t.check("lined up with it", [n for n in notes(tab("late.vcd", RUN)) if "against" in n],
            ["tb.y against the run kept (late.vcd): 60 samples, 5 samples ahead of it, no difference; compared up to 596 ns, where the run kept (late.vcd) ends"])
    shutil.rmtree(t.state(P, "waves"), ignore_errors=True)
    lines = tab("other.vcd")  # (the line as it is offered)
    t.check("a signal the other has not got", [n for n in notes(lines) if "ompared" in n], ["Not compared: tb.y is not in the run kept (other.vcd)"])
    t.check("said in the row", row(lines, r"compared\.y_kept"), ">compared.y_kept = ! tb.y is not in the run kept (other.vcd) in keyword")


def test_timing_logs(t):
    # The same two violations as four simulators write them: marked on the
    # data's rows, from the one change to the other, a row of them all
    # first; ]v and [v go from one to the next.
    P = fresh(t)
    said = "2 timing violations in %s.log: 1 hold, 1 setup"
    marks = "violations setup tb.dut.q_reg0.D: 3 ns before CK, needs 5 ns (247 ns to 250 ns); hold tb.dut.q_reg1.D: 6 ns after CK, needs 8 ns (450 ns to 456 ns)"
    for name, log in LOGS.items():
        t.write("proj/%s.log" % name, log)
        shutil.rmtree(t.state(P, "waves"), ignore_errors=True)
        lines = run(t, P, "gates.vcd", pick("mark timing violations from a log", name) + "wavedump")
        t.check(name + ": found", notes(lines), [said % name])
        t.check(name + ": marked", re.sub(r"^.*?(violations|$)", r"\1", next(l for l in lines if l.startswith("gates.vcd: "))), marks)
    t.check("a row of them, first", [l for l in lines if re.match("^[ >]", l)][0], ">timing.violations =  in error")
    lines = run(t, P, "gates.vcd", "key:];key:v;wavedump;key:];key:v;wavedump;key:[;key:v;wavedump;wavedump:at:0,247;wavedump:at:3,248,0,0,1;wavedump:at:3,280,0,0,1")
    t.check("]v, ]v, [v: at each, and on its row", [re.search(r"cursor (\S+ \S+),", l).group(1) if "cursor" in l else l.split(" = ")[0].strip("> ") for l in lines if re.match(r"^(gates.vcd: read|>)", l)],
            ["247 ns", "tb.dut.q_reg0.D", "450 ns", "tb.dut.q_reg1.D", "247 ns", "tb.dut.q_reg0.D"])
    t.check("each said", notes(lines)[-3:], ["setup tb.dut.q_reg0.D: 3 ns before CK, needs 5 ns", "hold tb.dut.q_reg1.D: 6 ns after CK, needs 8 ns", "setup tb.dut.q_reg0.D: 3 ns before CK, needs 5 ns"])
    colours = [l.split(" | ")[1] for l in lines if l.startswith("at ") and " | " in l]
    t.check("the band is on the row there, and not beside it", len(set(colours)), 2)
    t.write("proj/gates.log", "nothing wrong\n")
    lines = run(t, P, "gates.vcd", pick("mark timing violations from a log", "gates.log"))
    t.check("a log with none", notes(lines)[-1:], ["No timing violations in gates.log"])


def test_a_run_ends(t):
    # A simulation that ends: what it said is read for violations, which are
    # marked on the dump it wrote; run again without any, the row is empty.
    P = fresh(t)
    t.write("first.log", LOGS["vcs"])
    os.rename(P + "/gates.vcd", t.path("gates.vcd"))
    t.write("proj/.blit/tasks.json", '{ "tasks": [ { "label": "Sim", "command": "cat %s; cp %s gates.vcd", "kind": "simulation" } ] }' % (t.path("first.log"), t.path("gates.vcd")))
    t.write("init.lua", PLAIN)
    ended = "buildrun:Sim;buildwait;simwait;wavewait;settle;wavewait;wavedump;"
    lines = t.once("workdir:%s;frame;" % P + ended + "lua:os.execute('echo fine > %s');" % t.path("first.log") + ended, P + "/fir.vcd", size="1600x900")
    said = [l for l in lines if l.startswith("gates.vcd: ")]
    t.check("marked as it ends", re.sub(r"^.*?(violations|$)", r"\1", said[0]), "violations setup tb.dut.q_reg0.D: 3 ns before CK, needs 5 ns (247 ns to 250 ns); hold tb.dut.q_reg1.D: 6 ns after CK, needs 8 ns (450 ns to 456 ns)")
    t.check("said", [n for n in notes(lines) if "violation" in n], ["2 timing violations in the last run: 1 hold, 1 setup"])
    t.check("gone once a run has none", "violations setup" in said[1], False)


def test_not_trusted(t):
    # A folder that is not trusted: opening its dump runs none of its
    # scripts, asking for one by hand asks for the folder first.
    P = fresh(t)
    t.write("proj/.blit/translators/half.py", HALF.replace('print("said to nobody")', 'open(%r, "a").write("run\\n")' % t.path("ran")))
    run(t, P, "fir.vcd", TO_Y + pick("translate with a script", "half"))
    os.remove(t.path("ran"))
    real = {"BLIT_TRUST_PROJECTS": None}
    lines = run(t, P, "fir.vcd", "wavedump", env=real)
    t.check("opened: not run", row(lines, r"translated\."), " translated.half:y = ! not run: this folder is not trusted (\"Trust this folder\") in accent")
    t.check("(it was not)", os.path.exists(t.path("ran")), False)
    lines = run(t, P, "fir.vcd", TO_Y + pick("translate with a script", "half") + "asked;key:n;key:n;wavedump", env=real)
    t.check("asked for by hand: the folder is asked about", "asked" if any("half.py is a script of this folder's, and you have not trusted the folder yet" in l for l in lines) else J(lines), "asked")
    t.check("and then it runs", row(lines, r"translated\."), ">translated.half:y = half 29459 of tb.y, 16 bits in accent")


def test_on_another_machine(t):
    # A project there: its scripts run there, with its Python.
    T = t.path("fake")
    t.write("fake/work/fir.vcd", fir_vcd())
    t.write("fake/work/gates.vcd", gates_vcd())
    t.write("fake/work/.blit/translators/half.py", "import os\ndef translate(v):\n    return '%s %d' % (os.path.basename(os.getcwd()), v)\n")
    t.write("fake/work/fir.py", MODEL)
    t.write("fake/work/fir.m", MODEL_M)
    t.write("fake/work/sim.log", LOGS["questa"])
    t.env.update({"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": T})
    there = "ssh://box" + T + "/work"
    t.write("init.lua", PLAIN)
    def go(file, script):
        return [l.replace(t.dir, "~") for l in t.once("remotewait;frame;wavewait;settle;" + script + "remotewait;wavewait;settle;wavedump", there + "/" + file, size="1400x900") if not l.startswith("[")]
    lines = go("fir.vcd", TO_Y + "key:n;key:n;" + pick("translate with a script", "another", "translate half sig=tb.y"))
    t.check("a translator there", row(lines, r"translated\."), ">translated.half:y = work 58918 in accent")
    lines = go("fir.vcd", TO_Y + pick("compare with a model", "another", "model fir.py in=tb.x out=tb.y clk=tb.clk format=Q1.15"))
    t.check("a model there", re.sub(r" at .*", "", notes(lines)[-1]), "tb.y against fir.py: 63 samples, 2 samples behind it; largest error 2.67e-05 (0.875 LSB)")
    lines = go("gates.vcd", pick("mark timing violations from a log", "another", "timing sim.log"))
    t.check("a log there", notes(lines)[-1:], ["2 timing violations in sim.log: 1 hold, 1 setup"])
    # A run there: its output is read here, where its terminal is.
    t.write("fake/work/.blit/tasks.json", '{ "tasks": [ { "label": "Sim", "command": "cat sim.log; cp gates.vcd ran.vcd", "kind": "simulation" } ] }')
    lines = t.once("workdir:%s;remotewait;frame;buildrun:Sim;buildwait;simwait;remotewait;wavewait;settle;wavewait" % there, there + "/fir.vcd", size="1600x900")
    t.check("a run there", [n for n in notes(lines) if "violation" in n], ["2 timing violations in the last run: 1 hold, 1 setup"])
