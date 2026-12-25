"""Live results in notes (src/editor/noteresult.hpp, src/app/appnoteresults.cpp):
a ```result block in a note shows the newest build, test run, plot or
stretch of a waveform it names, with the run it came from, and another as
soon as there is one; one frozen at a run stays; a note opened where the
project is not shows what was saved with the notes, and says so; nothing is
run by a note that is opened, shown or exported. The blocks put into a note
and copied for one from what is on show. (The reading itself, for every kind
and what goes wrong: tests/noteresult_test.cpp; test runners' output:
tests/testtally_test.cpp.)

The programs a project runs here are sh scripts that say what CTest and a
compiler would, and count each time they are run.
"""

import os
import re
import shutil
import sys

import drive

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\n"
SHOW = "frame;mdpreview;frame;mdwait;mddump"
# The file's first and last places, by the machine's keys for them.
HOME, END = ("key:cmd+Up;", "key:cmd+Down;") if sys.platform == "darwin" else ("key:ctrl+Home;", "key:ctrl+End;")
WAVE = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "wave", "icarus.vcd")

TASKS = """{ "tasks": [
  { "label": "Build firmware", "command": "sh build.sh" },
  { "label": "Unit tests", "command": "sh test.sh" } ] }
"""
BUILD = "echo run >> ran\nmkdir -p build\nhead -c $(cat size) /dev/zero > build/fw\nchmod +x build/fw\n"
TEST = """echo run >> ran
printf '%s%% tests passed, %s tests failed out of 4\\n\\n' $(cat tests)
[ "$(cut -d' ' -f2 tests)" = 0 ] && exit 0
printf 'The following tests FAILED:\\n\\t  3 - lexer (Failed)\\n'
exit 8
"""


def setup(t):
    """The project, the notes, and init.lua's settings: the notes folder."""
    p = t.path("lab/cpu")
    t.write("lab/cpu/.blit/tasks.json", TASKS)
    t.write("lab/cpu/.blit/run.json", '{ "configurations": [ { "name": "fw", "program": "build/fw" } ] }\n')
    t.write("lab/cpu/build.sh", BUILD)
    t.write("lab/cpu/test.sh", TEST)
    t.write("lab/cpu/size", "11000")
    t.write("lab/cpu/tests", "75 1")
    t.write("lab/cpu/main.c", "int main(void) { return 0; }\n")
    d = t.path("Notes")
    os.makedirs(d, exist_ok=True)
    t.init(INIT + 'blit.opt.notes.folder = "%s"\n' % d)
    return p, d


def code(t, p, script, **kw):
    """A code window on the project."""
    return t.once("workdir:%s;frame;" % p + script, os.path.join(p, "main.c"), **kw)


def notes(t, *args, **kw):
    """The Notes window."""
    t.env["BLIT_INSTANCE_SOCKET"] = t.path("s")
    return t.blit(args=["--notes", *args], **kw)


def text(out):
    """A preview's rows as one text, however wide it was, its frames' edges left out."""
    return " ".join(" ".join(out).replace("\u258f", " ").split())


def ran(p):
    try:
        with open(os.path.join(p, "ran")) as f:
            return len(f.readlines())
    except OSError:
        return 0


def read(path):
    with open(path) as f:
        return f.read()


