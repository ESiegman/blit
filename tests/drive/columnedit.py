"""Text in columns: lines aligned, the carets filled with a sequence, a
column of numbers added to, multiplied and summed, Markdown tables and matrices edited
by rows and columns, and tables and test data generated, with what they
leave read back by Python and a C++ compiler.
"""

import ast
import math
import shutil
import subprocess

BASE = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.restore = false"
BELOW = "command:Add a caret on the line below"
SEQ = "command:Fill the carets with a sequence\u2026"
ADD = "command:Add to the numbers selected\u2026"
MUL = "command:Multiply the numbers selected\u2026"
ALIGN = "command:Align the lines on\u2026"
EVERY = "command:Align the lines on every match of\u2026"
ALL = "command:Select all"
GENERATE = "command:Generate a table or test data\u2026"
AGAIN = "command:Generate the file's data again"


def setup(t):
    t.init(BASE + "\nblit.opt.editor.modal = false\n")
    t.write("vim.lua", BASE + "\nblit.opt.editor.modal = true\n")


def answer(text):
    """The box's question answered: what is in it taken out first."""
    return "key:cmd+a;text:%s;key:Return" % text


def run(t, name, text, script, vim=False):
    """The text after the script (" / " between lines) and every caret."""
    t.write(name, text)
    env = {"BLIT_INIT": t.path("vim.lua")} if vim else None
    out = t.once("frame;%s;frame;lsptext;caretdump" % script, t.path(name), size="1000x600", env=env)
    said = [l[6:] for l in out if l.startswith("blit: ")]
    rest = [l for l in out if not l.startswith("blit: ")][-2:]
    return " @ ".join(rest) + "".join(" ! " + s for s in said)


def test_align(t):
    setup(t)
    code = "a = 1;\nlong += 2;\n\nz = 3;\n"
    t.check("on a sign, the lines around the cursor", run(t, "a.txt", code, ALIGN + ";" + answer("=")), "a     = 1; / long += 2; /  / z = 3; /  @ *1:1")
    t.check("the lines selected", run(t, "a.txt", code, ALL + ";" + ALIGN + ";" + answer("=")), "a     = 1; / long += 2; /  / z     = 3; /  @ *1:1")
    t.check("one undo step", run(t, "a.txt", code, ALL + ";" + ALIGN + ";" + answer("=") + ";key:cmd+z").split(" @ ")[0], "a = 1; / long += 2; /  / z = 3; / ")
    t.check("on a pattern", run(t, "b.txt", "x as y\nlong like z", ALIGN + ";" + answer(r"as\|like")), "x      as y / long like z @ *1:1")
    t.check("on every match", run(t, "b.txt", "a | bb | c\naa | b | c", EVERY + ";" + answer("|")), "a  | bb | c / aa | b  | c @ *1:1")
    t.check("none there", run(t, "b.txt", "a\nb", ALIGN + ";" + answer("=")), "a / b @ *1:1 ! No = in the lines to align")
    t.check("Vim: Visual mode's lines", run(t, "a.txt", "a = 1\nbcd = 2\nlonger = 3", "text:Vj;" + ALIGN + ";" + answer("="), vim=True), "a   = 1 / bcd = 2 / longer = 3 @ *1:1")


def test_sequence(t):
    setup(t)
    t.check("a number at each caret, hexadecimal", run(t, "s.txt", "a\nb\nc", "%s;%s;%s;%s" % (BELOW, BELOW, SEQ, answer("0x0C 4"))), "0x0Ca / 0x10b / 0x14c @ *1:5 2:5 3:5")
    t.check("decimal, base and width", run(t, "s.txt", "a\nb", "%s;%s;%s" % (BELOW, SEQ, answer("9 1 dec 3"))), "009a / 010b @ *1:4 2:4")
    t.check("one undo for all", run(t, "s.txt", "a\nb", "%s;%s;%s;key:cmd+z" % (BELOW, SEQ, answer("1"))).split(" @ ")[0], "a / b")
    t.check("lines selected: before each one's first word", run(t, "s.txt", "  a\n\nb\n", "%s;%s;%s" % (ALL, SEQ, answer("1"))).split(" @ ")[0], "  1a /  / 2b / ")
    t.check("one caret: told what to do", run(t, "s.txt", "a\nb", SEQ), "a / b @ *1:1 ! Put a caret on each line to fill, or select the lines")
    t.write("s.txt", "a\nb")
    t.check("the question says what may be typed", t.once("frame;%s;%s;findfoot" % (BELOW, SEQ), t.path("s.txt"), size="1000x600")[-1], "Start step base width, as in 0 1 hex 4")
    t.check("not a number", run(t, "s.txt", "a\nb", "%s;%s;%s" % (BELOW, SEQ, answer("x"))), "a / b @ *1:1 2:1")
    got = t.once("frame;%s;%s;%s;frame;finddump" % (BELOW, SEQ, answer("x")), t.path("s.txt"), size="1000x600")[-1]
    t.check("said under it, the line still open", "[x]" in got and "(Sequence: \"x\" is not a number)" in got, True)
    t.check("Vim: a block's lines, what is in it replaced", run(t, "s.txt", "r = 00;\nr = 00;\nr = 00;", "key:Right;key:Right;key:Right;key:Right;key:ctrl+v;text:jjl;%s;%s" % (SEQ, answer("8 1 hex 2")), vim=True).split(" @ ")[0], "r = 08; / r = 09; / r = 0a;")


