"""A compiler's IR drawn (src/app/appirgraph.cpp, src/editor/irgraph.cpp): the
control flow of the function at the cursor, its dominator tree and the
file's calls, asked for from the source and from the IR, LLVM's and GCC's; a
block chosen has its lines lit in the source and in the IR, and Enter goes
to them; a function of 500 blocks in groups gone into and back out of; the
graphs of an IR's own file, drawn again as it is edited. The compilers are
ir.py's stand-ins.
"""

import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ir import blit, called, setup, title  # noqa: E402

FLOW = "command:Show the function's control-flow graph;diagramwait;frame"
TREE = "command:Show the function's dominator tree;diagramwait;frame"
CALLS = "command:Show the file's call graph;diagramwait;frame"
DUMP = ";diagramwait;frame;diagramtab"


def seen(out):
    """Of a diagram tab's dump: its title, the chosen node, what is lit."""
    out = [l for l in out if l.startswith(("tab ", "> ", "lit "))]
    return [l.split(" \u00b7 ")[0] if l.startswith("> ") else l for l in out]


def ways(out):
    """The ways it draws, by the nodes' names."""
    name = dict(re.findall(r'^\| +(\w+)[\[(]+"([^<"]*)', "\n".join(out), re.M))
    return ["%s %s %s" % (name[a], (when + " " if when else "") + ("again" if arrow == "==>" else "to"), name[b]) for a, arrow, when, b in re.findall(r'^\| +(\w+) (-->|==>)(?:\|"([^"]*)"\|)? (\w+)$', "\n".join(out), re.M)]


def test_from_the_source(t):
    """From the source: the file's own compiler's IR opened beside it, and the graph beside that."""
    d = setup(t)
    b = blit(t, d, d + "/sum.cpp")
    out = b("vim:15G;" + FLOW + ";diagramtab")
    t.check("made by the file's own compiler", "-fdump-tree-optimized-lineno=stdout" in called(t)[-1], True)
    t.check("the function the cursor is in, its block chosen, and that one's lines", seen(out),
            ["tab Control flow: total", "> n2: bb 4", "lit 15-15 of sum.cpp, 53-61 of GIMPLE, optimized: sum.cpp (build, g++)"])
    t.check("its blocks and the ways between them", ways(out),
            ["bb 2 true to bb 3", "bb 2 false to bb 7", "bb 3 to bb 4", "bb 4 true to bb 5", "bb 4 false to bb 6", "bb 5 to bb 6", "bb 6 true again bb 4", "bb 6 false to bb 7"])
    top = int(re.search(r"top (\d+)", b.one("command:Go to the split on the left;viewtop")).group(1))
    t.check("the IR's split scrolled to them", 40 < top <= 53, True)
    b("command:Go to the split on the right")
    t.check("another block chosen, by a key", seen(b("key:k;key:k;key:k" + DUMP))[1:], ["> n5: bb 7", "lit 17-18 of sum.cpp, 76-79 of GIMPLE, optimized: sum.cpp (build, g++)"])
    t.check("s goes to its source", b("key:s;docdump")[-1], '> |    printf("sum; %d {\\n", s);')
    out = b("vim:9G;" + FLOW + ";diagramtab")
    t.check("another function, beside the first", seen(out)[:2], ["tab Control flow: norm", "> n0: bb 2"])
    b("command:Go to the split on the left;command:Go to the split on the left;vim:5G")
    t.check("outside any function: which", b.one("command:Show the function's dominator tree;diagramwait;finddump"), "pick [] 2 : >norm total")
    t.check("one chosen", seen(b("text:total;key:Return" + DUMP)), ["tab Dominator tree: total"])


def test_from_the_ir(t):
    """From LLVM IR: each of the graphs, and Enter to a block's lines."""
    d = setup(t)
    b = blit(t, d, d + "/sum.cpp")
    b("vim:15G;irdump:open:LLVM IR;command:Go to the split on the right")
    out = b("vim:gg/^if.then<CR>;" + FLOW + ";diagramtab")
    t.check("the block the cursor is in", seen(out), ["tab Control flow: total", "> n4: if.then", "lit 15-15 of sum.cpp, 49-53 of LLVM IR: sum.cpp (build, clang++)"])
    t.check("its ways", ways(out), ["entry true to for.body.preheader", "entry false to for.cond.cleanup", "for.body.preheader to for.body", "for.body true to if.then", "for.body false to for.inc",
                                    "if.then to for.inc", "for.inc true to for.cond.cleanup", "for.inc false again for.body"])
    out = b("key:j;key:Return;docdump")
    t.check("Enter goes to a block's lines", [title(out), out[-1][:10]], ["LLVM IR: sum.cpp (build, clang++)", "> |for.inc"])
    out = b(TREE + ";diagramtab")
    t.check("the dominator tree", [seen(out)[:2], ways(out)], [["tab Dominator tree: total", "> n5: for.inc"],
            ["entry to for.body.preheader", "entry to for.cond.cleanup", "for.body.preheader to for.body", "for.body to if.then", "for.body to for.inc"]])
    b("key:Return")
    out = b(CALLS + ";diagramtab")
    t.check("the file's calls", [seen(out)[:2], sorted(ways(out))], [["tab Calls: sum.cpp", "> n1: total(Point const*, int)"], ["total to norm", "total to printf"]])
    b("command:Go to the split on the left;irdump:open:GIMPLE, optimized;command:Go to the split on the right")
    out = b("key:j" + DUMP)
    t.check("another IR in that tab: drawn again, of that one", [l for l in out if l.startswith("about ")], ["about 2 functions with their code in this GIMPLE, and 1 that they call from elsewhere (dashed)."])
    b("command:Go to the split on the left;command:Go to the split on the left")
    t.check("a file that does not compile", b.one("vim:ggOBROKEN<Esc>;save;irdump:open:LLVM IR, before its passes;command:Go to the split on the right;" + FLOW).split("|")[-1], "blit: There is no IR to draw: its tab says why")


