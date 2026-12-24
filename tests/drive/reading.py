"""Reading and navigation aids: a type's parents and children in one tree,
the next read or write of a name, the exits of the function at the cursor
lit, and the outline filtered by kind and visibility, on the minimap too.
Against the test server (tests/fake_lsp.cpp) as two servers that answer
differently: one counts in UTF-16 and does not say what a use does (as
clangd for some), one counts bytes, says it, and has no type hierarchy (as
pyright).
"""

import os

BASE = "blit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\nblit.opt.lsp.semantic_colors = false\n"
# (Wide enough for the minimap with the Outline docked beside it.)
WIDE = "2400x900"

CPP = """struct Shape {
};
struct Round : Shape {
};
struct Circle : Round {
};
struct Ball : Circle {
};
struct Disc : Circle {
};
int run(int n) {
    int count = 0;
    count += n;
    if (count == 3) return count;
    count = 4;
    return count;
}
"""

PY = """class Shape:
    pass
class Circle(Shape):
    pass
total = 1
print(total)
total = 2
"""

EXITS = """int pick(int n) {
    if (n == 1) return 1;
    auto f = [](int k) {
        if (k) return 2;
        throw 3;
    };
    try {
        if (n == 2) throw 4;
        if (n == 3) return f(n);
    } catch (...) {
        n = 5;
    }
    try {
        throw 6;
    } catch (int e) {
    }
    return n;
}
void quiet() {
    pick(1);
}
"""

EXITS_PY = """def pick(n):
    if n == 1:
        raise ValueError
    try:
        raise KeyError
    except:
        pass
    return n
"""

WIDGET = """class Widget {
    int size_;
public:
    void draw() {
        size_ = 1;
    }
private:
    void hook() {
        size_ = 2;
    }
};
static int helper() {
    return 1;
}
int main() {
    return 0;
}
"""


def setup(t):
    fake = os.path.join(os.path.dirname(t.binary), "blit_fakelsp")
    if not os.access(fake, os.X_OK):
        raise RuntimeError("no %s" % fake)
    server = 'blit.opt.lsp.servers.%s = { command = { "%s", %s "--name", "%s" }, languages = { "%s" }, roots = { ".root" } }\n'
    off = "".join("blit.opt.lsp.servers.%s = { enabled = false }\n" % s for s in ("clangd", "ruff", "pyright", "basedpyright"))
    t.init(BASE + off + server % ("fakec", fake, "", "c", "cpp") + server % ("fakepy", fake, '"--utf8", "--use-kinds", "--no-types",', "py", "python"))
    t.write("bare.lua", BASE + off + server % ("fakec", fake, '"--no-navigation",', "c", "cpp"))
    t.write("none.lua", BASE + "blit.opt.lsp.enabled = false\n")
    t.write("p/.root", "")
    t.write("p/shapes.cpp", CPP)
    t.write("p/shapes.py", PY)
    t.write("p/exits.cpp", EXITS)
    t.write("p/exits.py", EXITS_PY)
    t.write("p/widget.cpp", WIDGET)
    t.write("p/plain.txt", "words\n")


def run(t, script, file, init=None, size="1400x900"):
    """What the script prints, and apart what blit said ("blit: ...")."""
    env = {"BLIT_INIT": t.path(init + ".lua")} if init else None
    out = t.once("workdir:%s;frame;lspsettle;%s" % (t.path("p"), script), t.path("p/" + file), size=size, env=env)
    return [l for l in out if not l.startswith(("blit: ", "["))], [l[6:] for l in out if l.startswith("blit: ")]


def keys(name, n):
    return ";".join(["key:" + name] * n)