def test_runs(t):
    # A build and a test run made in a code window; the note shows both,
    # another when one is made while it is open, and runs neither.
    p, d = setup(t)
    code(t, p, "buildrun:Build firmware;buildwait;settle;buildrun:Unit tests;buildwait;settle")
    t.check("both ran", ran(p), 2)
    note = t.write("Notes/Lab.md", "# Lab\n\n```result\nbuild: %s\ntask: Build firmware\n```\n\n```result\ntest: %s\n```\n\nAfter\n" % (p, p))
    b = notes(t, d, note, size="1500x1100")
    got = text(b(SHOW))
    t.check("the build", re.search(r"Build firmware \u2713 ok, [0-9.]+ (?:µs|ms|s)", got) is not None, True)
    t.check("the program's size", re.search(r"fw: 10\.7 KB", got) is not None, True)
    t.check("the tests, and the one that failed", re.search(r"Unit tests \u2717 3 passed, 1 failed, [0-9.]+ (?:µs|ms|s)", got) is not None and "lexer" in got, True)
    t.check("which run: the newest, frozen by a link", got.count("The newest run \u00b7 Freeze"), 2)
    t.check("what is after them", got.endswith("After"), True)
    # Run again meanwhile, by another blit.
    t.write("lab/cpu/size", "12024")
    t.write("lab/cpu/tests", "100 0")
    code(t, p, "buildrun:Build firmware;buildwait;settle;buildrun:Unit tests;buildwait;settle")
    came = drive.wait_for(lambda: "4 passed" in text(b("settle;frame;mdwait;mddump")) and "11.7 KB" in text(b("mddump")))
    t.check("the newer ones, by themselves", came, True)
    t.check("against the one before", "11.7 KB (+1 KB)" in text(b("mddump")), True)
    t.check("the note says what it said", read(note).count("```result"), 2)
    t.check("nothing was run by the note", ran(p), 4)
    b.close()


def test_elsewhere(t):
    # The notes on a machine the project is not on: the copy that was
    # saved, marked; and with no copy, that there is none.
    p, d = setup(t)
    code(t, p, "buildrun:Build firmware;buildwait;settle")
    note = t.write("Notes/Lab.md", "```result\nbuild: %s\n```\n" % p)
    b = notes(t, d, note, size="1500x900")
    b(SHOW)
    b.close()
    t.check("kept beside the notes", [re.sub(r"[0-9a-f]{12}", "#", n) for n in os.listdir(os.path.join(d, "attachments/results"))], ["build-cpu-#.json"])
    shutil.move(p, t.path("lab/away"))
    b = notes(t, d, note, size="1500x900")
    got = text(b(SHOW))
    t.check("what was saved", re.search(r"Build firmware \u2713 ok, [0-9.]+ (?:µs|ms|s)", got) is not None, True)
    t.check("marked as saved, and why", "Saved copy: the project's folder is not on this machine" in got, True)
    b.close()
    b = notes(t, d, t.write("Notes/Other.md", "```result\ntest: %s\n```\n" % p), size="1500x900")
    got = text(b(SHOW))
    t.check("one never read here", "the project's folder is not on this machine" in got and "Saved copy" not in got, True)
    t.check("not made by asking", os.path.exists(p), False)
    b.close()
    # The PDF of it says the same.
    b = t.blit(note)
    b("frame;command:Export to PDF;docwait;messagewait:Exported Lab.pdf;frame")
    t.check("exported", os.path.exists(os.path.join(d, "Lab.pdf")), True)
    b.close()
    t.check("nothing was run", ran(t.path("lab/away")), 1)


def test_frozen(t):
    # A click on Freeze writes the run into the block; the next run leaves
    # it, and says there is a newer one; followed again from the list.
    p, d = setup(t)
    code(t, p, "buildrun:Build firmware;buildwait;settle")
    block = "```result\nbuild: %s\n```\n" % p
    note = t.write("Notes/Lab.md", "Text\n\n" + block)
    b = notes(t, d, note, size="1500x900")
    out = b(SHOW.replace("mddump", "mdlooks"))
    link = re.search(r">(result:freeze:2:\d+)", "\n".join(out))
    t.check("a link for this run", link is not None, True)
    b("mdclick:%s;settle;mdwait;frame" % link.group(1))
    left, right = "command:Go to the split on the left;frame;", "command:Go to the split on the right;frame;"
    b(left + "save;settle")
    t.check("the block names it", re.fullmatch(r"Text\n\n```result\nbuild: \S+\nrun: \d{4}-\d\d-\d\d \d\d:\d\d:\d\d [+-]\d{4}\n```\n", read(note)) is not None, True)
    t.check("said", "Frozen at this run" in text(b(right + "mdwait;mddump")), True)
    t.write("lab/cpu/size", "12024")
    code(t, p, "wait:1100;buildrun:Build firmware;buildwait;settle")
    came = drive.wait_for(lambda: "there is a newer one" in text(b("settle;frame;mdwait;mddump")))
    got = text(b("mddump"))
    t.check("a newer one: said, not shown", came and "10.7 KB" in got and "11.7 KB" not in got, True)
    out = b(left + END + "key:Up;key:Up;command:Freeze a live result at a run\u2026;noteswait;frame;finddump")
    t.check("the runs there are", len(re.findall(r"ok, [0-9.]+ (?:µs|ms|s)", "\n".join(out))), 2)
    b("key:Return;settle;frame;save;settle")
    t.check("the newest followed again", read(note), "Text\n\n" + block)
    b(HOME + "command:Freeze a live result at a run\u2026;noteswait;frame")
    t.check("the cursor in none: said", any("nothing said" in l for l in b("messagewait:Put the cursor in a note's")), False)
    b.close()