def test_numbers(t):
    setup(t)
    t.check("added to, each in its base", run(t, "n.c", "int a[] = {0x0F, 16, 8};", "%s;%s;%s" % (ALL, ADD, answer("0x10"))), "int a[] = {0x1F, 32, 24}; @ *1:12")
    t.check("multiplied", run(t, "n.txt", "0x10 10 1.5", "%s;%s;%s" % (ALL, MUL, answer("2"))), "0x20 20 3.0 @ *1:1")
    t.check("nothing selected: the matrix's column", run(t, "n.py", "a = [[1, 2],\n     [3, 4]]", "%s;%s;%s" % ("key:Down;key:End;key:Left;key:Left", ADD, answer("10"))).split(" @ ")[0], "a = [[1, 12], /      [3, 14]]")
    t.check("a result that does not fit: nothing changed", run(t, "n.txt", "8'hFF 8'h01", "%s;%s;%s" % (ALL, ADD, answer("1"))).split(" @ ")[0], "8'hFF 8'h01")
    t.check("Vim: a block's column alone", run(t, "n.txt", "1 1\n2 2\n3 3", "text:w;key:ctrl+v;text:jj;%s;%s" % (ADD, answer("5")), vim=True).split(" @ ")[0], "1 6 / 2 7 / 3 8")
    t.check("no numbers", run(t, "n.txt", "abc", ALL + ";" + ADD).split(" ! ")[-1], "No numbers in what is selected")
    t.write("sum.txt", "0x0F\n0x01\n")
    out = t.once("frame;%s;command:Sum the numbers selected;frame;finddump;key:Down;key:Return;key:cmd+Down;key:cmd+v;frame;lsptext" % ALL, t.path("sum.txt"), size="1000x600")
    t.check("summed, hexadecimal first", [l for l in out if l.startswith(("blit: Sum", "pick"))], ["blit: Sum of 2 numbers: 0x10", "pick [] 3 : >0x10 16 0b10000"])


def test_markdown_table(t):
    setup(t)
    table = "| a   | b   |\n| --- | --: |\n| 1   |   2 |\n| 3   |   4 |\n"
    t.check("a column right", run(t, "t.md", table, "command:Move the table's column right").split(" @ ")[0], "|   b | a   | / | --: | --- | / |   2 | 1   | / |   4 | 3   | / ")
    t.check("a row down, one undo", run(t, "t.md", table, "key:Down;key:Down;command:Move the table's row down;command:Undo").split(" @ ")[0], "| a   | b   | / | --- | --: | / | 1   |   2 | / | 3   |   4 | / ")
    t.check("a row below, typed in", run(t, "t.md", table, "key:Down;key:Down;command:Insert a table row below;text:x").split(" @ ")[0], "| a   |   b | / | --- | --: | / | 1   |   2 | / | x    |     | / | 3   |   4 | / ")
    t.check("the header stays", run(t, "t.md", table, "command:Delete the table's row").split(" ! ")[-1], "The header stays the table's first row")
    t.check("by the command menu's keys", run(t, "t.md", table, "leader:E|l").split(" @ ")[0], "|   b | a   | / | --: | --- | / |   2 | 1   | / |   4 | 3   | / ")
    t.check("none there", run(t, "t.txt", "text", "command:Delete the table's row"), "text @ *1:1 ! No table or matrix at the cursor")


