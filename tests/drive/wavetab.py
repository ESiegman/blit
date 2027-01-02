"""The wave tab (src/editor/wavetabs.cpp, appwave.cpp, waveview.cpp, wavetile.cpp): a .vcd opened
shows its waves, not its text. On the real dumps in tests/wave (Icarus,
Verilator, pyvcd; tests/wave/*.txt say what made each): the rows a dump
starts with, values at the cursor in each radix (names given to values,
fixed point, float), the keys (pan, zoom, fit, rows, next change,
markers with deltas, a stretch chosen and zoomed to, a bus opened into its
bits, groups, removing and undoing), the picker that adds a signal, the
commands in Command search, the view kept (in blit's state folder) and brought back
(rows whose signals the dump has not got left out), the tiles painted and
their pixels where colour matters (x, z, a busy band, a high line), a dump
over timeline.max_mb, one that cannot be read, dumps on another
machine (tests/fake-ssh.sh stands in for ssh): one fetched whole, one too
large to be yet, an ILA capture's CSV told from another .csv there; and
ILA captures (Vivado's, of a Basys 3), as VCD and as CSV: their samples,
radixes (ASCII and values given names too), triggers and windows; and
times in a terminal (as Icarus and Verilator print them) Cmd+clicked into
the cursor.

As they change: a dump written again (a rerun) read
again with the view kept, here and there; one still being written
followed as it grows, live only while its tab is on show and the file
changes, drawn at most 30 times a second, nothing drawn while idle; an
FST still being written said, and read once closed.
"""

import glob
import gzip
import os
import re
import shutil
import subprocess

import drive

PLAIN = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"


def J(lines):
    return " ;; ".join(lines)


def setup(t):
    """The dumps, the captures and the logs of tests/wave in work/: its path."""
    w = t.path("work")
    os.makedirs(w, exist_ok=True)
    for pat in ("*.vcd", "*.csv", "*.log"):
        for f in glob.glob(os.path.join(t.here, "wave", pat)):
            shutil.copy(f, w)
    t.keep_views()
    return w


def fresh(t):
    """No view kept of any dump."""
    shutil.rmtree(t.path("work", ".blit"), ignore_errors=True)
    shutil.rmtree(t.state(t.path("work"), "waves"), ignore_errors=True)
    t.forget_views()


def run(t, size, script, file, keep=False, env=None):
    """What the run printed, a line each (the test's folder written ~). Each
    run starts with no view kept of any dump, unless keep."""
    if not keep:
        fresh(t)
    out = t.once(script, file, size=size, env=env)
    return [l.replace(t.dir, "~") for l in out if not l.startswith("[")]


def two_splits_as_it_comes(t, there):
    """The capture's tab there, still coming, split in two and opened in the
    new split too, then waited for. (Split once its tab is there: before, a
    slow machine split an empty window, and the open went to the one tab.)"""
    fresh(t)
    # (The host slow, so that the capture is still coming when the split is
    # made: one that came already is a wave tab, which a second split does
    # not share, and the open goes to its tab. A test machine slowed down
    # by other work let it come first.)
    b = t.blit(there + "ila_windows.csv", size="1600x900", env={"BLIT_FAKE_SLOW": "1"})
    drive.wait_for(lambda: any(tab.get("label") == "ila_windows.csv" for p in b.state()["panes"] for tab in p["tabs"]), 30)
    out = b("key:cmd+\\;open:%sila_windows.csv;dump;remotewait;frame;wavewait;dump" % there)
    return [l.replace(t.dir, "~") for l in out if not l.startswith("[")]


def head1(lines):
    """The first line of a wavedump (what it shows, the cursor and the stretch on show)."""
    return lines[0] if lines else ""


def row(lines, pat):
    """The row of a wavedump whose name begins so (a regex), as it is printed (> where it is the row chosen)."""
    for l in lines:
        if re.match(r"^>? *" + pat, l):
            return l
    return ""


def names(lines, n, m):
    """Lines N to M of a wavedump, its rows without their values."""
    return J(re.sub(r" = .*", "", l) for l in lines[n - 1 : m])


J7 = "key:j;key:j;key:j;key:j;key:j;key:j;key:j"
STAR = "key:shift+8;wavedump"
HASH = "key:shift+3;wavedump"
MARKS = "frame;wavewait;key:j;key:j;key:j;key:j;key:n;key:n;key:m;key:a;key:n;key:n;key:n;key:m;key:b;key:n"


def colour(name):
    return "key:c;text:%s;findwait;key:Return" % name


def test_opened(t):
    # Opened, it is waves: the rows a dump starts with (a group for each scope,
    # aliases left out: u_cnt's clk, en, rst and wrap are tb's), each value at
    # the cursor (the start: x and z as Icarus dumped them), the radix of each
    # bus (an integer signed).
    W = setup(t)
    got = J(run(t, "1600x900", "frame;wavewait;wavedump", W + "/icarus.vcd"))
    t.check(
        "icarus.vcd opened: its waves",
        got,
        "icarus.vcd: read, cursor 0 ps, view 0 ps to 2.772 us ;; >tb (open) ;;    tb.done =  ;;    tb.wrap = x ;;    tb.drv[3:0] = z hex ;;    tb.count[7:0] = xx hex ;;    tb.clk = 0 ;;    tb.en = 0 ;;    tb.nib[3:0] = x hex ;;    tb.rst = 1 ;;    tb.wide[95:0] = xxxxxxxxxxxxxxxxxxxxxxxx hex ;;    tb.steps[31:0] = 0 signed ;;    tb.temp = 0 ;;  tb.u_cnt (open) ;;    tb.u_cnt.W = 00000008 hex ;;    tb.u_cnt.count[7:0] = xx hex",
    )
    # A dump of one scope: its signals, with no group.
    got = J(run(t, "1600x900", "frame;wavewait;wavedump", W + "/yosys.vcd"))
    t.check("yosys.vcd: one scope, no group", got, "yosys.vcd: read, cursor 0 ns, view 0 ns to 242 ns ;; >counter.wrap = x ;;  counter.rst = 1 ;;  counter.en = x ;;  counter.count[7:0] = xx hex ;;  counter.clk = x")
    # Strings and an event (pyvcd: task and fork scopes, GTKWave's strings).
    got = J(run(t, "1600x900", "frame;wavewait;wavedump", W + "/pyvcd.vcd"))
    t.check(
        "pyvcd.vcd: strings, an event, a real",
        got,
        "pyvcd.vcd: read, cursor 0 ns, view 0 ns to 1.03 us ;; >top (open) ;;    top.clk = 0 ;;  top.uart (open) ;;    top.uart.tx = 1 ;;    top.uart.state = IDLE ;;    top.uart.volts = 3.3 ;;    top.uart.sent =  ;;  top.uart.fifo (open) ;;    top.uart.fifo.data = zzzz hex ;;    top.uart.fifo.level = 0 signed",
    )


def test_a_gzipped_dump(t):
    # Unpacked and read as it is: gzip's members one after another are one
    # file (as logs added to are, and pigz or bgzip write); one cut short, as
    # far as it goes.
    W = setup(t)
    with open(W + "/yosys.vcd", "rb") as f:
        dump = f.read()
    half = len(dump) // 2
    want = run(t, "1600x900", "frame;wavewait;key:End;wavedump", W + "/yosys.vcd")
    got = {}
    for name, packed in (("one", gzip.compress(dump)), ("two", gzip.compress(dump[:half]) + gzip.compress(dump[half:])), ("cut", gzip.compress(dump)[:-6])):
        t.write("work/%s.vcd.gz" % name, packed)
        got[name] = [l.replace(name + ".vcd.gz", "yosys.vcd") for l in run(t, "1600x900", "frame;wavewait;key:End;wavedump", W + "/%s.vcd.gz" % name)]
    t.check("gzipped", got["one"], want)
    t.check("in two members", got["two"], want)
    t.check("cut short after its last byte", got["cut"], want)


CLOCKED = """$timescale 1ns $end
$scope module top $end
$var wire 1 ! clk $end
$var wire 4 " cnt [3:0] $end
$var wire 1 # go $end
$upscope $end
$enddefinitions $end
#0
0!
bxxxx "
0#
#5
1!
b0 "
#10
0!
#15
1!
b1 "
1#
#20
0!
#25
1!
b10 "
#30
0!
#35
1!
b11 "
0#
#40
0!
#45
1!
b100 "
#50
0!
"""


def test_copy_as_wavedrom(t):
    # "Copy as WaveDrom": the rows on show over the view as WaveJSON, a cell
    # a period of the clock among them (its first two rises), each value as
    # it is in the middle of its cell; a bus's values as data.
    W = setup(t)
    t.write("work/clocked.vcd", CLOCKED)
    got = run(t, "1600x900", "frame;wavewait;wavedromdump;command:Copy as WaveDrom;frame;toastdump", W + "/clocked.vcd")
    for what, part in (
        ("the clock", '{"name": "clk", "wave": "p..."}'),
        ("a bus: its values in boxes, their text", '{"name": "cnt", "wave": "====", "data": ["0", "1", "2", "3"]}'),
        ("a bit: its levels, held with dots", '{"name": "go", "wave": "01.0"}'),
    ):
        t.check("WaveDrom: " + what, any(part in l for l in got), True)
    t.check("WaveDrom: copied, and said", any("Copied 3 signals as WaveDrom" in l for l in got), True)


def test_saving_what_is_on_show(t):
    # "Save the waves as CSV or a picture": the rows on show over the view,
    # or over the stretch chosen, a line a change; and drawn, as an SVG or a PNG.
    W = setup(t)
    t.write("work/clocked.vcd", CLOCKED)
    ask = "command:Save the waves as CSV or a picture\u2026;key:ctrl+U;text:%s;key:Return;settle;frame;toastdump"
    got = run(t, "1600x900", "frame;wavewait;" + ask % (W + "/out.csv"), W + "/clocked.vcd")
    with open(W + "/out.csv") as f:
        lines = f.read().split("\n")
    t.check("CSV: a column a row, how it is written", lines[0], "time (ns),top.clk,top.cnt[3:0] (hex),top.go")
    t.check("CSV: a line a change", lines[1:5], ["0,0,x,0", "5,1,0,0", "10,0,0,0", "15,1,1,1"])
    t.check("CSV: said", any("Saved out.csv: 3 signals, %d lines" % (len(lines) - 2) in l for l in got), True)
    run(t, "1600x900", "frame;wavewait;key:n;key:v;key:n;key:n;" + ask % (W + "/part.csv"), W + "/clocked.vcd")
    with open(W + "/part.csv") as f:
        part = [l.split(",")[0] for l in f.read().split("\n")[1:-1]]
    t.check("CSV: a stretch chosen, and no more", (len(part) < len(lines) - 2, len(part) > 1), (True, True))
    run(t, "1600x900", "frame;wavewait;" + ask % (W + "/out.svg"), W + "/clocked.vcd")
    with open(W + "/out.svg") as f:
        svg = f.read()
    t.check("SVG: drawn", (svg.startswith("<svg"), svg.rstrip().endswith("</svg>"), svg.count("<path") > 20), (True, True, True))
    run(t, "1600x900", "frame;wavewait;" + ask % (W + "/out.png"), W + "/clocked.vcd")
    with open(W + "/out.png", "rb") as f:
        t.check("PNG: drawn", f.read(8), b"\x89PNG\r\n\x1a\n")
    # The dump itself is never written over.
    got = run(t, "1600x900", "frame;wavewait;" + ask % (W + "/ila_one.csv") + ";finddump", W + "/ila_one.csv")
    t.check("a capture's own CSV: refused", any("That is the dump itself" in l for l in got), True)


def test_copy_as_a_table(t):
    # "Copy the waves as a table": tabs between, a line for each rise of the
    # clock among the rows; with no clock, a line for each change.
    W = setup(t)
    t.write("work/clocked.vcd", CLOCKED)

    def copied(to, first, said):
        t.write("work/" + to, "")
        got = run(t, "1600x900", "frame;wavewait;%scommand:Copy the waves as a table;settle;frame;toastdump;open:%s;frame;settle;command:Paste;frame;save;settle" % (first, W + "/" + to), W + "/clocked.vcd")
        t.check("a table: said", any(said in l for l in got), True)
        with open(W + "/" + to) as f:
            return f.read().rstrip("\n").split("\n")

    t.check(
        "a table: a line a rise of the clock, its values once it has risen",
        copied("rises.txt", "", "Copied 2 signals as a table: 5 lines, one a rise of top.clk"),
        ["time (ns)\ttop.cnt[3:0] (hex)\ttop.go", "5\t0\t0", "15\t1\t1", "25\t2\t1", "35\t3\t0", "45\t4\t0"],
    )
    # (The clock's row removed: dd.)
    lines = copied("changes.txt", "key:d;key:d;frame;wavewait;", "as a table: 6 lines, one a change")
    t.check("no clock: a line a change", lines[1:4], ["0\tx\t0", "5\t0\t0", "15\t1\t1"])


def test_wide_numbers(t):
    # A bus wider than 64 bits in fixed point, and drawn as a plot: small
    # values, whose highest 64 bits are 0, as well as large ones.
    W = setup(t)
    values = [0, 1 << 62, 3 << 63, -(1 << 62), -(5 << 64)]
    t.write(
        "work/acc.vcd",
        "$timescale 1ns $end\n$scope module top $end\n$var reg 96 ! acc [95:0] $end\n$upscope $end\n$enddefinitions $end\n"
        + "".join("#%d\nb%s !\n" % (10 * i, format(v % (1 << 96), "b")) for i, v in enumerate(values))
        + "#50\n",
    )
    lines = run(t, "1600x900", "frame;wavewait;command:Waves: the row in fixed point\u2026;text:Q32.64;key:Return;key:a;key:n;frame;wavewait;wavedump", W + "/acc.vcd")
    t.check("96 bits in fixed point, plotted", row(lines, "top.acc"), ">top.acc[95:0] = 0.25 fixed, a plot 4 rows tall from -5 to 1.5")
    lines = run(t, "1600x900", "frame;wavewait;frame;wavewait;wavedump", W + "/acc.vcd", keep=True)
    t.check("kept in the view", row(lines, "top.acc"), ">top.acc[95:0] = 0.25 fixed, a plot 4 rows tall from -5 to 1.5")


