"""Veryl, SpinalHDL and Amaranth (hdlgen.cpp, apphdlgen.cpp, hdlbuild.cpp): a
counter in each, from an edit to its waves and back through the one adapter
that knows which line of the source each part of the generated Verilog came
from. The sources, their Verilog and their dumps are the tools' own
(tests/hdlgen); tests/fake-hdlgen.py stands in for the tools.
"""

import os
import re
import shutil
import sys

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"


class Lang:
    """A language's counter: its sources, the edit, and what is asked of it."""

    def __init__(self, name, sources, counter, top, build, sim, dump, tool):
        self.name, self.sources, self.counter, self.top = name, sources, counter, top
        self.build, self.sim, self.dump, self.tool = build, sim, dump, tool


VERYL = Lang("veryl", ["Veryl.toml", "src/counter.veryl", "src/top.veryl", "src/tb.veryl", "src/tb2.veryl"], "src/counter.veryl", "src/top.veryl",
             "Build", "Test test_native, with waves", "src/test_native.vcd", "veryl")
SPINAL = Lang("spinal", ["build.sbt", "hw/spinal/counter/Counter.scala", "hw/spinal/counter/TopSim.scala"], "hw/spinal/counter/Counter.scala", "hw/spinal/counter/Counter.scala",
              "Write the Verilog: TopVerilog", "Simulate TopSim", "simWorkspace/Top/test/wave.vcd", "sbt")
AMARANTH = Lang("amaranth", ["counter.py", "sim_counter.py"], "counter.py", "counter.py",
                "Write the Verilog: counter.py", "Simulate sim_counter.py", "counter.vcd", "python")
LANGS = (VERYL, SPINAL, AMARANTH)


def project(t, lang, made=False):
    """Its sources, and its tool's stand-in first on the PATH; with `made`, the Verilog and the dump the tool wrote too."""
    p = t.path(lang.name)
    shutil.rmtree(p, ignore_errors=True)
    for f in lang.sources:
        os.makedirs(os.path.dirname(os.path.join(p, f)), exist_ok=True)
        shutil.copy(os.path.join(t.here, "hdlgen", lang.name, f), os.path.join(p, f))
    script = '#!/bin/sh\nexec "%s" "%s" %s "$@"\n' % (sys.executable, os.path.join(t.here, "fake-hdlgen.py"), lang.tool)
    if lang.tool == "python":
        t.write(lang.name + "/.venv/bin/python", script, 0o755)
    else:
        t.write("bin/" + lang.tool, script, 0o755)
    t.env["HOME"] = t.path("home")
    os.makedirs(t.path("home"), exist_ok=True)
    t.env["PATH"] = t.path("bin") + ":" + os.environ["PATH"]
    t.init(INIT)
    if made:
        run(t, lang, "buildrun:%s;buildwait;buildrun:%s;buildwait;simwait" % (lang.build, lang.sim), lang.top)
    return p


def run(t, lang, script, file):
    p = t.path(lang.name)
    return [l.replace(p, "@").replace(t.dir, "~") for l in t.once("workdir:%s;frame;%s" % (p, script), os.path.join(p, file), size="1500x900", cwd=p) if not l.startswith("[")]


SIMMED = "buildwait;simwait;wavewait"


def place(lines, k=-1):
    """Where the front file's cursor is, from its status lines' K-th: "FILE LINE:COLUMN"."""
    got = [re.match(r"(\S+) .*Ln (\d+), Col (\d+)", l) for l in lines]
    got = ["%s %s:%s" % m.groups() for m in got if m]
    return got[k] if got else "nowhere"


def rows(lines, starts=("E ", "W ", "none")):
    return [l for l in lines if l.startswith(starts)]


def picks(lines, k=-1):
    """The rows of the K-th list shown, a line of its own each."""
    got = [l for l in lines if l.startswith("pick")]
    return got[k] if got else "no list"


def wave(lang, p, down=0):
    """Its dump opened beside the source in front, and the DOWN-th row under the first chosen."""
    return "key:cmd+\\;open:%s/%s;frame;wavewait;%sframe;" % (p, lang.dump, "key:j;" * down)