EDITS = [
    "Move the table's column right", "Insert a table column on the left", "Insert a table column on the right", "Move the table's row down",
    "Insert a table row above", "Insert a table row below", "Delete the table's column", "Delete the table's row",
]
# What each leaves of [[1, 2, 3], [4, 5, 6]] with the cursor at the 1.
WANT = [
    [[2, 1, 3], [5, 4, 6]], [[0, 1, 2, 3], [0, 4, 5, 6]], [[1, 0, 2, 3], [4, 0, 5, 6]], [[4, 5, 6], [1, 2, 3]],
    [[0, 0, 0], [1, 2, 3], [4, 5, 6]], [[1, 2, 3], [0, 0, 0], [4, 5, 6]], [[2, 3], [5, 6]], [[4, 5, 6]],
]


def each_edit(t, name, text, keys):
    """The file as each edit leaves it."""
    out = []
    for i, e in enumerate(EDITS):
        path = t.write("%d%s" % (i, name), text)
        t.once("frame;%s;command:%s;frame;command:Save;settle" % (keys, e), path, size="1000x600")
        with open(path) as f:
            out.append(f.read())
    return out


def test_matrix_python(t):
    setup(t)
    text = "m = [\n    [1, 2, 3],  # one\n    [4, 5, 6]   # two\n]\n"
    got = [ast.literal_eval(s.split("=", 1)[1].strip()) for s in each_edit(t, "m.py", text, "key:Down;key:Home;key:Right")]
    t.check("Python reads back what each edit meant", got, WANT)


def test_matrix_cpp(t):
    setup(t)
    cxx = shutil.which("g++") or shutil.which("c++") or shutil.which("clang++")
    if not cxx:
        t.skip("no C++ compiler")
    text = "constexpr int m[2][3] = {\n    {1, 2, 3},  // one\n    {4, 5, 6},  // two\n};\n"
    # Each file with checks of its own size and values after it, compiled at once.
    source = ""
    for i, (s, want) in enumerate(zip(each_edit(t, "m.cpp", text, "key:Down;key:Home;key:Right"), WANT)):
        source += "namespace n%d {\n%s" % (i, s)
        source += "static_assert(sizeof m / sizeof m[0] == %d && sizeof m[0] / sizeof m[0][0] == %d);\n" % (len(want), len(want[0]))
        source += "".join("static_assert(m[%d][%d] == %d);\n" % (r, c, v) for r, row in enumerate(want) for c, v in enumerate(row)) + "}\n"
    t.write("all.cpp", source)
    done = subprocess.run([cxx, "-std=c++17", "-fsyntax-only", t.path("all.cpp")], capture_output=True, text=True)
    t.check("a C++ compiler takes each, sizes and values as meant", (done.returncode, done.stderr), (0, ""))


def test_matrix_matlab(t):
    setup(t)
    m = "A = [1 2; 3 4]; % ["
    keys = "key:Right;key:Right;key:Right;key:Right;key:Right"
    t.check("MATLAB: a column in", run(t, "f.m", m, keys + ";command:Insert a table column on the right"), "A = [1 0 2; 3 0 4]; % [ @ *1:8")
    t.check("MATLAB: a row in", run(t, "f.m", m, keys + ";command:Insert a table row below"), "A = [1 2; 0 0; 3 4]; % [ @ *1:11")
    t.check("a size with a name: said", run(t, "f.c", "int m[2][N] = {{1, 2}, {3, 4}};", "key:End;key:Left;key:Left;key:Left;key:Left;command:Insert a table column on the right").split(" ! ")[-1], "The number of columns is declared as N: change it there too")


def recipe(text):
    """A recipe typed in the list of those to start from."""
    return "%s;text:%s;key:Return" % (GENERATE, text)