def test_a_type_both_ways(t):
    # Its parents (↑) and its children (↓) in one tree; Right opens a parent's
    # own parents, a child's own children; Left closes a row.
    setup(t)
    at = keys("Down", 4) + ";" + keys("Right", 8) + ";command:Show the type hierarchy;hierdump;settle;hierdump"
    whole = "▾ Circle  · struct  · shapes.cpp:5 |   ▸ ↑ Round  · struct  · shapes.cpp:3 |   ▸ ↓ Ball  · struct  · shapes.cpp:7 |   ▸ ↓ Disc  · struct  · shapes.cpp:9"
    out, _ = run(t, at, "shapes.cpp")
    t.check("parents over children, the type itself at the top", out[-1], whole)
    out, _ = run(t, at + ";key:Down;key:Right;settle;hierdump", "shapes.cpp")
    t.check("a parent's own parents", out[-1], whole.replace("▸ ↑ Round  · struct  · shapes.cpp:3", "▾ ↑ Round  · struct  · shapes.cpp:3 |     ▸ ↑ Shape  · struct  · shapes.cpp:1"))
    out, said = run(t, at + ";key:Down;key:Down;key:Right;settle;hierdump", "shapes.cpp")
    t.check("a child with none says so", said[-1:], ["No children: Ball"])
    out, _ = run(t, at + ";key:Left;hierdump;key:Right;settle;hierdump", "shapes.cpp")
    t.check("Left closes the type, Right opens it both ways again", out[-2:], ["▸ Circle  · struct  · shapes.cpp:5", whole])
    out, _ = run(t, at + ";key:Down;key:Down;key:Return;vimdump", "shapes.cpp")
    t.check("Enter goes to the row's type", out[-1], "NORMAL |  | 7:8 | struct Ball : Circle {")
    _, said = run(t, keys("Down", 2) + ";" + keys("Right", 8) + ";command:Show the type hierarchy;settle", "shapes.py")
    t.check("by its name (%s)" % said[-1:], bool(said) and said[-1].endswith(" has no type hierarchy"), True)


def test_the_next_read_or_write(t):
    # From one use of a name to the next that reads it, or that writes it,
    # round the ends of the file.
    setup(t)
    on = keys("Down", 11) + ";" + keys("Right", 8)  # (on count's declaration)
    go = {"r": "Go to the next read of this name", "R": "Go to the previous read of this name", "w": "Go to the next write of this name", "W": "Go to the previous write of this name"}

    def places(file, on, how, init=None):
        script = on + "".join(";command:%s;lspwait;frame;vimdump" % go[h] for h in how)
        out, said = run(t, script, file, init)
        return " ".join(l.split(" | ")[2] for l in out), said

    at, said = places("shapes.cpp", on, "www")
    t.check("C++, by its lines: the writes after its declaration", at, "13:5 15:5 12:9")
    t.check("and which each is", said[-3:], ["Write 2 of 3", "Write 3 of 3", "Write 1 of 3, from the top"])
    at, said = places("shapes.cpp", on, "rrrrR")
    t.check("the reads, round the end, and back", at, "14:9 14:28 16:12 14:9 16:12")
    t.check("which each is", said[-2:], ["Read 1 of 3, from the top", "Read 3 of 3, from the end"])
    at, said = places("shapes.py", keys("Down", 4), "wrW")
    t.check("Python, as its server says", at, "7:1 6:7 5:1")
    at, said = places("shapes.cpp", keys("Down", 10) + ";" + keys("Right", 13), "w")
    t.check("a parameter never written", said[-1:], ["Nothing writes n in this file"])
    _, said = places("shapes.cpp", on, "w", "bare")
    t.check("a server that does not find uses says so (%s)" % said[-1:], bool(said) and said[-1].endswith(" does not say where a name is read and written"), True)
    _, said = places("shapes.cpp", on, "w", "none")
    t.check("and no server at all (%s)" % said[-1:], bool(said) and not said[-1].startswith("Write"), True)


