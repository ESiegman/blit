"""Edits of the code's structure, and folds of one kind, through the real
event handlers: an argument, list item or statement swapped with its
neighbour, a list split onto lines and joined, a block and a string that
takes values put round text and taken away; in C++, Python, SystemVerilog and
MATLAB, each by its keys, repeated by ".", and undone in one step. (Which
text each makes of what is tests/structedit_test.cpp's.) Needs the four
languages' grammars (blit --install-grammar).
"""

BASE = 'blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.restore = false\n'

CPP = """\
#include <vector>
int add(int one, int two, int three);
int xs[] = {10, 20, 30};
int ys[] = {40, 50};
void run(int n) {
    start(n);
    stop(n);
    finish(n);
    log("first is n");
    log("second is n");
}
"""

PYTHON = """\
xs = [10, 20, 30]
ys = [40, 50]
def run(one, two, three):
    start(one)
    stop(two)
    finish(three)
    log("first is {one}")
    log("second is")
"""

SV = """\
module m(input logic clk, input logic d, output logic q);
  logic [7:0] x, y;
  assign x = {10, 20, 30};
  assign y = {40, 50};
  always_ff @(posedge clk) begin
    start(d);
    stop(d);
    finish(d);
    $display("first is d");
    $display("second is d");
  end
endmodule
"""

MATLAB = """\
xs = [10, 20, 30];
ys = [40, 50];
start(one, two, three);
stop(two);
finish(3);
disp("first is n");
disp("second is n");
"""

