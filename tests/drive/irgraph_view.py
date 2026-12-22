"""A compiler's IR drawn (src/app/appirgraph.cpp, src/editor/irgraph.cpp): the
control flow of the function at the cursor, its dominator tree and the
file's calls, asked for from the source and from the IR, LLVM's and GCC's; a
block chosen has its lines lit in the source and in the IR, and Enter goes
to them; a function of 500 blocks in groups, each drawn as large as it is
read; the graphs of an IR's own file, drawn again as it is edited. The
compilers are ir.py's stand-ins.
"""

import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ir import blit, setup, title  # noqa: E402

FLOW = "command:Show the function's control-flow graph;diagramwait"
TREE = "command:Show the function's dominator tree;diagramwait"
CALLS = "command:Show the file's call graph;diagramwait"


def lines(out, *starts):
    """The lines of a dump that start so."""
    return [l for l in out if l.startswith(starts)]


def test_from_the_source(t):
    d = setup(t)
    b = blit(t, d, d + "/sum.cpp")
    out = b("vim:15G;" + FLOW + ";frame;diagramtab")
    t.check("the function the cursor is in, by the file's own compiler", title(out), "tab Control flow: total")
    print("\n".join(out))


def test_from_the_ir(t):
    d = setup(t)
    b = blit(t, d, d + "/sum.cpp")
    b("vim:15G;irdump:open:LLVM IR;command:Go to the split on the right")
    out = b("vim:gg/^if.then<CR>;" + FLOW + ";frame;diagramtab")
    print("\n".join(out))
    out = b("key:j;diagramwait;frame;diagramtab")
    print("\n".join(lines(out, ">", "lit")))
    out = b("key:Return;docdump")
    print("\n".join(out))
