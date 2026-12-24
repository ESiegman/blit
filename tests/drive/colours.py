"""Colours and symbols: the colours of the text underlined in themselves, the
picker that writes one back in the way it was written, a colour's hover, and
the list of Unicode's, TeX's and Nerd Fonts' symbols by name.

`colours` prints the colours marked in the split in front (LINE:COL=#rrggbb),
`colours:picker` what the picker shows, `findnotes` what the list says after
its first six rows.
"""

import re

BASE = 'blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.restore = false\nblit.opt.theme.dark = "blit-dark"\nblit.opt.theme.light = "blit-dark"\n'
PICK = "command:Pick a colour\u2026"
SYMBOL = "command:Insert a symbol by name\u2026"
CSS = "a {\n  color: #ff8800;\n  background: #000;\n}\n"
RED = "text:t;text:rgb(255 0 0);key:Return;frame"  # (another colour, typed in the picker)


def setup(t):
    t.init(BASE + "blit.opt.editor.modal = false\n")
    t.write("vim.lua", BASE + "blit.opt.editor.modal = true\n")
    t.write("off.lua", BASE + "blit.opt.editor.modal = false\nblit.opt.editor.colour_swatches = false\n")


def lines(t, script, text, name="x.css", init="init", size="1000x700"):
    """What the script prints, with nothing told."""
    setup(t)
    t.write(name, text)
    out = t.once("frame;" + script, t.path(name), size=size, env={"BLIT_INIT": t.path(init + ".lua")})
    return [l for l in out if not l.startswith("blit: ")]


def text(t, script, before, name="x.css", init="init"):
    out = lines(t, script + ";frame;lsptext", before, name, init)
    return out[-1] if out else ""


def picked(t, before, name="x.css", then=RED + ";key:Return", at="", init="init"):
    """The text once a colour of it is picked and written."""
    return text(t, "%s%s;frame;%s" % (at + ";" if at else "", PICK, then), before, name, init)


def test_marked_in_the_text(t):
    t.check("a style sheet's", lines(t, "colours", CSS), ["colours: 2:10=#ff8800 3:15=#000000"])
    code = 'auto tint = rgb(255, 136, 0);\nu32 color = 0xFF8800;\nu32 mask = 0xFF8800;\nauto s = "#336699";\n'
    t.check("a program's: what is a colour for sure, and no mask", lines(t, "colours", code, "x.cpp"), ["colours: 1:13=#ff8800 2:13=#ff8800 4:11=#336699"])
    t.check("after an edit, where they are now", lines(t, "text:x;key:Return;frame;colours", CSS), ["colours: 3:10=#ff8800 4:15=#000000"])
    t.check("editor.colour_swatches = false: none", lines(t, "colours", CSS, init="off"), ["colours: none"])
    t.check("a secret drawn as dots: not its colour either", lines(t, "colours", "\nCOLOUR=#336699\nAPI_TOKEN=#ff8800\n", ".env"), ["colours: 2:8=#336699"])
    long = "/* " + "word " * 60 + "*/ a { color: #ff8800; }\n"
    t.check("on a wrapped line", lines(t, "command:Toggle soft wrap;frame;colours", long)[-1:], ["colours: 1:318=#ff8800"])


def test_format_kept(t):
    # Whatever the way it is written, the new colour is written so.
    for what, before, after, name in [
        ("hex", "color: #ff8800;", "color: #ff0000;", "x.css"),
        ("hex in capitals, short", "color: #FA0;", "color: #F00;", "x.css"),
        ("hex, its opacity left", "color: #ff880080;", "color: #ff000080;", "x.css"),
        ("rgb() with commas", "color: rgb(255, 136, 0);", "color: rgb(255, 0, 0);", "x.css"),
        ("rgb() with spaces and an opacity", "color: rgb(255 136 0 / 50%);", "color: rgb(255 0 0 / 50%);", "x.css"),
        ("floats", "vec3 color = vec3(1.0, 0.53, 0.0);", "vec3 color = vec3(1.0, 0.00, 0.0);", "x.glsl"),
        ("floats of C++, with their suffix", "float color[] = {1.0f, 0.5f, 0.0f, 1.0f};", "float color[] = {1.0f, 0.0f, 0.0f, 1.0f};", "x.cpp"),
        ("bytes", "Rgb color = {255, 136, 0};", "Rgb color = {255, 0, 0};", "x.cpp"),
        ("a number", "u32 color = 0xFF8800;", "u32 color = 0xFF0000;", "x.cpp"),
    ]:
        at = ";".join(["key:Right"] * (re.search(r"[#{(]|0x", before).start() + 1))
        # (typed with the opacity it has: the typed one's is 1)
        red = "text:t;text:%s;key:Return;frame;key:Return" % ("ff000080" if "80;" in before or "50%" in before else "ff0000")
        t.check(what, picked(t, before + "\n", name, red, at), after + " / ")


