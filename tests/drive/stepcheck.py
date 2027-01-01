"""Results in lower precisions (src/app/apparraycmp.cpp, src/editor/arrayformats.hpp),
and the first step whose result changes from run to run (src/app/appstepcheck.cpp,
src/editor/stepcheck/blit_steps.c). There is no GPU: tests/steps/fakegpu.c stands
in for HIP's runtime and for CUDA's, and blit's own library is built and loaded
into a program over them (tests/steps/program.c) as it is into a real one, on
Linux. What is wrong with the program is planted, and differs in each run.
"""

import os
import re
import struct
import subprocess
import sys

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\n"
KEYS = "key:ctrl+U;text:%s;key:Return;"


def built(t, api):
    """The program and its runtime, in a project; a window on it."""
    if not sys.platform.startswith("linux"):
        t.skip("blit's library is loaded into programs on Linux alone")
    cc = t.tool("cc", "gcc", "clang")
    d = t.path("p")
    if not os.path.isdir(d):
        os.makedirs(d)
    src = os.path.join(t.here, "steps")
    with open(os.path.join(src, "program.c"), encoding="utf-8") as f:
        t.write("p/program.c", f.read())
    subprocess.run([cc, "-shared", "-fPIC", "-DP=" + api, "-o", d + "/libfake.so", src + "/fakegpu.c"], check=True)
    subprocess.run([cc, "-g", "-DP=" + api, "-o", d + "/program", d + "/program.c", d + "/libfake.so"], check=True)
    t.init(INIT)
    b = t.blit(d + "/program.c", cwd=d, size="1500x1000")
    b("workdir:%s;frame" % d)
    return b


def line_of(t, text):
    with open(t.path("p/program.c"), encoding="utf-8") as f:
        return next(i + 1 for i, l in enumerate(f) if text in l)


def looked(b, command, runs=5):
    """The report's lines, once the command was run so often."""
    out = b("command:Find the first step whose result changes\u2026;" + KEYS % command + KEYS % runs + "buildwait;settle:90000;command:Show the first step whose result changes;embwait:steps=Repeatability  %s;embdump:steps" % command)
    return [l for l in out if l.startswith("emb: ")][-1][5:].split("|")


def race(t, api):
    b = built(t, api)
    tab = looked(b, "./program kernel")
    t.check("the kernel at fault, not the ones after it", tab[2], "The first result that changes is smooth's (step 2 of 4).")
    t.check("in how many runs", re.match(r"It was so in [1-4] of the 4 runs after the first\.$", tab[3]) is not None, True)
    t.check("what it follows", "  after fill(float*)" in tab, True)
    t.check("where it is launched", "  program.c:%d  in main" % line_of(t, "launch(smooth, a, 0);") in tab, True)
    t.check("one value of its buffer", [l for l in tab if l.startswith("Buffer")], ["Buffer 1  4096 bytes: 1 of 1024 values differ, read as f32"])
    t.check("which", [l.split()[0] for l in tab if re.match(r" +\d+ +3[0-9.]+ +3[0-9.]+$", l)], ["700"])
    out = b("problemsdump")
    t.check("a problem too", any("smooth" in l and "repeatability" in l for l in out) or any("The first result that changes" in l for l in out), True)
    return b, tab


def test_race_hip(t):
    """A kernel whose result depends on the run: found at its launch, with the value; its buffer compared whole."""
    b, tab = race(t, "hip")
    at = next(i for i, l in enumerate(tab) if l.startswith("Buffer"))
    out = b("key:ctrl+Home;" + "key:Down;" * at + "key:T;frame;embdump:steps")
    t.check("read as another type", any("read as f64" in l for l in out), True)
    out = b("key:Return;settle;frame;tabsdump")
    t.check("the two contents compared", any("Compare: buffer 1" in l for l in out), True)


def test_race_cuda(t):
    """The same over CUDA's runtime; Enter on the place goes there."""
    b, tab = race(t, "cuda")
    at = next(i for i, l in enumerate(tab) if l.startswith("  program.c:") and l.endswith(" in main"))
    out = b("key:ctrl+Home;" + "key:Down;" * at + "key:Return;settle;frame;vimdump")
    t.check("at the launch", re.findall(r"\b(\d+):\d+", out[-1])[:1], [str(line_of(t, "launch(smooth, a, 0);"))])


def test_overlap(t):
    """Two kernels right by themselves, of two streams and one buffer: only their overlap changes the result."""
    tab = looked(built(t, "hip"), "./program overlap")
    t.check("said so", tab[2], "Results changed by the wait hipMemcpy (wait 2 of 2), only when kernels overlap.")
    t.check("the two of them", tab[5:7], ["  scale(float*)", "  add(float*)"])


def test_others(t):
    """A program that repeats itself; one given other data; one that launches others; one with steps of its own."""
    b = built(t, "hip")
    t.check("nothing changes, though its unwritten memory does", looked(b, "./program none")[2], "4 steps gave the same results in all 5 runs, with the kernels overlapping too.")
    t.check("the host's data", looked(b, "./program host")[2], "scale (step 3 of 4) was given other data by the host, before any result changed.")
    tab = looked(b, "./program order")
    t.check("other kernels", re.match(r"The steps themselves change, from step 3 of [45] \((add|scale)\)\.$", tab[2]) is not None, True)
    tab = looked(b, "./program own")
    t.check("the program's own steps", tab[2:4], ["The first result that changes is the_sums's (step 2 of 2).", "It was so in 4 of the 4 runs after the first."])
    t.check("read as doubles", any(l.startswith("Its data  32 bytes: 1 of 4 values differ, read as f64") for l in tab), True)
    t.check("no GPU at all", looked(b, "echo hello")[2].startswith("No step was seen"), True)
    t.check("a command that fails", looked(b, "./nothere")[2].startswith("The command failed (status 127): "), True)


