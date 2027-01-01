"""The start screen, through the real key and text events: when it shows,
what its keys do, and the list of files and folders opened lately (kept
in a scratch file named by BLIT_RECENT_FILE, never the real one).

(A run here ends as a shell run of --script did: by its end, not by a
quit.)
"""

import os
import re
import shutil

import drive

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
ACTIONS = "n:New file p:New project… o:Open a file… f:Go to file s:Search in files d:Open a folder… r:Connect to a server… N:Notes c:Settings q:Quit"
AFTER_N = ACTIONS[len("n:New file ") :]
# (The welcome page starts on New Project, its main button.)
AT_P = "start n:New file >" + AFTER_N


def setup(t):
    t.write("work/src/main.cpp", "int main() {}\n")
    t.write("work/notes.txt", "notes\n")
    t.init(INIT)
    t.write("modal.lua", "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n")
    t.write("off.lua", "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.start_screen = false\n")
    t.write("plain.lua", INIT + "blit.opt.editor.toolbar = false\n")  # (the plain frame: the page is one column of rows)


def forget(t):
    """No file opened lately."""
    if os.path.exists(t.path("recent")):
        os.remove(t.path("recent"))


def lines(t, script, arg=None, env=None, size="1000x700"):
    """Every line a run printed (the test's folder written ~), the run ended by its end."""
    b = t.blit(*([arg] if arg else []), size=size, env=env)
    a = b._send({"script": script})
    if "error" in a:
        raise drive.Failed(a["error"])
    try:
        b.proc.stdin.close()
    except BrokenPipeError:
        pass
    b.proc.wait(timeout=60)
    return [l.replace(t.dir, "~") for l in b.started + a.get("log", []) + a.get("out", [])]


def run(t, script, arg=None, init=None, size="1000x700"):
    """The last line the run printed; init: the init.lua for this run only."""
    out = lines(t, "workdir:%s;frame;%s" % (t.path("work"), script), arg, env={"BLIT_INIT": t.path(init + ".lua")} if init else None, size=size)
    return out[-1] if out else ""


def chosen(t, keys, init=None, size="1800x1400"):
    """What the keys leave chosen on the start screen: an item's key ("p",
    "1"), or "template:KIND"."""
    got = run(t, (keys + ";" if keys else "") + "frame;startdump", init=init, size=size)
    if " >" not in got:
        return got
    rest = got.split(" >", 1)[1]
    return rest if rest.startswith("template:") else rest.split(":", 1)[0]


def test_when_it_shows(t):
    setup(t)
    forget(t)
    t.check("started with no file: the start screen, New project chosen", run(t, "startdump"), AT_P)
    t.check("in the plain frame, its first row: New file", run(t, "startdump", init="plain"), "start >n:New file " + AFTER_N)
    t.check("started with a file: none", run(t, "startdump", t.path("work/notes.txt")), "no start screen")
    t.check("editor.start_screen = false: none", run(t, "startdump", init="off"), "no start screen")