def test_picker(t):
    down = "key:Down;"
    out = lines(t, down + PICK + ";frame;colours:picker", CSS)
    t.check("the colour, its hue", out[0], "picker: #ff8800 was #ff8800, h 32 s 100 v 100, on the square")
    t.check("as it is written first, and chosen", out[1], "> As written: #ff8800")
    t.check("and in every other form", [l.split(":")[0].strip() for l in out[2:] if not l.startswith("contrast")] != [], True)
    t.check("contrast with the background beside it", [l for l in out if l.startswith("contrast")][0], "contrast 8.77 with #000000, its background: AAA")
    t.check("keys: darker, paler", lines(t, down + PICK + ";frame;key:shift+Down;key:Left;frame;colours:picker", CSS)[0].split(",", 1)[1], " h 32 s 99 v 90, on the square")
    t.check("the hue", lines(t, down + PICK + ";frame;key:Tab;key:shift+Right;key:Left;frame;colours:picker", CSS)[0].split(",", 1)[1], " h 41 s 100 v 100, on the hue")
    t.check("the opacity, written", text(t, down + PICK + ";frame;key:Tab;key:Tab;%skey:Return" % ("key:shift+Left;" * 5), CSS), "a { /   color: #ff880080; /   background: #000; / } / ")
    t.check("another form", text(t, down + PICK + ";frame;text:f;key:Return", CSS).split(" / ")[1] != "  color: #ff8800;", True)
    t.check("Esc: the text as it was", text(t, down + PICK + ";frame;" + RED + ";key:Escape;frame", CSS), CSS.replace("\n", " / "))
    t.check("written, and one undo step", text(t, down + PICK + ";frame;" + RED + ";key:Return;key:cmd+z", CSS), CSS.replace("\n", " / "))
    t.check("Esc shuts it", lines(t, PICK + ";frame;key:Escape;frame;colours:picker", CSS), ["picker: shut"])
    t.check("contrast against another", [l for l in lines(t, down + PICK + ";frame;text:c;key:cmd+a;text:white;key:Return;frame;colours:picker", CSS) if "with" in l], ["contrast 2.39 with #ffffff, the one typed: fails"])
    t.check("no colour at the cursor: a new one", text(t, PICK + ";frame;" + RED + ";key:Return", "\n", "x.txt"), "#ff0000 / ")
    t.check("eight digits, the alpha first then last", [l.split(" was")[0] for l in lines(t, "key:End;key:Left;key:Left;" + PICK + ";frame;colours:picker;text:o;text:o;text:o;frame;colours:picker", "color = 0x80FF8800;\n", "x.cpp") if l.startswith("picker")], ["picker: #ff880080", "picker: #80ff8800"])
    t.check("Vim: \\Esc", text(t, "text:j;text:\\;text:E;text:s;text:c;frame;" + RED + ";key:Return", CSS, init="vim"), "a { /   color: #ff0000; /   background: #000; / } / ")