# A function of 500 blocks: pairs of a branch and what it skips, in a loop.
def large_ll():
    s = "define void @large(i32 %n) {\nentry:\n  br label %b1\n"
    for k in range(1, 499):
        s += "\nb%d:\n" % k
        if k == 498:
            s += "  br i1 undef, label %b1, label %b499\n"
        elif k % 2:
            s += "  br i1 undef, label %%b%d, label %%b%d\n" % (k + 1, min(k + 2, 498))
        else:
            s += "  br label %%b%d\n" % (k + 1)
    return s + "\nb499:\n  ret void\n}\n"


def large_gimple():
    s = "void large (int n)\n{\n"
    for k in range(2, 502):
        s += "  <bb %d> :\n" % k
        if k == 501:
            s += "  return;\n"
        elif k % 2 and k < 499:
            s += "  if (n_1(D) > %d)\n    goto <bb %d>; [50.00%%]\n  else\n    goto <bb %d>; [50.00%%]\n" % (k, k + 1, k + 2)
        elif k == 500:
            s += "  if (n_1(D) > 0)\n    goto <bb 3>; [50.00%]\n  else\n    goto <bb 501>; [50.00%]\n"
        s += "\n"
    return s + "}\n"


def test_large(t):
    """500 blocks, in an IR's own file: in groups that are each small enough to read."""
    d = setup(t)
    for name, text, block in (("large.ll", large_ll(), "^b321:"), ("large.gimple", large_gimple(), "^  <lt>bb 323>")):
        path = t.write("sum/" + name, text)
        b = blit(t, d, path)
        out = b("vim:gg/" + block + "<CR>;" + FLOW + ";diagramtab")
        named = block.strip("^: ").replace("<lt>", "").strip(">")
        t.check(name + ": opened on the block's own diagram", [l.split(": ")[1] for l in seen(out) if l.startswith("> ")], [named])
        parts = int(re.search(r"^diagram \d+ of (\d+)", "\n".join(out), re.M).group(1))
        t.check(name + ": in groups", 500 / 30 < parts < 60, True)
        big = [0, 0, 0]
        for _ in range(parts):
            out = b("key:]" + DUMP)
            boxes = [[float(x) for x in l.split()[2:]] for l in out if l.startswith("node ")]
            big = [max(big[0], len(boxes)), max([big[1]] + [x + w for x, _, w, _ in boxes]), max([big[2]] + [y + h for _, y, _, h in boxes])]
        t.check(name + ": each with few boxes, and no larger than a picture may be (%s)" % big, big[0] <= 60 and big[1] < 4096 and big[2] < 4096, True)
        inner = b("key:Backspace" + DUMP)
        t.check(name + ": Backspace, out to the diagram it is a part of, this part of it chosen", [re.sub(r"\d+", "N", l) for l in inner if l.startswith("diagram N") or l.startswith("> ")][0][:3], "> n")
        out = b("key:Return" + DUMP)
        t.check(name + ": and into it again", re.search(r"^diagram (\d+)", "\n".join(out), re.M).group(1) != re.search(r"^diagram (\d+)", "\n".join(inner), re.M).group(1), True)


def test_edited(t):
    """An IR's own file: its graph drawn again as it is edited, the node chosen kept."""
    d = setup(t)
    path = t.write("sum/own.ll", "define i32 @f(i1 %c) {\nentry:\n  br i1 %c, label %a, label %b\n\na:\n  br label %b\n\nb:\n  ret i32 0\n}\n")
    b = blit(t, d, path)
    out = b("vim:5G;" + FLOW + ";diagramtab")
    t.check("its graph", [seen(out), ways(out)], [["tab Control flow: f", "> n1: a", "lit 5-6 of own.ll"], ["entry true to a", "entry false to b", "a to b"]])
    out = b("command:Go to the split on the left;vim:6GS  br label %a<Esc>;settle;frame;command:Go to the split on the right" + DUMP)
    t.check("edited: drawn again", [seen(out)[1], ways(out)], ["> n1: a", ["entry true to a", "entry false to b", "a again a"]])
    out = b("command:Go to the split on the left;vim::1s/@f/@g/<CR>;settle;frame;command:Go to the split on the right" + DUMP)
    t.check("its function gone: said", [l for l in out if l.startswith("why ")], ["why It has no code of its own in the IR any more."])
