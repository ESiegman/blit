"""Filters quantized: from a Python script's variables (a stand-in for SciPy
gives what SciPy itself worked out) and from MATLAB's workspace (the
stand-in, tests/fake-matlab-session.py), rounded, warned of where rounding
makes one unstable, its response plotted, and the source written read back:
by a C compiler, and as Verilog and VHDL text.
"""

import cmath
import math
import os
import re
import shutil
import subprocess
import sys

OFF = "blit.opt.git.enabled = false\nblit.opt.editor.restore = false\nblit.opt.lsp.enabled = false\nblit.opt.editor.modal = false\n"
SCIPY = "command:Quantize a filter from SciPy\u2026;cppwait;settle;frame"
MATLAB = "command:Quantize a filter from MATLAB\u2026;matlabanswered;cppwait;settle;frame"

# What SciPy 1.17's butter(4, 0.2) and ellip(6, 0.5, 60, 0.05) gave.
SOS = [[0.004824343357716228, 0.009648686715432456, 0.004824343357716228, 1.0, -1.0485995763626117, 0.2961403575616696], [1.0, 2.0, 1.0, 1.0, -1.3209134308194264, 0.6327387928852766]]
B = [0.001058917160370562, -0.005718733098848905, 0.013414165267948943, -0.017506672989543535, 0.013414165267948941, -0.005718733098848905, 0.001058917160370562]
A = [1.0, -5.7800220629032975, 13.961884793584527, -18.03952903617519, 13.148407268597007, -5.125599850012808, 0.8348610326076156]

SCRIPT = """import sys
from scipy import signal
fs = 48000
sos = signal.butter(4, 0.2, output="sos")
b, a = signal.ellip(6, 0.5, 60, 0.05)
title = "a design"
print("printed")
if __name__ == "__main__":
    taps = signal.firwin(3, 0.5)
"""


def project(t):
    t.init(OFF)
    t.write("p/numpy.py", "")
    t.write("p/scipy/__init__.py", "")
    t.write("p/scipy/signal.py", "def butter(n, w, output='ba'):\n    return %r\ndef ellip(n, r, s, w):\n    return %r, %r\ndef firwin(n, w):\n    return [0.25, 0.5, 0.25]\n" % (SOS, B, A))
    t.env["PYTHONPATH"] = t.path("p")
    t.write("p/design.py", SCRIPT)
    return t.path("p/design.py")


def said(out):
    return [l[6:] for l in out if l.startswith("blit: ")]


def answer(text):
    return "key:cmd+a;text:%s;key:Return;cppwait;tablewait;settle;frame" % text


def pick(name):
    return "text:%s;frame;key:Return;frame" % name


def gain(sections, at):
    """The level (dB) at a frequency, 1 half the sample rate."""
    z, h = cmath.exp(-1j * math.pi * at), 1
    for b, a in sections:
        h *= sum(c * z ** k for k, c in enumerate(b)) / (1 + sum(c * z ** (k + 1) for k, c in enumerate(a)))
    return 20 * math.log10(max(abs(h), 1e-300))


def plotted(t, line):
    """The response tab's rows as numbers: tabledump's, its frequency 1 half the rate."""
    cells = [r.split(":", 1)[1].split(",") for r in line.split(" | rows ")[1].split(" ") if ":" in r]
    return [[float(c) for c in r] for r in cells if len(r) == 3]


def source(t, ask, name="sos"):
    """The filter of the script called so, quantized: what was said, the response's rows, the source."""
    out = t.once("%s;%s;%s;tabledump;%s;key:cmd+shift+[;frame;key:cmd+s;frame;key:cmd+a;text:%s;key:Return;settle" % (SCIPY, pick(name), answer(ask), ";".join("%s;key:shift+G;frame;tabledump" % ";".join("key:" + c for c in n) for n in ("300", "700", "1100", "1600")), t.path("saved")), t.path("p/design.py"), size="1400x900")
    tables = [l for l in out if " | rows " in l]
    rows = [r for l in tables for r in plotted(t, l)]
    text = "not saved"
    try:
        with open(t.path("saved")) as f:
            text = f.read()
        os.remove(t.path("saved"))
    except OSError:
        pass
    return said(out), rows, text


