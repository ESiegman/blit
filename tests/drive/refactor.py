"""The preview of a change to many files (src/app/apprefactor.cpp): what a
rename, a code action (of the test server's, tests/fake_lsp.cpp), Replace in
files or a move's #includes would change, as one diff with a checkbox for
each file and each change; what is unticked left as it is, the rest made as
one change that one undo takes back. And the #includes (and Python imports)
that named a file moved in the Files tab or in a folder edited as text,
fixed, in a CMake project that still builds; the links in Markdown and HTML
that did, and what a language server says names it.
"""

import os
import shutil
import subprocess

import drive

ENTER = "key:cmd+Return" if drive.sys.platform == "darwin" else "key:ctrl+Return"
UNDO = "command:Undo the last change to files;remotewait;settle;frame"
BASE = "blit.opt.git.enabled = false\nblit.opt.editor.restore = false\nblit.opt.editor.modal = %s\n"
A = "int shared = 1;\nint other;\nint more = shared;\n"
B = "shared = 2\n"
D = "shared in d, not open\n"


def right(n):
    return ";".join(["key:Right"] * n)


def setup(t, modal=False, flags=""):
    """A folder with the test server for it, its files as they start."""
    fake = os.path.join(os.path.dirname(t.binary), "blit_fakelsp")
    t.init('blit.opt.lsp.servers.fakec = { command = { "%s", %s"--name", "c" }, languages = { "cpp" }, roots = { ".root" } }\n' % (fake, flags)
           + "blit.opt.lsp.servers.ruff = { enabled = false }\n" + BASE % ("true" if modal else "false"))
    shutil.rmtree(t.path("proj"), ignore_errors=True)
    for name, text in ((".root", ""), ("a.cpp", A), ("b.py", B), ("d.cpp", D)):
        t.write("proj/" + name, text)
    return t.path("proj")


def run(t, P, script, file="a.cpp", env=None):
    return t.once("workdir:%s;frame;lspsettle;%s" % (P, script), P + "/" + file, size="1400x800", env=env)


def read(path):
    with open(path) as f:
        return f.read()


def texts(P):
    return tuple(read(P + "/" + f) for f in ("a.cpp", "b.py", "d.cpp"))


def said(out):
    return [l[6:] for l in out if l.startswith("blit: ")]


RENAME = right(5) + ";command:Rename the symbol, showing each edit…;lspwait;key:ctrl+U;text:common;key:Return;lspwait;settle"
ALL = (A.replace("shared", "common"), B.replace("shared", "common"), D.replace("shared", "common"))


def test_a_rename_looked_over_first(t):
    P = setup(t)
    out = run(t, P, RENAME + ";lsptext")
    t.check("one diff of the files, a checkbox for each and for each change", out[-1].split(" / ", 2)[0::2],
            ["Rename to common  · 4 changes in 3 files",
             " / [x] a.cpp  2 changes / [x] b.py   1 change / [x] d.cpp  1 change /  / [x] a.cpp  (2 changes) /   [x] 1 - int shared = 1; /         + int common = 1; /       2   int other; /   [x] 3 - int more = shared; /         + int more = common;"
             " /  / [x] b.py  (1 change) /   [x] 1 - shared = 2 /         + common = 2"
             " /  / [x] d.cpp  (1 change) /   [x] 1 - shared in d, not open /         + common in d, not open"])
    t.check("nothing changed yet", texts(P), (A, B, D))
    out = run(t, P, RENAME + ";" + ENTER + ";settle;dump")
    t.check("Cmd+Enter makes it, and the file it was asked for in is back", (texts(P), out[-1], said(out)[-1]), (ALL, ">[a.cpp*]", "Renamed: 4 edits in 3 files"))


