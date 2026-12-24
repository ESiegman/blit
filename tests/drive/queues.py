"""Models of queues in the window (src/app/appqueues.cpp): a new one made and
drawn, its numbers following its text as it is edited, mistakes said, and a
measured run set beside it: the handshakes of waves in a tab and the spans of
a trace, each made here. (The numbers themselves: tests/queuemodel_test.cpp.)
"""

import json
import os

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
SIZE = "1800x1000"
OPEN = "frame;command:Open the queue model;frame;diagramwait;frame"
RIGHT = "command:Go to the split on the right;frame"
BESIDE = "command:Set a measured run beside the queue model\u2026;frame;diagramwait;frame"
DUMP = "frame;diagramwait;frame;" + RIGHT + ";diagramtab"

FIFO = """queues "Fifo"
clock 100MHz
source in rate max
stage work time 2 cycles fixed buffer 3
in -> work
"""
SERVER = """source in rate 330/s
stage work time 3ms servers 2
in -> work
"""


def once(t, script, file=None):
    t.init(INIT)
    return [l for l in t.once(script, *([file] if file else []), size=SIZE) if not l.startswith("[")]


def has(t, what, got, part):
    t.check(what, part if part in got else got, part)


def lacks(t, what, got, part):
    t.check(what, got if part in got else "", "")


def fifo(cycles=2000):
    """A dump: a stage that takes one every other cycle, four in it at most, always one more at its door."""
    s = ["$timescale 1ns $end", "$scope module tb $end", "$var wire 1 c clk $end", "$scope module u_work $end"]
    s += ["$var wire 1 %s %s $end" % v for v in (("a", "s_valid"), ("b", "s_ready"), ("d", "m_valid"), ("e", "m_ready"))]
    s += ["$upscope $end", "$upscope $end", "$enddefinitions $end", "#0", "0c", "0a", "1b", "0d", "0e"]
    inside = 0
    for k in range(cycles):
        come, ready, out, takes = k >= 10, inside < 4, inside > 0, k % 2 == 0
        s += ["#%d" % (k * 10 + 1), "%da" % come, "%db" % ready, "%dd" % out, "%de" % takes, "#%d" % (k * 10 + 5), "1c", "#%d" % (k * 10 + 9), "0c"]
        inside += (come and ready) - (out and takes)
    return "\n".join(s) + "\n"


def spans(ms=6):
    """Two workers in turn, each `ms` long: a trace in Chrome's JSON."""
    ev = [{"ph": "X", "pid": 1, "tid": 1 + k % 2, "ts": k * 3000, "dur": ms * 1000, "name": "Work #%d" % k} for k in range(200)]
    return json.dumps({"traceEvents": ev})


def test_new_and_edited(t):
    """A new model from nothing: its example drawn; its numbers follow its text; mistakes said by line."""
    os.makedirs(t.path("w"), exist_ok=True)
    f = t.path("w/line.queues")
    out = once(t, "workdir:%s;frame;command:Open the queue model;frame;key:cmd+a;text:line;key:Return;frame;diagramwait;frame;%s;key:cmd+s;frame" % (t.path("w"), DUMP))
    t.check("its tab", [l for l in out if l.startswith(("tab ", "follows"))], ["tab Queues: line.queues", "follows its file"])
    has(t, "its numbers", " ".join(out), "900/s gets through")
    with open(f) as saved:
        t.check("saved: what it began with", saved.readline(), 'queues "line"\n')
    once(t, "workdir:%s;frame;command:Open the queue model;frame;key:cmd+a;text:other;key:Return;frame;diagramwait;frame" % t.path("w"))
    t.check("not there unless it is saved", os.path.exists(t.path("w/other.queues")), False)
    f = t.write("w/two.queues", "source in rate 50/s\nstage work time 10ms\nin -> work\n")
    out = once(t, OPEN + ";" + DUMP, f)
    has(t, "half busy", " ".join(out), "50/s gets through, in 20 ms on average")
    has(t, "by the formula", " ".join(out), "50% busy")
    out = once(t, OPEN + ";key:Home;key:shift+End;text:source in rate 200/s;" + DUMP, f)
    has(t, "edited: more than it can do", " ".join(out), "grows without end")
    out = once(t, OPEN + ";key:Home;key:shift+End;text:sauce in;" + DUMP, f)
    has(t, "a mistake, at its line", " ".join(out), "line 1")
    has(t, "the menu: as it was opened", " ".join(once(t, "frame;mdpreview;" + DUMP, f)), "gets through")


def test_beside_waves(t):
    """The handshakes of a dump in a tab, found by the stage's scope; the same again without it."""
    f, w = t.write("fifo.queues", FIFO), t.write("fifo.vcd", fifo())
    opened = "open:%s;wavewait;frame;open:%s;%s" % (w, f, OPEN)
    out = " ".join(once(t, opened + ";" + RIGHT + ";key:m;" + DUMP, f))
    has(t, "beside the run", out, "Beside fifo.vcd, ")
    has(t, "the stage found", out, "run: goes on 0.5/cycle")
    has(t, "what is furthest apart: a place is filled again a cycle after it is free", out, "time in it: 69.8 ns in the run, 80 ns in the model")
    out = " ".join(once(t, opened + ";" + RIGHT + ";key:m;frame;diagramwait;key:m;frame;key:Down;key:Return;" + DUMP, f))
    lacks(t, "taken away again", out, "Beside fifo.vcd")
    has(t, "the model is there still", out, "0.5/cycle gets through")
    out = " ".join(once(t, OPEN + ";" + BESIDE + ";toastdump", f))
    has(t, "none open: said what to open", out, "Open the measured run first")


def test_beside_a_trace(t):
    """A trace's spans of the stage's name; the run chosen from those open; what is furthest apart said."""
    f, j, w = t.write("server.queues", SERVER), t.write("run.json", spans()), t.write("fifo.vcd", fifo(100))
    traced = "frame;command:Open a trace\u2026;key:ctrl+U;text:%s;key:Return;tracewait;frame" % j
    out = " ".join(once(t, "%s;open:%s;%s;%s;%s" % (traced, f, OPEN, BESIDE, DUMP), f))
    has(t, "beside the trace", out, "Beside run.json, ")
    has(t, "how much gets through", out, "run: goes on 332/s")
    has(t, "the time one takes is what is off", out, "6 ms in the run, 3 ms in the model")
    out = " ".join(once(t, "open:%s;wavewait;frame;%s;open:%s;%s;%s;key:Down;key:Return;%s" % (w, traced, f, OPEN, BESIDE, DUMP), f))
    has(t, "chosen from two", out, "Beside run.json, ")


def test_in_markdown(t):
    """A queues block drawn in the preview."""
    f = t.write("a.md", "# Queues\n\n```queues\nsource in rate 50/s\nstage work time 10ms\nin -> work\n```\n")
    out = " ".join(once(t, "frame;mdpreview;frame;mdwait;settle;mddump", f))
    has(t, "drawn, its answer said", out, "50/s gets through, in 20 ms on average")