def test_from_a_script(t):
    p = project(t)
    out = t.once(SCIPY + ";finddump;findnotes", p, size="1400x900")
    t.check("the filters it made, those under __main__ too", out[-2:], ["pick [] 3 : >sos b, a taps", "order 4, 2 sections, 48 kHz | order 6, 48 kHz | FIR, 3 taps"])
    out = t.once(SCIPY + ";" + pick("sos") + ";findfoot;finddump", p, size="1400x900")
    t.check("the options asked for", "format=Q1.15 as=c form=auto scale=peak shift=auto round=nearest name=sos" in out[-1], True)
    out = t.once("%s;%s;%s;findfoot;finddump" % (SCIPY, pick("sos"), answer("format=u8 name=sos")), p, size="1400x900")
    t.check("a mistake: under what was typed", (out[-2], "format=u8 name=sos" in out[-1]), ("coefficients have signs: Q1.15 or i16, not u8", True))
    message, _, text = source(t, "format=Q1.15 as=c name=low")
    t.check("made: how far off, where the source is", bool(re.match(r"low in Q1\.15, 2 sections: at most 0\.\d+ dB off in its passband \(at \d+ Hz\)\. Save its source, in the tab before this one, as low\.h$", message[-1])) or message, True)
    t.check("the source says where it is from", text.split("\n")[0], "// low: the filter sos of design.py, rounded by blit")
    t.write("p/design.py", "raise ValueError('no such band')\n")
    t.check("a script that fails", said(t.once(SCIPY, p))[-1], "design.py: ValueError: no such band")
    t.write("p/design.py", "x = 'nothing'\n")
    t.check("one with none", said(t.once(SCIPY, p))[-1].split(" (")[0], "No filter among design.py's variables")
    f = t.write("a.txt", "")
    out = t.once("workdir:%s;command:Quantize a filter from SciPy\u2026;frame;key:cmd+a;text:signal.butter(4, 0.2);key:Return;cppwait;settle;frame;findheading" % t.path("p"), f, size="1400x900")
    t.check("no script in front: an expression", out[-1], "Quantize filter (order 4, 2 sections)")


def test_unstable(t):
    project(t)
    message, _, text = source(t, "form=direct name=narrow", "b")
    t.check("as one section in 16 bits: warned of", message[-1].startswith("narrow in Q1.15, 1 section: rounding makes it UNSTABLE (its furthest pole goes from 0.9917 to 1.") and "or form=sections" in message[-1] or message, True)
    t.check("in the source too", "\n// WARNING: narrow in Q1.15" in text, True)
    message, _, text = source(t, "name=narrow", "b")
    t.check("as sections: stable", "3 sections: at most" in message[-1] or message, True)