def test_plots(t):
    # a: a real, or a bus, drawn as a plot four rows tall
    # (its scale its lowest and highest), and back; a bit is not one; kept
    # in the view.
    W = setup(t)
    j5 = ";".join(["key:j"] * 5)
    lines = run(t, "1600x900", "frame;wavewait;%s;key:a;frame;wavewait;wavedump" % j5, W + "/pyvcd.vcd")
    t.check("a: the real a plot", row(lines, "  top.uart.volts"), ">  top.uart.volts = 3.3, a plot 4 rows tall from 0.11 to 3.3")
    t.check("its rows under it: the next row the next signal's", row(lines, "  top.uart.sent").strip(), "top.uart.sent =")
    lines = run(t, "1600x900", "frame;wavewait;%s;key:a;key:j;key:j;key:j;key:j;key:j;key:j;key:a;frame;wavewait;wavedump" % j5, W + "/pyvcd.vcd")
    t.check("a bus, signed: a plot of its numbers", row(lines, "  top.uart.fifo.level"), ">  top.uart.fifo.level = 0 signed, a plot 4 rows tall from 0 to 1")
    lines = run(t, "1600x900", "frame;wavewait;%s;key:a;key:a;wavedump" % j5, W + "/pyvcd.vcd")
    t.check("a again: its values", row(lines, "  top.uart.volts"), ">  top.uart.volts = 3.3")
    lines = run(t, "1600x900", "frame;wavewait;key:j;key:j;key:j;key:a;wavedump", W + "/pyvcd.vcd")
    t.check("a bit: not a plot", row(lines, "  top.uart.tx"), ">  top.uart.tx = 1")
    run(t, "1600x900", "frame;wavewait;%s;key:a;frame;wavewait" % j5, W + "/pyvcd.vcd")
    lines = run(t, "1600x900", "frame;wavewait;frame;wavewait;wavedump", W + "/pyvcd.vcd", keep=True)
    t.check("kept in the view", row(lines, "  top.uart.volts").lstrip(">").strip(), "top.uart.volts = 3.3, a plot 4 rows tall from 0.11 to 3.3")


def test_next_change(t):
    # The cursor to the next change of the row chosen (n, N back), and the values there.
    W = setup(t)
    lines = run(t, "1600x900", "frame;wavewait;key:j;key:j;key:j;key:j;key:n;key:n;key:n;key:n;wavedump", W + "/icarus.vcd")
    t.check("n: the next changes of tb.count", head1(lines), "icarus.vcd: read, cursor 35 ns, view 0 ps to 2.772 us")
    lines = run(t, "1600x900", "frame;wavewait;key:j;key:j;key:j;key:j;key:n;key:n;key:n;key:n;key:shift+N;wavedump", W + "/icarus.vcd")
    t.check("N: back one", head1(lines), "icarus.vcd: read, cursor 25 ns, view 0 ps to 2.772 us")
    t.check("tb.count at 25 ns", row(lines, "  tb.count"), ">  tb.count[7:0] = 02 hex")
    # A bit of a bus opened (Enter): n goes to where that bit changes.
    lines = run(t, "1600x900", "frame;wavewait;key:j;key:j;key:j;key:j;key:Return;key:j;key:j;key:j;key:j;key:j;key:j;key:j;key:n;key:n;wavedump", W + "/icarus.vcd")
    t.check("a bus opened: n on its bit 1 (from x to 0 at 5 ns, to 1 at 25 ns)", head1(lines), "icarus.vcd: read, cursor 25 ns, view 0 ps to 2.772 us")
    t.check("bit 1 there", row(lines, r"count\[1\]"), ">    count[1] = 1")


def test_star_and_hash(t):
    # * and # (Vim's, for the value under the cursor): the cursor to the start
    # of the next run of the row's value at the cursor (#: of the last run of
    # it before the one the cursor is in), never a change inside a run, the
    # view moved to keep it in sight; at the ends, none, said. Values are their
    # bits: x matches x alone (tb.nib's 1x0z, partly x, is not x), z z alone;
    # a bus wider than 64 bits, a real, a string; a bit of a bus opened, that
    # bit's runs; a group's heading and an event have no value to look for.
    W = setup(t)

    def seen(lines, first):
        """The cursor and the row chosen after each, and what was said, " ;; " between."""
        return J(re.sub(r", view [^,]*", "", l) for l in lines if re.match("^" + first + "|^>|^blit: ", l))

    icarus = W + "/icarus.vcd"
    lines = run(t, "1600x900", "frame;wavewait;key:j;key:j;key:j;key:j;key:n;key:n;key:n;key:n;key:shift+N;%s;%s;%s;%s" % (STAR, STAR, HASH, HASH), icarus)
    t.check(
        "*: tb.count's 02 again once it has gone round, then none; # back, then none",
        seen(lines, "icarus.vcd"),
        "icarus.vcd: read, cursor 2.605 us ;; >  tb.count[7:0] = 02 hex ;; blit: No later time with 02 ;; icarus.vcd: read, cursor 2.605 us ;; >  tb.count[7:0] = 02 hex ;; icarus.vcd: read, cursor 25 ns ;; >  tb.count[7:0] = 02 hex ;; blit: No earlier time with 02 ;; icarus.vcd: read, cursor 25 ns ;; >  tb.count[7:0] = 02 hex",
    )
    lines = run(t, "1600x900", "frame;wavewait;key:j;key:j;key:j;key:j;key:=;key:=;key:=;key:=;key:=;key:n;key:n;key:n;key:n;key:shift+N;" + STAR, icarus)
    t.check("*: the view moved to the cursor, zoomed in", head1(lines), "icarus.vcd: read, cursor 2.605 us, view 2.561688 us to 2.648313 us")
    lines = run(t, "1600x900", "frame;wavewait;key:j;key:j;key:j;key:j;key:Return;key:j;key:n;wavedump;%s;%s;%s;%s;%s" % (STAR, STAR, STAR, HASH, HASH), icarus)
    t.check(
        "* on bit 7 of tb.count opened: the next run of its 0 (after $dumpoff's x, then after the wrap), not the bus's next change",
        seen(lines, "icarus.vcd"),
        "icarus.vcd: read, cursor 5 ns ;; >    count[7] = 0 ;; icarus.vcd: read, cursor 97 ns ;; >    count[7] = 0 ;; icarus.vcd: read, cursor 2.585 us ;; >    count[7] = 0 ;; blit: No later time with 0 ;; icarus.vcd: read, cursor 2.585 us ;; >    count[7] = 0 ;; icarus.vcd: read, cursor 97 ns ;; >    count[7] = 0 ;; icarus.vcd: read, cursor 5 ns ;; >    count[7] = 0",
    )
    lines = run(t, "1600x900", "frame;wavewait;%s;%s;%s;key:shift+N;key:shift+N;key:shift+N;key:shift+N;key:n;wavedump;%s" % (J7, STAR, STAR, STAR), icarus)
    t.check(
        "x: tb.nib's x again at $dumpoff, not its 1x0z; that one (X) never again",
        seen(lines, "icarus.vcd"),
        "icarus.vcd: read, cursor 72 ns ;; >  tb.nib[3:0] = x hex ;; blit: No later time with x ;; icarus.vcd: read, cursor 72 ns ;; >  tb.nib[3:0] = x hex ;; icarus.vcd: read, cursor 32 ns ;; >  tb.nib[3:0] = X hex ;; blit: No later time with X ;; icarus.vcd: read, cursor 32 ns ;; >  tb.nib[3:0] = X hex",
    )
    lines = run(t, "1600x900", "frame;wavewait;key:j;key:j;key:j;" + STAR, icarus)
    t.check("z: tb.drv floating again", seen(lines, "icarus.vcd"), "icarus.vcd: read, cursor 137 ns ;; >  tb.drv[3:0] = z hex")
    lines = run(t, "1600x900", "frame;wavewait;%s;key:j;key:j;key:n;key:n;%s;%s" % (J7, STAR, STAR), icarus)
    t.check(
        "96 bits: tb.wide's deadbeef... again after $dumpoff",
        seen(lines, "icarus.vcd"),
        "icarus.vcd: read, cursor 97 ns ;; >  tb.wide[95:0] = deadbeef0123456789abcdef hex ;; blit: No later time with deadbeef0123456789abcdef ;; icarus.vcd: read, cursor 97 ns ;; >  tb.wide[95:0] = deadbeef0123456789abcdef hex",
    )
    lines = run(t, "1600x900", "frame;wavewait;%s;key:j;key:j;key:j;key:j;key:n;key:n;%s;key:shift+N;%s" % (J7, STAR, STAR), icarus)
    t.check(
        "a real: tb.temp's -0.00225 again; its NaN (dumping off) never again",
        seen(lines, "icarus.vcd"),
        "icarus.vcd: read, cursor 97 ns ;; >  tb.temp = -0.00225 ;; blit: No later time with nan ;; icarus.vcd: read, cursor 72 ns ;; >  tb.temp = nan",
    )
    lines = run(t, "1600x900", "frame;wavewait;%s;key:j;key:j;key:j;key:j;%s;%s;%s;key:j;key:j;%s" % (STAR, STAR, STAR, HASH, STAR), W + "/pyvcd.vcd")
    t.check(
        "a string (top.uart.state), a group's heading and an event: none to look for",
        seen(lines, "pyvcd.vcd"),
        "blit: A group has no value of its own to look for ;; pyvcd.vcd: read, cursor 0 ns ;; >top (open) ;; pyvcd.vcd: read, cursor 420 ns ;; >  top.uart.state = IDLE ;; pyvcd.vcd: read, cursor 920 ns ;; >  top.uart.state = IDLE ;; pyvcd.vcd: read, cursor 420 ns ;; >  top.uart.state = IDLE ;; blit: An event has no value to look for ;; pyvcd.vcd: read, cursor 420 ns ;; >  top.uart.sent = ",
    )
    # (As a layout may give them: their own keys, * and #, as Command search runs them too.)
    lines = run(
        t,
        "1600x900",
        "frame;wavewait;key:j;key:j;key:j;key:j;key:n;key:n;key:n;key:n;key:shift+N;keyof:Waves: next time the row has the value at the cursor;wavedump;keyof:Waves: previous time the row had the value at the cursor;wavedump",
        icarus,
    )
    got = J(re.sub(r", view .*", "", l) for l in lines if l.startswith("icarus"))
    t.check("* and # by their own keys", got, "icarus.vcd: read, cursor 2.605 us ;; icarus.vcd: read, cursor 25 ns")


def test_radixes(t):
    # Each radix in turn (r), and names given to values, and fixed point.
    W = setup(t)
    icarus = W + "/icarus.vcd"
    radix = "frame;wavewait;key:j;key:j;key:j;key:j" + ";key:n" * 19
    want = [
        ("hex", ">  tb.count[7:0] = 13 hex"),
        ("unsigned", ">  tb.count[7:0] = 19 unsigned"),
        ("signed", ">  tb.count[7:0] = 19 signed"),
        ("binary", ">  tb.count[7:0] = 00010011 binary"),
        ("octal", ">  tb.count[7:0] = 023 octal"),
        ("ascii", ">  tb.count[7:0] = . ascii"),
    ]
    for r, (what, expect) in enumerate(want):
        lines = run(t, "1600x900", "%s;%swavedump" % (radix, "key:r;" * r), icarus)
        t.check(what, row(lines, "tb.count"), expect)
    # Past the radixes a signal has (no names, no Q given, 8 bits: no float), round to hex.
    lines = run(t, "1600x900", radix + ";key:r;key:r;key:r;key:r;key:r;key:r;wavedump", icarus)
    t.check("round again to hex", row(lines, "tb.count"), ">  tb.count[7:0] = 13 hex")
    lines = run(t, "1600x900", radix + ";command:Waves: name the row's values…;text:0x13=LOW 20=HIGH;key:Return;wavedump;key:n;wavedump", icarus)
    t.check("names given to values: a value named, and one not (in hex)", J(l for l in lines if "tb.count[" in l), ">  tb.count[7:0] = LOW enum ;; >  tb.count[7:0] = HIGH enum")
    lines = run(t, "1600x900", radix + ";command:Waves: the row in fixed point…;text:UQ4.4;key:Return;wavedump", icarus)
    t.check("fixed point UQ4.4: 0x13", row(lines, "tb.count"), ">  tb.count[7:0] = 1.1875 fixed")
    lines = run(t, "1600x900", radix + ";command:Waves: the row in fixed point…;text:Q4.3;key:Return;wavedump", icarus)
    t.check("a Q that is not 8 bits: refused", row(lines, "tb.count"), ">  tb.count[7:0] = 13 hex")
    # Signed fixed point and IEEE float on the 32-bit integer (-7 at 220 ns).
    flt = "frame;wavewait;key:0" + ";key:j" * 10 + ";key:n;key:n;key:n;key:n"
    lines = run(t, "1600x900", flt + ";wavedump", icarus)
    t.check("steps: -7, signed", row(lines, "tb.steps"), ">  tb.steps[31:0] = -7 signed")
    lines = run(t, "1600x900", flt + ";command:Waves: the row in fixed point…;text:Q30.2;key:Return;wavedump", icarus)
    t.check("steps in Q30.2", row(lines, "tb.steps"), ">  tb.steps[31:0] = -1.75 fixed")
    lines = run(t, "1600x900", flt + ";key:r;key:r;key:r;key:r;wavedump", icarus)
    t.check("steps as a float (0xfffffff9: a NaN)", row(lines, "tb.steps"), ">  tb.steps[31:0] = -nan float")