def test_its_keys(t):
    setup(t)
    forget(t)
    t.check("n: an empty file, and what is typed goes into it", run(t, "text:n;text:hi;frame;statusdump"), "untitled ● | Ln 1, Col 3 Spaces: 4 LF Plain text")
    t.check("Esc: gone", run(t, "key:Escape;frame;startdump"), "no start screen")
    t.check("j and k, Down and Up choose (the plain frame: down its one column)", run(t, "text:j;text:j;text:j;key:Down;key:Up;frame;startdump", init="plain"), "start n:New file p:New project… o:Open a file… >f:Go to file s:Search in files d:Open a folder… r:Connect to a server… N:Notes c:Settings q:Quit")
    # The application's own chords reach it past the page: Command search, Go
    # to file (Ctrl+P where Ctrl is the shortcut key: not a move up the list,
    # which is Ctrl+P only on a Mac) and Flash the board (Alt+Shift+B there).
    forget(t)
    got = run(t, "keyof:Command search;finddump")
    t.check("Command search's chord: its box, not a move on the list", "Command search" if got.startswith("commands [] ") else got, "Command search")
    forget(t)
    got = run(t, "keyof:Go to file;finddump")
    t.check("Go to file's chord: its box, not a move on the list", "Go to file" if got.startswith("names [] ") else got, "Go to file")
    forget(t)
    # (What the command looks at first waited for: settle. An ST-LINK
    # plugged in, in a stand-in sysfs, for the probes it then offers: the
    # tests see no USB devices but their own, and with none it says so.)
    for f, v in (("idVendor", "0483"), ("idProduct", "3748"), ("bDeviceClass", "00"), ("product", "STM32 STLink")):
        t.write("usb/1-1/" + f, v + "\n")
    t.env["BLIT_USB_ROOT"] = t.path("usb")
    t.check("Flash the board's chord: the command's", run(t, "keyof:Flash the board;settle"), "blit: No run configuration has a board: choose its probe, then it is flashed")
    t.env["BLIT_USB_ROOT"] = t.path("nousb")
    t.check("Enter does what is chosen: the box that finds files", run(t, "key:Down;key:Right;key:Return;findwait;finddump"), "names [] 2 of 2 : >notes.txt src/main.cpp")
    t.check("o: a file opened by its path", run(t, "text:o;finddump"), "open [~/work/] 3 : >../ src/ notes.txt")
    t.check("Esc shuts the box, and the start screen is still there", run(t, "text:o;key:Escape;frame;startdump"), "start n:New file p:New project… >" + ACTIONS[len("n:New file p:New project… ") :])
    t.check("a file opened from the box: the start screen is gone", run(t, "text:o;text:notes.txt;key:Return;frame;statusdump"), "notes.txt | Ln 1, Col 1 Spaces: 4 LF Plain text")
    shutil.copy(t.path("init.lua"), t.path("settings.lua"))
    t.check("c: the settings screen, in place of the empty tab", run(t, "text:c;frame;dump", init="settings"), ">[Settings*]")
    t.check("with Vim: n, then Vim's keys", run(t, "text:n;text:ihello;key:Escape;frame;vimdump", init="modal"), "NORMAL |  | 1:5 | hello")


def test_opened_lately(t):
    # Opened lately: what is kept, what is shown, what the keys open.
    setup(t)
    forget(t)
    W = t.path("work")
    run(t, "frame", W + "/notes.txt")
    run(t, "text:o;text:src/main.cpp;key:Return;frame")
    with open(t.path("recent")) as f:
        got = "".join(l.replace(t.dir, "~") + " " for l in f.read().split("\n")[:-1])
    t.check("files opened are kept, the latest first", got, "f\t~/work/src/main.cpp f\t~/work/notes.txt ")
    with open(t.path("recent"), "a") as f:
        f.write("d\t%s/src\nf\t%s/gone.txt\n" % (W, W))
    t.check("shown with numbers; one that is gone is left out", run(t, "startdump"), "%s 1:~/work/src/main.cpp 2:~/work/notes.txt 3:~/work/src/" % AT_P)
    t.check("a number opens it", run(t, "text:2;frame;statusdump"), "notes.txt | Ln 1, Col 1 Spaces: 4 LF Plain text")
    t.check("a folder: it is the first of those opened lately now, and the start screen stays", run(t, "text:3;frame;startdump"), "start n:New file %s >1:~/work/src/ 2:~/work/notes.txt 3:~/work/src/main.cpp" % AFTER_N)
    t.check("and it is the working directory", run(t, "text:1;frame;lua:print(blit.workdir())"), "blit: ~/work/src")