def test_a_file_unticked_is_left_alone(t):
    P = setup(t)
    env = {"BLIT_STATE_DB": t.path("state/state.db")}
    # (The cursor starts on a.cpp in the list: ] to its first change, its second, then to b.py's; x there; and a.cpp's second.)
    pick = ";key:];key:];key:];key:x;key:[;key:x;frame;lsptext;"
    out = run(t, P, RENAME + pick + ENTER + ";settle", env=env)
    shown = [l for l in out if l.startswith("Rename to")][-1]
    t.check("how much is ticked", shown.split(" / ")[0], "Rename to common  · 2 of 4 changes in 2 of 3 files")
    t.check("a file with one of its two, and one with none", ("[-] a.cpp  (2 changes)" in shown, "[ ] b.py  (1 change)" in shown, "[x] d.cpp" in shown), (True, True, True))
    t.check("those unticked are untouched", texts(P), ("int common = 1;\nint other;\nint more = shared;\n", B, ALL[2]))
    t.check("said", said(out)[-1], "Renamed: 2 edits in 2 files")
    out = run(t, P, UNDO, env=env)
    t.check("one undo takes back the rest", (texts(P), said(out)[-1]), ((A, B, D), "Undone: the rename: 2 files changed"))


def test_the_checkboxes(t):
    P = setup(t)
    count = lambda out: [l.split(" / ")[0].split("· ")[1] for l in out if l.startswith("Rename to")]
    out = run(t, P, RENAME + ";clickat:8,2;release;frame;lsptext;clickat:16,5;release;frame;lsptext;clickat:8,8;release;frame;lsptext;key:a;lsptext;key:a;lsptext;" + ENTER)
    t.check("a click on a file's, on a change's, on a name (nothing), a: all, a: none", count(out),
            ["2 of 4 changes in 2 of 3 files", "1 of 4 changes in 1 of 3 files", "1 of 4 changes in 1 of 3 files", "4 changes in 3 files", "0 of 4 changes in 0 of 3 files"])
    t.check("nothing ticked: nothing made", (texts(P), said(out)[-1]), ((A, B, D), "Nothing is ticked"))
    out = run(t, P, RENAME + ";key:];key:];key:Return;frame;dump;statusdump")
    t.check("Enter goes to the place", (out[-2], "Ln 3" in out[-1]), (">[a.cpp* Rename to common]", True))
    # The same with Vim's keys on, by the leader's commands and ]c.
    P = setup(t, modal=True)
    out = run(t, P, "vim:5l;command:Rename the symbol, showing each edit…;lspwait;key:ctrl+U;text:common;key:Return;lspwait;settle;key:];key:c;key:];key:c;command:Preview: tick the change, or untick it;lsptext;"
              "command:Preview: make the changes ticked;settle")
    t.check("Vim's ]c, and the commands", (count(out), read(P + "/a.cpp")), (["3 of 4 changes in 3 files"], "int common = 1;\nint other;\nint more = shared;\n"))
    out = run(t, P, "command:Preview: make the changes ticked")
    t.check("with no preview in front: said", said(out)[-1], "No preview of changes in front: a rename, a code action or Replace in files opens one")