def test_the_view(t):
    # The view: pan (h l, H L), zoom about the cursor (= -), fit (0).
    W = setup(t)
    lines = run(t, "1600x900", "frame;wavewait;key:=;wavedump;key:l;wavedump;key:shift+L;wavedump;key:h;wavedump;key:-;wavedump;key:0;wavedump", W + "/icarus.vcd")
    got = J(l.replace("icarus.vcd: read, cursor 0 ps, ", "", 1) if l.startswith("icarus.vcd: read, cursor 0 ps, ") else l for l in lines if l.startswith("icarus.vcd"))
    t.check(
        "zoomed about the cursor, panned and fitted",
        got,
        "view 0 ps to 1.386 us ;; view 138.6 ns to 1.5246 us ;; view 1.5246 us to 2.9106 us ;; view 1.386 us to 2.772 us ;; view 693 ns to 3.465 us ;; view 0 ps to 2.772 us",
    )


def test_markers(t):
    # Markers: m{a-z} at the cursor, '{a-z} back to one, each with its delta
    # from the cursor; v chooses a stretch, z zooms to it; z with none zooms
    # from the cursor to the last marker.
    W = setup(t)
    icarus = W + "/icarus.vcd"
    t.check("two markers, and their deltas", head1(run(t, "1600x900", MARKS + ";wavedump", icarus)), "icarus.vcd: read, cursor 55 ns, view 0 ps to 2.772 us, markers a=15 ns(-40 ns) b=45 ns(-10 ns)")
    t.check("'a: the cursor to marker a", head1(run(t, "1600x900", MARKS + ";key:';key:a;wavedump", icarus)), "icarus.vcd: read, cursor 15 ns, view 0 ps to 2.772 us, markers a=15 ns(+0 ps) b=45 ns(+30 ns)")
    t.check("z: from the cursor to the last marker", head1(run(t, "1600x900", MARKS + ";key:z;wavedump", icarus)), "icarus.vcd: read, cursor 55 ns, view 44.5 ns to 55.5 ns, markers a=15 ns(-40 ns) b=45 ns(-10 ns)")
    lines = run(t, "1600x900", MARKS + ";key:v;key:n;key:n;key:n;key:n;wavedump;key:z;wavedump", icarus)
    t.check(
        "v: a stretch chosen, and z zooms to it",
        J(l for l in lines if l.startswith("icarus.vcd")),
        "icarus.vcd: read, cursor 105 ns, view 0 ps to 2.772 us, chosen from 55 ns, markers a=15 ns(-90 ns) b=45 ns(-60 ns) ;; icarus.vcd: read, cursor 105 ns, view 52.5 ns to 107.5 ns, markers a=15 ns(-90 ns) b=45 ns(-60 ns)",
    )
    lines = run(t, "1600x900", MARKS + ";key:';key:q;wavedump", icarus)
    t.check("'q with no marker q: nothing moves", head1([l for l in lines if not l.startswith("blit: ")]), "icarus.vcd: read, cursor 55 ns, view 0 ps to 2.772 us, markers a=15 ns(-40 ns) b=45 ns(-10 ns)")


def test_rows(t):
    # Rows: moved (J K), removed (dd) and back (u), grouped (V, j, gG), a group shut (Enter).
    W = setup(t)
    icarus = W + "/icarus.vcd"
    t.check("J twice: tb.done two rows down", names(run(t, "1600x900", "frame;wavewait;key:j;key:shift+J;key:shift+J;wavedump", icarus), 3, 6), "   tb.wrap ;;    tb.drv[3:0] ;; >  tb.done ;;    tb.count[7:0]")
    lines = run(t, "1600x900", "frame;wavewait;key:j;key:d;key:d;key:d;key:d;wavedump;key:u;wavedump", icarus)
    t.check("dd twice, u once: tb.done gone, tb.wrap back", str(sum(1 for l in lines if "tb.done" in l or "tb.wrap" in l)), "1")
    t.check(
        "V, j j, gG: three rows in a group of their own",
        names(run(t, "1600x900", "frame;wavewait;key:j;key:j;key:shift+V;key:j;key:j;key:g;key:shift+G;wavedump", icarus), 11, 15),
        ">Group 1 (open) ;;    tb.wrap ;;    tb.drv[3:0] ;;    tb.count[7:0] ;;  tb.u_cnt (open)",
    )
    t.check("Enter on a group: shut", names(run(t, "1600x900", "frame;wavewait;key:Return;wavedump", icarus), 2, 4), ">tb (shut) ;;  tb.u_cnt (open) ;;    tb.u_cnt.W")


def test_the_picker(t):
    # The picker (/): a signal added after the row chosen; one listed already is chosen.
    W = setup(t)
    icarus = W + "/icarus.vcd"
    t.check("/: tb.done added back", names(run(t, "1600x900", "frame;wavewait;key:j;key:d;key:d;key:/;text:tb.done;findwait;key:Return;wavedump", icarus), 2, 4), " tb (open) ;;    tb.wrap ;; >  tb.done")
    lines = run(t, "1600x900", "frame;wavewait;key:/;text:u_cnt.W;findwait;key:Return;wavedump", icarus)
    t.check("/: one listed already is chosen", "\n".join(re.sub(r" = .*", "", l) for l in lines if l.startswith(">")), ">  tb.u_cnt.W")


def test_the_mouse(t):
    # The mouse (window points: the pixels halved): a click on the traces puts
    # the cursor there and chooses the row; a drag along the ruler zooms to
    # that stretch.
    W = setup(t)
    icarus = W + "/icarus.vcd"
    # (Points from the split's corner: the frame's toolbar and strip before it.)
    sp = drive.Layout(run(t, "1600x900", "frame;wavewait;frame;layoutdump", icarus)).splits[0]
    x, y = sp.x0, sp.y0
    lines = run(t, "1600x900", "frame;wavewait;click:%d,%d;release;wavedump" % (x + 370, y + 124), icarus)
    t.check("a click on tb.count at 500 ns", J(l for l in lines if l.startswith("icarus") or l.startswith(">")), "icarus.vcd: read, cursor 495 ns, view 0 ps to 2.772 us ;; >  tb.count[7:0] = 2f hex")
    lines = run(t, "1600x900", "frame;wavewait;click:%d,%d;drag:%d,%d;drag:%d,%d;release;wavedump" % (x + 400, y + 31, x + 450, y + 31, x + 500, y + 31), icarus)
    t.check("a drag along the ruler", head1(lines), "icarus.vcd: read, cursor 1.21 us, view 632.5 ns to 1.2375 us")


def test_without_modes(t):
    # Without Vim's modes, the same keys.
    W = setup(t)
    plain = t.write("plain.lua", PLAIN)
    lines = run(t, "1600x900", "frame;wavewait;key:j;key:j;key:j;key:j;key:n;key:n;key:=;wavedump", W + "/icarus.vcd", env={"BLIT_INIT": plain})
    t.check("without modes: j n =", "\n".join(l for l in lines if l.startswith("icarus")), "icarus.vcd: read, cursor 15 ns, view 7.5 ns to 1.3935 us")


def test_commands(t):
    # Its keys are commands: Command search finds them, and runs them.
    W = setup(t)
    icarus = W + "/icarus.vcd"
    got = J(run(t, "1600x900", "frame;wavewait;key:cmd+shift+p;text:waves pan right a screen;findwait;finddump", icarus))
    got = re.sub(r"\) .*", ")", re.sub(r".* : ", "", got))
    t.check("Command search finds the keys", got, ">Waves: pan right a screen (Shift+L)")
    lines = run(t, "1600x900", "frame;wavewait;command:Waves: zoom in about the cursor;command:Waves: zoom in about the cursor;wavedump", icarus)
    t.check("a command run from the search", head1(lines), "icarus.vcd: read, cursor 0 ps, view 0 ps to 693 ns")
    # (Listed only while a wave tab is in front: elsewhere they are nobody's.)
    a = t.write("a.txt", "text\n")
    got = J(run(t, "1600x900", "frame;key:cmd+shift+p;text:waves pan right a screen;findwait;finddump", a))
    t.check("with no wave tab in front, not listed", "listed" if "Waves:" in got else "not listed", "not listed")


def test_the_view_kept(t):
    # The view kept (in blit's state, not the folder's .blit) and brought
    # back as it was.
    W = setup(t)
    icarus = W + "/icarus.vcd"
    kept = lambda **kw: t.kept_view("waves", W + "/icarus", **kw)
    # (A frame after the last key: the view is kept as a frame draws it.)
    before = J(run(t, "1600x900", MARKS + ";key:k;key:r;key:Return;key:=;frame;wavedump", icarus)).replace(">", " ")
    t.check("the view kept in blit's state folder", "kept" if kept() else "not kept", "kept")
    got = J(run(t, "1600x900", "frame;wavewait;wavedump", icarus, keep=True)).replace(">", " ")
    t.check("and brought back as it was (but for the row chosen)", got, before)
    # Rows of a kept view whose signals the dump has not: left out, and said.
    kept(put=kept().replace('"tb.wrap"', '"tb.gone"'))
    lines = run(t, "1600x900", "frame;wavewait;wavedump", icarus, keep=True)
    t.check("a kept row the dump has not got", head1(lines), "icarus.vcd: read, cursor 55 ns, view 27.5 ns to 1.4135 us, 1 kept rows dropped, markers a=15 ns(-40 ns) b=45 ns(-10 ns)")
    # Not changed by hand: nothing kept.
    run(t, "1600x900", "frame;wavewait;key:j;key:k;wavedump", W + "/verilator.vcd")
    t.check("a dump only looked at: nothing written", "kept" if os.path.isdir(W + "/.blit") or t.kept_view("waves", W + "/verilator") else "nothing kept", "nothing kept")


def test_two_dumps_of_one_name(t):
    # Two folders' dumps of one name each have their own view; one an older
    # blit kept, by the name alone, is read where there is none.
    W = setup(t)
    for d in ("sim1", "sim2"):
        os.makedirs(W + "/" + d, exist_ok=True)
        shutil.copy(W + "/icarus.vcd", W + "/" + d + "/dump.vcd")
    fresh(t)
    def show(d):
        return "workdir:%s;panel;frame;open:%s/%s/dump.vcd;frame;wavewait;" % (W, W, d)
    log = W + "/times-icarus.log"
    count = "key:j;key:j;key:j;key:j;"
    run(t, "1600x900", show("sim1") + count + "key:r;frame", log, keep=True)
    run(t, "1600x900", show("sim2") + count + "key:r;key:r;frame", log, keep=True)
    got = [row(run(t, "1600x900", show(d) + "wavedump", log, keep=True), "tb.count").split()[-1] for d in ("sim1", "sim2")]
    t.check("each its own radix", got, ["unsigned", "signed"])
    # What older blits kept in files: one for the dump's path, and before
    # that one for every dump of the name.
    views = [t.kept_view("waves", W + "/" + d + "/dump") for d in ("sim1", "sim2")]
    t.forget_views()
    radix = lambda: row(run(t, "1600x900", show("sim2") + "wavedump", log, keep=True), "tb.count").split()[-1]
    os.makedirs(t.state(W, "waves"), exist_ok=True)
    with open(t.state(W, "waves", "dump.json"), "w") as f:
        f.write(views[0])
    t.check("an older blit's view: read", radix(), "unsigned")
    with open(t.old_wave_view(W, "sim2/dump.vcd"), "w") as f:
        f.write(views[1])
    t.check("one of the dump's own before it", radix(), "signed")
    run(t, "1600x900", show("sim2") + count + "key:r;frame", log, keep=True)
    changed = radix()
    t.check("changed since: kept in blit's state, the file as it was", (changed != "signed", bool(t.kept_view("waves", W + "/sim2/dump")), open(t.old_wave_view(W, "sim2/dump.vcd")).read() == views[1]), (True, True, True))


def test_slow_wheel(t):
    # A touchpad moved slowly: fractions of a row an event, added up.
    W = setup(t)
    top = lambda lines: next(i for i, l in enumerate(l for l in lines if re.match(r"^[ >]", l)) if l.startswith(">"))
    slow = "frame;wavewait;mouse:400,150;" + "wheel:-0.4;" * 40 + "wavedump"
    lines = run(t, "1600x600", slow, W + "/icarus.vcd")
    still = run(t, "1600x600", "frame;wavewait;wavedump", W + "/icarus.vcd")
    t.check("the rows turned, the chosen one with them", top(lines) > top(still), True)


def test_the_wheels_lines(t):
    # The wheel turns the rows by scroll.lines, as it does a file's.
    W = setup(t)
    top = lambda lines: next(i for i, l in enumerate(l for l in lines if re.match(r"^[ >]", l)) if l.startswith(">"))
    at = {}
    for n in (1, 6):
        lua = t.write("wheel%d.lua" % n, PLAIN + "blit.opt.scroll.lines = %d\n" % n)
        at[n] = top(run(t, "1600x350", "frame;wavewait;mouse:400,150;" + "wheel:-1;" * 2 + "wavedump", W + "/icarus.vcd", env={"BLIT_INIT": lua}))
    t.check("further with more lines", at[6] > at[1], True)


def test_esc_in_a_drag_along_the_ruler(t):
    # Esc lets go of a stretch being dragged: letting the button up zooms to nothing.
    W = setup(t)
    icarus = W + "/icarus.vcd"
    sp = drive.Layout(run(t, "1600x900", "frame;wavewait;frame;layoutdump", icarus)).splits[0]
    x, y = sp.x0, sp.y0
    lines = run(t, "1600x900", "frame;wavewait;click:%d,%d;drag:%d,%d;key:Escape;release;wavedump" % (x + 400, y + 31, x + 500, y + 31), icarus)
    t.check("the view as it was", head1(lines).split(", ")[2], "view 0 ps to 2.772 us")