def test_taken_off_the_list(t):
    # Delete on one of those opened lately: off the list, not off the disk;
    # the one after it chosen, or with none after the one before.
    setup(t)
    W = t.path("work")

    def fill():
        with open(t.path("recent"), "w") as f:
            f.write("f\t%s/notes.txt\nd\t%s/src\nf\t%s/src/main.cpp\n" % (W, W, W))

    def kept():
        with open(t.path("recent")) as f:
            return f.read().replace(t.dir, "~").split("\n")[:-1]

    t.write("narrow.lua", INIT + "blit.opt.editor.toolbar = false\n")
    for page, init in (("the welcome page", None), ("the plain page", "narrow")):
        fill()
        up = "key:End;frame;"
        there = lambda script: run(t, script + "frame;startdump", init=init).split(" 1:", 1)
        if init:
            got = there(up + "key:Up;key:Delete;")
            t.check(page + ": the second taken off, the next one chosen", (got[1], kept()), ("~/work/notes.txt >2:~/work/src/main.cpp", ["f\t~/work/notes.txt", "f\t~/work/src/main.cpp"]))
            fill()
            got = there(up + "key:Backspace;")
            t.check(page + ": the last (Backspace): the one before", (got[1], kept()), ("~/work/notes.txt >2:~/work/src/", ["f\t~/work/notes.txt", "d\t~/work/src"]))
            fill()
            got = there(up + "key:Delete;frame;key:Delete;frame;key:Delete;")
            t.check(page + ": all of them", (len(got), " >n:New file " in got[0], kept()), (1, True, []))
        else:
            got = run(t, "key:Down;key:Down;key:Delete;frame;startdump", size="1800x1400").split(" >1:", 1)
            t.check(page + ": the first", (got[1], kept()), ("~/work/src/ 2:~/work/src/main.cpp", ["d\t~/work/src", "f\t~/work/src/main.cpp"]))
    t.check("still on disk", os.path.exists(W + "/notes.txt") and os.path.exists(W + "/src/main.cpp"), True)
    fill()
    run(t, "key:Delete;frame")
    t.check("on a button: nothing", len(kept()), 3)


def test_two_at_once(t):
    # Two blits at once: what one opens is not lost when the other adds its own.
    setup(t)
    forget(t)
    W = t.path("work")
    b = t.blit(size="1000x700")
    b("workdir:%s;frame;startdump" % W)
    run(t, "frame", W + "/notes.txt")
    b("open:%s/src/main.cpp;frame" % W)
    b.close()
    with open(t.path("recent")) as f:
        t.check("both kept", f.read().replace(t.dir, "~").split("\n")[:-1], ["f\t~/work/src/main.cpp", "f\t~/work/notes.txt"])


def test_a_narrow_one(t):
    # Too narrow for the welcome page: the plain one, with what it shows and
    # the row chosen its own.
    setup(t)
    forget(t)
    t.check("its first row chosen, and all that is chosen shown", run(t, "startdump", size="400x700"), "start >n:New file " + AFTER_N)
    t.check("Down goes down its one column", chosen(t, "key:Down;key:Down", size="400x700"), "o")


def test_kinds_added_later(t):
    # A kind of project a script adds once the page is up is on it.
    setup(t)
    forget(t)
    add = "frame;lua:blit.project.add('Mine', { create = function() end });frame;key:shift+Tab"
    t.check("the last template", chosen(t, add, size="1800x2200"), "template:Mine")
    t.check("and gone with it", chosen(t, "frame;lua:blit.project.add('Mine', { create = function() end });frame;lua:blit.project.remove('Mine');frame;key:shift+Tab", size="1800x2200"), chosen(t, "frame;key:shift+Tab", size="1800x2200"))