def test_edit_to_wave_and_back(t):
    # The whole way round, in one blit: a mistake typed in the counter, the
    # build, its error at that line (F8 goes there); undone, built and
    # simulated, its waves opened; a signal in them gone to: its declaration
    # in the source, not in the generated Verilog; and from there, back.
    wrong = {"veryl": "E @/src/counter.veryl:16:22 [undefined_identifier] \"totl\" is undefined",
             "spinal": "E @/hw/spinal/counter/Counter.scala:14:22 not found: value totl",
             "amaranth": "E @/counter.py:18 NameError: name 'totl' is not defined"}
    # (the counter's own register in each dump, how far down its row is, and where it is declared)
    value = {"veryl": ("test_native.dut.u_counter.value", 11, "src/counter.veryl 10:9"),
             "spinal": ("TOP.Top.uCounter.io_en", 5, "hw/spinal/counter/Counter.scala 8:9"),
             "amaranth": ("bench.top.u_counter.value", 8, "counter.py 16:9")}
    for lang in LANGS:
        project(t, lang)
        old, new = ("value += 1", "value += totl") if lang is VERYL else ("value + 1", "value + totl")
        name, down, declared = value[lang.name]
        got = run(t, lang, "key:cmd+f;text:%s;key:Return;key:Escape;text:%s;key:cmd+s;frame;buildrun:%s;buildwait;buildproblemsdump;command:Go to the next problem;frame;statusdump;"
                  "key:cmd+z;frame;key:cmd+s;frame;buildrun:%s;buildwait;buildproblemsdump;buildrun:%s;%s;buildproblemsdump;%swavedump;key:g;key:d;frame;statusdump;"
                  "command:Add the signal at the cursor to the waves;frame;wavewait;tabsdump"
                  % (old, new, lang.build, lang.build, lang.sim, SIMMED, "key:j;" * down), lang.counter)
        found = rows(got)
        t.check(lang.name + ": the mistake, at its line of the source", found[:1], [wrong[lang.name]])
        t.check(lang.name + ": gone to", place(got, 0), wrong[lang.name][4:].split(" ")[0].replace(":", " ", 1) + (":1" if lang is AMARANTH else ""))
        t.check(lang.name + ": undone, built", found[1:2], ["none"])
        # (Veryl's own test fails, as it does with the real one: at its $assert)
        t.check(lang.name + ": simulated", found[2:], ["E @/src/tb2.veryl:12:29 [test] test_native: led is wrong again"] if lang is VERYL else ["none"])
        t.check(lang.name + ": its waves", [l for l in got if l.startswith(">") and name in l][:1] != [], True)
        t.check(lang.name + ": from the waves to its declaration", place(got), declared)


def test_signals_and_values(t):
    # From other rows of the waves to the source, the values beside the
    # source's lines, a signal added from it by the name it has there.
    where = {"veryl": {3: "src/tb2.veryl 5:9", 6: "src/top.veryl 4:5", 12: "src/counter.veryl 6:5"},
             "spinal": {1: "hw/spinal/counter/Counter.scala 21:9", 5: "hw/spinal/counter/Counter.scala 8:9"},
             "amaranth": {3: "counter.py 10:14", 6: "counter.py 24:5"}}
    values = {"veryl": "2: clk = 1 | 3: rst = 0 | 4: led = 0 | 6: total = 0 | 11: clk = 1 | 12: rst = 0 | 14: total = 0 | 17: led = 0, total = 0",
              "spinal": "8: en = 1 | 9: count = 2 | 12: value = 2 | 13: io.en = 1 | 14: value = 2 | 16: io.count = 2, value = 2 | 21: led = 2 | 26: total = 2, uCounter.io.count = 2 | 27: io.led = 2, total = 2",
              "amaranth": "10: en = 1 | 11: count = 1 | 16: value = 1 | 17: en = 1 | 18: value = 1 | 19: count = 1, value = 1 | 24: led = 1"}
    added = {"veryl": ">  test_native.dut.u_counter.value = 0 hex", "spinal": ">  TOP.Top.uCounter.value[3:0] = 0 hex", "amaranth": ">  bench.top.u_counter.value = 0 hex"}
    for lang in LANGS:
        p = project(t, lang, made=True)
        for down, at in where[lang.name].items():
            t.check("%s: row %d of the waves, in the source" % (lang.name, down), place(run(t, lang, wave(lang, p, down) + "key:g;key:d;frame;statusdump", lang.top)), at)
        got = run(t, lang, wave(lang, p) + "key:cmd+alt+Left;key:cmd+f;text:value;key:Return;key:Escape;command:Add the signal at the cursor to the waves;frame;wavedump", lang.counter)
        t.check(lang.name + ": the counter's register added from the source", [l for l in got if l.startswith(">")], [added[lang.name]])
        got = run(t, lang, wave(lang, p, 1) + "key:n;key:n;key:cmd+alt+Left;frame;wavewait;frame;hdlvalues", lang.top)
        t.check(lang.name + ": the values at the wave cursor after the source's lines", got[-1], values[lang.name])