def test_a_view_that_cannot_be_read(t):
    # A view an older blit kept, of over a megabyte, is read whole; one that is there and
    # cannot be read is said, and not written over.
    W = setup(t)
    icarus = W + "/icarus.vcd"
    kept = t.old_wave_view(W, "icarus.vcd")
    run(t, "1600x900", MARKS + ";key:r;frame", icarus)
    text = t.kept_view("waves", W + "/icarus")
    t.forget_views()
    os.makedirs(os.path.dirname(kept), exist_ok=True)
    with open(kept, "w") as f:
        f.write(" " * (2 << 20) + text)
    t.check("over a megabyte: brought back", "markers a=" in head1(run(t, "1600x900", "frame;wavewait;wavedump", icarus, keep=True)), True)
    os.remove(kept)
    os.mkdir(kept)
    out = run(t, "1600x900", MARKS + ";frame;wavedump;toastdump", icarus, keep=True)
    t.check("one that cannot be read: said, the waves shown", ("could not be read" in J(out), any(l.startswith("icarus.vcd: read") for l in out), os.path.isdir(kept), t.kept_view("waves", W + "/icarus")), (True, True, True, None))


def test_a_capture_of_many_windows(t):
    # A trigger every sample: the cursor is drawn over them all the same.
    W = setup(t)
    rows = ["Sample in Buffer,Sample in Window,TRIGGER,m,count[7:0]", "Radix - UNSIGNED,UNSIGNED,UNSIGNED,HEX,HEX"]
    rows += ["%d,0,1,%d,%02x" % (i, 4000 <= i < 6000, i & 255) for i in range(8192)]
    t.write("work/many.csv", "\n".join(rows) + "\n")
    cursor = lambda script: [l for l in run(t, "1600x900", "frame;wavewait;key:0;" + script + "wavewait;wavedump;wavedump:at:1,4000,-1,0,4", W + "/many.csv") if l.startswith("at ")]
    at = {}
    for away in (False, True):
        got = cursor("key:n;" * (2 if away else 1))
        at[away] = got[0].split(" | ", 1)[1] if got else "none"
    t.check("the cursor's line at sample 4000 is there", at[False] != at[True] and "none" not in at.values(), True)


def test_colours(t):
    # Colours (c, a picker of the theme's colours by name): a row given one,
    # rows chosen (V) given one, a group's heading (its signals with none of
    # their own drawn in it), undone (u); kept in the view and brought back;
    # none clears it.
    W = setup(t)
    icarus = W + "/icarus.vcd"
    coloured = "frame;wavewait;key:j;key:j;key:j;key:j;%s;key:k;key:k;key:k;key:k;%s;key:j;key:shift+V;key:j;%s" % (colour("warning"), colour("keyword"), colour("hint"))
    # (A frame after the last: the view is kept as a frame draws it, and a
    # run that ends at once, on a busy machine, ended before one did.)
    lines = run(t, "1600x900", coloured + ";frame;wavedump", icarus)
    got = J(re.sub(r" = [^ ]*", "", l) for l in lines[1:7])
    t.check("c: a row, two rows chosen, a group (its others in its colour)", got, " tb (open) in keyword ;;    tb.done in hint ;; >  tb.wrap in hint ;;    tb.drv[3:0] hex in keyword ;;    tb.count[7:0] hex in warning ;;    tb.clk in keyword")
    got = str(t.kept_view("waves", W + "/icarus").count('"colour"'))
    t.check("kept in the view: the group's and three signals' own", got, "4")
    before = J(lines).replace(">", " ")
    got = J(run(t, "1600x900", "frame;wavewait;wavedump", icarus, keep=True)).replace(">", " ")
    t.check("and brought back", got, before)
    lines = run(t, "1600x900", "%s;key:k;key:k;%s;wavedump;key:u;wavedump;key:j;key:j;key:j;key:j;%s;frame;wavedump" % (coloured, colour("none"), colour("none")), icarus)
    got = J(re.sub(r" = [^ ]*", "", l) for l in lines if re.match(r"^ ?>? *(tb \(|tb.count)", l))
    t.check(
        "cleared (none), undone (u); a signal's own cleared, its group's",
        got,
        ">tb (open) ;;    tb.count[7:0] hex in warning ;; >tb (open) in keyword ;;    tb.count[7:0] hex in warning ;;  tb (open) in keyword ;; >  tb.count[7:0] hex in keyword",
    )
    t.check("(and none kept)", "kept" if '"colour":"warning"' in t.kept_view("waves", W + "/icarus") else "not kept", "not kept")
    # The picker shows each colour before its name: a swatch drawn in it
    # (blit-dark's error, warning, hint, accent and keyword colours), none
    # before none; and the same as what is typed narrows the list.
    got = J(run(t, "1600x900", "frame;wavewait;key:c;findwait;frame;finddump;text:war;findwait;frame;finddump", icarus))
    t.check("c: the picker's rows with their colours' swatches", got, "pick [] 6 : >#e06c75 error #e5c07b warning #56b6c2 hint #61afef accent #c678dd keyword - none ;; pick [war] 1 : >#e5c07b warning")


# Pixels: the colours wavedump:at gives, "R G B" each, " | " between.


def pix(t, row_, time, dx, dy, n=1, zoom="", size="1200x800", file="icarus.vcd", keep=False):
    """The colours of N pixels running from there (zoomed in first by zoom, keys), " | " between."""
    out = run(t, size, "frame;wavewait;%swavewait;wavedump:at:%s,%s,%s,%s,%s" % (zoom, row_, time, dx, dy, n), t.path("work", file), keep=keep)
    return "\n".join(re.sub(r"^at [-0-9,]* \| ", "", l) for l in out if l.startswith("at "))


def rgb_is(c, what):
    """Whether the colour is that."""
    f = c.split()
    if len(f) != 3:
        return False
    try:
        r, g, b = (int(x) for x in f)
    except ValueError:
        return False
    if what == "x":  # orange: red over green over blue
        return r > b + 20 and r >= g and g > b
    if what == "line":  # green
        return g > r + 20 and g > b + 20
    if what == "z":  # blue
        return b > r + 40
    if what == "bg":
        return r < 50 and g < 50 and b < 50
    return False


def any_is(colours, what):
    """Whether any of the colours given, " | " between, is that."""
    return any(rgb_is(c, what) for c in colours.split(" | "))


def filled(t, row_, time, dx, zoom=""):
    """Six pixels running from DX, all drawn on: none the background."""
    c = pix(t, row_, time, dx, 0, 6, zoom=zoom)
    if "none" in c:
        return False
    return not any_is(c, "bg")


def test_tiles(t):
    # Tiles: painted on workers, none to come once waited for; at this width
    # the clock is a busy band in places, zoomed out.
    W = setup(t)
    got = J(run(t, "1200x800", "frame;wavewait;wavedump:tiles", W + "/icarus.vcd"))
    got = re.sub(r"last .*", "", re.sub(r"^tiles: [0-9]*", "tiles: N", got.replace(" painted,", ",", 1)))
    t.check("tiles painted, none to come", got, "tiles: N, 1 sharp, 0 stretched, 0 to come, ")


def test_pixels(t):
    # Pixels: the x of tb.wide at the start (filled in the x ink, orange),
    # the high line of tb.rst (the signal's ink, green), the z of tb.nib at the
    # end (a dashed blue line), and tb.clk zoomed out: a busy band, filled
    # across six pixels running, where zoomed in it is edges with room between.
    setup(t)
    zoom = "key:=;key:=;key:=;"
    c = pix(t, 9, 16000, 0, -8, zoom=zoom)
    t.check("x: tb.wide before 32 ns, filled in the x ink", "x" if rgb_is(c, "x") else "not x: " + c, "x")
    c = pix(t, 8, 6000, 0, -10, zoom=zoom)
    t.check("a high line: tb.rst at the start", "line" if rgb_is(c, "line") else "not the line: " + c, "line")
    t.check("tb.clk zoomed in: edges, room between", "filled" if filled(t, 5, 200000, 0, zoom=zoom) else "room between", "room between")
    t.check("z: tb.nib at the end, a dashed line in the z ink", "yes" if any_is(pix(t, 7, 2500000, 0, 0, 10), "z") else "no", "yes")
    t.check("a busy band: tb.clk zoomed out", "filled" if filled(t, 5, 1000000, 0) else "room between", "filled")
    t.check("beside it, tb.rst low: nothing in the middle of the row", "bg" if rgb_is(pix(t, 8, 1500000, 0, 0), "bg") else "not bg", "bg")


def test_a_label_across_tiles(t):
    # A bus's value written once in its run, though the run crosses from one
    # tile into the next (tb.temp's NaN, $dumpoff's, 72 to 97 ns, zoomed in:
    # a tile ends at 88.7 ns), each tile drawing its part of the one label;
    # the same once the view has panned away and back (tiles kept, others
    # painted meanwhile). The text's pixels along the middle of the row, from
    # the run's start: where the first and last are (each tile wrote its own,
    # 140 pixels apart, before).
    setup(t)

    def text_span(keys):
        """The first and last pixels of text along tb.temp's NaN run, after keys."""
        c = pix(t, 11, 72000, 8, 0, 270, zoom="key:=;key:=;key:=;key:=;key:=;" + keys, size="1600x900")
        first = last = None
        for k, rec in enumerate(c.split(" | "), 1):
            f = rec.split()
            if len(f) != 3:
                continue
            try:
                r, g, b = (float(x) for x in f)
            except ValueError:
                continue
            if r > 110 and (r - g) ** 2 < 625 and (g - b) ** 2 < 625:
                if first is None:
                    first = k
                last = k
        return [x for x in (first, last) if x is not None]

    def once(span):
        if len(span) == 2 and span[1] - span[0] < 60:
            return "once, %d to %d" % (span[0], span[1])
        return "not once: %s" % " ".join(str(x) for x in span)

    span = text_span("key:l;")
    got = once(span)
    t.check("a run across two tiles: its value written once", got, "once, %d to %d" % tuple(span) if len(span) == 2 else "once")
    t.check("(panned away and back: the same)", once(text_span("key:l;key:l;key:l;wavewait;key:h;key:h;")), got)


def test_a_row_coloured(t):
    # A row given a colour (c, error) draws its high line in that colour (red
    # in blit-dark) where it was the signal's own (green); still red when the
    # dump is opened again; green again once its colour is none.
    setup(t)

    def red(c):
        f = c.split()
        if len(f) != 3:
            return False
        r, g, b = (int(x) for x in f)
        return r > g + 40 and r > b + 20

    to_rst = "key:=;key:=;key:=" + ";key:j" * 8 + ";"
    c = pix(t, 8, 6000, 0, -10, zoom=to_rst + colour("error") + ";")
    t.check("a row coloured: tb.rst's high line in the errors' colour", "red" if red(c) else "not red: " + c, "red")
    out = run(t, "1200x800", "frame;wavewait;wavedump:at:8,6000,0,-10,1", t.path("work", "icarus.vcd"), keep=True)
    c = "\n".join(re.sub(r"^at [-0-9,]* \| ", "", l) for l in out if l.startswith("at "))
    t.check("(opened again: still red)", "red" if red(c) else "not red: " + c, "red")
    c = pix(t, 8, 6000, 0, -10, zoom=to_rst + colour("error") + ";" + colour("none") + ";")
    t.check("its colour none: the signal's own again", "line" if rgb_is(c, "line") else "not the line: " + c, "line")
    # A colour given paints again only the tiles of its block of rows (16
    # rows): tb.wide opened into its bits (two blocks on show), tb.nib (in the
    # first) coloured: its block's two tiles, not the second block's.
    out = run(t, "1200x800", "frame;wavewait" + ";key:j" * 9 + ";key:Return;wavewait;wavedump:tiles;key:k;key:k;%s;wavewait;wavedump:tiles" % colour("hint"), t.path("work", "icarus.vcd"))
    got = J(re.sub(r"^tiles: ([0-9]*) painted, ([0-9]*) sharp.*", r"\1 \2", l) for l in out if l.startswith("tiles"))
    f = got.split()
    ok = len(f) == 5 and f[1] == "2" and f[4] == "2" and int(f[3]) - int(f[0]) == 2
    t.check("a row coloured: only its block's tiles painted again", "its block's 2 tiles" if ok else "painted " + got, "its block's 2 tiles")


def test_past_max_mb_and_fst(t):
    # A dump past timeline.max_mb: what it read shows, and the tab says why it stopped.
    W = setup(t)
    tl = os.path.join(os.path.dirname(t.binary), "blit_timeline_test")
    if os.access(tl, os.X_OK):
        subprocess.run([tl, "gen", t.path("big.vcd"), "48"], check=True, stdout=subprocess.DEVNULL)
        small = t.write("small.lua", "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.timeline.max_mb = 16\n")
        out = run(t, "1600x900", "frame;wavewait;wavedump", t.path("big.vcd"), env={"BLIT_INIT": small})
        got = "\n".join(re.sub(r"read up to .*", "read up to …", re.sub(r"cursor.*stopped", "stopped", l)) for l in out if l.startswith("big.vcd"))
        t.check("a dump past timeline.max_mb", got, "big.vcd: read, stopped: the dump needs more memory than timeline.max_mb allows: read up to …")
    # An FST (Icarus's and Verilator's of the same runs as their VCDs): the
    # same run, the same view, and its values at a time the same; except that
    # Verilator's FST says steps is a signed integer, which its VCD cannot, so
    # that it is shown signed.
    for tool in ("icarus", "verilator"):
        v = J(run(t, "1600x900", "frame;wavewait;wavedump", os.path.join(t.here, "wave", tool + ".vcd"))).replace(tool + ".vcd", "X")
        if tool == "verilator":
            v = v.replace("tb.steps[31:0] = 00000000 hex", "tb.steps[31:0] = 0 signed")
        got = J(run(t, "1600x900", "frame;wavewait;wavedump", os.path.join(t.here, "wave", tool + ".fst"))).replace(tool + ".fst", "X")
        t.check("%s's FST: as its VCD" % tool, got, v)
    # One that cannot be read.
    t.check("a dump that is not there", J(run(t, "1600x900", "frame;wavewait;wavedump", W + "/none.vcd")), "none.vcd: cannot show it: No such file or directory")