def test_recent_notes(t):
    # The last three notes opened in the Notes window (its list is in notes/,
    # beside the code windows' own), of the notes folder there is now; under
    # the Notes button, or a heading of their own in the plain frame.
    setup(t)
    forget(t)
    notes = os.path.realpath(t.path("Vault"))
    for n in ("a.md", "b.md", "in/c.md", "d.md"):
        t.write("Vault/" + n, "x\n")
    t.write("notes/recent", "")
    with open(t.path("notes/recent"), "w") as f:
        f.write("d\t%s\n" % notes + "".join("f\t%s\n" % p for p in (notes + "/in/c.md", notes + "/gone.md", "/elsewhere/o.md", notes + "/a.md", notes + "/b.md", notes + "/d.md")))
    t.init(INIT + 'blit.opt.notes.folder = "%s"\n' % notes)
    t.write("plain.lua", INIT + 'blit.opt.editor.toolbar = false\nblit.opt.notes.folder = "%s"\n' % notes)
    three = " :~/Vault/in/c.md :~/Vault/a.md :~/Vault/b.md"
    t.check("the last three, those there still", run(t, "startdump"), AT_P + three)
    t.check("in the plain frame too", run(t, "startdump", init="plain"), "start >n:New file " + AFTER_N + three)
    on_page = "key:Tab;" * 11  # (past the big buttons and the small ones)
    t.check("Tab goes through them after the buttons", run(t, on_page + "frame;startdump", size="1800x1400").split(" >")[1], ":~/Vault/a.md :~/Vault/b.md")
    t.check("one chosen: for the Notes window", [l for l in lines(t, "frame;" + on_page + "key:Return;settle:3000", size="1800x1400") if "Notes window" in l], ["blit: opens the Notes window: ~/Vault ~/Vault/a.md"])
    t.check("Delete: off the list, the next one chosen", run(t, on_page + "key:Delete;frame;startdump", size="1800x1400").split("Quit")[1], " :~/Vault/in/c.md >:~/Vault/b.md :~/Vault/d.md")
    with open(t.path("notes/recent")) as f:
        t.check("its own list, the folder's others kept", ("/a.md" in f.read(), os.path.exists(notes + "/a.md")), (False, True))


def test_arrows_on_the_welcome_page(t):
    # The arrows go to what is beside the chosen thing that way, as the page
    # is laid out: the five big buttons in a row, the small ones under them,
    # Recent Projects under those at the left and the templates beside it in
    # two columns. Tab goes in the order it reads in. (In a room large enough
    # for all of Recent and the templates, and wide enough that the small
    # buttons end before Notes.)
    setup(t)
    forget(t)
    W = t.path("work")
    with open(t.path("recent"), "w") as f:
        f.write("f\t%s/src/main.cpp\nf\t%s/notes.txt\nd\t%s/src\n" % (W, W, W))
    c = lambda keys, **kw: chosen(t, keys, **kw)
    t.check("it starts on New Project", c(""), "p")
    t.check("Right: along the big buttons", [c("key:Right"), c("key:Right;key:Right"), c("key:Right;key:Right;key:Right")], ["d", "o", "r"])
    t.check("and no further than their row's end, either way", [c("key:Right;key:Right;key:Right;key:Right;key:Right"), c("key:Left")], ["N", "p"])
    t.check("Down from New Project: New File, under it", c("key:Down"), "n")
    t.check("then down Recent Projects, to its end", [c("key:Down;key:Down"), c("key:Down;key:Down;key:Down;key:Down"), c("key:Down;key:Down;key:Down;key:Down;key:Down")], ["1", "3", "3"])
    t.check("and Up back the way it came", c("key:Down;key:Down;key:Up;key:Up"), "p")
    t.check("along the small buttons", c("key:Down;key:Right;key:Right;key:Right;key:Right"), "q")
    t.check("Up and Down keep to the column they began in", c("key:Down;key:Right;key:Right;key:Right;key:Down;key:Up"), "c")
    # (How far the small buttons reach is the machine's font's width, and
    # its keys', "Ctrl+Shift+F" or "⇧⌘F": under Notes, and Down goes to the
    # last; or not, and it goes to the template there, whose Up is the last
    # button where that is over it.)
    under = [c("key:Right;key:Right;key:Right;key:Right;key:Down"), c("key:Right;key:Right;key:Right;key:Right;key:Down;key:Up")]
    t.check("Down from Notes, the last, to what is under it, and Up from there", under in (["q", "N"], ["template:HIP", "N"], ["template:HIP", "q"]) or under, True)
    t.check("Right from Recent Projects: the template beside it", c("key:Down;key:Down;key:Right"), "template:C++")
    t.check("and Left, back", c("key:Down;key:Down;key:Right;key:Left"), "1")
    t.check("around the templates' grid", [c("key:Down;key:Down;key:Right;key:Right"), c("key:Down;key:Down;key:Right;key:Down")], ["template:HIP", "template:C"])
    t.check("h j k l as the arrows", c("text:j;text:l;text:h;text:k"), "p")
    t.check("Tab: in the order it reads in", [c("key:Tab"), c("key:Tab;" * 5), c("key:Tab;key:shift+Tab")], ["d", "n", "p"])
    t.check("Shift+Tab from the first: round to the last template", c("key:shift+Tab"), "template:MATLAB")
    t.check("Home and End: the first and the last", [c("key:End"), c("key:End;key:Home")], ["template:MATLAB", "p"])
    got = run(t, "key:Down;key:Down;key:Right;key:Right;key:Down;key:Return;frame;startdump", size="1800x1400")
    t.check("Enter on a template: the New project tab, with its kind", got.split(" name=")[0], "new project: kind=Python")
    t.check("the plain frame: Right and Left go nowhere, Down down its column", [c("key:Right;key:Left", init="plain"), c("key:Down", init="plain")], ["n", "p"])


