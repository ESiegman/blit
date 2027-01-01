"""Lines that lose precision (src/app/appprecision.cpp, src/editor/precision.hpp):
a program run under Herbgrind and under Verrou, the cancellation in it marked,
listed, and led back to from the results it spoils; which checker is used, and
a machine that has none. Neither checker is run: a stand-in Valgrind answers,
Herbgrind's with the report it gave of tests/precision/root.c, Verrou's by
the options it is given; and `uname` is one too, so it is all the same on a Mac.
"""

import os
import re
import shutil
import sys

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\n"

VALGRIND = r'''#!@PYTHON@
import os, re, sys
a = sys.argv[1:]
tool = a[0].split("=", 1)[1]
if tool not in os.environ["FAKE_CHECKERS"].split():
    sys.exit("valgrind: failed to start tool '%s'" % tool)
if "--help" in a:
    sys.exit(0)
opt = dict(x.split("=", 1) for x in a if x.startswith("--") and "=" in x)
def write(name, text):
    if name in opt:
        open(opt[name], "w").write(text)
exact = ["2.7178571429", "1.0000003385e-05", "7.4505805969e-09"]
if tool == "herbgrind":
    said = open("@RECORDED@", encoding="utf-8").read().split("==blit== report\n")[1]
    write("--outfile", said)
    print("\n".join(exact))
    sys.exit(0)
line = lambda n: "root.c\t%d\tsmall_root\n" % n
write("--log-file", "==1== \n==1== 2 errors in context 1 of 1:\n==1== Cancellation: \n==1==    at 0x109190: small_root (@DIR@/root.c:8)\n==1==    by 0x1091F0: main (@DIR@/root.c:17)\n")
LIBRARY = "Interlibmath/interlibmath.cxx\t1690\tsqrt\n"
write("--gen-source", LIBRARY + "root.c\t7\tmain\n" + line(8) + line(9) + "root.c\t14\tmain\n")
if "--gen-backtrace" in opt:
    os.mkdir(opt["--gen-backtrace"])
    open(opt["--gen-backtrace"] + "/backInfo-1", "w").write("4:11,12,13,14\n2:15,14\n")
    open(opt["--gen-backtrace"] + "/backAddrInfo-1", "w").write("11\tsqrt+146\tinterlibmath.cxx\t1465\n12\tsmall_root+42\troot.c\t7\n13\tmain+125\troot.c\t17\n15\tmain+30\troot.c\t14\n")
write("--cc-gen-file", line(8) if int(opt.get("--cc-threshold-double", 0)) <= 40 else "")
if opt["--rounding-mode"] == "random":
    if "--source" not in opt or LIBRARY in open(opt["--source"]).read():
        exact[2] = "2.2351741791e-08"
print("\n".join(exact))
'''


def project(t, checkers, machine="Linux x86_64"):
    t.init(INIT)
    d = t.path("p")
    os.makedirs(d)
    shutil.copy(os.path.join(t.here, "precision", "root.c"), d)
    t.write("p/old/root.c", "int root;\n")  # (another file of the name: not the one with the function)
    t.write("p/prog", "#!/bin/sh\nexit 0\n", 0o755)
    t.write("bin/uname", "#!/bin/sh\necho '%s'\n" % machine, 0o755)
    t.write("tools/bin/valgrind", VALGRIND.replace("@PYTHON@", sys.executable).replace("@RECORDED@", os.path.join(t.here, "precision", "herbgrind.txt")).replace("@DIR@", d), 0o755)
    init = t.write("precision.lua", INIT + 'blit.opt.debug.precision_path = "%s:%s"\n' % (t.path("none"), t.path("tools")))
    b = t.blit(os.path.join(d, "root.c"), cwd=d, size="1500x900",
               env={"BLIT_INIT": init, "FAKE_CHECKERS": checkers, "PATH": t.path("bin") + os.pathsep + os.environ["PATH"]})
    b("workdir:%s;frame;debug:program=%s" % (d, t.path("p/prog")))
    return b


SHOW = ";buildwait;command:Show the lines that lose precision;embwait:precision=Operations that lose precision;"


def dumped(out):
    """The report's lines, and the notes after the source's, as embdump says them."""
    return [l for l in out if l.startswith("emb: ")][-1][5:].split("|")