def watched(W):
    return "workdir:%s;panel;frame;wavewait" % W


def test_run_again(t):
    # Run again (the folder worked in, watched): a dump written again while
    # it is open is read again, keeping the rows, the radix, the marker, the
    # cursor and the whole run on show (the run's new end); the values are the
    # new run's (Icarus's of the same design, built without DUMPOFF:
    # tests/wave/icarus.txt). A row whose signal the new run has not got is
    # left out, and said, as a kept view's is.
    W = setup(t)
    marked = "key:j;key:j;key:j;key:j;key:r" + ";key:n" * 8 + ";key:m;key:a;key:n;key:n"
    fresh(t)
    shutil.copy(W + "/icarus.vcd", W + "/run.vcd")
    lines = run(t, "1600x900", "%s;%s;wavedump;lua:os.execute('cp %s/icarus-rerun.vcd %s/run.vcd');watchwait;wavewait;wavedump;wavedump:load" % (watched(W), marked, W, W), W + "/run.vcd")
    got = J(re.sub(r"[0-9]* bytes", "N bytes", l) for l in lines if re.match(r"^(run.vcd|>  tb.count|   tb.en =|load)", l))
    t.check(
        "written again while open: read again, the view kept",
        got,
        "run.vcd: read, cursor 105 ns, view 0 ps to 2.772 us, markers a=72 ns(-33 ns) ;; >  tb.count[7:0] = 10 unsigned ;;    tb.en = 1 ;; run.vcd: read, cursor 105 ns, view 0 ps to 2.737 us, markers a=72 ns(-33 ns) ;; >  tb.count[7:0] = 9 unsigned ;;    tb.en = 0 ;; load: run.vcd on show, N bytes read, grown 0 times, read again 1 times, waiting for more",
    )
    fresh(t)
    shutil.copy(W + "/icarus.vcd", W + "/run.vcd")
    lines = run(t, "1600x900", "%s;key:=;lua:os.execute('cp %s/icarus-top.vcd %s/run.vcd');watchwait;wavewait;wavedump" % (watched(W), W, W), W + "/run.vcd")
    got = J(l for l in lines if re.match(r"^(run.vcd| *tb.u_cnt)", l))
    t.check("written again without two of its signals: they are left out, and said", got, "run.vcd: read, cursor 0 ps, view 0 ps to 1.386 us, 2 kept rows dropped ;;  tb.u_cnt (open)")


def test_compare_runs(t):
    # Two runs compared: this run kept ("Waves: keep this run to compare"),
    # then read again (run again): each row's value at the cursor beside the
    # kept run's where they differ, and the rows that differ anywhere said;
    # ]c [c to where the next (the last) stretch of difference starts, its row
    # chosen; "Waves: stop comparing". And another tab's run ("Waves: compare
    # with another wave tab…"): a row whose signal it has not got said.
    W = setup(t)
    marked = "key:j;key:j;key:j;key:j;key:r" + ";key:n" * 8 + ";key:m;key:a;key:n;key:n"
    fresh(t)
    shutil.copy(W + "/icarus.vcd", W + "/run.vcd")
    keep = "command:Waves: keep this run to compare;frame"
    lines = run(t, "1600x900", "%s;%s;%s;wavedump;lua:os.execute('cp %s/icarus-rerun.vcd %s/run.vcd');watchwait;wavewait;wavedump" % (watched(W), marked, keep, W, W), W + "/run.vcd")
    got = J(l for l in lines if re.match(r"^(run.vcd|>  tb.count|   tb.en =|   tb.clk =)", l))
    t.check(
        "kept, then read again: the kept run's values where they differ",
        got,
        "run.vcd: read, cursor 105 ns, view 0 ps to 2.772 us, markers a=72 ns(-33 ns), compared with run.vcd as kept ;; >  tb.count[7:0] = 10 unsigned ;;    tb.clk = 1 ;;    tb.en = 1"
        " ;; run.vcd: read, cursor 105 ns, view 0 ps to 2.737 us, markers a=72 ns(-33 ns), compared with run.vcd ;; >  tb.count[7:0] = 9 unsigned (kept 10) differs ;;    tb.clk = 1 differs ;;    tb.en = 0 (kept 1) differs",
    )  # (tb.clk the same at the cursor but not everywhere: the kept run's dump is off from 72 to 97 ns, all x, and the rerun's is not)
    fresh(t)
    shutil.copy(W + "/icarus.vcd", W + "/run.vcd")
    again = "%s;%s;%s;lua:os.execute('cp %s/icarus-rerun.vcd %s/run.vcd');watchwait;wavewait" % (watched(W), marked, keep, W, W)
    lines = run(t, "1600x900", again + ";key:];key:c;wavedump;key:[;key:c;wavedump;command:Waves: stop comparing;frame;wavedump", W + "/run.vcd")
    heads = [l for l in lines if l.startswith("run.vcd")]
    at = [re.search(r"cursor ([0-9.]+ [pnu]s)", l).group(1) for l in heads]
    chosen = [l for l in lines if l.startswith(">")]
    t.check("]c: later, its row differing there", len(heads) == 3 and at[0] != "105 ns" and "(kept " in chosen[0], True)
    t.check("[c: back before it", at[1] != at[0], True)
    last = lines[lines.index(heads[2]) :] if len(heads) == 3 else []
    t.check("stop comparing: said no more", any("compared with" in l or "(kept " in l or l.endswith(" differs") for l in last), False)
    lines = run(t, "1600x900", "frame;wavewait;key:];key:c;frame;toastdump", W + "/icarus.vcd")
    t.check("]c with no run kept: said", any("No run kept to compare with" in l for l in lines), True)
    # Another tab's run: the rerun's dump in a tab of its own.
    lines = run(t, "1600x900", "frame;wavewait;open:%s/icarus-rerun.vcd;frame;wavewait;command:Waves: compare with another wave tab…;findwait;key:Return;frame;wavedump" % W, W + "/icarus.vcd")
    t.check("another tab's run: compared with it", head1([l for l in lines if l.startswith("icarus-rerun.vcd")]), "icarus-rerun.vcd: read, cursor 0 ps, view 0 ps to 2.737 us, compared with icarus.vcd")
    t.check("another tab's run: the rows that differ said", any(l.endswith(" differs") for l in lines), True)


def test_in_parts(t):
    # A large dump read in parts at once (made to cut Icarus's, small, by
    # BLIT_WAVE_PARTS: from 1 byte, every 512): the same waves as read in one.
    W = setup(t)
    script = "frame;wavewait;key:j;key:j;key:j;key:j;key:r" + ";key:n" * 8 + ";wavedump;wavedump:load"
    whole = run(t, "1600x900", script, W + "/icarus.vcd")
    parts = run(t, "1600x900", script, W + "/icarus.vcd", env={"BLIT_WAVE_PARTS": "1,512"})
    load = [l for l in parts if l.startswith("load:")]
    t.check("read in parts", bool(load) and re.search(r", in \d+ parts$", load[0]) is not None, True)
    t.check("the same waves", J(l for l in parts if not l.startswith("load:")), J(l for l in whole if not l.startswith("load:")))