def test_a_box_over_it(t):
    # A box opened over it (Go to file, by its key there: Ctrl+P, its chord
    # on Linux, moves up the list) ends on the edge of one of its rows, so
    # that no row shows half of itself under the box, at any size.
    setup(t)
    for size in ("1000x700", "1400x900", "1600x1000"):
        out = lines(t, "workdir:%s;frame;text:f;findedge" % t.path("work"), size=size)
        t.check("a box over it ends on a row's edge (%s)" % size, out[-1] if out else "", "edge 0")


def test_what_a_kind_lacks(t):
    # A kind whose tools the machine has not got (looked for with the
    # PATH the user's shell gives, Arm's GCC where the STM32 kind's
    # toolchain file looks, ESP-IDF where blit looks for it): said under the
    # kind, which can be made all the same. And each row's note under it.
    setup(t)
    W = t.path("work")
    t.write("plainsh", '#!/bin/sh\nshift\nexec /bin/sh -c "$@"\n', 0o755)
    for n in ("iverilog", "dfu-util"):
        t.write("tools/" + n, "#!/bin/sh\n", 0o755)
    t.write("home/.local/opt/arm-gnu-toolchain-15.2.rel1/bin/arm-none-eabi-gcc", "#!/bin/sh\n", 0o755)
    os.makedirs(t.path("home/esp"), exist_ok=True)

    def note(script, say="projectnote"):
        env = {"SHELL": t.path("plainsh"), "PATH": t.path("tools"), "HOME": t.path("home"), "IDF_PATH": None, "IDF_TOOLS_PATH": None}
        out = lines(t, "workdir:%s;frame;newproject;project:where=%s;projectfacts;%s;frame;%s" % (W, W, script, say), env=env, size="1600x900")
        return (out[-1] if out else "").replace(" / ", " ")  # (its two lines as one)

    t.check("Verilog: Icarus there, Verilator (for its lint) not", note("project:kind=Verilog"),
            "under Kind: Verilator is not installed on %s: it can be made anyway, or made where it is with a Location of ssh://host/\u2026 (\"Install a missing program\u2026\" installs it)" % t.machine)
    again = "project:kind=Verilog;frame;settle;project:kind=MATLAB;frame;settle;"
    t.check("and offered to be installed", "verilator on %s" % t.machine in note(again, "installdump").split(" | "), True)
    t.check("in one message, though the kind is looked at twice", note(again + again, "toastdump").count("verilator is not installed"), 1)
    t.check("two of them", note("project:kind=Verilog;project:sim=Vivado xsim").endswith("(\"Install a missing program\u2026\" installs Verilator)"), True)
    t.check("and with its lint off, nothing", note("project:kind=Verilog;project:lint=false"), "under Kind: RTL and a testbench, Icarus, Verilator or xsim")
    t.check("STM32: Arm's GCC where its toolchain file looks, and dfu-util", note("project:kind=STM32"), "under Kind: STM32H743 firmware, CMake, Arm's GCC")
    t.check("flashed by probe-rs, which is not there", note("project:kind=STM32;project:flash=ST-LINK (probe-rs)").split(":", 2)[1:2], [" probe-rs is not installed on %s" % t.machine])
    t.check("ESP-IDF: not installed", note("project:kind=ESP-IDF").split(": it can be made")[0],
            "under Kind: ESP-IDF is not installed on %s (not in IDF_PATH, ~/esp or ~/.espressif)" % t.machine)
    t.check("another row's note: under it", note("key:Down"), "under Name: The name of its folder and targets: letters, digits, '-', '_' and '.'")
    t.check("Create's (Up from Kind: round to it)", note("project:kind=MATLAB;project:name=app;key:Up")[:19], "under Create: Makes")