def test_picker_by_mouse(t):
    open_it = "key:Down;" + PICK + ";frame;"
    at = [[float(n) for n in p.split(",")] for p in lines(t, open_it + "colours:places", CSS)[0].split()]

    def spot(i, x, y):
        return "%.0f,%.0f" % (at[i][0] + at[i][2] * x, at[i][1] + at[i][3] * y)

    def now(script):
        return lines(t, open_it + script + ";frame;colours:picker", CSS)[0]

    t.check("the square's middle", re.search(r"h (\d+) s (4[89]|5[012]) v (4[89]|5[012]), on the square", now("click:" + spot(0, 0.5, 0.5))) is not None, True)
    t.check("dragged past its corner: black, the hue kept", now("click:%s;drag:%s;release" % (spot(0, 0.5, 0.5), "5,%.0f" % (at[0][1] + at[0][3] + 200))), "picker: #000000 was #ff8800, h 32 s 0 v 0, on the square")
    t.check("the hues", re.search(r"h (17\d|18\d) s 100 v 100, on the hue", now("click:" + spot(1, 0.5, 0.5))) is not None, True)
    t.check("a form, two clicks: written so", text(t, open_it + "click:%s,2" % spot(4, 0.5, 0.5), CSS), "a { /   color: rgb(255 136 0); /   background: #000; / } / ")
    t.check("a click outside: shut, the text as it was", lines(t, open_it + "click:5,300;frame;colours:picker;lsptext", CSS), ["picker: shut", CSS.replace("\n", " / ")])


def test_hover(t):
    out = lines(t, "key:Down;key:End;key:Left;key:Left;key:cmd+I;frame;hoverdump:text", CSS)[-1]
    t.check("the colour in other forms", "colour #ff8800" in out and "rgb(255 136 0)" in out and "hsl(32 100% 50%)" in out, True)
    t.check("and its contrast with the background", "contrast 8.77 with #000000 (its background): AAA" in out, True)


def test_symbols_by_name(t):
    def rows(typed, how="", command=SYMBOL):
        return lines(t, "%s;text:%s;%sframe;finddump;findnotes" % (command, typed, how), "\n", "x.txt")[-2:]

    got = rows("rightwards arrow")
    t.check("by its name", re.search(r">(\S+) +(.+?) {1,2}\S+ ", got[0] + " ").group(1), "\u2192")
    t.check("the font has it: its number only", got[1].split(" | ")[0], "U+2192")
    # (A digit of 11th-century Fez: no font of code has it, and whether another here has depends on the machine.)
    lacks = rows("rumi digit one")[1].split(" | ")[0]
    t.check("one the font lacks is marked", lacks in ("not in the font \u00b7 U+10E60", "no font has it \u00b7 U+10E60"), True)
    t.check("by its number", rows("U+03bb")[1].split(" | ")[0], "U+03BB")
    t.check("by TeX's name", rows("\\rightarrow")[1].split(" | ")[0], "U+2192")
    t.check("math only", rows("integral", command="command:Insert a math symbol by name\u2026")[1].split(" | ")[0], "U+222B")
    t.check("Nerd Fonts' icons", "nf-" in rows("git branch", command="command:Insert a Nerd Font icon by name\u2026")[0] or "branch" in rows("git branch", command="command:Insert a Nerd Font icon by name\u2026")[0], True)
    t.check("none", rows("zzqqxx")[0].endswith(" 0 :"), True)
    t.check("Option+S: another set, what is typed kept", "[integral]" in rows("integral", "key:alt+S;")[0], True)


def test_symbols_put_in(t):
    put = SYMBOL + ";text:%s;frame;key:Return;frame"
    t.check("at the cursor", text(t, "key:Right;" + put % "greek small letter lambda", "ab\n", "x.txt"), "a\u03bbb / ")
    t.check("one undo step", text(t, put % "greek small letter lambda" + ";key:cmd+z", "ab\n", "x.txt"), "ab / ")
    t.check("the ones put in last come first", lines(t, "%s;%s;%s;frame;findnotes" % (put % "greek small letter lambda", put % "rightwards arrow", SYMBOL), "\n", "x.txt")[-1][:15], "U+2192 | U+03BB")
    t.check("Vim: \\Ess", text(t, "text:\\;text:E;text:s;text:s;frame;text:greek small letter lambda;frame;key:Return;frame", "ab\n", "x.txt", "vim"), "a\u03bbb / ")