# For each: the pattern the cursor goes to first, the keys, what of the text
# they change (from, to), and what "." after them does more (its own keys
# before it, from, to).
CASES = {
    "a.cpp": (CPP, [
        ("an argument with the next", "int one", "text:g)", ("one, int two, int three", "two, int one, int three"), ("", "one, int three", "three, int one")),
        ("an argument with the one before", "int three", "text:g(", ("two, int three", "three, int two"), ("", "one, int three", "three, int one")),
        ("a list's item", "10", "text:g)", ("10, 20, 30", "20, 10, 30"), ("", "10, 30", "30, 10")),
        ("a statement", "start", "text:g)", ("start(n);\n    stop(n);", "stop(n);\n    start(n);"), ("", "start(n);\n    finish(n);", "finish(n);\n    start(n);")),
        ("a list split", "10", "text:g|", ("{10, 20, 30}", "{\n    10,\n    20,\n    30\n}"), ("text:/40;key:Return;", "{40, 50}", "{\n    40,\n    50\n}")),
        ("a block round a line", "start", "text:ysse", ("    start(n);", "    {\n        start(n);\n    }"), ("text:/stop;key:Return;", "    stop(n);", "    {\n        stop(n);\n    }")),
        ("a string that takes values", "first", 'text:cs"F', ('"first is n"', 'std::format("first is n")'), ("text:/second;key:Return;", '"second is n"', 'std::format("second is n")')),
    ]),
    "a.py": (PYTHON, [
        ("an argument with the next", "one,", "text:g)", ("one, two, three", "two, one, three"), ("", "one, three)", "three, one)")),
        ("an argument with the one before", "three", "text:g(", ("two, three", "three, two"), ("", "one, three", "three, one")),
        ("a list's item", "10", "text:g)", ("10, 20, 30", "20, 10, 30"), ("", "10, 30", "30, 10")),
        ("a statement", "start", "text:g)", ("start(one)\n    stop(two)", "stop(two)\n    start(one)"), ("", "start(one)\n    finish(three)", "finish(three)\n    start(one)")),
        ("a list split", "10", "text:g|", ("[10, 20, 30]", "[\n    10,\n    20,\n    30,\n]"), ("text:/40;key:Return;", "[40, 50]", "[\n    40,\n    50,\n]")),
        ("a block round a line", "start", "text:ysseif one;key:Return", ("    start(one)", "    if one:\n        start(one)"), ("text:/stop;key:Return;", "    stop(two)", "    if one:\n        stop(two)")),
        ("a string that takes values", "first", 'text:cs"F', ('"first is {one}"', 'f"first is {one}"'), ("text:/second;key:Return;", '"second is"', 'f"second is"')),
    ]),
    "a.sv": (SV, [
        ("a port with the next", "input logic clk", "text:g)", ("input logic clk, input logic d", "input logic d, input logic clk"), ("", "input logic clk, output logic q", "output logic q, input logic clk")),
        ("a port with the one before", "output logic q", "text:g(", ("input logic d, output logic q", "output logic q, input logic d"), ("", "input logic clk, output logic q", "output logic q, input logic clk")),
        ("a list's item", "10", "text:g)", ("10, 20, 30", "20, 10, 30"), ("", "10, 30", "30, 10")),
        ("a statement", "start", "text:g)", ("start(d);\n    stop(d);", "stop(d);\n    start(d);"), ("", "start(d);\n    finish(d);", "finish(d);\n    start(d);")),
        ("a module's item", "assign x", "text:g)", ("assign x = {10, 20, 30};\n  assign y = {40, 50};", "assign y = {40, 50};\n  assign x = {10, 20, 30};"), None),
        ("a list split", "10", "text:g|", ("{10, 20, 30}", "{\n    10,\n    20,\n    30\n  }"), ("text:/40;key:Return;", "{40, 50}", "{\n    40,\n    50\n  }")),
        ("begin and end round a line", "start", "text:ysse", ("    start(d);", "    begin\n      start(d);\n    end"), ("text:/stop;key:Return;", "    stop(d);", "    begin\n      stop(d);\n    end")),
        ("a string that takes values", "first", 'text:cs"F', ('"first is d"', '$sformatf("first is d")'), ("text:/second;key:Return;", '"second is d"', '$sformatf("second is d")')),
    ]),
    "a.m": (MATLAB, [
        ("an argument with the next", "one", "text:g)", ("one, two, three", "two, one, three"), ("", "one, three", "three, one")),
        ("an argument with the one before", "three", "text:g(", ("two, three", "three, two"), ("", "one, three", "three, one")),
        ("a list's item", "10", "text:g)", ("10, 20, 30", "20, 10, 30"), ("", "10, 30", "30, 10")),
        ("a statement", "stop", "text:g)", ("stop(two);\nfinish(3);", "finish(3);\nstop(two);"), ("", 'stop(two);\ndisp("first is n");', 'disp("first is n");\nstop(two);')),
        ("a list split", "10", "text:g|", ("[10, 20, 30]", "[ ...\n    10, ...\n    20, ...\n    30 ...\n]"), ("text:/40;key:Return;", "[40, 50]", "[ ...\n    40, ...\n    50 ...\n]")),
        ("a block round a line", "stop", "text:ysseif two;key:Return", ("stop(two);", "if two\n    stop(two);\nend"), ("text:/finish;key:Return;", "finish(3);", "if two\n    finish(3);\nend")),
        ("a string that takes values", "first", 'text:cs"F', ('"first is n"', 'sprintf("first is n")'), ("text:/second;key:Return;", '"second is n"', 'sprintf("second is n")')),
    ]),
}

SAVE = ";text::w;key:Return"


def setup(t, modal=True):
    t.grammar("cpp", "python", "systemverilog", "matlab")
    t.init(BASE + 'blit.opt.syntax.grammars.matlab = { extensions = { "m" } }\nblit.opt.editor.modal = %s\n' % ("true" if modal else "false"))


def read(t, name):
    with open(t.path(name)) as f:
        return f.read()


def swap(text, change):
    """The text with the change's one place changed."""
    assert text.count(change[0]) >= 1, change
    return text.replace(change[0], change[1], 1)


