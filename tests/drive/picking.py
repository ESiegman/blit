"""What the find box takes besides words (fuzzy.hpp: ext:cpp, !word, @ and
#) and several rows of it at once (Tab, Option+M or Alt+M, the primary key's
click), through the real key and text events.

`finddump` prints the box (its kind, what is typed, how many, the rows);
`findfoot` what its footer says on the left.
"""

import re

import find

INIT = find.INIT
MARK = "key:alt+M"


def both(t, script):
    """The list and the footer after a script."""
    w = find.fresh(t)
    return t.once("workdir:%s;frame;%s;findwait;frame;finddump;findfoot" % (w, script), w + "/README.md", size="1400x800")[-2:]


def rows(t, script):
    return both(t, script)[0].split(" : ", 1)[-1].replace(">", "")


def test_filters_by_name(t):
    t.init(INIT)
    names = lambda typed: rows(t, "key:cmd+P;text:" + typed)
    t.check("ext:", names("ext:cpp"), "src/main.cpp")
    t.check("two of them", names("ext:cpp,hpp"), "src/helper.hpp src/main.cpp")
    t.check("with a word", names("ext:cpp,hpp help"), "src/helper.hpp")
    t.check("!word", names("src !main"), "src/helper.hpp src/deep/inner.txt")
    t.check("!ext:", sorted(names("!ext:md").split()), [".gitignore", "src/deep/inner.txt", "src/helper.hpp", "src/main.cpp"])
    t.check("with a line", find.run(t, "key:cmd+P;text:ext:cpp main:2;key:Return;vimdump"), "NORMAL |  | 2:1 | the needle is here")
    t.check("a lone ! leaves the list", names("!"), names(""))
    foot = both(t, "key:cmd+P;text:ext:cpp !test")[1]
    t.check("the footer says what is left out (%s)" % foot, ".cpp" in foot and "test" in foot, True)


def test_filters_in_files(t):
    t.init(INIT)
    text = lambda typed: rows(t, "key:cmd+shift+F;text:" + typed)
    t.check("ext:", text("needle ext:cpp"), "src/main.cpp:2:5")
    t.check("!ext:", text("needle !ext:cpp"), "src/deep/inner.txt:2:14 src/helper.hpp:2:12")
    t.check("!a/folder/", text("needle !deep/"), "src/helper.hpp:2:12 src/main.cpp:2:5")
    t.check("!*.glob", text("needle !*.txt"), "src/helper.hpp:2:12 src/main.cpp:2:5")

    def code(typed, keys=""):
        w = find.fresh(t)
        t.write("work/src/c.cpp", "if (!ready) go();\nwhile (a != b) {}\ns = \"ext:cpp\";\n")
        return find.last(t.once("workdir:%s;frame;key:cmd+shift+F;%stext:%s;finddump" % (w, keys, typed), w + "/README.md", size="1400x800")).split(" : ", 1)[-1].replace(">", "")

    t.check("!ready is text", code("!ready").startswith("src/c.cpp:1:"), True)
    t.check("a != b too", code("a != b").startswith("src/c.cpp:2:"), True)
    t.check("\\ext:cpp: as it is written", code("\\ext:cpp").startswith("src/c.cpp:3:"), True)


def test_filters_in_a_list(t):
    t.init(INIT)
    got = find.run(t, "command:Choose a theme\u2026;frame;text:blit;finddump")
    less = find.run(t, "command:Choose a theme\u2026;frame;text:blit !light;finddump")
    t.check("!word on the rows' text", ("blit-light" in got, "blit-light" in less.split(" : ", 1)[-1], "blit" in less.split(" : ", 1)[-1]), (True, False, True))


def test_symbols_without_a_server(t):
    t.init(INIT)
    for sigil, why in ("@", "No headings here"), ("#", "language servers are off"):
        got = both(t, "key:cmd+P;text:" + sigil + "abc")[0]
        t.check(sigil + ": what is typed is kept, and the list says why it is empty (%s)" % got, sigil + "abc" in got and why in got, True)
    t.check("@: a Markdown file's headings", "Two" in find.run(t, "open:%s;key:cmd+P;text:@two;frame;finddump" % t.write("heads.md", "# One\n\n## Two\n")), True)


def test_marks(t):
    t.init(INIT)
    pick = "key:cmd+P;text:src;"
    t.check("Tab marks and goes on to the next", both(t, pick + "key:Tab;key:Tab")[1].split(" \u00b7 ")[0].strip(), "2 marked")
    t.check("marked again: not", both(t, pick + "key:Tab;key:Up;key:Tab")[1].startswith("1 marked"), False)
    t.check("the other key", both(t, pick + MARK)[1].split(" \u00b7 ")[0].strip(), "1 marked")
    opened = find.run(t, pick + "key:Tab;key:Tab;key:Return;frame;dump")
    t.check("Enter opens each (%s)" % opened, sorted(re.findall(r"[\w.]+", opened)), ["README.md", "helper.hpp", "main.cpp"])
    t.check("they stay as the words change", sorted(re.findall(r"[\w.]+", find.run(t, "key:cmd+P;text:main;key:Tab;key:ctrl+U;text:inner;key:Tab;key:Return;frame;dump"))), ["README.md", "inner.txt", "main.cpp"])
    right = find.run(t, pick + "key:Tab;key:Tab;key:cmd+Return;frame;dump")
    t.check("Cmd+Enter: to the right (%s)" % right, right.startswith("H([README.md*] | ") and "main.cpp" in right and "helper.hpp" in right, True)
    t.check("gone once it is shut", both(t, pick + "key:Tab;key:Escape;key:cmd+P;text:src")[1].startswith("1 marked"), False)


def test_marked_hits(t):
    t.init(INIT)
    hits = "key:cmd+shift+F;text:needle;findwait;"
    two = hits + MARK + ";" + MARK + ";"
    t.check("counted", both(t, two)[1].split(" \u00b7 ")[0].strip(), "2 marked")
    got = find.run(t, two + find.OPEN_HITS + ";resultsdump")
    t.check("only they are in the results' tab", ("inner.txt" in got, "helper.hpp" in got, "main.cpp" in got), (True, True, False))
    got = find.run(t, two + "key:Return;frame;dump")
    t.check("Enter opens each (%s)" % got, ("inner.txt" in got, "helper.hpp" in got, "main.cpp" in got), (True, True, False))