def test_the_exits_of_a_function(t):
    # Every return and throw that leaves the function at the cursor: not a
    # lambda's, nor a throw a catch (...) in it takes; followed from function
    # to function; off again.
    t.grammar("cpp", "python")
    setup(t)
    on = "command:Light the function's exits (on or off);frame;exitsdump"
    out, said = run(t, on, "exits.cpp")
    t.check("the function's", out[-1], "exits of 1-18: 2:17-23 9:21-27 14:9-14 17:5-11")
    t.check("counted by word", said[-1:], ["4 exits: 3 return, 1 throw"])
    out, _ = run(t, on + ";" + keys("Down", 3) + ";frame;exitsdump;" + keys("Down", 16) + ";frame;exitsdump;" + on, "exits.cpp")
    t.check("the lambda's own, then a function with none, then off", out[-3:], ["exits of 3-6: 4:16-22 5:9-14", "exits of 19-21: none", "exits: off"])
    out, _ = run(t, on + ";key:End;key:Return;text:return 9;;settle;exitsdump", "exits.cpp")
    t.check("found again after an edit", out[-1].startswith("exits of 1-19: 2:"), True)
    out, said = run(t, on, "exits.py", "none")
    t.check("Python, with no server", (out[-1], said[-1:]), ("exits of 1-8: 3:9-14 8:5-11", ["2 exits: 1 raise, 1 return"]))
    _, said = run(t, on, "plain.txt")
    t.check("no tree: said", said[-1:], ["No syntax tree for this file: its functions' exits are not known"])


def test_the_outline_filtered(t):
    # The filter's list: Enter turns a kind or a visibility off and stays;
    # the docked Outline, the outline's box and the minimap all follow it.
    t.grammar("cpp")
    setup(t)
    # (Types, Variables, Other off: Functions stays. Then Public and Protected off.)
    choose = "command:Filter the outline by kind and visibility…;frame;key:Return;frame;key:Down;key:Down;key:Return;frame;key:Down;key:Return;frame"
    private = choose + ";key:Down;key:Return;frame;key:Down;key:Return;frame;key:Escape;frame"
    for init, by in (("init", "the server's symbols"), ("none", "the syntax tree's")):
        init = None if init == "init" else init
        out, _ = run(t, "right:outline;outlinewait;%s;key:Escape;outlinewait;frame;right:?" % choose, "widget.cpp", init, WIDE)
        t.check("functions, in the class they are in (%s)" % by, [l.strip("> ") for l in out[-5:]], ["(Widget)", "draw", "hook", "helper", "main"])
        out, _ = run(t, "right:outline;outlinewait;%s;outlinewait;frame;right:?;settle;frame;minimapdump" % private, "widget.cpp", init, WIDE)
        t.check("the private ones alone (%s)" % by, [l.strip("> ") for l in out[-4:-1]], ["(Widget)", "hook", "helper"])
        t.check("lit on the minimap, the rest faint (%s)" % by, out[-1].split(" lit ")[-1], "8-10 12-14")
        out, _ = run(t, private + ";frame;lspwait;settle;frame;minimapdump", "widget.cpp", init, WIDE)
        t.check("with the Outline not on show too (%s)" % by, out[-1].split(" lit ")[-1], "8-10 12-14")
        out, _ = run(t, private + ";command:Show the file's outline;lspwait;frame;finddump;findheading", "widget.cpp", init, WIDE)
        t.check("and in the box (%s): %s" % (by, out[-2]), ["draw" in out[-2], "hook" in out[-2], "helper" in out[-2], "main" in out[-2]], [False, True, True, False])
        t.check("which says what it keeps", out[-1], "Outline of widget.cpp (functions, private)")
    out, _ = run(t, "minimapdump;%s;command:Filter the outline by kind and visibility…;frame;%s;key:Return;settle;frame;minimapdump" % (private, keys("Down", 7)), "widget.cpp", size=WIDE)
    t.check("everything again: the minimap as it was", (out[-1], out[0].startswith("top 0 ")), (out[0], True))