def test_generate(t):
    setup(t)
    walk = "table 1<<i n=3 format=u8 name=w"
    block = "// blit: generate %s as=c / static const uint8_t w[3] = { /     1, 2, 4 / }; / // blit: end"
    want = block % walk
    out = run(t, "g.c", "int a;\n\nint b;\n", "key:Down;" + recipe(walk))
    t.check("a C array on the blank line", out, "int a; / %s / int b; /  @ *2:1 ! Generated 3 values of u8, from 1 to 4" % want)
    t.check("one undo step", run(t, "g.c", "int a;\n\nint b;\n", "key:Down;%s;key:cmd+z" % recipe(walk)).split(" @ ")[0], "int a; /  / int b; / ")
    t.check("above a line with text, indented as it is", run(t, "g.c", "  int b;", recipe("table i n=1 name=w note=no")).split(" @ ")[0], "  static const int32_t w[1] = { /       0 / }; /   int b;".replace("/ };", "/   };"))
    made = "int a;\n%s\nint b;\n" % want.replace(" / ", "\n")
    t.check("by the command menu's keys: the recipe at the cursor, changed", run(t, "g.c", made, "key:Down;key:Down;leader:E#g;frame;" + answer("table 1<<i n=2 format=u8 name=w as=c")).split(" @ ")[0],
            "int a; / // blit: generate table 1<<i n=2 format=u8 name=w as=c / static const uint8_t w[2] = { /     1, 2 / }; / // blit: end / int b; / ")
    t.check("made again: the same", run(t, "g.c", made, AGAIN).split(" ! ")[-1], "Generated again: 1 set of data, the same as before")
    out = run(t, "g.c", made.replace("1, 2, 4", "9, 9"), ";".join(["key:Down"] * 7) + ";leader:E#r")
    t.check("made again: put right, the cursor where it was", out, "int a; / %s / int b; /  @ *8:1 ! Generated again: 1 set of data, 1 changed" % want)
    t.check("none in the file", run(t, "g.c", "int a;", AGAIN).split(" ! ")[-1].split(" (")[0], "No generated data in this file")
    t.write("g.c", "int a;")
    out = t.once("frame;%s;frame;findfoot;finddump" % recipe("table sine(i) n=4"), t.path("g.c"), size="1000x600")
    t.check("a mistake: said under what was typed", (out[-2], "table sine(i) n=4" in out[-1]), ("there is no function sine()", True))
    t.check("chosen from the list", run(t, "g.txt", "", "%s;text:gray;key:Return;frame;key:Return" % GENERATE).split(" @ ")[0].split(" / ")[:5], ["0", "1", "3", "2", "6"])
    t.check("a .mem file", run(t, "g.mem", "", recipe("random n=2 format=u16 seed=7")).split(" @ ")[0].split(" / ")[0], "// blit: generate random n=2 format=u16 seed=7 as=mem")
    out = run(t, "g.v", "module m; endmodule\n", recipe("table i n=2 format=u8 name=rom note=no"))
    t.check("from a Verilog file: a new tab", out, "00 / 01 /  @ *1:1 ! Generated 2 values of u8, from 0 to 1. Save it as rom.mem for $readmemh")
    t.check("Vim's command line", run(t, "g.txt", "", "text::Generate prbs7 n=2 format=u8 seed=2;key:Return", vim=True).split(" @ ")[0].count(" / "), 2)


def test_generated_c(t):
    # A C++ compiler reads the arrays, and they hold what Python works out.
    setup(t)
    cxx = shutil.which("g++") or shutil.which("c++") or shutil.which("clang++")
    if not cxx:
        t.skip("no C++ compiler")
    path = t.write("t.cpp", "#include <cstdint>\n#include <cstdio>\n\nint main() {\n    for (int v : sine) std::printf(\"%d \", v);\n    for (float v : f) std::printf(\"%.9g \", v);\n    std::printf(\"%d %zu %d\", least[0] == INT64_MIN, sizeof ids, ids[2][8] >> 6);\n}\n")
    recipes = ["table sin(2*pi*i/n) n=64 format=Q1.15 name=sine", "table i/8 n=4 format=f32 name=f", "table -(2**63) n=1 format=i64 name=least", "uuid n=3 seed=1 name=ids"]
    for r in recipes:  # (each above the second #include)
        t.once("frame;key:Down;%s;command:Save;settle" % recipe("%s note=no" % r), path, size="1000x600")
    done = subprocess.run([cxx, "-std=c++17", "-Wall", "-Werror", path, "-o", t.path("t")], capture_output=True, text=True)
    t.check("a C++ compiler takes them", (done.returncode, done.stderr), (0, ""))
    got = subprocess.run([t.path("t")], capture_output=True, text=True).stdout.split()
    sine = [max(-32768, min(32767, int(math.copysign(math.floor(abs(math.sin(2 * math.pi * i / 64)) * 32768 + 0.5), math.sin(2 * math.pi * i / 64))))) for i in range(64)]
    t.check("a sine as Python works it out", [int(v) for v in got[:64]], sine)
    t.check("floats, the least integer, UUIDs", got[64:], ["0", "0.125", "0.25", "0.375", "1", "48", "2"])