def test_where_a_new_project_goes(t):
    # The New project tab's Location: the folder the window has open (not
    # the folder blit was started in, / from Finder), or the folder a
    # repository open there is in.
    setup(t)
    os.makedirs(t.path("home/code"), exist_ok=True)
    os.makedirs(t.path("home/src/repo/.git"), exist_ok=True)
    env = {"HOME": t.path("home")}
    got = lines(t, "workdir:%s;frame;newproject;projectdump" % t.path("home/code"), env=env)
    t.check("the window's folder", re.search(r" where=\S*/?code ", got[-1] if got else "") is not None, True)
    got = lines(t, "workdir:%s;frame;newproject;projectdump" % t.path("home/src/repo"), env=env)
    t.check("a repository's: the folder it is in", re.search(r" where=\S*/?src ", got[-1] if got else "") is not None, True)


def test_the_new_project_tab(t):
    # The New project tab, where what it runs is not installed (the user's
    # shell keeps the PATH it is given, which has none of them; blit's data
    # folder the test's own): uv (pip in its place), pkg-config (told apart
    # from one with no modules) and curl (for PyPI's list), each said.
    setup(t)
    W = t.path("work")
    bare = t.path("bare")
    os.makedirs(bare)
    for d in ("/usr/bin", "/bin"):
        for n in os.listdir(d):
            if not os.path.lexists(os.path.join(bare, n)):
                os.symlink(os.path.join(d, n), os.path.join(bare, n))
    for n in ("uv", "pkg-config", "pkgconf", "curl"):
        if os.path.lexists(os.path.join(bare, n)):
            os.remove(os.path.join(bare, n))
    t.write("empty-pc/pkg-config", "#!/bin/sh\nexit 0\n", 0o755)  # (one with no modules: it lists none)
    t.write("plainsh", '#!/bin/sh\nshift\nexec /bin/sh -c "$@"\n', 0o755)

    def np(path, script):
        """The New project tab with that PATH, in the start screen's folder; the last line."""
        env = {"SHELL": t.path("plainsh"), "PATH": path, "XDG_DATA_HOME": t.path("data")}
        out = lines(t, "workdir:%s;frame;newproject;project:where=%s;%s" % (W, W, script), env=env)
        return out[-1] if out else ""

    def down(n):
        return "key:Down;" * n

    got = np(bare, "project:kind=Python;projectfacts")
    got = got.split(" | missing: ", 1)[1] if " | missing: " in got else got
    t.check("the facts: uv and pkg-config not installed", got, "uv is not installed on %s; pkg-config is not installed on %s;" % (t.machine, t.machine))
    import re

    got = np(bare, "project:kind=Python;projectfacts;%skey:Right;projectdump" % down(8))
    got = re.sub(r" deps=.* \| ", " | ", re.sub(r" type=.* backend_pip=", " ... backend_pip=", got, count=1), count=1)
    t.check("and pip in uv's place, its rows pip's (Right on Build backend: pip's that changes)", got, "kind=Python name= where=~/work git=on | manager=pip ... backend_pip=setuptools | at 8")
    got = np(bare, "project:kind=C;project:build=Make;projectfacts;%skey:Return;projectwait;projectdump" % down(7))
    t.check("C's libraries from pkg-config, and none: said", got.rsplit(" | ", 1)[-1], "error: pkg-config is not installed on %s." % t.machine)
    got = np(t.path("empty-pc") + ":" + bare, "project:kind=C;project:build=Make;projectfacts;%skey:Return;projectwait;projectdump" % down(7))
    t.check("and one with no modules: told apart", got.rsplit(" | ", 1)[-1], "error: pkg-config has no modules on %s." % t.machine)
    t.check("PyPI's list, with no curl to fetch it: said under it", np(bare, "project:kind=Python;projectfacts;%skey:Return;projectwait;finddump" % down(9)), "pick [] (curl is not installed on %s) 1 : >  Another package, by its exact name…" % t.machine)
    env = {"SHELL": t.path("plainsh"), "XDG_DATA_HOME": t.path("data2"), "BLIT_PYPI_URL": t.path("no-such.json")}
    out = lines(t, "workdir:%s;frame;newproject;project:where=%s;project:kind=Python;projectfacts;%skey:Return;projectwait;finddump" % (W, W, down(9)), env=env)
    got = (out[-1] if out else "").replace("Could not open file", "Couldn't open file")  # (curl's own words: the Mac's 8.7 says "Couldn't", Arch's 8.23 "Could not")
    t.check("and one curl could not fetch: curl's words", got, "pick [] (curl: (37) Couldn't open file ~/no-such.json) 1 : >  Another package, by its exact name…")


