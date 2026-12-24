"""The engineering scratchpad: a page of calculations beside the code, each
line worked out as it is typed, what does not go together said at its line,
the presets, and an answer put in the code.

`calcdump` prints the page in front: LINE: ANSWER, or LINE! WHAT IS WRONG.
"""

import drive

BASE = 'blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.restore = false\nblit.opt.editor.modal = false\n'
OPEN = "command:Calculator\u2026;frame"
ADD = "command:Add a calculation (divider, filter, trace, power)\u2026"
PUT = "command:Put the scratchpad line's answer in the code\u2026"


def run(t, script, *files, page=None):
    """What a script prints, the scratchpad kept in the test's own folder
    (`page`: with this text in it already)."""
    t.init(BASE)
    if page is not None:
        t.write("pad/scratchpad.calc", page)
    return t.once("frame;" + script, *files, size="1200x700", env={"BLIT_SCRATCH_DIR": t.path("pad")})


def last(t, script, *files, page=None):
    out = run(t, script, *files, page=page)
    return out[-1] if out else ""


def kept(t):
    with open(t.path("pad/scratchpad.calc"), encoding="utf-8") as f:
        return f.read()


def test_opens_beside_the_code(t):
    code = t.write("a.c", "int x = ;\n")
    out = run(t, OPEN + ";text:1 V + 1 mV;frame;calcdump;lsptext;layoutdump", code)
    t.check("the old calculator command: a page in a split beside the file", [(list(s.tabs), s.keys) for s in drive.Layout(out).splits], [(["a.c"], False), (["scratchpad.calc"], True)])
    t.check("worked out as it is typed", out[0], "4: 1.001 V")
    t.check("a file of its own, with a word on what it is", out[1].startswith("# Scratchpad: each line is worked out"), True)
    t.check("opened again: the same page, a line more", last(t, OPEN + ";text:1 A;frame;" + OPEN + ";text:2 A;frame;calcdump", code, page="3 V\n"), "1: 3 V | 2: 1 A | 3: 2 A")
    t.check("with no file open", last(t, OPEN + ";text:2 mm in mil;frame;calcdump", page=""), "1: 78.7402 mil")


def test_volts_and_amps(t):
    page = "Vin = 5 V\nI = 2 A\nVin + I\nVin * I\n"
    t.check("an error at that line, and only there", last(t, OPEN + ";calcdump", page=page), "1: 5 V | 2: 2 A | 3! a voltage and a current do not add | 4: 10 W")
    f = t.write("x.calc", page)
    t.check("in any .calc file", last(t, "calcdump", f), "1: 5 V | 2: 2 A | 3! a voltage and a current do not add | 4: 10 W")
    t.check("put right: worked out again", last(t, "key:Down;key:Down;key:End;key:Backspace;text:Vin;frame;calcdump", f), "1: 5 V | 2: 2 A | 3: 10 V | 4: 10 W")


def test_saved_by_itself(t):
    run(t, OPEN + ";text:3 V;frame;filewait:" + t.path("pad/scratchpad.calc") + "|3 V", page="")
    t.check("once typing pauses", kept(t), "3 V")
    run(t, OPEN + ";text:4 V;frame;command:Close the tab;frame", page="")
    t.check("and before its tab closes, not asked about", kept(t), "4 V")
    run(t, OPEN + ";text:5 V;frame;quit", page="")
    t.check("and before quitting", kept(t), "5 V")


def test_presets(t):
    t.check("a list, narrowed as it is typed", last(t, ADD + ";text:skin dep;frame;finddump", page=""), "pick [skin dep] 1 : >Skin depth")
    t.check("with what each is for", last(t, ADD + ";frame;findnotes", page="").startswith("Dividers"), True)
    out = last(t, ADD + ";text:rc low;key:Return;frame;calcdump", page="7 V\n")
    t.check("the one chosen, at the page's end", out, "1: 7 V | 4: 1 k\u03a9 | 5: 100 nF | 6: 1.59155 kHz | 7: 100 \u00b5s | 8: 10 kHz | 9: -16.07223527 | 10: -80.9569\u00b0")
    f = t.write("x.calc", "")
    t.check("in the .calc file in front", last(t, ADD + ";text:skin dep;key:Return;frame;calcdump", f), "2: 1 GHz | 3: 17.24 n\u03a9\u00b7m | 4: 2.08972 \u00b5m")


def test_answer_into_the_code(t):
    code = t.write("a.c", "int x = ;\n")
    at = ";".join(["key:Right"] * 8) + ";"
    out = run(t, at + OPEN + ";text:5 V / 3 kohm;frame;" + PUT + ";frame;finddump;findnotes;key:Down;key:Down;key:Return;frame;lsptext", code, page="")
    t.check("each way it can be written", out[0], "pick [] 3 : >1.66667 mA 1.666666667 0.001666666667")
    t.check("the one chosen, where the cursor was", out[-1], "int x = 0.001666666667; / ")
    t.check("a line with none", last(t, OPEN + ";" + PUT, code, page="# nothing\n"), "blit: This line has no answer")
    t.check("not on a page", last(t, PUT, code), "blit: Put the cursor on a line of the scratchpad first (Calculator\u2026 opens it)")


def test_hover(t):
    page = "1 << 5\n5 V + 2 A\n"
    f = t.write("x.calc", page)
    t.check("an answer each way", "0b100000  (binary)" in last(t, "key:cmd+I;frame;hoverdump:text", f), True)
    t.check("all of what is wrong", "a voltage and a current do not add" in last(t, "key:Down;key:cmd+I;frame;hoverdump:text", f), True)