def test_herbgrind(t):
    """One run: the line, how much, with which inputs; the results it spoils, and the way back from one."""
    b = project(t, "herbgrind verrou")
    tab = dumped(b("command:Find the lines that lose precision" + SHOW + "embdump:precision"))
    t.check("the first checker there is", tab[0], "Precision  prog under Herbgrind")
    found = [l for l in tab if re.match(r"  root\.c:\d+  \d+ bits", l)]
    t.check("the subtraction, and nothing of the sum", [l.split("  ")[1] for l in found], ["root.c:8"])
    t.check("the result it spoils", any(re.match(r"  The number passed out: \d+ bits wrong.*root\.c:18", l) for l in tab), True)
    t.check("the inputs", any(l.startswith("      with ") and " from " in l for l in tab), True)
    notes = dumped(b("open:%s;frame;embdump:precisionnotes" % t.path("p/root.c")))
    t.check("a note after each of the two lines", [l.split(":")[0] for l in notes], ["8", "18"])
    t.check("the result's leads back", notes[-1].endswith("\u2190 root.c:8"), True)
    out = b("line:18;frame;command:Follow a bad result to its cause;frame;vimdump")
    t.check("followed to the subtraction", re.findall(r"\b\d+:\d+", out[-1]), ["8:1"])
    out = b("problemsdump")
    t.check("a problem too, in the file with the function", [l for l in out if "Loses precision" in l and " 8 " in l] != [], True)


def test_verrou(t):
    """Chosen: many runs, the cancellation and its bits, the line whose rounding spoils a number printed."""
    b = project(t, "herbgrind verrou")
    tab = dumped(b("command:Find the lines that lose precision with\u2026;buildwait;settle;frame;key:Down;key:Return" + SHOW + "embdump:precision"))
    t.check("the one chosen", tab[0], "Precision  prog under Verrou")
    t.check("the number spoiled, and by what", [l for l in tab if l.startswith("  Number") or "\u2190" in l],
            ["  Number 3 printed, 7.4505805969e-09: none of its 11 digits hold", "    \u2190 root.c:7  how sqrt() rounds costs a result 37 bits"])
    t.check("where digits cancel, how many and how often", [l for l in tab if "cancel" in l and l.startswith("  root")], ["  root.c:8  at least 40 bits cancel  in small_root  ran 2 times"])
    t.check("a rounding, where it is called", "  root.c:7  how sqrt() rounds costs a result 37 bits  in small_root" in tab, True)
    out = b("key:Home;key:Down;key:Down;key:Down;key:Return;frame;vimdump")
    t.check("Enter on the number: to the line that spoils it", re.findall(r"\b\d+:\d+", out[-1]), ["7:1"])


def test_in_recent_runs(t):
    """A check kept: found by how it ended, and made again with the checker it had."""
    b = project(t, "herbgrind verrou")
    rows = lambda out: [l[6:].split(" | ") for l in out if l.startswith("runs: ")][-1]
    out = b("command:Find the lines that lose precision with\u2026;buildwait;settle;frame;key:Down;key:Return;buildwait;runsended;runsdump")
    t.check("one entry, and what was found", [r.startswith("check Precision of prog (Verrou) Verrou: ") for r in rows(out)], [True])
    out = b("command:Show the recent runs;runswait;frame;key:/;settle;frame;key:cmd+a;text:status == failed and kind == check;key:Return;settle;frame;key:shift+R;buildwait;settle;runsended;runsdump")
    t.check("again, by the same checker", [r.startswith("check Precision of prog (Verrou) ") for r in rows(out)], [True, True])


def test_none(t):
    """A machine that can run neither is told so; one that could, what to install."""
    say = "command:Find the lines that lose precision;buildwait;settle;frame"
    out = project(t, "", "Darwin arm64")(say)
    t.check("a Mac", any("Neither Herbgrind nor Verrou runs on this machine (Darwin arm64): they need Linux" in l for l in out), True)
    shutil.rmtree(t.path("p"))
    out = project(t, "", "Linux aarch64")(say)
    t.check("Linux on Arm: the one it could run", any("is installed on this machine. Install Verrou (" in l for l in out), True)
