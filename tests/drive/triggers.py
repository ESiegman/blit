"""Trigger sequences (apptrig.cpp): rows typed, stepped, moved and undone in
their tab, the file in .blit/triggers written at each; tried on an ILA's
capture, on LiteScope's dump and on a simulation's; written out for both
analysers; and armed on stand-ins for them: Vivado's Tcl session (hdl.py's,
with a trigger state machine), and litex and litescope as Python packages
that note what the script blit wrote asks of them.
"""

import os
import re
import shutil

from hdl import FAKE_VIVADO

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"
SHOW = "workdir:@;frame;command:Trigger on one event after another…;settle;frame;"
OPEN = SHOW + "key:Return;settle;trigwait;frame;"
END = "trigwait;settle;frame;trigdump;toastdump"

LITEX = r'''
import os
def note(*a): print(*a, file=open(os.environ["LITE_LOG"], "a"))
class RemoteClient:
    regs = "regs"
    def __init__(self, host, port, csr_csv): note("bus", host, port, os.path.basename(csr_csv))
    def open(self): note("open")
    def close(self): note("close")
'''
LITESCOPE = r'''
import os, shutil
from litex import note
class LiteScopeAnalyzerDriver:
    def __init__(self, regs, name, config_csv):
        note("analyzer", name)
        self.depth = 1024
        self.layouts = {0: [(l.split(",")[2], int(l.split(",")[3])) for l in open(config_csv) if l.startswith("signal,0,")]}
    def configure_group(self, n): note("group", n)
    def add_trigger(self, cond): note("trigger", *["%s=%s" % c for c in cond.items()])
    def run(self, offset): note("run", offset)
    def done(self): return "LITE_NEVER" not in os.environ
    def clear(self): note("clear")
    def upload(self): note("upload")
    def save(self, path): shutil.copy(os.environ["LITE_VCD"], path)
'''


def project(t, sequence="wraps", analyser=True):
    t.init(INIT)
    p = t.path("soc")
    shutil.rmtree(p, ignore_errors=True)
    t.write("soc/README.md", "A design.\n")
    if sequence:
        t.write("soc/.blit/triggers/wraps.trig", open(os.path.join(t.here, "trigger", "wraps.trig")).read() if sequence == "wraps" else sequence)
    if analyser:
        os.makedirs(p + "/build")
        shutil.copy(os.path.join(t.here, "trigger", "analyzer.csv"), p + "/build/analyzer.csv")
        t.write("soc/build/csr.csv", "csr_base,analyzer,0xf0000000,,\n")
    return p


def run(t, script, *files, env=None):
    p = t.path("soc")
    lines = t.once(script.replace("@", p, 1), *(files or (p + "/README.md",)), size="1500x1300", env=env)
    return "\n".join(l.replace(t.dir, "@") for l in lines if not l.startswith("["))


def saved(t):
    return open(t.path("soc/.blit/triggers/wraps.trig")).read()


def has(t, what, got, *want):
    for w in want:
        t.check(what, w if re.search(w, got) else got, w)