def live(out):
    """A notelivedump's text, its frames' edges left out."""
    return text(l.removeprefix("  | ") for l in out)


def test_edited(t):
    # The note where it is edited, no preview open: its results drawn in the
    # place of their blocks, another as soon as there is one; a click on
    # Freeze writes the run, with the cursor left where it was; the block's
    # own lines while the cursor is in it.
    p, d = setup(t)
    code(t, p, "buildrun:Build firmware;buildwait;settle;buildrun:Unit tests;buildwait;settle")
    csv = t.write("lab/load.csv", "time,temp\n0,20\n1,22\n2,21\n")
    block = "```result\nbuild: %s\ntask: Build firmware\n```\n" % p
    note = t.write("Notes/Lab.md", "Text\n\n```result\ntest: %s\n```\n\n%s\n```result\nplot: %s\n```\n" % (p, block, csv))
    b = notes(t, d, note, size="1500x1300")
    dump = "settle;frame;mdwait;frame;mdwait;frame;notelivedump"
    out = b("frame;" + dump)
    got = live(out)
    t.check("the tests and the build", (re.search(r"Unit tests \u2717 3 passed, 1 failed", got) is not None, re.search(r"Build firmware \u2713 ok, [0-9.]+ (?:µs|ms|s)", got) is not None), (True, True))
    t.check("the plot, drawn", ("temp over time, 3 rows" in got, "{diagram}" in got), (True, True))
    t.check("no block's own lines", "```" in got or "build: " in got, False)
    t.write("lab/cpu/size", "12024")
    code(t, p, "buildrun:Build firmware;buildwait;settle")
    t.check("the newer one, by itself", drive.wait_for(lambda: "11.7 KB (+1 KB)" in live(b(dump))), True)
    # The row the build's Freeze is on: the rows of the lines before it, and those of its own.
    row, at, inside = 0, None, False
    for l in b("notelivedump"):
        m = re.match(r"(\d+)\+(\d+): (.*)", l)
        if m and int(m.group(2)) == 0:
            continue
        if not m and not l.startswith("  | "):
            continue
        row += 1
        inside = int(m.group(1)) == 7 if m else inside
        said = m.group(3).removeprefix("| ") if m else l[4:]
        if inside and "Freeze" in said:
            at = (row, said.index("Freeze") + 2)
    t.check("its Freeze", at is not None, True)
    out = b("clickat:%d,%d;release;%s;save;settle;frame;statusdump" % (*at, dump))
    t.check("the run written in that block", re.sub(r"run: \d{4}-\d\d-\d\d \d\d:\d\d:\d\d [+-]\d{4}", "run: #", read(note)).count(block.replace("\n```\n", "\nrun: #\n```\n")), 1)
    t.check("said", "Frozen at this run \u00b7 Follow the newest" in live(out), True)
    t.check("the cursor where it was", "Ln 1, Col 1" in out[-1], True)
    out = b(4 * "key:Down;" + dump)
    t.check("the cursor in one: as it is written", ("= test: " in " ".join(out), "Unit tests" in live(out)), (True, False))
    b("command:Live note editing (on or off);" + dump)
    b.close()
    t.check("nothing was run by the note", ran(p), 3)