def test_drivers_and_loads(t):
    # What drives and reads the counter's register, through the design as
    # yosys elaborates the generated Verilog: each a line of the source.
    want = {"veryl": ["pick [] 6 : >drives  14: value = 0; drives  16: value += 1; ", "wired   counter_Top.led  top.veryl:4: led: output logic<4>,", "wired   counter_Top.total  top.veryl:6: var total: logic<4>;",
                      "wired   counter_Top.u_counter.count  counter.veryl:8: count: output logic<WIDTH>,", "reads   20: assign count = value;"],
            "spinal": ["pick [] 6 : >drives  14: value := value + 1 ", "wired   Top.io_led  Counter.scala:21: val led = out UInt (4 bits)", "wired   Top.total  Counter.scala:26: val total = CombInit(uCounter.io.count)",
                       "wired   Top.uCounter.io_count  Counter.scala:9: val count = out UInt (width bits)", "reads   16: io.count := value"],
            "amaranth": ["pick [] 7 : >drives  18: m.d.sync += value.eq(value + 1) ", "wired   top.led  counter.py:24: led: Out(4)", "wired   top.total  counter.py:29: total = Signal(4)",
                         "wired   top.u_counter.count  counter.py:11: \"count\": Out(width),", "reads   19: m.d.comb += self.count.eq(value)"]}
    first = {"veryl": "src/counter.veryl 14:13", "spinal": "hw/spinal/counter/Counter.scala 14:5", "amaranth": "counter.py 18:25"}
    if not shutil.which("yosys"):
        t.skip("yosys is not installed here")
    for lang in LANGS:
        p = project(t, lang, made=True)
        got = run(t, lang, wave(lang, p) + "key:cmd+alt+Left;key:cmd+f;text:value;key:Return;key:Escape;command:Show the drivers and loads of the signal at the cursor;settle;frame;finddump;key:Return;frame;statusdump", lang.counter)
        t.check(lang.name + ": in the source's own lines", [w for w in want[lang.name] if w not in picks(got)], [])
        t.check(lang.name + ": Enter: to the first", place(got), first[lang.name])


def test_design(t):
    # The hierarchy before and after the first build, the schematic and the block diagram: from each to the source.
    tree = {"veryl": ("\u25be test_native   \u25b8 dut : Top", "\u25be test_native   \u25b8 dut : counter_Top"),
            "spinal": ("\u25be Top     uCounter : Counter",) * 2,
            "amaranth": ("\u25be top     u_counter : Counter", "\u25be top     u_counter : top.u_counter")}
    instance = {"veryl": "src/tb2.veryl 6:10", "spinal": "hw/spinal/counter/Counter.scala 24:7", "amaranth": "counter.py 28:22"}
    drawn = {"veryl": "src/top.veryl 8:10", "spinal": "hw/spinal/counter/Counter.scala 21:9", "amaranth": "counter.py 28:22"}
    box = {"veryl": "(top.veryl:8)", "spinal": "(Counter.scala:24)", "amaranth": "(counter.py:28)"}
    for lang in LANGS:
        for made in (False, True):
            project(t, lang, made)
            got = run(t, lang, "command:Show the design hierarchy;settle;frame;finddump;key:Down;key:Return;frame;statusdump", lang.top)
            what = lang.name + (": built: " if made else ": not built yet: ")
            t.check(what + "its tree", picks(got), "pick [] 2 : >" + tree[lang.name][made])
            t.check(what + "an instance gone to", place(got), instance[lang.name])
        if not shutil.which("yosys"):
            continue
        got = run(t, lang, "command:Show the schematic;schematicwait;frame;schematicwait;key:l;key:l;schematicwait;key:g;key:d;settle;frame;statusdump", lang.top)
        t.check(lang.name + ": g d in its schematic", place(got), drawn[lang.name])
        got = run(t, lang, "command:Show the block diagram (instances and the bundles between them);frame;diagramwait;diagramtab", lang.top)
        t.check(lang.name + ": the box of its counter in the block diagram, by its place", [l for l in got if "B1: " in l and l.endswith(box[lang.name])] != [], True)