def test_rows(t):
    project(t, sequence="")
    # None yet: a name, then its first state; a row typed wrong is asked for again.
    row = lambda text: "text:%s;key:Return;trigwait;settle;frame;" % text
    got = run(t, SHOW + "text:wraps;key:Return;settle;trigwait;frame;key:Return;frame;key:End;"
              + "text:wrap risin then stay;key:Return;settle;frame;toastdump;key:cmd+A;" + row("if wrap rising && $n == 2 then goto after")
              + "key:o;frame;key:cmd+A;" + row("if wrap rising then count $n") + "trigdump")
    has(t, "a row typed wrong: said", got, r"Not a row: ")
    has(t, "the rows", got, r"\| start  wrap rising && \$n == 2 +→ after \|", r"\| +wrap rising +count \$n, stay \|", r"\| after  otherwise +stay \|")
    has(t, "what is wrong with it said", got, "No row triggers")
    t.check("the file, the state it goes to made", saved(t), "state start\n  if wrap rising && $n == 2 then goto after\n  if wrap rising then count $n\nstate after\n")
    # Stepped, moved, undone and done again.
    was = saved(t)
    run(t, OPEN + "key:Right;trigwait;frame")
    t.check("Right: from a state to the trigger", "$n == 2 then trigger" in saved(t), True)
    run(t, OPEN + "key:Left;trigwait;frame")
    t.check("Left: back", saved(t), was)
    run(t, OPEN + "key:shift+J;trigwait;frame")
    t.check("J: the row down", saved(t).split("\n")[1], "  if wrap rising then count $n")
    run(t, OPEN + "key:Down;key:shift+K;trigwait;frame;key:d;trigwait;frame;key:u;trigwait;frame")
    t.check("K: and up; d deletes; u brings it back", saved(t), was)
    run(t, OPEN + "key:d;trigwait;frame;key:u;trigwait;frame;key:shift+U;trigwait;frame")
    t.check("U: done again", saved(t), "state start\n  if wrap rising then count $n\nstate after\n")
    t.write("soc/.blit/triggers/wraps.trig", was)
    run(t, OPEN + "key:Down;key:Down;key:Down;key:e;frame;key:cmd+A;text:last;key:Return;trigwait;frame;key:n;frame;text:spare;key:Return;trigwait;frame")
    t.check("e: renamed, where rows go to it too; n: one more", saved(t), "state start\n  if wrap rising && $n == 2 then goto last\n  if wrap rising then count $n\nstate last\nstate spare\n")
    # Changed by another program meanwhile: not written over.
    theirs = "# theirs\\nstate start\\n  if wrap == 1 then trigger\\n"
    got = run(t, OPEN + "lua:local f = io.open('%s/.blit/triggers/wraps.trig', 'w') f:write('%s') f:close();key:d;trigwait;settle;frame;%s" % (t.path("soc"), theirs, END))
    has(t, "changed on disk: read again", got, "had changed", r"start  wrap == 1 +trigger")
    t.check("and kept", saved(t), theirs.replace("\\n", "\n"))
    t.write("soc/.blit/triggers/wraps.trig", "state start\n  when wrap then trigger\n")
    has(t, "a file that cannot be read: said, and opened", run(t, OPEN + "toastdump;statusdump"), r"wraps\.trig, line 2", r"triggers/wraps\.trig")