def test_the_source_has_the_plotted_response(t):
    project(t)
    _, rows, text = source(t, "format=Q1.15 as=verilog name=low")
    t.check("Verilog: rows to compare", len(rows) >= 20 or rows, True)
    signed = lambda v, bits: v - (1 << bits) if v >> (bits - 1) else v
    part = lambda name: [signed(int(v, 16), int(w)) for w, v in reversed(re.findall(r"(\d+)'h([0-9a-f]+)", text.split("] %s = {" % name)[1].split("};")[0]))]
    b, a, bs, as_ = part("LOW_B"), part("LOW_A"), part("LOW_B_SHIFT"), part("LOW_A_SHIFT")
    verilog = [([v * 2.0 ** (bs[s] - 15) for v in b[s * 3:s * 3 + 3]], [v * 2.0 ** (as_[s] - 15) for v in a[s * 2:s * 2 + 2]]) for s in range(2)]
    off = max(abs(gain(verilog, f / 24000) - after) for f, before, after in rows if after > -150)
    t.check("Verilog: its numbers give the plotted response", off < 1e-5 or off, True)

    _, _, text = source(t, "format=Q1.15 as=vhdl name=low")
    vhdl = [signed(int(v, 16), 16) for v in re.findall(r'x"([0-9a-f]{4})"', text)]
    t.check("VHDL: the same numbers", vhdl, b + a)
    t.check("VHDL: the same shifts", [[int(v) for v in re.findall(r"=> (-?\d+)", text.split("low_%s_shift :" % k)[1].split(";")[0])] for k in "ba"], [bs, as_])

    _, _, text = source(t, "format=Q1.15 as=c name=low")
    cc = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang") or shutil.which("gcc-16")
    if not cc:
        t.skip("no C compiler")
    t.write("low.h", text)
    t.write("m.c", """#include <stdio.h>
#include "low.h"
int main(void) {
    for (int s = 0; s < LOW_SECTIONS; ++s) for (int k = 0; k < LOW_B_COUNT; ++k) printf("%d ", low_b[s][k]);
    for (int s = 0; s < LOW_SECTIONS; ++s) for (int k = 0; k < LOW_A_COUNT; ++k) printf("%d ", low_a[s][k]);
    for (int s = 0; s < LOW_SECTIONS; ++s) printf("%d ", low_b_shift[s]);
    for (int s = 0; s < LOW_SECTIONS; ++s) printf("%d ", low_a_shift[s]);
    return 0;
}
""")
    done = subprocess.run([cc, "-Wall", "-Wextra", "-Werror", "-o", t.path("m"), t.path("m.c")], capture_output=True, text=True)
    t.check("a C compiler takes it", (done.returncode, done.stderr), (0, ""))
    t.check("C: the same numbers and shifts", [int(v) for v in subprocess.run([t.path("m")], capture_output=True, text=True).stdout.split()], b + a + bs + as_)


def test_from_matlab(t):
    # b and a, a struct of them, and sections with their g, in the workspace.
    t.init(OFF)
    for d in ("data", "home", "bin", "MATLAB/R2099a/bin"):
        os.makedirs(t.path(d), exist_ok=True)
    shutil.copy(os.path.join(t.here, "fake-matlab.sh"), t.path("MATLAB/R2099a/bin/matlab"))
    os.chmod(t.path("MATLAB/R2099a/bin/matlab"), 0o755)
    os.symlink(t.path("MATLAB/R2099a/bin/matlab"), t.path("bin/matlab"))
    t.env.update({"HOME": t.path("home"), "XDG_DATA_HOME": t.path("data"), "PATH": t.path("bin") + ":/usr/bin:/bin", "FAKE_MATLAB_LOG": t.path("matlab.log"),
                  "FAKE_MATLAB_PY": os.path.join(t.here, "fake-matlab-session.py")})
    f = t.write("p/main.m", "x = 1;\n")
    row = lambda v: "[" + " ".join("%.17g" % x for x in v) + "]"
    t.write("p/filters.m", "fs = 8000;\nsos = [%s];\ng = [0.5 1 2];\nb = %s;\na = %s;\nH.b = b;\nH.a = a;\n" % ("; ".join(row(s)[1:-1] for s in SOS), row(B), row(A)))
    start = "workdir:%s;frame;matlabwait;matlabcmd:filters;matlabanswered;" % t.path("p")
    out = t.once(start + MATLAB + ";finddump;findnotes", f, size="1400x900")
    t.check("the workspace's", out[-2:], ["pick [] 4 : >sos, g sos H b, a", "order 4, 2 sections, 8 kHz | order 4, 2 sections, 8 kHz | order 6, 8 kHz | order 6, 8 kHz"])
    out = t.once(start + MATLAB + ";" + pick("H") + ";" + answer("format=i18 as=vhdl name=notch") + ";key:cmd+shift+[;frame;lsptext", f, size="1400x900")
    t.check("made", bool(re.match(r"notch in i18, 3 sections: at most \S+ dB off", said(out)[-1])) or said(out), True)
    text = out[-1].replace(" / ", "\n")
    t.check("a VHDL package, of 18 bits", ("package notch_pkg is" in text, len(re.findall(r'=> "[01]{18}"', text))), (True, 15))