def test_the_verilog_and_back(t):
    # "Show the Verilog made from this line, or its source", both ways, and before there is any.
    V = "command:Show the Verilog made from this line, or its source;frame;statusdump;"
    make = {"veryl": "veryl build", "spinal": "SpinalVerilog", "amaranth": "amaranth.back.verilog.convert()"}
    there = {"veryl": ("target/counter.sv 20:5", "src/counter.veryl 20:5"), "spinal": ("hw/gen/Top.v 35:1", "hw/spinal/counter/Counter.scala 16:3"), "amaranth": ("top.v 65:10", "counter.py 19:26")}
    find = {"veryl": "assign count", "spinal": "io.count := ", "amaranth": "self.count.eq"}
    for lang in LANGS:
        project(t, lang)
        got = run(t, lang, V, lang.counter)
        t.check(lang.name + ": none yet: how it is made", [l for l in got if l.startswith("blit:")], ["blit: No Verilog has been made yet: build the design (%s)" % make[lang.name]])
        project(t, lang, made=True)
        got = run(t, lang, "key:cmd+f;text:%s;key:Return;key:Escape;" % find[lang.name] + V + V, lang.counter)
        t.check(lang.name + ": the counter's output assigned, there and back", (place(got, 0), place(got, 1)), there[lang.name])


def test_problems_in_the_verilog(t):
    # What another tool says of the generated Verilog: at the source's line, the Verilog's a note.
    want = {"veryl": "W @/src/counter.veryl:16:13 [WIDTHEXPAND] Operator ADD expects 32 bits < @/target/counter.sv:16:13 in the Verilog Veryl made",
            "spinal": "W @/hw/spinal/counter/Counter.scala:14:5 [WIDTHEXPAND] Operator ADD expects 32 bits < @/hw/gen/Top.v:41:9 in the Verilog SpinalHDL made",
            "amaranth": "W @/counter.py:18:25 [WIDTHEXPAND] Operator ADD expects 32 bits < @/top.v:56:5 in the Verilog Amaranth made"}
    said = {"veryl": "target/counter.sv:16:13", "spinal": "hw/gen/Top.v:41:9", "amaranth": "top.v:56:5"}
    for lang in LANGS:
        project(t, lang, made=True)
        t.write(lang.name + "/.blit/tasks.json", '{ "tasks": [ { "label": "Lint", "command": "echo \'%%Warning-WIDTHEXPAND: %s: Operator ADD expects 32 bits\'" } ] }' % said[lang.name])
        got = run(t, lang, "buildrun:Lint;buildwait;buildproblemsdump", lang.counter)
        t.check(lang.name + ": at the line it was made from", got, [want[lang.name]])


def test_another_machine(t):
    # A design on another machine (tests/fake-ssh.sh): its sources and its Verilog read there.
    want = {"veryl": ("src/tb2.veryl 6:10", "src/top.veryl 4:5"), "spinal": ("hw/spinal/counter/Counter.scala 24:7", "hw/spinal/counter/Counter.scala 8:9"), "amaranth": ("counter.py 28:22", "counter.py 24:5")}
    for lang in LANGS:
        project(t, lang, made=True)
        env = {"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.path("home")}
        p = "ssh://box" + t.path(lang.name)
        got = [l.replace(t.dir, "~") for l in t.once("workdir:%s;remotewait;frame;command:Show the design hierarchy;settle;frame;finddump;key:Down;key:Return;settle;frame;statusdump;"
                      "key:cmd+\\;open:%s/%s;frame;wavewait;remotewait;wavewait;%skey:g;key:d;settle;frame;statusdump" % (p, p, lang.dump, "key:j;" * 6), p + "/" + lang.top, size="1500x900", env=env) if not l.startswith("[")]
        got = [re.sub(r"^(\u21c4 )?box ", "", l) for l in got]
        t.check(lang.name + ": an instance of its tree, and a signal of its waves, in the sources there", (place(got, 0), place(got, 1)), want[lang.name])


def test_a_component_written(t):
    # The Build tab's task that writes a component as Verilog, for a file with no main() that does.
    p = project(t, AMARANTH)
    got = run(t, AMARANTH, "buildrun:Write Top as Verilog;buildwait;buildproblemsdump;key:cmd+f;text:self.count.eq;key:Return;key:Escape;command:Show the Verilog made from this line, or its source;frame;statusdump", "counter.py")
    t.check("its Verilog in build/, and found there", (os.path.exists(p + "/build/Top.v"), place(got)), (True, "build/Top.v 65:10"))