def test_the_new_project_forms_rows(t):
    # A click on a row is Enter on it (a row of libraries opens their list);
    # a text emptied by hand is left so; and a form left before what Create
    # waits for has come makes nothing.
    setup(t)
    W = t.path("work")
    t.write("plainsh", '#!/bin/sh\nshift\nexec /bin/sh -c "$@"\n', 0o755)
    # (A vcpkg of its own, of one library: some machines have a real one.)
    t.write("vcpkg/scripts/buildsystems/vcpkg.cmake", "")
    t.write("vcpkg/versions/baseline.json", '{"default": {"zlib": {"baseline": "1.3.1"}}}\n')
    t.write("vcpkg/ports/zlib/vcpkg.json", '{"name": "zlib", "description": "Compression"}\n')
    t.write("rocm/lib/cmake/hip/x", "")
    t.write("rocm/bin/rocm_agent_enumerator", "#!/bin/sh\necho gfx1100\n", 0o755)
    env = {"SHELL": t.path("plainsh"), "VCPKG_ROOT": t.path("vcpkg"), "ROCM_PATH": t.path("rocm")}
    go = "workdir:%s;frame;newproject;project:where=%s;" % (W, W)
    clicks = "".join("click:300,%d;release;projectwait;frame;finddump;" % y for y in range(215, 300, 6))  # (the rows under the first group's)
    got = lines(t, go + "project:kind=C;project:build=Make;projectfacts;frame;" + clicks, env=env, size="1000x1400")
    t.check("its libraries, by a click", any(l.startswith("pick [] 1 :") and "zlib" in l for l in got), True)

    gpu = lambda script: re.search(r" gpu=(\S*)", lines(t, go.replace("project:where=%s;" % W, "") + script, env=env)[-1]).group(1)
    t.check("the GPUs found", gpu("project:kind=HIP;projectfacts;projectdump"), "gfx1100")
    rows = [gpu("project:kind=HIP;%skey:Backspace;projectfacts;projectdump" % ("key:Down;" * n)) for n in range(1, 16)]
    t.check("emptied before they were found: left so", "" in rows or rows, True)

    got = lines(t, go + "project:kind=Python;project:name=left;projectcreate;key:Escape;projectfacts;frame;wait:300;frame;startdump", env=env)
    t.check("left before it was made: the page, and nothing made", (got[-1].startswith("start "), os.path.exists(os.path.join(W, "left"))), (True, False))


def test_a_pin_the_chip_has_not(t):
    # The STM32's LED pin, one its chip has not: said on the form, nothing made.
    setup(t)
    W = t.path("work")
    go = "workdir:%s;frame;newproject;project:where=%s;project:kind=STM32;project:name=fw;project:configure=false;" % (W, W)
    got = lines(t, go + "project:led=PL1;projectcreate;projectwait;frame;projectdump", size="1000x1400")[-1]
    t.check("said", got.split(" | error: ")[1:], ['"PL1" is not a pin of the STM32H743: PA0 to PJ15, or PK0 to PK7.'])
    t.check("nothing made", os.path.exists(W + "/fw"), False)