def test_not_linux(t):
    """A machine it cannot be done on is told so."""
    t.init(INIT)
    t.write("p/a.c", "int main(void) { return 0; }\n")
    t.write("bin/uname", "#!/bin/sh\necho Darwin\n", 0o755)
    b = t.blit(t.path("p/a.c"), cwd=t.path("p"), env={"PATH": t.path("bin") + os.pathsep + os.environ["PATH"]})
    b("workdir:%s;frame" % t.path("p"))
    t.check("why", looked(b, "true")[2].startswith("It needs Linux (this is Darwin)"), True)


# The command run in each format: the sum of a series, as its format rounds it
# at every step, written raw (bf16's bits are the first 16 of a float's).
SERIES = r'''import struct, sys
kind, out = sys.argv[1], sys.argv[2]
if kind == "broken": sys.exit("no such type")
def kept(x):
    if kind == "bfloat16": return struct.unpack("<f", b"\0\0" + struct.pack("<f", x)[2:])[0]
    return struct.unpack("<" + {"f32": "f", "f16": "e"}[kind], struct.pack("<" + {"f32": "f", "f16": "e"}[kind], x))[0]
x, all = 0.0, []
for i in range(64):
    x = kept(x + kept(0.1))
    all.append(x)
with open(out, "wb") as f:
    for v in all: f.write(struct.pack("<f", v)[2:] if kind == "bfloat16" else struct.pack("<" + {"f32": "f", "f16": "e"}[kind], v))
print("done", kind)
'''


def page(out):
    return [l for l in out if "values are the nearest" in l or l.lstrip().startswith("docdump")]


def test_formats(t):
    """A command run in f32, f16 and bf16, its results compared with the first; a file that was there is put back."""
    t.init(INIT)
    t.write("p/series.py", SERIES)
    t.write("p/out-f16.bin", "mine")
    b = t.blit(t.path("p/series.py"), cwd=t.path("p"), size="1900x1000")
    run = "command:Run a command in each number format\u2026;" + KEYS % ("'%s' series.py {format} out-{format}.bin" % sys.executable) + KEYS % "out-{format}.bin"
    b("workdir:%s;frame" % t.path("p"))
    text = "\n".join(b(run + KEYS % "f32 f16 bf16=bfloat16" + "buildwait;settle:90000;frame;vim:gg;docdump:80"))
    t.check("f16 loses a little", re.search(r"f16.{0,4} \(1-out-f16\.bin\): \d", text) is not None, True)
    t.check("bf16, by the command's name for it", re.search(r"bf16.{0,4} \(2-out-bfloat16\.bin\): \d", text) is not None, True)
    t.check("more than rounding would", "dB more than rounding" in text, True)
    t.check("and what 8 bits would cost", "e4m3" in text, True)
    with open(t.path("p/out-f16.bin"), encoding="utf-8") as f:
        t.check("the file that was there", f.read(), "mine")
    t.check("the results are not left in the project", sorted(os.listdir(t.path("p"))), ["out-f16.bin", "series.py"])
    out = b(run + KEYS % "f32 f16=broken" + "buildwait;settle:90000;frame")
    t.check("a format it does not know", any("The command failed with broken (status 1): no such type" in l for l in out), True)
    # Each of them among the recent runs, and the first run again from there.
    runs = lambda out: [l for l in out if l.startswith("runs: ")][-1][6:].split(" | ")
    rows = runs(b("runsended;command:Show the recent runs;runswait;frame;runsdump"))
    t.check("both are kept", ([r.startswith("check ") for r in rows], "broken" in rows[0]), ([True, True], True))
    b("key:Home;key:Down;key:shift+R;settle;buildwait;settle:90000;frame;vim:gg;docdump:80")
    again = runs(b("runsended;command:Show the recent runs;runswait;frame;runsdump"))
    t.check("run again from the list", (len(again), again[0]), (3, rows[1]))


def test_lower(t):
    """An array in full, and what was computed of it in e4m3 and saved by NumPy as ml_dtypes has it."""
    t.init(INIT)
    os.makedirs(t.path("p"))

    def npy(name, descr, data):
        h = "{'descr': '%s', 'fortran_order': False, 'shape': (4,), }\n" % descr
        with open(t.path("p/" + name), "wb") as f:
            f.write(b"\x93NUMPY\x01\x00" + struct.pack("<H", len(h)) + h.encode() + data)

    npy("full.npy", "<f4", struct.pack("<4f", 1, -2, 1000, 0.3))
    npy("low.npy", "|V1", bytes([0x38, 0xC0, 0x7E, 0x30]))  # (1, -2, 448, and 0.5 for 0.3)
    b = t.blit(t.path("p/full.npy"), cwd=t.path("p"), size="1900x1000")
    b("workdir:%s;frame" % t.path("p"))
    ask = "command:Compare an array in lower precisions\u2026;" + KEYS % t.path("p/full.npy")
    text = "\n".join(b(ask + KEYS % "e4m3=low.npy" + "settle;frame;vim:gg;docdump:80"))
    t.check("three of four as near as they can be", re.search(r"e4m3.{0,4} \(low\.npy\): 75% of its values are the nearest e4m3 numbers", text) is not None, True)
    t.check("one beyond the format", re.search(r"e4m3 .{0,12}448 .{0,12}1 \(25%\)", text) is not None, True)
    out = b(ask + KEYS % "bf16=low.npy" + "settle;frame;finddump;key:Escape")
    t.check("another type than its size", any("holds values of 8 bits, not bf16" in l for l in out), True)