def test_many_files(t):
    """Forty files: a list with how many changes each has, and keys that go
    from file to file."""
    t.init("blit.opt.lsp.enabled = false\n" + BASE % "false")
    for i in range(40):
        t.write("many/src/f%02d.txt" % i, "needle\nx\n" + "needle again\n" * (i % 3))
    t.write("many/readme.txt", "nothing\n")
    w = t.path("many")
    ask = "workdir:%s;frame;key:cmd+shift+F;text:needle;key:cmd+shift+H;text:pin;findwait;key:alt+Return;settle;frame;" % w
    at = "frame;resultsdump;"
    cursor = lambda out: [next(i for i, x in enumerate(l.split(": ", 1)[1].split("|"), 1) if x.startswith(">")) for l in out if l.startswith("Replace ") and "|" in l]
    out = t.once(ask + "lsptext;" + at + "key:shift+];" + at + "key:shift+];" + at + "key:];" + at + "key:shift+[;" + at + "key:shift+[;" + at + "key:shift+[;" + at + "key:shift+[;" + at,
                 w + "/readme.txt", size="1400x800")
    shown = [l for l in out if l.startswith("Replace") and " / " in l][-1].split(" / ")
    t.check("how much in all", shown[0], "Replace needle with pin  · 79 changes in 40 files")
    t.check("then each file and its count", (shown[3:6], shown[42], len([l for l in shown if l.startswith("[x]")])),
            (["[x] src/f00.txt  1 change", "[x] src/f01.txt  2 changes", "[x] src/f02.txt  3 changes"], "[x] src/f39.txt  1 change", 80))
    first, second = shown.index("[x] src/f00.txt  (1 change)") + 1, shown.index("[x] src/f01.txt  (2 changes)") + 1
    t.check("on the list; }, } to the files, ] to a change; { to its file, the one before, the list, and there it stays", cursor(out),
            [4, first, second, second + 1, second, first, 4, 4])
    t.check("said there", said(out)[-1], "The first file")
    out = t.once(ask + "key:Down;key:x;key:Return;" + at + "key:shift+];key:x;" + ENTER + ";settle", w + "/readme.txt", size="1400x800")
    t.check("x on a row of the list is its file, Enter goes to it", (cursor(out), said(out)[-1]), ([second], "Replaced: 74 edits in 38 files"))
    t.check("those two left alone", (read(w + "/src/f01.txt"), read(w + "/src/f02.txt").count("needle"), read(w + "/src/f39.txt")), ("needle\nx\nneedle again\n", 3, "pin\nx\n"))
    # With Vim's keys on, the same two.
    t.init("blit.opt.lsp.enabled = false\n" + BASE % "true")
    out = t.once("workdir:%s;frame;command:Replace in files, showing each change first;text:needle again;key:Tab;text:pin;findwait;%s;settle;key:shift+];key:shift+];%s" % (w, ENTER, at), w + "/readme.txt", size="1400x800")
    t.check("and with Vim's keys", cursor(out), [[l for l in out if l.startswith("Replace ") and "|" in l][-1].split(": ", 1)[1].split("|").index(">[x] src/f02.txt  (2 changes)") + 1])


def test_a_preview_out_of_date(t):
    P = setup(t)
    out = run(t, P, RENAME + ";lua:local f = io.open('%s/d.cpp', 'w') f:write('new shared\\n') f:close();%s;settle" % (P, ENTER))
    t.check("a file changed since: nothing made, and why", (texts(P), said(out)[-1]), ((A, B, "new shared\n"), "Nothing changed, as the preview is out of date: d.cpp (changed since). Untick it, or ask again"))
    P = setup(t)
    os.chmod(P + "/d.cpp", 0o444)
    out = run(t, P, RENAME + ";lsptext;" + ENTER + ";settle")
    os.chmod(P + "/d.cpp", 0o644)
    t.check("a file that cannot be written: none is changed", texts(P), (A, B, D))


def test_from_the_renames_list(t):
    P = setup(t)
    on = right(5) + ";key:F2;lspwait;key:ctrl+U;text:common;key:Return;lspwait;"
    out = run(t, P, on + "key:Down;key:Down;key:Return;settle;frame;dump;key:x;lsptext")
    t.check("a file of F2's list: the preview, at that file", (out[-2], "[ ] b.py" in out[-1]), (">[a.cpp Rename to common*]", True))
    out = run(t, P, on + "key:Return;settle")
    t.check("its first row makes it all", texts(P), ALL)