def test_tried(t):
    p = project(t)
    on = lambda path: OPEN + "key:t;settle;frame;text:Another file;settle;key:Return;settle;frame;key:cmd+A;text:%s;key:Return;settle;" % path
    got = run(t, OPEN + END)
    has(t, "nothing to try it on: said; what LiteScope takes known", got, "Tried on +nothing yet", r"LiteScope +7 of 16 matches", "Vivado's ILA +not known until")
    ila = shutil.copy(os.path.join(t.here, "wave", "ila_one.csv"), p + "/ila_one.csv")
    got = run(t, on(ila) + END)
    has(t, "on an ILA's capture", got, "It fires at sample 612", r"wraps +from sample 0", r"Vivado's ILA +2 of 16 states, 1 of 4 counters, the same there", "LiteScope +7 of 16 matches, the same there")
    # A simulation's dump in the project is on the list.
    shutil.copy(os.path.join(t.here, "trigger", "litescope.vcd"), p + "/board.vcd")
    pick = OPEN + "key:t;settle;frame;text:board;settle;key:Return;settle;"
    got = run(t, pick + END)
    has(t, "on LiteScope's: where the board itself fired", got, r"board\.vcd · 700 samples", r"It fires at sample 600, 1\.2 us", "LiteScope +7 of 16 matches, the same there")
    # Enter on where it fires, and on a state's step: there in the waves.
    lines = got.split(" | ")
    at = lambda what: "key:Down;" * (next(i for i, l in enumerate(lines) if what in l) - next(i for i, l in enumerate(lines) if l.startswith("wraps  wrap")))
    for what, line, time in (("where it fires", "It fires", "1.2 us"), ("a state's start", "after       from", "1.072 us")):
        has(t, "Enter on " + what + ": the waves there", run(t, pick + "trigwait;frame;" + at(line) + "key:Return;settle;trigwait;settle;frame;wavedump"), r"board\.vcd: read, cursor " + time)
    # A simulation: the clock's rising edges, by c where there are several.
    shutil.copy(os.path.join(t.here, "busregs", "waves", "axil.vcd"), p + "/axil.vcd")
    t.write("soc/.blit/triggers/wraps.trig", "clock tb_axil.clk\nstate a\n  if awvalid == 1 && awaddr == 0x40000000 then goto b\nstate b\n  if bvalid rising then trigger\n")
    got = run(t, OPEN + "key:t;settle;frame;text:axil;settle;key:Return;settle;" + END)
    has(t, "on a simulation: its clock's edges", got, r"rising edges of tb_axil\.clk", "It fires at sample")
    got = run(t, OPEN + "key:t;settle;frame;text:axil;settle;key:Return;settle;key:c;frame;key:cmd+A;text:nothere;key:Return;" + END)
    has(t, "a clock that is not there: said", got, "Not tried: .*nothere")
    # One that only the ILA can take: why LiteScope cannot.
    t.write("soc/.blit/triggers/wraps.trig", "state a\n  if wrap rising then reset $t, goto b\nstate b\n  if phase == 0 && $t == 100 then trigger\n  if $t == 100 then goto a\n  else count $t\n")
    got = run(t, on(ila) + END)
    has(t, "one that LiteScope cannot take: why", got, "It fires at sample 136", "Vivado's ILA +2 of 16 states.*the same there", r"LiteScope +cannot take it\. \w+")
    # Written out for each.
    t.write("soc/.blit/triggers/wraps.trig", open(os.path.join(t.here, "trigger", "wraps.trig")).read())
    got = run(t, pick + "trigwait;frame;key:w;settle;key:Return;settle;frame;toastdump;statusdump")
    has(t, "w: written for Vivado, opened", got, r"Written for Vivado's ILA: wraps\.tsm")
    tsm = open(p + "/.blit/triggers/wraps.tsm").read()
    t.check("its state machine", all(w in tsm for w in ("state wraps:", "wrap == 1'bR", "$counter0 == 'u2", "goto after;", "trigger;")), True)
    run(t, pick + "trigwait;frame;key:w;settle;key:Down;key:Return;settle;frame")
    py = open(p + "/.blit/triggers/wraps_litescope.py").read()
    t.check("and for LiteScope", py.count('"wrap": "0b1"') == 3 and '"count": "0b01000000"' in py, True)