def edits(t, name):
    setup(t)
    text, cases = CASES[name]
    t.write(name, text)
    b = t.blit(t.path(name))
    b("frame;settle")
    for what, at, keys, change, more in cases:
        go = "text:gg0/%s;key:Return;%s" % (at, keys)
        b(go + SAVE)
        once = swap(text, change)
        t.check("%s: %s" % (name, what), read(t, name), once)
        b("text:u" + SAVE)
        t.check("%s: %s: undone in one step" % (name, what), read(t, name), text)
        if more:
            b(go + ";" + more[0] + "text:." + SAVE)
            t.check('%s: %s: and again with "."' % (name, what), read(t, name), swap(once, more[1:]))
            b("text:uu" + SAVE)
            t.check("%s: %s: both undone" % (name, what), read(t, name), text)


def test_cpp(t):
    edits(t, "a.cpp")


def test_python(t):
    edits(t, "a.py")


def test_systemverilog(t):
    edits(t, "a.sv")


def test_matlab(t):
    edits(t, "a.m")


MEMBERS = [
    ("k.cpp", "struct K {\n    int a;\n    void f() {}\npublic:\n    int b;\n};\n", [
        ("int a", ("int a;\n    void f() {}", "void f() {}\n    int a;")), ("void f", "Nothing after this statement to swap with")]),
    ("s.cpp", "void f(int x) {\n    switch (x) {\n        case 1: a(); break;\n        default: b();\n    }\n}\n", [
        ("case 1", ("case 1: a(); break;\n        default: b();", "default: b();\n        case 1: a(); break;"))]),
    ("k.py", "class K:\n    def f(self):\n        return 1\n\n    @prop\n    def g(self):\n        return 2\n", [
        ("def f", ("def f(self):\n        return 1\n\n    @prop\n    def g(self):\n        return 2", "@prop\n    def g(self):\n        return 2\n\n    def f(self):\n        return 1"))]),
    ("k.sv", "typedef struct packed {\n  logic a;\n  logic b;\n} s_t;\nclass C;\n  function new();\n    super.new();\n    x = 1;\n    y = 1;\n  endfunction\n  task t();\n  endtask : t\nendclass\n", [
        ("logic a", ("logic a;\n  logic b;", "logic b;\n  logic a;")), ("x = 1", ("x = 1;\n    y = 1;", "y = 1;\n    x = 1;")),
        ("super", "Nothing after this statement to swap with"),
        ("function", ("function new();\n    super.new();\n    x = 1;\n    y = 1;\n  endfunction\n  task t();\n  endtask : t", "task t();\n  endtask : t\n  function new();\n    super.new();\n    x = 1;\n    y = 1;\n  endfunction"))]),
    ("k.m", "classdef K\n    properties\n        a = 1;\n        b = 2;\n    end\n    methods\n        function f(o)\n            g(o);\n        end\n        function h(o)\n        end\n    end\nend\n", [
        ("a = 1", ("a = 1;\n        b = 2;", "b = 2;\n        a = 1;")),
        ("function f", ("function f(o)\n            g(o);\n        end\n        function h(o)\n        end", "function h(o)\n        end\n        function f(o)\n            g(o);\n        end"))]),
]


def test_members(t):
    """What the tree has as the blocks' own: a class's or a struct's members,
    a switch's cases, methods; and what nothing passes."""
    setup(t)
    for name, text, cases in MEMBERS:
        t.write(name, text)
        b = t.blit(t.path(name))
        b("frame;settle")
        for at, want in cases:
            out = b("text:gg0/%s;key:Return;text:g);vimdump%s" % (at, SAVE))
            if isinstance(want, str):
                t.check("%s: %s: said" % (name, at), [l for l in out if l.startswith("NORMAL")][0].split(" | ")[1], want)
                t.check("%s: %s: as it was" % (name, at), read(t, name), text)
                continue
            t.check("%s: %s" % (name, at), read(t, name), swap(text, want))
            b("text:u" + SAVE)