def test_a_code_action(t):
    P = setup(t, flags='"--many", ')
    at = right(5) + ";key:alt+Return;lspwait;text:%s;key:Return;lspwait;settle;"
    loud = (A.replace("shared", "shared!"), B.replace("shared", "shared!"), D.replace("shared", "shared!"))
    out = run(t, P, at % "Say it louder" + "dump;lsptext")
    t.check("an action on several files shows its changes first", (out[-2], out[-1].split(" / ")[0], texts(P)), (">[a.cpp Say it louder*]", "Say it louder  · 4 changes in 3 files", (A, B, D)))
    run(t, P, at % "Say it louder" + ENTER + ";settle")
    t.check("and makes them", texts(P), loud)
    # A command, whose edit the server asks for: it hears whether it was made.
    P = setup(t, flags='"--many", ')
    out = run(t, P, at % "by command" + "dump;" + ENTER + ";lspwait;settle;toastdump")
    t.check("one the server asks for: shown, made, the server told", ([l for l in out if l.startswith(">[")], texts(P), "fake: applied true" in "\n".join(out)), ([">[a.cpp Louder*]"], loud, True))
    P = setup(t, flags='"--many", ')
    out = run(t, P, at % "by command" + "key:cmd+W;settle;lspwait;settle;toastdump")
    t.check("closed with nothing made: told so", (texts(P), "fake: applied false" in "\n".join(out)), ((A, B, D), True))
    # One file's: made at once, or shown first when asked to be.
    out = run(t, P, at % "comment above" + "lsptext")
    t.check("an action on this file alone is made at once", out[-1].startswith("// fake / "), True)
    P = setup(t)
    out = run(t, P, right(5) + ";command:Code actions, showing each edit first…;lspwait;text:comment above;key:Return;lspwait;settle;lsptext;" + ENTER + ";settle;lsptext")
    shown = [l for l in out if " / " in l]
    t.check("or shown first, when asked", (shown[-2].split(" / ")[0], shown[-1].startswith("// fake / ")), ("Add a comment above  · 1 change in 1 file", True))


def test_a_key_in_the_list_shows_the_edit_first(t):
    """Option+Enter on an action: its edit first, in a list of one sort too."""
    shown = lambda out: [l.split(" / ")[0] for l in out if "1 change in 1 file" in l]
    for opens in ("key:alt+Return", "command:Refactor…"):
        for title, done in (("comment above", "// fake\n" + A), ("capitals", A.replace("shared = 1", "SHARED = 1"))):  # (a command's edit, and one filled in when asked for)
            P = setup(t)
            out = run(t, P, right(5) + ";" + opens + ";lspwait;text:" + title + ";key:alt+Return;lspwait;settle;lsptext;" + ENTER + ";settle;lsptext")
            t.check("%s, %s: the edit first, then made" % (opens, title), (len(shown(out)), out[-1].replace(" / ", "\n").strip()), (1, done.strip()))
    P = setup(t)
    out = run(t, P, right(5) + ";command:Refactor…;lspwait;text:comment above;key:Return;lspwait;settle;lsptext")
    t.check("Enter alone makes it at once", (shown(out), out[-1].startswith("// fake / ")), ([], True))
    # The list opened again has the key too.
    P = setup(t)
    out = run(t, P, right(5) + ";key:alt+Return;lspwait;text:comment above;key:Escape;command:Reopen the last finder;key:alt+Return;lspwait;settle;lsptext")
    t.check("reopened: the same", len(shown(out)), 1)