def halves(t, W):
    """The first half of Icarus's dump (cut in a line) and the rest: their paths, and its size."""
    with open(W + "/icarus.vcd", "rb") as f:
        data = f.read()
    half = t.write("half.vcd", data[: len(data) // 2])
    rest = t.write("rest.vcd", data[len(data) // 2 :])
    return half, rest, len(data)


def test_still_being_written(t):
    # A dump still being written (the first half of Icarus's, cut in a line):
    # what is there is shown, and what is added is read as it comes, the
    # whole run on show following its end. A view not at the end stays where
    # it is.
    W = setup(t)
    half, rest, size = halves(t, W)
    fresh(t)
    shutil.copy(half, W + "/grow.vcd")
    lines = run(t, "1600x900", "%s;wavedump;lua:os.execute('cat %s >>%s/grow.vcd');watchwait;wavewait;wavedump;wavedump:load;wavedump:tiles;wavedump:at:5,2600000,0,0,6" % (watched(W), rest, W), W + "/grow.vcd")
    t.check(
        "followed as it grows: the end followed",
        J(l for l in lines if re.match(r"^(grow.vcd|load)", l)),
        "grow.vcd: read, cursor 0 ps, view 0 ps to 1.33 us ;; grow.vcd: read, following, cursor 0 ps, view 0 ps to 2.772 us ;; load: grow.vcd on show, %d bytes read, grown 1 times, read again 0 times, waiting for more" % size,
    )
    got = "\n".join(re.sub(r", last .*", "", re.sub(r"^tiles: [0-9]* painted, [0-9]* sharp", "tiles: sharp", l)) for l in lines if l.startswith("tiles"))
    t.check("(its tiles painted again, sharp)", got, "tiles: sharp, 0 stretched, 0 to come")
    c = "\n".join(re.sub(r"^at [-0-9,]* \| ", "", l) for l in lines if l.startswith("at "))
    t.check("(tb.clk drawn to the new end)", "the end not drawn: " + c if any_is(c, "bg") else "drawn to the end", "drawn to the end")
    fresh(t)
    shutil.copy(half, W + "/grow.vcd")
    lines = run(t, "1600x900", "%s;key:=;key:l;wavedump;lua:os.execute('cat %s >>%s/grow.vcd');watchwait;wavewait;wavedump" % (watched(W), rest, W), W + "/grow.vcd")
    t.check(
        "followed, a view not at the end: it stays",
        J(l for l in lines if l.startswith("grow.vcd")),
        "grow.vcd: read, cursor 0 ps, view 66.5 ns to 731.5 ns ;; grow.vcd: read, following, cursor 0 ps, view 66.5 ns to 731.5 ns",
    )


WRITER = """size=$(wc -c <"$1" | tr -d ' ')
piece=$(( (size + 19) / 20 ))
i=0
while [ $i -lt 20 ]; do
    dd if="$1" bs="$piece" skip=$i count=1 2>/dev/null >>"$2"
    i=$((i + 1))
    perl -e 'select(undef, undef, undef, 0.05)'
done
: >"$3"
"""


def test_live(t):
    # Live, under the rule: while it is written (twenty pieces, 50 ms apart)
    # the tab reads it and draws it again (with what the watched folder draws
    # anyway) no more than 30 times a second; once it is not (its writer done,
    # and what it last wrote read), nothing is drawn and nothing read. Nor is
    # anything drawn before it is.
    #
    # (Time is what is tested here: the writer's pieces are paced 50 ms apart,
    # and waveframes:MS counts the frames drawn in that long of the main loop,
    # against the rule of 30 a second and against none while nothing changes.)
    W = setup(t)
    half, rest, _ = halves(t, W)
    writer = t.write("writer.sh", WRITER)
    written = t.path("written")
    fresh(t)
    shutil.copy(half, W + "/grow.vcd")
    lines = run(
        t,
        "1600x900",
        "%s;frame;waveframes:300;waveframes:500;lua:os.execute('sh %s %s %s/grow.vcd %s >/dev/null 2>&1 &');waveframes:2500;waveuntil:%s;waveframes:1000;wavedump" % (watched(W), writer, rest, W, written, written),
        W + "/grow.vcd",
    )

    def line(n):
        return lines[n - 1] if len(lines) >= n else ""

    t.check("nothing drawn before it is written to", line(2), "0 frames drawn, 0 bytes read")  # (the first: what starting up still had to draw)
    f = line(3).split()
    ok = len(f) >= 4 and int(f[0]) <= 75 and int(f[3]) > 0
    t.check("while it is written: read, at most 30 frames a second", "read, at most 30 frames a second" if ok else "%s frames, %s bytes" % (f[0] if f else "", f[3] if len(f) > 3 else ""), "read, at most 30 frames a second")
    t.check("written no more: nothing drawn, nothing read", line(4), "0 frames drawn, 0 bytes read")
    t.check("(and all of it read)", line(5), "grow.vcd: read, following, cursor 0 ps, view 0 ps to 2.772 us")


def test_empty_when_opened(t):
    # Opened while still empty (as Verilator 5.054 leaves a VCD it writes
    # until its buffer fills): waited at, not said to be no dump, and read
    # once something is written.
    W = setup(t)
    half, _, _ = halves(t, W)
    fresh(t)
    t.write("work/grow.vcd", "")
    lines = run(t, "1600x900", "%s;wavedump;lua:os.execute('cat %s >>%s/grow.vcd');watchwait;wavewait;wavedump" % (watched(W), half, W), W + "/grow.vcd")
    t.check("empty when opened: waited at, then read", J(l for l in lines if l.startswith("grow.vcd")), "grow.vcd: nothing in it yet ;; grow.vcd: read, following, cursor 0 ps, view 0 ps to 1.33 us")


def test_behind_another_tab(t):
    # Behind another tab it is not read; brought to the front, it is.
    W = setup(t)
    half, rest, _ = halves(t, W)
    t.write("work/notes.txt", "text\n")
    fresh(t)
    shutil.copy(half, W + "/grow.vcd")
    lines = run(
        t,
        "1600x900",
        "%s;open:%s/notes.txt;frame;lua:os.execute('cat %s >>%s/grow.vcd');watchwait;frame;wavewait;wavedump:load;open:%s/grow.vcd;frame;wavewait;wavedump:load" % (watched(W), W, rest, W, W),
        W + "/grow.vcd",
    )
    t.check(
        "behind another tab: read once it is on show",
        J(re.sub(r"[0-9]* bytes", "N bytes", l) for l in lines),
        "load: grow.vcd behind another tab, N bytes read, grown 0 times, read again 0 times, changed, waiting for more ;; load: grow.vcd on show, N bytes read, grown 1 times, read again 0 times, waiting for more",
    )


def test_an_fst_being_written(t):
    # An FST its writer has not closed (Icarus's, caught while it ran: its
    # header alone; Verilator's, a header of zeros): said, and read once it
    # has been (as libfst can only then).
    W = setup(t)
    for tool in ("icarus", "verilator"):
        fresh(t)
        shutil.copy(os.path.join(t.here, "wave", tool + "-writing.fst"), W + "/sim.fst")
        lines = run(t, "1600x900", "%s;wavedump;lua:os.execute('cp %s/wave/%s.fst %s/sim.fst');watchwait;wavewait;wavedump" % (watched(W), t.here, tool, W), W + "/sim.fst")
        t.check("%s: an FST still being written, then closed" % tool, J(l for l in lines if l.startswith("sim.fst")), "sim.fst: still being written ;; sim.fst: read, cursor 0 ps, view 0 ps to 2.772 us")


def code(i):
    # A VCD's identifier code for the i-th variable: printable ASCII from !.
    out = ""
    i += 1
    while i:
        i -= 1
        out += chr(33 + i % 94)
        i //= 94
    return out


def test_on_another_machine(t):
    # On another machine: read there by blit's agent, and only its lanes
    # fetched, in parts (a 5 MB one too, as the reply may be no larger than
    # 1 MB: its lanes a tenth of that); one whose lanes are larger than
    # wave.remote_fetch_mb is not shown.
    setup(t)
    T = t.path("fake")
    os.makedirs(T + "/work", exist_ok=True)
    shutil.copy(os.path.join(t.here, "wave", "verilator.vcd"), T + "/work/")
    large = ["$timescale 1ns $end", "$scope module t $end", "$var wire 1 ! a $end", "$upscope $end", "$enddefinitions $end"]
    for i in range(500000):
        large.append("#%d" % (i * 10))
        large.append("%d!" % (i % 2))
    t.write("fake/work/large.vcd", "\n".join(large) + "\n")
    t.env.update({"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": T})
    there = "ssh://box" + T + "/work/"
    t.check("another machine's dump, fetched whole", head1(run(t, "1600x900", "remotewait;frame;wavewait;wavedump", there + "verilator.vcd")), "verilator.vcd: read, cursor 0 ps, view 0 ps to 2.772 us")
    # Written again there: once blit looks again (as when a run there ends,
    # or the window comes back to the front), its time stamp asked there, it
    # is read again, the view kept.
    shutil.copy(os.path.join(t.here, "wave", "icarus.vcd"), T + "/work/run.vcd")
    subprocess.run(["touch", "-t", "202601010000", T + "/work/run.vcd"], check=True)
    lines = run(t, "1600x900", "remotewait;frame;wavewait;key:m;key:a;reload;wavewait;wavedump;lua:os.execute('cp %s/wave/icarus-rerun.vcd %s/work/run.vcd');reload;wavewait;wavedump" % (t.here, T), there + "run.vcd")
    t.check("another machine's dump written again: read again", J(l for l in lines if l.startswith("run.vcd")), "run.vcd: read, cursor 0 ps, view 0 ps to 2.772 us, markers a=0 ps(+0 ps) ;; run.vcd: read, cursor 0 ps, view 0 ps to 2.737 us, markers a=0 ps(+0 ps)")
    lines = run(t, "1600x900", "remotewait;frame;wavewait;wavedump;wavedump:load", there + "large.vcd")
    t.check("another machine's dump over 4 MB, read there", head1(lines), "large.vcd: read, cursor 0 ns, view 0 ns to 4.99999 ms")
    load = next((l for l in lines if l.startswith("load:")), "")
    got = re.search(r"(\d+) bytes read", load)
    t.check("(only its lanes fetched: a fifth of it or less)", bool(got) and 0 < int(got.group(1)) * 5 < os.path.getsize(T + "/work/large.vcd"), True)
    fetch1 = t.write("fetch1.lua", "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.wave.remote_fetch_mb = 1\n")
    lines = run(t, "1600x900", "remotewait;frame;wavewait;wavedump", there + "large.vcd", env={"BLIT_INIT": fetch1})
    t.check("one of 5 MB, its lanes under wave.remote_fetch_mb: shown", head1([l for l in lines if l.startswith("large.vcd")]), "large.vcd: read, cursor 0 ns, view 0 ns to 4.99999 ms")
    wide = ["$timescale 1ns $end", "$scope module t $end", "$var wire 32 ! n [31:0] $end", "$upscope $end", "$enddefinitions $end"]
    for i in range(300000):
        wide.append("#%d\nb%s !" % (i * 10, format(i * 2654435761 % (1 << 32), "b")))
    t.write("fake/work/wide.vcd", "\n".join(wide) + "\n")
    lines = run(t, "1600x900", "remotewait;frame;wavewait;wavedump", there + "wide.vcd", env={"BLIT_INIT": fetch1})
    t.check("one whose lanes are over wave.remote_fetch_mb, on show: shown all the same", head1([l for l in lines if l.startswith("wide.vcd")]), "wide.vcd: read, cursor 0 ns, view 0 ns to 2.99999 ms")
    # Kept open there (an agent of level 12): its lanes come as they are
    # wanted, those on show first, then the rest up to wave.remote_fetch_mb;
    # those past it only once they are on show. 64 signals of 32 bits, 6000
    # changes each: about 2 MB of lanes, 30 KB a lane.
    many = ["$timescale 1ns $end", "$scope module t $end"]
    many += ["$var wire 32 %s s%d [31:0] $end" % (code(i), i) for i in range(64)]
    many += ["$upscope $end", "$enddefinitions $end"]
    for k in range(6000):
        many.append("#%d" % (k * 10))
        many += ["b%s %s" % (format((k * 2654435761 + i * 40503) % (1 << 32), "b"), code(i)) for i in range(64)]
    t.write("fake/work/many.vcd", "\n".join(many) + "\n")
    down = ";".join(["key:j"] * 63)
    lines = run(t, "1600x500", "remotewait;frame;wavewait;wavedump;wavedump:load;%s;frame;wavewait;wavedump" % down, there + "many.vcd", env={"BLIT_INIT": fetch1})
    dumps = "\n".join(lines).split("many.vcd: ")
    first, last = dumps[1].split("\n"), dumps[-1].split("\n")
    t.check("many lanes over wave.remote_fetch_mb: the first on show, the last coming", (first[1].strip(), first[64].strip()), (">t.s0[31:0] = 00000000 hex", "t.s63[31:0] coming"))
    load = next((l for l in lines if l.startswith("load:")), "")
    got = re.search(r"(\d+) bytes read", load)
    whole = re.search(r"(\d+) bytes read", next((l for l in run(t, "1600x500", "remotewait;frame;wavewait;wavedump:load", there + "many.vcd") if l.startswith("load:")), ""))
    t.check("(less fetched than all of its lanes)", bool(got and whole) and int(got.group(1)) < int(whole.group(1)) * 0.85, True)
    t.check("the last lanes on show: come", last[64].strip(), ">t.s63[31:0] = 0026ef89 hex")
    # Another machine's FST: read there by libfst, its lanes fetched (none
    # of it written into the cache folder here).
    shutil.copy(os.path.join(t.here, "wave", "verilator.fst"), T + "/work/")
    t.check("another machine's FST, fetched and read", head1(run(t, "1600x900", "remotewait;frame;wavewait;wavedump", there + "verilator.fst")), "verilator.fst: read, cursor 0 ps, view 0 ps to 2.772 us")
    cache = t.path("cache", "waves")
    t.check("(nothing of it left here)", str(len(os.listdir(cache)) if os.path.isdir(cache) else 0), "0")
    # Another machine's .csv: an ILA capture's (told by its first bytes,
    # asked for alone as its tab opens) is fetched as any dump there is, and
    # opens as its waves, in its radixes, with its triggers and windows; any
    # other opens as text; a capture over wave.remote_fetch_mb is not shown.
    for f in ("ila_windows.csv", "ila_radix.csv"):
        shutil.copy(os.path.join(t.here, "wave", f), T + "/work/")
    t.write("fake/work/table.csv", "a,b\n1,2\n")
    with open(os.path.join(t.here, "wave", "ila_one.csv")) as f:
        big = f.read().split("\n")[:2]
    big += ["%d,%d,0,%02x,0,0,%d,0000" % (i, i, i % 256, i % 4096) for i in range(60000)]
    t.write("fake/work/big.csv", "\n".join(big) + "\n")
    t.check(
        "another machine's ILA capture: its waves, triggers, windows and radixes",
        J(run(t, "1600x900", "remotewait;frame;wavewait;key:n;wavedump", there + "ila_windows.csv")),
        "ila_windows.csv: read, cursor 33, view 0 to 1023, triggers at 32 288 544 800, windows from 256 512 768 ;; >dut.count[7:0] = 0 signed ;;  dut.wrap = 0 ;;  dut.phase[1:0] = 2 octal ;;  dut.sum[11:0] = 255 unsigned ;;  dut.sw_q[3:0] = 0000 binary",
    )
    # (Shown in two splits while it was coming: the other split's view goes, with the split.)
    t.check(
        "another machine's capture shown in two splits as it came: one wave tab",
        J(two_splits_as_it_comes(t, there)),
        "H([ila_windows.csv*] | >[ila_windows.csv*])0.50 ;; >[ila_windows.csv*]",
    )
    t.check(
        "another machine's capture in ASCII and with names",
        J(run(t, "1600x900", "remotewait;frame;wavewait;wavedump", there + "ila_radix.csv")),
        "ila_radix.csv: read, cursor 100, view 0 to 1023, triggers at 100 ;; >dut.count[7:0] = 40 hex ;;  dut.ch[7:0] = z ascii ;;  dut.pair[7:0] = H ascii ;;  dut.odd[7:0] = z ascii ;;  dut.state[2:0] = 7",
    )
    t.check("another machine's CSV that is not a capture: a table", J(run(t, "1600x900", "remotewait;frame;tablewait;wavedump;tabledump", there + "table.csv")), "no wave tab ;; table.csv 1 rows 2 cols ',' | cursor 1,1 | cols a# b# | rows 1:1,2")
    t.check("another machine's capture over 1 MB, fetched in parts", head1(run(t, "1600x900", "remotewait;frame;wavewait;wavedump", there + "big.csv")), "big.csv: read, cursor 0, view 0 to 59999")
    lines = run(t, "1600x900", "remotewait;frame;wavewait;wavedump", there + "big.csv", env={"BLIT_INIT": fetch1})
    t.check("a capture over wave.remote_fetch_mb, its lanes under it: shown", head1([l for l in lines if l.startswith("big.csv")]), "big.csv: read, cursor 0, view 0 to 59999")


def test_ila_captures(t):
    # ILA captures (tests/wave/ila.txt): their times are samples; the cursor
    # starts at the trigger; Vivado's own _TRIGGER, _WINDOW and _GAP are not
    # rows (the triggers and windows are drawn instead); the CSV form's radix
    # row is each probe's radix; the form with no radix row is not shown, and
    # why. A CSV that is not a capture opens as a table.
    W = setup(t)
    t.check(
        "an ILA capture's VCD: samples, the cursor at the trigger",
        J(run(t, "1600x900", "frame;wavewait;wavedump", W + "/ila_one.vcd")),
        "ila_one.vcd: read, cursor 100, view 0 to 1023, triggers at 100 ;; >dut.count[7:0] = 40 hex ;;  dut.wrap = 0 ;;  dut.phase[1:0] = 0 hex ;;  dut.sum[11:0] = 03f hex ;;  dut.sw_q[3:0] = 0 hex",
    )
    t.check(
        "its CSV: the same, in the radixes it gives",
        J(run(t, "1600x900", "frame;wavewait;wavedump", W + "/ila_one.csv")),
        "ila_one.csv: read, cursor 100, view 0 to 1023, triggers at 100 ;; >dut.count[7:0] = 40 hex ;;  dut.wrap = 0 ;;  dut.phase[1:0] = 0 hex ;;  dut.sum[11:0] = 63 unsigned ;;  dut.sw_q[3:0] = 0000 binary",
    )
    t.check(
        "four windows: a trigger each, n from the first, a marker",
        J(run(t, "1600x900", "frame;wavewait;key:n;key:n;key:m;key:a;wavedump", W + "/ila_windows.csv")),
        "ila_windows.csv: read, cursor 34, view 0 to 1023, markers a=34(+0), triggers at 32 288 544 800, windows from 256 512 768 ;; >dut.count[7:0] = 1 signed ;;  dut.wrap = 0 ;;  dut.phase[1:0] = 2 octal ;;  dut.sum[11:0] = 0 unsigned ;;  dut.sw_q[3:0] = 0000 binary",
    )
    t.check("the CSV form with no radix row: not shown, and why", J(run(t, "1600x900", "frame;wavewait;wavedump", W + "/ila_one-legacy.csv")), "ila_one-legacy.csv: cannot show it: no radix row (-legacy_csv_file): write it with -csv_file")
    t.write("work/table.csv", "a,b\n1,2\n")
    t.check("a CSV that is not a capture: a table", J(run(t, "1600x900", "frame;tablewait;wavedump;tabledump", W + "/table.csv")), "no wave tab ;; table.csv 1 rows 2 cols ',' | cursor 1,1 | cols a# b# | rows 1:1,2")


def test_ila_ascii_and_names(t):
    # Probes in ASCII and with names for their values (tests/wave/ila_radix.txt):
    # ASCII's start in ASCII, a character each (a byte not printable x), a
    # wider one as its lowest byte; r goes round from there; state's values
    # as written, a name or a value with none (7, in hex).
    W = setup(t)
    t.check(
        "ASCII and names: at the trigger, a byte not printable, a comma, a name",
        J(run(t, "1600x900", "frame;wavewait;wavedump;key:j;key:shift+N;wavedump;key:n;key:n;key:n;wavedump;key:j;key:j;key:j;key:n;wavedump", W + "/ila_radix.csv")),
        "ila_radix.csv: read, cursor 100, view 0 to 1023, triggers at 100 ;; >dut.count[7:0] = 40 hex ;;  dut.ch[7:0] = z ascii ;;  dut.pair[7:0] = H ascii ;;  dut.odd[7:0] = z ascii ;;  dut.state[2:0] = 7 ;; ila_radix.csv: read, cursor 97, view 0 to 1023, triggers at 100 ;;  dut.count[7:0] = 3d hex ;; >dut.ch[7:0] = x ascii ;;  dut.pair[7:0] = x ascii ;;  dut.odd[7:0] = x ascii ;;  dut.state[2:0] = 7 ;; ila_radix.csv: read, cursor 102, view 0 to 1023, triggers at 100 ;;  dut.count[7:0] = 42 hex ;; >dut.ch[7:0] = i ascii ;;  dut.pair[7:0] = , ascii ;;  dut.odd[7:0] = i ascii ;;  dut.state[2:0] = IDLE ;; ila_radix.csv: read, cursor 117, view 0 to 1023, triggers at 100 ;;  dut.count[7:0] = 51 hex ;;  dut.ch[7:0] = H ascii ;;  dut.pair[7:0] = i ascii ;;  dut.odd[7:0] = H ascii ;; >dut.state[2:0] = LOAD",
    )
    r6 = ";".join(["key:r;wavedump"] * 6)
    lines = run(t, "1600x900", "frame;wavewait;key:j;" + r6, W + "/ila_radix.csv")
    t.check(
        "r on an ASCII probe: hex, unsigned, signed, binary, octal, ASCII",
        J(l for l in lines if "dut.ch" in l),
        ">dut.ch[7:0] = 7a hex ;; >dut.ch[7:0] = 122 unsigned ;; >dut.ch[7:0] = 122 signed ;; >dut.ch[7:0] = 01111010 binary ;; >dut.ch[7:0] = 172 octal ;; >dut.ch[7:0] = z ascii",
    )
    t.check(
        "a name among ASCII's characters, names in binary, octal, signed",
        J(run(t, "1600x900", "frame;wavewait;wavedump;key:j" + ";key:n" * 8 + ";wavedump", W + "/ila_radix2.csv")),
        "ila_radix2.csv: read, cursor 20, view 0 to 1023, triggers at 20 532, windows from 512 ;; >dut.count[7:0] = 100 octal ;;  dut.ch[7:0] = z ;;  dut.pair[15:0] = 31304 signed ;;  dut.odd[11:0] = 3962 unsigned ;;  dut.state[2:0] = 111 ;; ila_radix2.csv: read, cursor 28, view 0 to 1023, triggers at 20 532, windows from 512 ;;  dut.count[7:0] = 110 octal ;; >dut.ch[7:0] = AYE ;;  dut.pair[15:0] = 16674 signed ;;  dut.odd[11:0] = 1857 unsigned ;;  dut.state[2:0] = IDLE",
    )
    # The trigger's line, in the errors' ink (red), and the cursor's, moved
    # ten samples on (n), in its own: four pixels about each.
    lines = run(t, "1600x900", "frame;wavewait;key:0" + ";key:n" * 10 + ";wavewait;wavedump:at:8,100,-1,0,4;wavedump:at:8,110,-1,0,4", W + "/ila_one.vcd")
    at = [re.sub(r"^at [-0-9,]* \| ", "", l) for l in lines if l.startswith("at ")]

    def reds(colours):
        n = 0
        for rec in colours.split(" | "):
            f = rec.split()
            if len(f) == 3:
                r, g, b = (int(x) for x in f)
                if r > g + 60 and r > b + 30:
                    n += 1
        return n

    trig = at[0] if at else ""
    cur = at[1] if len(at) > 1 else trig
    c = "red" if reds(trig) > 0 else "not red: " + trig
    c += ", the cursor not" if reds(cur) == 0 else ", the cursor red too: " + cur
    t.check("the trigger's line at sample 100: red", c, "red, the cursor not")


def test_times_in_a_terminal(t):
    # Times in a terminal, as testbenches print them (tests/wave/times.txt:
    # make/times.v under Icarus and Verilator, times.vcd Icarus's dump of the
    # same run, in 1ps): Cmd+click on one sets the wave tab's cursor there, a
    # bare number in the dump's unit, one with a unit converted. The terminal
    # is a split below the wave tab (Ctrl+`), and stays there to be clicked
    # again; a shell of the test's own prints the logs.
    W = setup(t)
    t.env["BLIT_TERM_SHELL"] = "exec env PS1='$ ' /bin/sh -i"
    below = "frame;wavewait;key:ctrl+`;frame;termwait:$;key:space"

    def clicks(log, *texts):
        """The cursor after each Cmd+click, " ;; " between."""
        s = "%s;text:cat %s/%s;key:Return;termwait:finish" % (below, W, log)
        for c in texts:
            s += ";termclick:%s;frame;wavedump" % c
        out = []
        for l in run(t, "1600x900", s, W + "/times.vcd"):
            m = re.match(r"^times.vcd: read, cursor (.*), view .*", l)
            if m:
                out.append(m.group(1))
            elif l.startswith("blit: ") or l.startswith("termclick: "):
                out.append(l)
        return J(out)

    t.check(
        "Icarus's: @ %0t, [%0t], %t, $timeformat's, Time:, $error's Time and $finish's",
        clicks("times-icarus.log", "@ 50000", "62500]", "73000 count", "93.00 ns", "94.00 ns", "0.124us", "0.129us", "128500", "131500 (1ps)"),
        "50 ns ;; 62.5 ns ;; 73 ns ;; 93 ns ;; 94 ns ;; 124 ns ;; 129 ns ;; 128.5 ns ;; 131.5 ns",
    )
    t.check(
        "Verilator's: the same, and its $finish past the dump's end, said",
        clicks("times-verilator.log", "@ 50000", "62500]", "73000 count", "93.00 ns", "0.1240us", "0.1290us]", "132ns"),
        "50 ns ;; 62.5 ns ;; 73 ns ;; 93 ns ;; 124 ns ;; 129 ns ;; blit: 132 ns is not in times.vcd (0 ps to 131.5 ns) ;; 129 ns",
    )
    # Not times: a count after "count =", a version, a rate, the word Time itself.
    t.check("not times: nothing moves", clicks("times-verilator.log", "9", "5.054", "4.249 ms/s", "Time:", "Verilog $stop"), "0 ps ;; 0 ps ;; 0 ps ;; 0 ps ;; 0 ps")
    # A path:line in the same lines is still a path (it opens the file).
    lines = run(t, "1600x900", "%s;text:cat %s/times-icarus.log;key:Return;termwait:finish;termclick:times.v:26;frame;dump" % (below, W), W + "/times.vcd")
    got = lines[-1] if lines else ""
    if re.search(r"No file.*times\.v", got) or "[times.v" in got:
        got = "a path"
    t.check("times.v:26 beside them: a path, not a time", got, "a path")
    # The wave tab behind the terminal in the same split: brought to the front.
    lines = run(t, "1600x900", "frame;wavewait;term;frame;termwait:$;text:cat %s/times-icarus.log;key:Return;termwait:finish;dump;termclick:94.00 ns;frame;dump;wavedump" % W, W + "/times.vcd")
    got = J(re.sub(r", view .*", "", l) for l in lines if l.startswith(">[") or l.startswith("times.vcd"))
    t.check("a wave tab behind: shown", got, ">[times.vcd Terminal*] ;; >[times.vcd* Terminal] ;; times.vcd: read, cursor 94 ns")
    # With no wave tab open, a time is no target: the click is a click.
    out = [l for l in t.once("term;frame;termwait:$;text:cat %s/times-icarus.log;key:Return;termwait:finish;termclick:@ 50000;frame;dump" % W, size="1600x900") if not l.startswith("[")]
    t.check("no wave tab: the click is a click", out[-1] if out else "", ">[untitled Terminal*]")
    # An ILA capture counts samples: a bare number is one, a time with a unit is none.
    lines = run(t, "1600x900", "%s;text:echo @ 300 and 5 ns;key:Return;termwait:and 5;termclick:@ 300;frame;wavedump;termclick:5 ns;frame;wavedump" % below, W + "/ila_one.vcd")
    got = J(re.sub(r", view .*", "", l) for l in lines if l.startswith("ila_one.vcd"))
    t.check("an ILA capture: @ 300 is sample 300, 5 ns nothing", got, "ila_one.vcd: read, cursor 300 ;; ila_one.vcd: read, cursor 300")


def uart_vcd(text, baud_ns=1000):
    """A dump of tb.tx carrying `text` as UART (8N1, a bit each baud_ns ns), and a clock beside it."""
    out = ["$timescale 1ns $end", "$scope module tb $end", "$var wire 1 ! tx $end", "$var wire 1 \" clk $end", "$upscope $end", "$enddefinitions $end", "#0", "1!", "0\""]
    t = 2000
    for ch in text.encode():
        bits = [0] + [(ch >> k) & 1 for k in range(8)] + [1]
        for b in bits:
            out += ["#%d" % t, "%d!" % b]
            t += baud_ns
        t += 2 * baud_ns
    out += ["#%d" % t, "1\""]
    return "\n".join(out) + "\n"


def test_decoders(t):
    # Protocol decoders (src/editor/wavedecode.hpp; tests/wavedecode_test.cpp has
    # each protocol's bits): "Waves: decode a protocol…" picks one, offers a
    # line with the signals guessed (the row chosen's), and adds a row of
    # its transactions (a box a byte, a line while idle) at the end, in a
    # scope "decoded". The decoder is kept with the view and decodes again
    # when the dump is opened again; dd on its row removes it.
    W = setup(t)
    t.write("work/uart.vcd", uart_vcd("Hi"))
    vcd = W + "/uart.vcd"
    decode = "frame;wavewait;command:Waves: decode a protocol…;findwait;text:UART;findwait;key:Return;text:uart rx=tb.tx baud=1M;key:Return;settle"
    lines = run(t, "1600x900", decode + ";wavedump;key:j;key:j;key:n;wavedump;key:n;key:n;wavedump", vcd)
    rows = [l for l in lines if "decoded." in l]
    t.check("the decoded row, idle at the start", rows[0] if rows else "", " decoded.uart:tx = ")
    t.check("its first byte", rows[1] if len(rows) > 1 else "", ">decoded.uart:tx = 0x48 'H'")
    t.check("its second", rows[2] if len(rows) > 2 else "", ">decoded.uart:tx = 0x69 'i'")
    t.check("kept with the view", "kept" if '"uart rx=tb.tx baud=1M"' in t.kept_view("waves", W + "/uart") else "not kept", "kept")
    lines = run(t, "1600x900", "frame;wavewait;settle;wavedump", vcd, keep=True)
    t.check("decoded again when opened again", re.sub(r" = .*", "", row(lines, r"decoded\.")), " decoded.uart:tx")
    # (a frame after dd: the view is kept as a frame draws it, and a run that
    # quit before the next frame left the decoder in what was kept)
    lines = run(t, "1600x900", "frame;wavewait;settle;key:j;key:j;key:d;key:d;frame;wavedump", vcd, keep=True)
    t.check("dd on its row: gone", row(lines, r"decoded\."), "")
    t.check("and the decoder with it", "kept" if "decoders" in t.kept_view("waves", W + "/uart") else "gone", "gone")
    # A line that cannot be decoded: said, and no row.
    lines = run(t, "1600x900", decode.replace("baud=1M", "baud=1000M"), vcd)
    t.check("a baud rate too fast for the dump: said", "said" if any("shorter than two of the dump's time units" in l for l in lines) else J(lines), "said")


def test_two_decoders_at_once(t):
    # Decoders work off the main loop, one after the other: a second one
    # added before the first has its row, and both come.
    W = setup(t)
    t.write("work/uart.vcd", uart_vcd("Hi"))
    pick = "command:Waves: decode a protocol…;findwait;text:UART;findwait;key:Return;text:uart rx=tb.tx baud=%s;key:Return;"
    lines = run(t, "1600x900", "frame;wavewait;" + pick % "1M" + pick % "2M" + "settle;wavedump", W + "/uart.vcd")
    t.check("both rows", [re.sub(r" = .*", "", l).strip(" >") for l in lines if "decoded." in l], ["decoded.uart:tx", "decoded.uart:tx#2"])


FAKE_WLF2VCD = """#!/bin/sh
# wlf2vcd FILE -o OUT, as a stand-in: where it writes is said, half of it
# written, and the rest once the file of $WLF_HOLD is there, if it is set.
echo "$3" > "$WLF_SAID.part"
echo half > "$3"
mv "$WLF_SAID.part" "$WLF_SAID"
while [ -n "$WLF_HOLD" ] && [ ! -e "$WLF_HOLD" ]; do sleep 0.05; done
cp "$1" "$3"
"""


def test_questa_wlf(t):
    # Questa's .wlf, through its wlf2vcd (a stand-in: the .wlf is a VCD),
    # here and on another machine: read, and nothing of it left. Closed while
    # wlf2vcd is at it: at once, wlf2vcd ended, and nothing left either.
    setup(t)
    T = t.path("fake")
    t.write("bin/wlf2vcd", FAKE_WLF2VCD, 0o755)
    os.makedirs(T + "/work", exist_ok=True)
    shutil.copy(os.path.join(t.here, "wave", "verilator.vcd"), T + "/work/sim.wlf")
    said = t.path("said")
    t.env.update({"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": T, "PATH": t.path("bin") + ":" + os.environ["PATH"], "WLF_SAID": said})

    def left():
        """What is left of where it wrote: the file, and the folder made for it there."""
        with open(said) as f:
            at = f.read().strip()
        return [p for p in (at, os.path.dirname(at)) if os.path.exists(p) and (p == at or os.path.basename(p).startswith("tmp."))]

    for what, file, wait in (("here", T + "/work/sim.wlf", "frame;"), ("another machine's", "ssh://box" + T + "/work/sim.wlf", "remotewait;frame;")):
        b = t.blit(file, size="1600x900")
        try:
            lines = [l for l in b(wait + "wavewait;wavedump") if not l.startswith("[")]
            t.check(what + ": read", head1(lines), "sim.wlf: read, cursor 0 ps, view 0 ps to 2.772 us")
            drive.wait_for(lambda: not left())
            t.check(what + ": nothing left", left(), [])
        finally:
            b.close()
        os.remove(said)
        b = t.blit(file, size="1600x900", env={"WLF_HOLD": t.path("never")})
        try:
            b(wait + "frame")
            drive.wait_for(lambda: os.path.exists(said))
            t.check(what + ": closed under way, at once", b.last("clock;key:cmd+w;frame;within:500"), "within 500 ms")
            drive.wait_for(lambda: not left())
            t.check(what + ": closed under way, nothing left", left(), [])
        finally:
            b.close()
        os.remove(said)


def test_spectrum(t):
    # "Waves: spectrum of the row": the FFT of a real (or a bus) over the
    # view, in a table tab of its own, plotted (levels in dB against Hz),
    # its peak said.
    import math

    out = ["$timescale 1us $end", "$scope module tb $end", "$var real 64 ! adc $end", "$upscope $end", "$enddefinitions $end"]
    for i in range(4000):
        out += ["#%d" % (i * 10), "r%.6f !" % math.sin(2 * math.pi * 2500 * i * 10e-6)]
    p = t.write("adc.vcd", "\n".join(out) + "\n")
    lines = [l for l in t.once("frame;wavewait;command:Waves: spectrum of the row;tablewait;frame;dump", p, size="1600x900") if not l.startswith("[")]
    said = [l for l in lines if "Spectrum of" in l]
    t.check("its peak said", re.sub(r"(\d+)\.\d+ Hz", r"\1 Hz", re.sub(r" at .*", "", said[0])) if said else J(lines), "blit: Spectrum of tb.adc: peak 2500 Hz")
    t.check("in a table tab of its own", "tab" if any("Spectrum: adc" in l for l in lines) else J(lines), "tab")
    # Its changes evenly spaced, samples: an ADC's figures from them.
    t.check("an ADC's figures", re.sub(r"[-\d.]+ (dB|bits)", r"N \1", re.sub(r".*?; ", "", said[0], count=1)) if said else J(lines),
            "SNR N dB, THD N dB, SINAD N dB, SFDR N dB, ENOB N bits (a tone of 2500 Hz, 2048 samples at 100000 Hz)")


def test_logic_captures(t):
    # A logic analyser's capture opened as waves: a Saleae export (its
    # channels, times in seconds from the first) and a sigrok session
    # (tests/wavedecode_test.cpp reads one made by hand).
    p = t.write("logic.csv", "Time [s],Channel 0,Channel 1\n0.000000,1,0\n0.000001,0,0\n0.000002,0,1\n0.000003,1,1\n")
    lines = [l for l in t.once("frame;wavewait;wavedump", p, size="1600x900") if not l.startswith("[")]
    t.check("a Saleae export: its waves", J(lines[:3]), "logic.csv: read, cursor 0 ps, view 0 ps to 3 us ;; >capture.Channel_0 = 1 ;;  capture.Channel_1 = 0")


def virtual_vcd():
    """clk rising at 5, 15, 25, 35; a high from 12 to 32; b high from 20; n counting at each rising edge."""
    out = ["$timescale 1ns $end", "$scope module tb $end", "$var wire 1 ! clk $end", "$var wire 1 \" a $end", "$var wire 1 # b $end",
           "$var wire 4 $ n [3:0] $end", "$upscope $end", "$enddefinitions $end", "#0", "0!", "0\"", "0#", "b0000 $"]
    n = 0
    for at in range(5, 45, 5):
        out.append("#%d" % at)
        rising = at % 10 == 5
        out.append(("1" if rising else "0") + "!")
        if rising:
            n += 1
            out.append("b{0:04b} $".format(n))
    for at, c in ((12, "1\""), (20, "1#"), (32, "0\"")):
        out.append("#%d" % at)
        out.append(c)
    # (in time order: a VCD's times only go forwards)
    times, cur = {}, None
    body = out[8:]
    for l in body:
        if l.startswith("#"):
            cur = int(l[1:])
            times.setdefault(cur, [])
        else:
            times[cur].append(l)
    head = out[:8]
    for at in sorted(times):
        head.append("#%d" % at)
        head += times[at]
    return "\n".join(head) + "\n"


def test_virtual_signals(t):
    # "Waves: add a signal from an expression…" (e): a row made from an
    # expression over the dump's signals, in a scope "virtual": evaluated
    # wherever what it reads changes, or sampled at a clock's edges with
    # prev() the sample before; kept with the view, made again when the
    # dump is opened again.
    W = setup(t)
    t.write("work/virt.vcd", virtual_vcd())
    vcd = W + "/virt.vcd"
    add = "frame;wavewait;key:j;key:e;text:%s;key:Return;settle"
    step = ";key:j;key:j;key:j;wavedump;key:n;wavedump;key:n;wavedump"
    def values(lines):
        return [re.sub(r" in accent$", "", row(lines[i:], r"virtual\.")) + " @" + re.search(r"cursor (\d+)", l).group(1)
                for i, l in enumerate(lines) if l.startswith("virt.vcd: read")]
    lines = run(t, "1600x900", add % "both = a && b" + step, vcd)
    t.check("combinational: wherever a or b changes", values(lines), [">virtual.both = 0 @0", ">virtual.both = 1 @20", ">virtual.both = 0 @32"])
    lines = run(t, "1600x900", add % "rose = a && !prev(a) @ posedge clk" + step + ";key:n;wavedump", vcd)
    t.check("sampled at the clock's rising edges, prev() the sample before: a's rise, one cycle long",
            values(lines), [">virtual.rose =  @0", ">virtual.rose = 0 @5", ">virtual.rose = 1 @15", ">virtual.rose = 0 @25"])
    text = t.kept_view("waves", W + "/virt")
    t.check("kept with the view, its names written whole", "kept" if "virtual rose = tb.a && !prev(tb.a) @ posedge tb.clk" in text else text, "kept")
    lines = run(t, "1600x900", "frame;wavewait;settle;wavedump", vcd, keep=True)
    t.check("made again when the dump is opened again", re.sub(r" = .*", "", row(lines, r"virtual\.")), " virtual.rose")
    lines = run(t, "1600x900", add % "wide = n + 1" + ";key:j;key:j;key:j;key:n;key:n;wavedump", vcd)
    t.check("a bus: as wide as what it reads", row(lines, r"virtual\."), ">virtual.wide[3:0] = 3 hex in accent")
    # In a generate block: a path no Verilog name can be, kept and made again.
    t.write("work/gen.vcd", virtual_vcd().replace("module tb", "begin g[0]"))
    lines = run(t, "1600x900", add % "both = a && b" + step, W + "/gen.vcd")
    t.check("in a generate block: made", "Not" in J(lines), False)
    lines = run(t, "1600x900", "frame;wavewait;settle;wavedump", W + "/gen.vcd", keep=True)
    t.check("and again when the dump is opened again", re.sub(r" = .*", "", row(lines, r"virtual\.")), " virtual.both")
    lines = run(t, "1600x900", add % "bad = nosuch + 1" + ";finddump", vcd)
    t.check("a name the dump has not: said, and no row", ("said" if any("Not made" in l and "nosuch" in l for l in lines) else J(lines)), "said")


def test_look_for_a_wide_value(t):
    # f: signals wider than 64 bits compared whole, ~ of one bit one bit, and a
    # select by the range the signal is declared with; a bit that is not there is said.
    W = setup(t)
    top = "1" + "0" * 99
    t.write("work/wide.vcd", "$timescale 1ns $end\n$scope module tb $end\n$var wire 100 ! d [99:0] $end\n$var wire 8 \" addr [9:2] $end\n$var wire 1 # rst_n $end\n$upscope $end\n$enddefinitions $end\n"
            '#0\nb0 !\nb0 "\n1#\n#10\nb%s !\n#20\nb1 "\n#30\n0#\n#40\n1#\n' % top)
    def look(text):
        lines = run(t, "1600x900", "frame;wavewait;key:j;key:f;text:%s;key:Return;settle;wavedump;finddump" % text, W + "/wide.vcd")
        return re.search(r"cursor (\d+)", J(l for l in lines if l.startswith("wide.vcd: read"))).group(1), J(lines)
    t.check("bit 99 of 100", look("d[99]")[0], "10")
    t.check("all 100 bits", look("d != 0")[0], "10")
    t.check("~rst_n: while it is low alone", look("~rst_n")[0], "30")
    t.check("addr[2] of [9:2]", look("addr[2]")[0], "20")
    at, said = look("addr[0]")
    t.check("a bit that is not there: said, the cursor stays", (at, "has no [0]: it is [9:2]" in said), ("0", True))


ORIGIN = 1_766_000_000_000_000_000  # (a time origin in Unix ns: December 2025)


def time_vcd(origin, changes, end):
    """A dump of one signal, top.sig, toggling at each of `changes` (ns), to
    `end`; its time 0 at `origin` by the wall clock, if one is given."""
    text = "$timescale 1ns $end\n"
    if origin is not None:
        text += "$comment blit time origin unix_ns=%d $end\n" % origin
    text += "$scope module top $end\n$var wire 1 ! sig $end\n$upscope $end\n$enddefinitions $end\n#0\n0!\n"
    v = 0
    for c in changes:
        v ^= 1
        text += "#%d\n%d!\n" % (c, v)
    return text + "#%d\n" % end


def test_time_bus(t):
    # The time bus (apptimebus.cpp, timebus.hpp): two dumps whose VCDs say
    # when their time 0 was by the wall clock (b's 5 us after a's) share one
    # time cursor: a's moved by hand moves b's to the same moment. A
    # simulation's dump states none: it stays where it is until it is
    # aligned with the shared cursor (once: its offset), then follows; aligned
    # again at another place (unlinked meanwhile, so that it can be moved
    # alone), its drift is fitted too; cleared, it is its own again.
    W = setup(t)
    t.write("work/a.vcd", time_vcd(ORIGIN, [5100, 6000, 8100], 10000))
    t.write("work/b.vcd", time_vcd(ORIGIN + 5000, [50, 100, 2000, 3000], 4000))
    t.write("work/sim.vcd", time_vcd(None, [100, 1000, 3000], 5000))
    fresh(t)
    b = t.blit(W + "/a.vcd", W + "/b.vcd", W + "/sim.vcd", size="1600x900")
    try:
        def cursor(name):
            return re.sub(r", view .*", "", head1(b("open:%s/%s;frame;wavewait;wavedump" % (W, name))))

        def bus():
            return [re.sub(r"[0-9]{19}", lambda m: "O%+d" % (int(m.group(0)) - ORIGIN), re.sub(r", shows -?[0-9]+$", "", l)) for l in b.last("timebusdump").split(" ;; ")]

        b("frame;wavewait")
        for name in ("a.vcd", "b.vcd", "sim.vcd"):
            cursor(name)
        t.check("each joins the bus: the two that say when they began, linked", bus(),
                ["no cursor", "a.vcd: linked, known, offset O+0, drift 0.000 ppm, pairs 0", "b.vcd: linked, known, offset O+5000, drift 0.000 ppm, pairs 0",
                 "sim.vcd: unlinked, offset 0, drift 0.000 ppm, pairs 0"])
        b("open:%s/a.vcd;frame;wavewait;key:j;key:n;frame" % W)
        t.check("a's cursor moved by hand: the shared cursor", bus()[0], "cursor O+5100 from a.vcd")
        t.check("b's follows, in its own time", cursor("b.vcd"), "b.vcd: read, cursor 100 ns")
        t.check("the simulation's stays where it was: its time is its own", cursor("sim.vcd"), "sim.vcd: read, cursor 0 ns")
        align = "command:Align this tab's time with the shared cursor"
        got = b("open:%s/sim.vcd;frame;key:j;key:n;%s;frame" % (W, align))
        t.check("aligned: its 100 ns is a's 5100", [l for l in got if l.startswith("blit:")][-1:],
                ["blit: Lined up with the shared cursor (1 place: align again somewhere else to fit its drift too)"])
        b("open:%s/a.vcd;frame;key:n;frame" % W)
        t.check("aligned once, it follows: a at 6000 ns, it at 1000", cursor("sim.vcd"), "sim.vcd: read, cursor 1 us")
        b("open:%s/sim.vcd;frame;command:Link this tab's time cursor (on or off);key:n;frame" % W)
        t.check("unlinked, moved alone: the shared cursor stays", bus()[0], "cursor O+6000 from a.vcd")
        b("open:%s/a.vcd;frame;key:n;frame" % W)
        t.check("and it does not follow", cursor("sim.vcd"), "sim.vcd: read, cursor 3 us")
        b("open:%s/sim.vcd;frame;%s;frame" % (W, align))
        t.check("aligned again (its 3000 ns at a's 8100): its drift fitted", bus()[3], "sim.vcd: linked, known, offset O+4997, drift 34482.759 ppm, pairs 2, at 3000")
        b("open:%s/a.vcd;frame;key:shift+N;frame" % W)
        t.check("a back at 6000 ns: it at 970, its clock slower", cursor("sim.vcd"), "sim.vcd: read, cursor 970 ns")
        t.check("b at 1000", cursor("b.vcd"), "b.vcd: read, cursor 1 us")
        b("open:%s/sim.vcd;frame;command:Clear this tab's time alignment;frame" % W)
        t.check("cleared: its own again", bus()[3], "sim.vcd: unlinked, offset 0, drift 0.000 ppm, pairs 0, at O+6000")
        got = b("command:Show the time bus;frame;dump")
        t.check("Show the time bus: a page of each tab's clock", "shown" if any("Docs: The time bus" in l for l in got) else got, "shown")
    finally:
        b.close()