def test_there_and_back(t):
    """g| twice, F and e put round and taken away: the text as it was; and
    each taken away by its own keys, repeated and undone."""
    setup(t)
    back = [("a.cpp", "10", "text:g|", "text:g|"), ("a.py", "10", "text:g|", "text:g|"), ("a.sv", "10", "text:g|", "text:g|"), ("a.m", "10", "text:g|", "text:g|"),
            ("a.cpp", "start", "text:ysse", "text:dse"), ("a.py", "start", "text:ysseif one;key:Return", "text:dse"), ("a.sv", "start", "text:ysse", "text:dse"),
            ("a.m", "start", "text:ysseif one;key:Return", "text:dse"),
            ("a.cpp", "first", 'text:cs"F', 'text:csF"'), ("a.py", "first", 'text:cs"F', 'text:csF"'), ("a.sv", "first", 'text:cs"F', 'text:csF"'), ("a.m", "first", 'text:cs"F', 'text:csF"')]
    for name, at, there, home in back:
        text = CASES[name][0]
        t.write(name, text)
        b = t.blit(t.path(name))
        b("frame;settle;text:gg0/%s;key:Return;%s%s" % (at, there, SAVE))
        made = read(t, name)
        t.check("%s: %s changes it" % (name, there[5:]), made != text, True)
        b(home + SAVE)
        t.check("%s: then %s: as it was" % (name, home[5:]), read(t, name), text)
        b("text:u" + SAVE)
        t.check("%s: undone in one step" % name, read(t, name), made)


def test_where_there_is_none(t):
    """Nothing to swap with, nothing to split: said, and the text as it was."""
    setup(t)
    t.write("a.cpp", CPP)
    def said(script):
        return t.once("frame;settle;" + script + ";vimdump", t.path("a.cpp"), size="1200x700")[-1].split(" | ")[1]
    t.check("the last argument", said("text:gg0/int three;key:Return;text:g)"), "Nothing after it in the list to swap with")
    t.check("the first", said("text:gg0/int one;key:Return;text:g("), "Nothing before it in the list to swap with")
    t.check("no block around", said("text:gg0/int one;key:Return;text:dse"), "No block around the cursor")
    t.check("a count goes as far as it says", said("text:gg0/10;key:Return;text:2g)") + t.once("frame;settle;text:gg0/10;key:Return;text:2g);vimdump", t.path("a.cpp"), size="1200x700")[-1].split(" | ")[3], "int xs[] = {20, 30, 10};")


def test_commands(t):
    """The same by the command search's names, with no Vim: one step of
    Undo each; and from the menu under \\ E."""
    setup(t, modal=False)
    undo = "key:cmd+Z"
    save = ";key:cmd+S"
    down = lambda n: ";".join(["key:Down"] * n)
    runs = [
        ("a.cpp", down(5) + ";command:Swap with the next argument, item or statement", ("start(n);\n    stop(n);", "stop(n);\n    start(n);")),
        ("a.py", down(4) + ";command:Swap with the previous argument, item or statement", ("start(one)\n    stop(two)", "stop(two)\n    start(one)")),
        ("a.sv", down(5) + ";command:Surround the lines with a block (begin and end, braces)", ("    start(d);", "    begin\n      start(d);\n    end")),
        ("a.py", down(3) + ";command:Surround the lines with a block (begin and end, braces);text:if one;key:Return", ("    start(one)", "    if one:\n        start(one)")),
        ("a.m", down(3) + ";command:Surround the lines with a block (begin and end, braces);text:for k = 1:3;key:Return", ("stop(two);", "for k = 1:3\n    stop(two);\nend")),
        ("a.py", ";".join(["key:Right"] * 7) + ";command:Split the list onto a line each, or join it", ("[10, 20, 30]", "[\n    10,\n    20,\n    30,\n]")),
        ("a.py", down(6) + ";key:End;key:Left;key:Left;key:Left;command:Make an f-string of the string or word", ('"first is {one}"', 'f"first is {one}"')),
    ]
    for name, script, change in runs:
        text = CASES[name][0]
        t.write(name, text)
        b = t.blit(t.path(name))
        b("frame;settle;" + script + save)
        what = script.split("command:")[1].split(";")[0]
        t.check("%s: %s" % (name, what), read(t, name), swap(text, change))
        b(undo + save)
        t.check("%s: undone in one step" % name, read(t, name), text)
    body = "if (a) {\n    b();\n}\n"
    t.write("b.cpp", body)
    b = t.blit(t.path("b.cpp"))
    b("frame;settle;key:Down;command:Remove the block around the cursor, keeping its lines" + save)
    t.check("b.cpp: the block taken away", read(t, "b.cpp"), "if (a)\n    b();\n")
    t.write("w/third_party/made.cpp", CPP)
    b = t.blit()
    said = b("workdir:%s;open:%s;frame;settle;" % (t.path("w"), t.path("w/third_party/made.cpp")) + down(5) + ";command:Swap with the next argument, item or statement" + save)
    t.check("vendored code: refused, and why", any("is vendored code" in l for l in said), True)
    t.check("and as it was", read(t, "w/third_party/made.cpp"), CPP)
    setup(t)
    for keys, change in ((")", ("start(n);\n    stop(n);", "stop(n);\n    start(n);")), ("{", ("    start(n);", "    {\n        start(n);\n    }"))):
        t.write("a.cpp", CPP)
        b = t.blit(t.path("a.cpp"))
        b("frame;settle;text:gg0/start;key:Return;text:\\;text:E;text:" + keys + SAVE)
        t.check("\\ E %s" % keys, read(t, "a.cpp"), swap(CPP, change))