def test_started_at_a_place(t):
    # blit FILE:LINE:COL with none running: the cursor in that column, as a
    # blit that runs puts it; past the line's end, at its end; FILE:LINE at its start.
    setup(t)
    f = t.write("work/place.txt", "one\ntwo words\n" + "far " * 200 + "\nlast\n")
    at = lambda place: lines(t, "frame;lua:local l, c = blit.cursor() print(l, c)", f + place, size="1000x700")[-1].split()[-2:]
    t.check("a line and a column", at(":2:5"), at(":2:1")[:1] + [str(int(at(":2:1")[1]) + 4)])
    t.check("a line: its start", at(":2"), at(":2:1"))
    t.check("past the end: the end", at(":2:99"), at(":2:10"))
    x = int(re.search(r" area (-?[0-9]+),", lines(t, "frame;focus;frame;imedump", f + ":3:700", size="1000x700")[-1]).group(1))  # (where the system is told the cursor is)
    t.check("far along its line: in view", 0 < x < 1000 or x, True)


def test_packages_with_versions(t):
    # A package of PyPI's with the versions wanted of it, or its extras.
    setup(t)
    t.write("top.json", '{"rows": [{"project": "pandas", "download_count": 900000}, {"project": "rich", "download_count": 800000}]}')
    env = {"XDG_DATA_HOME": t.path("data"), "BLIT_PYPI_URL": t.path("top.json")}
    W = t.path("work")
    go = "workdir:%s;frame;newproject;project:where=%s;project:kind=Python;projectfacts;" % (W, W)
    at = next(n for n in range(4, 16) if "PyPI" in lines(t, go + "key:Down;" * n + "frame;projectnote", env=env)[-1])
    ask = lambda typed: "key:Return;projectwait;key:Return;text:%s;key:Return;frame;" % typed
    deps = lambda script: re.search(r" deps=(.*?) dev=", lines(t, go + "key:Down;" * at + script + "projectdump", env=env)[-1]).group(1)
    t.check("typed with spaces", deps(ask("pandas[excel, plot] >= 2, < 3") + "key:Escape;"), "pandas[excel,plot]>=2,<3")
    t.check("other versions: in its place", deps(ask("pandas>=2") + "key:Escape;" + ask("pandas>=3") + "key:Escape;"), "pandas>=3")
    got = lines(t, go + "key:Down;" * at + ask("pandas>=2") + "finddump", env=env)[-1]
    t.check("ticked in the list by its name", ("\u2713 pandas" in got, "\u2713 rich" in got), (True, False))
    got = lines(t, go + "key:Down;" * at + ask("pandas>") + "finddump", env=env)[-1]
    t.check("not a package: said under the line, which stays open", "[pandas>]" in got and "(\"pandas>\" is not a package's name" in got, True)


def test_a_machine_not_reached(t):
    # A Location on a machine that is not reached: what it has is not known,
    # which is said, and not that it has none.
    setup(t)
    t.write("nossh", "#!/bin/sh\necho 'ssh: connect to host lab port 22: No route to host' >&2\nexit 255\n", 0o755)
    env = {"BLIT_SSH": t.path("nossh")}
    go = "workdir:%s;frame;newproject;project:where=ssh://lab/x;project:kind=HIP;projectfacts;" % t.path("work")
    got = lines(t, go + "projectdump", env=env)[-1]
    t.check("not said to lack ROCm", "lacks:" in got, False)
    got = lines(t, go + "key:Down;key:Down;frame;projectnote", env=env)[-1]
    t.check("said under its Location", (got.startswith("under Location: ssh://lab/x is not reached"), "No route to host" in got), (True, True))
    got = lines(t, go + "project:name=app;projectcreate;projectwait;projectdump", env=env)[-1]
    t.check("Create says why not", "error: Cannot make ssh://lab/x/app: " in got, True)


def test_function_keys(t):
    # A command's function key is blit's on the start screen, which a folder
    # just opened shows, and on its New project page (F5 did nothing there,
    # without a word: an ESP32's project opened with no file).
    setup(t)
    t.write("fkey.lua", INIT + "blit.keys['Restart debugging'] = '<F9>'\n")  # (one that says so when it has nothing to do)
    for page, script in (("the start screen", ""), ("New project", "newproject;")):
        t.check("a function key's command on " + page, run(t, script + "key:F9", init="fkey"), "blit: Not debugging")