def test_replace_in_files(t):
    t.init("blit.opt.lsp.enabled = false\n" + BASE % "false")
    env = {"BLIT_STATE_DB": t.path("state/state.db")}
    w = t.path("work")

    def fresh():
        shutil.rmtree(w, ignore_errors=True)
        t.write("work/one.txt", "the needle\nand needle again needle\n")
        t.write("work/two.txt", "a needle\n")
        t.write("work/open.txt", "needle\n")
        t.write("work/readme.txt", "nothing\n")

    def now():
        return tuple(read(w + "/" + f) for f in ("one.txt", "open.txt", "two.txt"))

    fresh()
    ask = "workdir:%s;frame;key:cmd+shift+F;text:needle;key:cmd+shift+H;text:pin;findwait;" % w
    out = t.once(ask + "key:alt+Return;settle;frame;lsptext;key:];key:];key:x;%s;settle" % ENTER, w + "/readme.txt", size="1400x800", env=env)
    shown = [l for l in out if l.startswith("Replace")][-1]
    t.check("Option+Enter: every change first, those on one line together", shown.split(" / ", 2)[0::2],
            ["Replace needle with pin  · 4 changes in 3 files",
             " / [x] one.txt   2 changes / [x] open.txt  1 change / [x] two.txt   1 change /  / [x] one.txt  (2 changes) /   [x] 1 - the needle /         + the pin /   [x] 2 - and needle again needle /         + and pin again pin"
             " /  / [x] open.txt  (1 change) /   [x] 1 - needle /         + pin /  / [x] two.txt  (1 change) /   [x] 1 - a needle /         + a pin"])
    t.check("one unticked, the rest made", (now(), said(out)[-1]), (("the pin\nand needle again needle\n", "pin\n", "a pin\n"), "Replaced: 3 edits in 3 files"))
    out = t.once("workdir:%s;frame;%s" % (w, UNDO), w + "/readme.txt", size="1400x800", env=env)
    t.check("one undo", (now(), said(out)[-1]), (("the needle\nand needle again needle\n", "needle\n", "a needle\n"), "Undone: the replace in files: 3 files changed"))
    # From the question too, by the command, and with a regular expression's groups.
    out = t.once(ask + "key:cmd+Return;key:alt+Return;settle;dump", w + "/readme.txt", size="1400x800")
    t.check("asked already: each change instead", out[-1], ">[readme.txt Replace needle with pin*]")
    out = t.once("workdir:%s;frame;command:Replace in files, showing each change first;text:\\(a\\) needle;key:alt+R;key:Tab;text:\\1 pin;findwait;%s;settle;lsptext" % (w, ENTER), w + "/readme.txt", size="1400x800")
    t.check("the command's box: Cmd+Enter shows them", out[-1].split(" / ")[0::4], ["Replace \\(a\\) needle with \\1 pin  · 1 change in 1 file", "  [x] 1 - a needle"])


CMAKE = """cmake_minimum_required(VERSION 3.16)
project(shapes CXX)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
add_executable(shapes src/main.cpp src/area.cpp)
target_include_directories(shapes PRIVATE include)
"""
SHAPES = {
    "CMakeLists.txt": CMAKE,
    "include/detail/unit.hpp": "#pragma once\nusing unit = int;\n",
    "include/shape.hpp": '#pragma once\n#include "detail/unit.hpp"\nunit area(unit side);\n',
    "src/local.hpp": "#pragma once\n#include <shape.hpp>\ninline unit twice(unit n) { return 2 * n; }\n",
    "src/area.cpp": '#include "shape.hpp"\nunit area(unit side) { return side * side; }\n',
    "src/main.cpp": '#include <cstdio>\n\n#include "local.hpp"\n#include "shape.hpp"  // the shapes\n// #include "shape.hpp"\nint main() { std::printf("%d\\n", twice(area(3))); }\n',
}


def shapes(t):
    t.init("blit.opt.lsp.enabled = false\n" + BASE % "true")
    shutil.rmtree(t.path("shapes"), ignore_errors=True)
    for name, text in SHAPES.items():
        t.write("shapes/" + name, text)
    return t.path("shapes")


def now(P):
    out = {}
    for d, dirs, files in os.walk(P):
        dirs[:] = [x for x in dirs if x != "build"]
        for f in files:
            out[os.path.relpath(os.path.join(d, f), P)] = read(os.path.join(d, f))
    return out