def test_put_in(t):
    # Chosen from the projects opened lately, and put where the cursor is;
    # in a code window, what is on show copied for a note.
    p, d = setup(t)
    code(t, p, "buildrun:Unit tests;buildwait;settle")
    t.write("recent", "d\t%s\nd\t%s\n" % (p, t.path("gone")))
    note = t.write("Notes/Lab.md", "Text\n")
    b = notes(t, d, note, size="1500x900")
    out = b("frame;command:Embed a live result\u2026;noteswait;frame;finddump")
    t.check("the project's results", any(re.search(r"cpu: Unit tests \(test\), exit 8", l) for l in out), True)
    b("text:unit tests;frame;key:Return;settle;frame;save;settle")
    t.check("after the line the cursor is on", re.sub(r"(test: )\S*(lab/cpu)", r"\1\2", read(note)), "Text\n\n```result\ntest: lab/cpu\ntask: Unit tests\n```\n")
    t.check("and shown", "3 passed, 1 failed" in text(b(SHOW)), True)
    b.close()
    csv = t.write("lab/load.csv", "time,temp,load\n0,20,1\n1,22,3\n2,21,2\n")
    t.env.pop("BLIT_INSTANCE_SOCKET", None)
    copy = "command:Embed a live result\u2026;noteswait;frame;key:Return;settle;frame;"
    out = t.write("lab/out.txt", "")
    into = "open:%s;frame;key:cmd+V;frame;save;settle" % out
    b = t.blit(csv, size="1500x900")
    b("frame;settle;frame;" + copy + into)
    got = read(out)
    t.check("a table's plot", re.search(r"```result\W+plot: \S*lab/load.csv\W+```", got) is not None, True)
    b.close()
    dump = shutil.copy(WAVE, t.path("lab/tb.vcd"))
    b = t.blit(dump, size="1500x900")
    t.write("lab/out.txt", "")
    b("frame;wavewait;frame;" + copy + into)
    got = read(out)
    t.check("the signals on show, and the time", "waves: " in got and "signal: tb." in got and re.search(r"from: \d+.*\W+to: \d+", got) is not None, True)
    b.close()


def test_files(t):
    # A plot and waves drawn in the note; the file written again: the plot
    # is another; a file that is wrong: said, the copy kept.
    p, d = setup(t)
    csv = t.write("lab/load.csv", "time,temp,load\n0,20,1\n1,22,3\n2,21,2\n")
    dump = shutil.copy(WAVE, t.path("lab/tb.vcd"))
    note = t.write("Notes/Lab.md", "```result\nplot: %s\nx: time\ny: temp\n```\n\n```result\nwaves: %s\nsignal: tb.count (unsigned)\nsignal: tb.clk\nto: 50 ns\n```\n\n```result\nplot: %s\n```\n" % (csv, dump, t.path("lab/none.csv")))
    b = notes(t, d, note, size="1500x1300")
    out = b(SHOW)
    got = text(out)
    t.check("the plot and the waves drawn", len([l for l in out if "picture: diagram:" in l]), 2)
    t.check("what they are", "load.csv \u00b7 temp over time, 3 rows" in got and "0 ps to 50 ns, in tb" in got, True)
    t.check("a file that is not there", "the file is not on this machine" in got, True)
    with open(csv, "a") as f:
        f.write("3,25,1\n")
    t.check("written again: another", drive.wait_for(lambda: "temp over time, 4 rows" in text(b("settle;frame;mdwait;mddump"))), True)
    t.write("lab/load.csv", "time,load\n0,1\n")
    t.check("a column gone: said, over the copy", drive.wait_for(lambda: 'Saved copy: there is no column "temp" in it' in text(b("settle;frame;mdwait;mddump"))), True)
    t.check("(the copy)", "temp over time, 4 rows" in text(b("mddump")), True)
    b.close()