FOLDS = {
    "f.cpp": ("""\
// One comment
// of two lines
#ifdef FAST
int mode = 1;
#else
int mode = 2;
#endif
/* another,
   a block's */
int first(int n) {
    return n;
}
struct S {
    int second() const {
        return 2;
    }
};
""", "3-4 5-6", "1-2 8-9", "10-11 14-15"),
    "f.py": ("""\
# One comment
# of two lines
def first(n):
    m = n
    return m

class S:
    def second(self):
        x = 2
        return x
""", None, "1-2", "3-5 8-10"),
    "f.sv": ("""\
// One comment
// of two lines
module m;
`ifdef FAST
  logic a;
`else
  logic b;
`endif
  function int first(int n);
    int m = n;
    return m;
  endfunction
  task second;
    a = 1;
    b = 2;
  endtask
endmodule
""", "4-5 6-7", "1-2", "9-11 13-15"),
    "f.m": ("""\
% One comment
% of two lines
function y = first(n)
    m = n;
    y = m;
end
function second
    x = 2;
    disp(x);
end
""", None, "1-2", "3-5 7-9"),
}


def test_folds_of_a_kind(t):
    """Every #ifdef branch, comment or function body folded by one command,
    and by the same command shown again, leaving other folds alone."""
    setup(t)
    kinds = (("#ifdef branch", "#", "No #ifdef branches to fold in this file"), ("comment", "C", ""), ("function body", "B", ""))
    for name, (text, *want) in FOLDS.items():
        t.write(name, text)
        def folds(script):
            out = t.once("frame;settle;" + script + ";frame;folddump", t.path(name), size="1200x900")
            return out[-1].split(" | ")[0], out
        for (kind, key, none), at in zip(kinds, want):
            command = "command:Fold or unfold every " + kind
            got, out = folds(command)
            t.check("%s: every %s" % (name, kind), got, "folds " + (at or "none"))
            if not at:
                t.check("%s: none, and it says so" % name, any(none in l for l in out), True)
                continue
            t.check("%s: and again: all shown" % name, folds(command + ";" + command)[0], "folds none")
            t.check("%s: \\ E %s" % (name, key), folds("text:\\;text:E;text:" + key)[0], "folds " + at)
        both = folds("command:Fold or unfold every comment;command:Fold or unfold every function body;command:Fold or unfold every comment")[0]
        t.check("%s: a kind shown again leaves the other" % name, both, "folds " + want[2])