def built(t, P):
    """The project built (from its build folder as it is) and run."""
    cmake = t.tool("cmake")
    for words in ([cmake, "-S", P, "-B", P + "/build"], [cmake, "--build", P + "/build"]):
        r = subprocess.run(words, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        if r.returncode:
            return r.stdout
    return subprocess.run([P + "/build/shapes"], stdout=subprocess.PIPE, text=True).stdout


def test_a_header_moved_still_builds(t):
    P = shapes(t)
    env = {"BLIT_STATE_DB": t.path("state/state.db")}
    t.check("the project builds", built(t, P), "18\n")
    out = t.once("workdir:%s;frame;command:Edit the folder as text;remotewait;vim:2GIgeo/<Esc>;key:cmd+s;asked;remotewait;settle;finddump;key:Return;settle" % P, P + "/include/shape.hpp", size="1400x800", env=env)
    t.check("offered once it is moved", [l for l in out if l.startswith("pick")],
            ["pick [] (on a file: its changes first) 4 : >Update the #includes: 3 edits in 3 files src/area.cpp  1 edit src/local.hpp  1 edit src/main.cpp  1 edit"])
    want = dict(SHAPES)
    want["include/geo/shape.hpp"] = want.pop("include/shape.hpp")
    want["src/local.hpp"] = want["src/local.hpp"].replace("<shape.hpp>", "<geo/shape.hpp>")
    want["src/area.cpp"] = want["src/area.cpp"].replace('"shape.hpp"', '"geo/shape.hpp"')
    want["src/main.cpp"] = want["src/main.cpp"].replace('#include "shape.hpp"  //', '#include "geo/shape.hpp"  //')
    t.check("every #include that named it, by the include folder, as it was written", now(P), want)
    t.check("said", said(out)[-1], "Includes updated: 3 edits in 3 files")
    t.check("and it builds", built(t, P), "18\n")
    t.once("workdir:%s;frame;%s" % (P, UNDO), P + "/src/main.cpp", size="1400x800", env=env)
    t.check("one undo: the header back, and the #includes", now(P), SHAPES)
    t.check("which builds too", built(t, P), "18\n")


def test_renamed_in_the_files_tab(t):
    # With no compile commands to go by; and a file of the list unticked.
    P = shapes(t)
    env = {"BLIT_STATE_DB": t.path("state/state.db")}
    rename = "workdir:%s;frame;key:cmd+shift+E;panel;text:shape;key:F2;key:cmd+A;text:%s;key:Return;treewait;settle;"
    out = t.once(rename % (P, "form.hpp") + "finddump;key:Down;key:Return;settle;key:x;lsptext;%s;settle" % ENTER, P + "/include/shape.hpp", size="1400x800", env=env)
    t.check("offered", [l for l in out if l.startswith("pick")],
            ["pick [] (on a file: its changes first) 4 : >Update the #includes: 3 edits in 3 files src/area.cpp  1 edit src/local.hpp  1 edit src/main.cpp  1 edit"])
    got = now(P)
    t.check("the one unticked left alone, the others changed",
            (got["src/area.cpp"].split("\n")[0], got["src/local.hpp"].split("\n")[1], got["src/main.cpp"].split("\n")[3], "include/form.hpp" in got),
            ('#include "shape.hpp"', "#include <form.hpp>", '#include "form.hpp"  // the shapes', True))
    t.once("workdir:%s;frame;%s" % (P, UNDO), P + "/src/main.cpp", size="1400x800", env=env)
    t.check("one undo, the rename with them", now(P), SHAPES)
    # Moved by a path typed: what it includes itself, from where it is now.
    out = t.once(rename % (P, "../src/shape.hpp") + "key:Return;settle", P + "/include/shape.hpp", size="1400x800", env=env)
    got = now(P)
    t.check("moved beside those that use it: only <> no longer finds it, and its own is found from the folder above",
            (got["src/shape.hpp"].split("\n")[1], got["src/local.hpp"].split("\n")[1], got["src/area.cpp"].split("\n")[0]),
            ('#include "../include/detail/unit.hpp"', '#include "shape.hpp"', '#include "shape.hpp"'))


def test_a_folder_moved(t):
    P = shapes(t)
    built(t, P)
    out = t.once("workdir:%s;frame;command:Edit the folder as text;remotewait;vim:1Gccparts/<Esc>;key:cmd+s;asked;remotewait;settle;key:Return;settle" % P, P + "/include/shape.hpp", size="1400x800")
    t.check("a folder renamed: the files in it named anew", (said(out)[-1], now(P)["include/shape.hpp"].split("\n")[1]), ("Includes updated: 1 edit in 1 file", '#include "parts/unit.hpp"'))
    t.check("and it builds", built(t, P), "18\n")


def test_verilog_and_an_open_file(t):
    # Another language's includes; and a file open with changes of its own:
    # changed there, and not written for it.
    t.init("blit.opt.lsp.enabled = false\n" + BASE % "false")
    t.write("rtl/.hg/keep", "")
    t.write("rtl/defs.svh", "`define W 8\n")
    t.write("rtl/top.sv", '`include "defs.svh"\nmodule top; endmodule\n')
    t.write("rtl/alu.sv", '`include "defs.svh"\nmodule alu; endmodule\n')
    P = t.path("rtl")
    out = t.once("workdir:%s;frame;open:%s/top.sv;key:End;text: // mine;open:%s/defs.svh;key:cmd+shift+E;panel;text:defs;key:F2;key:cmd+A;text:params.svh;key:Return;treewait;settle;key:Return;settle;open:%s/top.sv;lsptext" % (P, P, P, P),
                 size="1400x800")
    t.check("the file open is changed in its tab", out[-1].split(" / ")[0], '`include "params.svh" // mine')
    t.check("not written, as it has changes of its own; the other is", (read(P + "/top.sv").split("\n")[0], read(P + "/alu.sv").split("\n")[0]), ('`include "defs.svh"', '`include "params.svh"'))


SITE = {
    ".hg/keep": "",
    "README.md": "# Site\n\nRead [the guide](docs/guide.md#start), ![a chart](docs/img/chart.png) and\n[docs/other.md](docs/other.md).\n\n`[code](docs/guide.md)`\n\n[ref]: docs/guide.md \"The guide\"\n",
    "docs/guide.md": "# Guide\n\nBack [home](../README.md), [other](other.md), ![](img/chart.png), [web](https://example.com/guide.md).\n",
    "docs/other.md": "See [the guide](./guide.md).\n",
    "docs/img/chart.png": "png\n",
    "index.html": '<a href="docs/guide.md">Guide</a>\n<img src="docs/img/chart.png">\n<!-- <a href="docs/guide.md"> -->\n',
}


def site(t):
    t.init("blit.opt.lsp.enabled = false\n" + BASE % "false")
    shutil.rmtree(t.path("site"), ignore_errors=True)
    for name, text in SITE.items():
        t.write("site/" + name, text)
    return t.path("site")


def rename_in_files(P, name, to):
    """The Files tab's F2 on the file with that name."""
    return "workdir:%s;frame;key:cmd+shift+E;panel;text:%s;key:F2;key:cmd+A;text:%s;key:Return;lspwait;treewait;settle;" % (P, name, to)


def test_links_follow_a_file(t):
    P = site(t)
    env = {"BLIT_STATE_DB": t.path("state/state.db")}
    out = t.once(rename_in_files(P, "guide", "the manual.md") + "finddump;key:Return;settle", P + "/docs/guide.md", size="1400x800", env=env)
    t.check("a document renamed: the links to it offered, code and comments left out", [l for l in out if l.startswith("pick")],
            ["pick [] (on a file: its changes first) 4 : >Update the links: 4 edits in 3 files README.md  2 edits docs/other.md  1 edit index.html  1 edit"])
    want = dict(SITE)
    want["docs/the manual.md"] = want.pop("docs/guide.md")
    want["README.md"] = want["README.md"].replace("(docs/guide.md#start)", "(docs/the%20manual.md#start)").replace("]: docs/guide.md", "]: docs/the%20manual.md")
    want["docs/other.md"] = "See [the guide](./the%20manual.md).\n"
    want["index.html"] = want["index.html"].replace('<a href="docs/guide.md">Guide', '<a href="docs/the%20manual.md">Guide')
    t.check("each as it was written", now(P), want)
    t.check("said", said(out)[-1], "Links updated: 4 edits in 3 files")
    t.once("workdir:%s;frame;%s" % (P, UNDO), P + "/README.md", size="1400x800", env=env)
    t.check("one undo: the name back, and the links", now(P), SITE)
    # Moved to another folder: what it links to itself, from where it is now.
    t.once(rename_in_files(P, "guide", "../guide.md") + "key:Return;settle", P + "/docs/guide.md", size="1400x800", env=env)
    got = now(P)
    t.check("moved up a folder: its own links too", (got["guide.md"].split("\n")[2], got["docs/other.md"]),
            ("Back [home](README.md), [other](docs/other.md), ![](docs/img/chart.png), [web](https://example.com/guide.md).", "See [the guide](../guide.md).\n"))
    P = site(t)
    out = t.once(rename_in_files(P, "guide", "manual.md") + "key:Escape;settle", P + "/docs/guide.md", size="1400x800", env=env)
    t.check("not wanted: only the file's name is changed", now(P), {("docs/manual.md" if k == "docs/guide.md" else k): v for k, v in SITE.items()})


def test_links_follow_a_folder(t):
    P = site(t)
    t.once("workdir:%s;frame;command:Edit the folder as text;remotewait;vim:/img<CR>ccpictures/<Esc>;key:cmd+s;asked;remotewait;settle;key:Return;settle" % P, P + "/docs/guide.md", size="1400x800")
    got = now(P)
    t.check("an image's folder renamed: Markdown's images and HTML's", ("docs/pictures/chart.png" in got, got["README.md"].count("docs/pictures/chart.png"), got["docs/guide.md"].count("![](pictures/chart.png)"), got["index.html"].split("\n")[1]),
            (True, 1, 1, '<img src="docs/pictures/chart.png">'))


def moved_with_server(t, flags=""):
    log = t.path("moves.log")
    if os.path.exists(log):
        os.remove(log)
    P = setup(t, flags='"--moves", "%s", %s' % (log, flags))
    t.write("proj/a.cpp", "int main() {}\n")
    t.write("proj/d.cpp", "import a; // a, d\n")
    t.write("proj/README.md", "[a](a.cpp)\n")
    out = t.once("workdir:%s;frame;lspsettle;" % P + rename_in_files(P, "a.cpp", "app.cpp").split(";", 2)[2] + "finddump;key:Return;settle;lspsettle", P + "/a.cpp", size="1400x800")
    return P, out, read(log).split("\n")[:-1] if os.path.exists(log) else []


def test_a_language_server_is_asked(t):
    P, out, log = moved_with_server(t)
    t.check("what the server says names the file, and the links, in one list", [l for l in out if l.startswith("pick")],
            ["pick [] (on a file: its changes first) 3 : >Update the imports and links: 3 edits in 2 files README.md  1 edit d.cpp  2 edits"])
    t.check("made", (read(P + "/d.cpp"), read(P + "/README.md"), os.path.exists(P + "/app.cpp"), os.path.exists(P + "/a.cpp")), ("import app; // app, d\n", "[a](app.cpp)\n", True, False))
    t.check("asked before, told after", log, ["will a.cpp app.cpp", "did a.cpp app.cpp"])
    P, out, log = moved_with_server(t, '"--late", "8000", ')
    t.check("one that never answers: renamed all the same, a few seconds later, and the links offered", (os.path.exists(P + "/app.cpp"), read(P + "/README.md"), read(P + "/d.cpp"), "Asking the language server" in " ".join(out)),
            (True, "[a](app.cpp)\n", "import a; // a, d\n", True))