def test_armed_on_the_ila(t):
    if not shutil.which("tclsh"):
        return t.skip("tclsh is not installed here")
    p = project(t, analyser=False)
    t.write("soc/top.ltx", "{}\n")
    log = t.path("ila.log")
    for support in ("1", "0"):
        extra = "set ::prop(CONTROL.TRIGGER_MODE,hw_ila_1) BASIC_ONLY\nset ::prop(STATIC.IS_ADVANCED_TRIGGER_MODE_SUPPORTED,hw_ila_1) %s\n" % support
        t.write("bin/vivado", FAKE_VIVADO.replace("proc note ", extra + "proc note ", 1), 0o755)
        open(log, "w").close()
        env = {"PATH": t.path("bin") + ":" + os.environ["PATH"], "ILA_LOG": log, "ILA_CSV": os.path.join(t.here, "wave", "ila_one.csv")}
        arm = OPEN + "key:r;settle;frame;key:Return;settle;ilawait;settle;frame;"
        if support == "0":
            has(t, "an ILA with no state machine: said how to build one", run(t, arm + "iladump", env=env), "no trigger state machine: build it with C_ADV_TRIGGER")
            t.check("and not armed", "run_hw_ila" in open(log).read(), False)
            continue
        got = run(t, arm + "wavewait;wavedump", env=env)
        said = open(log).read()
        path = t.state(p, "ila", "wraps.tsm")
        order = [said.find(w) for w in ("CONTROL.TRIGGER_MODE ADVANCED_ONLY hw_ila_1", "CONTROL.TSM_FILE %s hw_ila_1" % path, "run_hw_ila hw_ila_1")]
        t.check("r: the state machine given, then armed", -1 not in order and order == sorted(order), True)
        t.check("for the ILA's own probes", "wrap == 1'bR" in open(path).read(), True)
        has(t, "the capture opened", got, r"capture-001\.csv: read")
        # The next one is what the sequence is tried on from then on, the tab open meanwhile.
        got = run(t, arm + "wavewait;key:cmd+shift+[;settle;key:cmd+shift+[;settle;frame;" + END, env=env)
        has(t, "what it is tried on now", got, r"Tried on +capture-002\.csv", "It fires at sample 612")
        # The ILA tab's own r: its basic trigger again.
        open(log, "w").close()
        t.write("bin/vivado", FAKE_VIVADO.replace("proc note ", extra.replace("BASIC", "ADVANCED") + "proc note ", 1), 0o755)
        run(t, "workdir:@;frame;command:Show the ILA;frame;ilawait;frame;key:r;ilawait;frame", env=env)
        t.check("the ILA tab's r: basic again", "CONTROL.TRIGGER_MODE BASIC_ONLY hw_ila_1" in open(log).read(), True)
        # And the capture is what the next sequence is tried on.
        has(t, "tried on the last capture to begin with", run(t, OPEN + END), r"Tried on +capture-00\d\.csv", "It fires at sample 612")
        wraps = saved(t)
        # An ILA that compares each probe one way (Vivado's own default): said, not sent to it.
        open(log, "w").close()
        t.write("soc/.blit/triggers/wraps.trig", "state a\n  if count == 0x10 then goto b\nstate b\n  if count == 0x20 then trigger\n")
        has(t, "more ways than it has comparators for: said", run(t, arm + "iladump", env=env), "wraps: count is compared 2 ways, and this ILA has one comparator for it")
        t.check("and not armed for that", "run_hw_ila" in open(log).read(), False)
        t.write("soc/.blit/triggers/wraps.trig", wraps)


def test_armed_on_litescope(t):
    p = project(t)
    log = t.path("lite.log")
    env = {"PYTHONPATH": t.path("py"), "LITE_LOG": log, "LITE_VCD": os.path.join(t.here, "trigger", "litescope.vcd"), "PYTHONDONTWRITEBYTECODE": "1"}
    arm = OPEN + "key:r;settle;frame;text:LiteScope;settle;key:Return;settle;"
    shutil.rmtree(t.path("py"), ignore_errors=True)
    has(t, "no litex: said", run(t, arm + END, env=env), "LiteScope: ModuleNotFoundError: No module named 'litex'")
    t.write("py/litex/__init__.py", LITEX)
    t.write("py/litescope/__init__.py", LITESCOPE)
    open(log, "w").close()
    t.write("soc/.blit/registers.json", '{"bridge": {"kind": "litex", "host": "bench", "port": 4321}}')
    got = run(t, arm + "trigwait;settle;wavewait;frame;wavedump;key:cmd+shift+[;settle;frame;" + END, env=env)
    said = open(log).read().split("\n")
    t.check("r: the project's litex_server", said[:4], ["bus bench 4321 csr.csv", "open", "analyzer analyzer", "group 0"])
    t.check("its matches, in order, then armed", (said[4:11], said[11:14]), (["trigger wrap=0b0", "trigger wrap=0b1"] * 3 + ["trigger count=0b01000000"], ["run 128", "upload", "close"]))
    t.check("the capture kept", os.path.exists(t.state(p, "litescope", "capture-001.vcd")), True)
    has(t, "opened, and what it is tried on now", got, r"capture-001\.vcd: read", r"Captured: capture-001\.vcd", "It fires at sample 600")
    os.remove(p + "/build/analyzer.csv")
    has(t, "no analyzer.csv: said", run(t, arm + END, env=env), r"No analyzer\.csv in the project")
