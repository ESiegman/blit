"""A folder as text (src/editor/dired.cpp, src/app/appdired.cpp): "Edit the folder as
text" lists its entries a line each, folders first; the text edited and
saved does what the edit asks, once asked: a name changed where it stands
renamed (a "/" in it: moved into that folder), a line gone to the Trash, a
new line made (a folder, ending in "/"); what cannot be done said, and
nothing done. Enter on a line opens it; a folder on another machine is
changed through its agent (tests/fake-ssh.sh).
"""

import os

import drive

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"
ENTER = "key:cmd+Return" if drive.sys.platform == "darwin" else "key:ctrl+Return"


def setup(t, root):
    t.init(INIT)
    t.env["BLIT_TRASH_DIR"] = t.path("trash")
    os.makedirs(t.path("trash"), exist_ok=True)
    t.write(root + "/sub/inner.txt", "inner\n")
    t.write(root + "/.hidden", "h\n")
    t.write(root + "/a.txt", "a\n")
    t.write(root + "/b.txt", "b\n")


def tree(t, root):
    out = []
    for d, dirs, files in os.walk(t.path(root)):
        dirs.sort()
        rel = os.path.relpath(d, t.path(root))
        for f in sorted(files):
            out.append(f if rel == "." else rel + "/" + f)
        if not files and not dirs and rel != ".":
            out.append(rel + "/")
    return sorted(out)


def test_a_folder_edited_as_text(t):
    setup(t, "work")
    w = t.path("work")
    out = t.once(
        "command:Edit the folder as text;remotewait;frame;dump;lsptext;"
        "vim:3GIdocs/<Esc>;vim:4Gdd;vim:Gonew.txt<Esc>omade/<Esc>;lsptext;key:cmd+s;asked;remotewait;frame;dump;lsptext;statusdump",
        w + "/a.txt",
    )
    got = [l.replace(t.dir, "@") for l in out]
    t.check("listed: folders first, then files, a line each", got[:2], [">[a.txt work/*]", "sub/ / .hidden / a.txt / b.txt / "])
    t.check("asked first, all of it said", [l for l in got if l.startswith(("Move", "Rename", "Make", "in @"))],
            ["Move to the Trash b.txt", "Rename a.txt to docs/a.txt", "Make new.txt", "Make the folder made/", "in @/work?"])
    t.check("done, said, and the folder read again, as saved", got[-4:],
            ["blit: All 4 done", ">[a.txt work/*]", "docs/ / made/ / sub/ / .hidden / new.txt / ", "NORMAL work/ | Ln 5, Col 1 Spaces: 4 LF Plain text"])
    t.check("the folder now", tree(t, "work"), [".hidden", "docs/a.txt", "made/", "new.txt", "sub/inner.txt"])
    t.check("what went: in the Trash", os.listdir(t.path("trash")), ["b.txt"])


def test_the_edit_undone_and_redone(t):
    # The folder's edit is one change to files (src/app/appfiletx.cpp):
    # undone whole, what went to the Trash taken back out of it; redone,
    # sent there again.
    setup(t, "work")
    w = t.path("work")
    env = {"BLIT_STATE_DB": t.path("state/state.db")}
    out = t.once(
        "command:Edit the folder as text;remotewait;"
        "vim:3GIdocs/<Esc>;vim:4Gdd;vim:Gonew.txt<Esc>omade/<Esc>;key:cmd+s;asked;remotewait;"
        "command:Undo the last change to files;remotewait;frame",
        w + "/a.txt", env=env,
    )
    t.check("undone, said", [l for l in out if l.startswith("blit: ")][-1],
            "blit: Undone: the folder's edit: 1 file moved, 2 files made and 1 file sent to the Trash")
    t.check("the folder as it was (but the folder the move made)", tree(t, "work"), [".hidden", "a.txt", "b.txt", "docs/", "sub/inner.txt"])
    t.check("the Trash empty again", os.listdir(t.path("trash")), [])
    t.once("command:Redo the last change to files;remotewait;frame", w + "/sub/inner.txt", env=env)
    t.check("redone after a restart", tree(t, "work"), [".hidden", "docs/a.txt", "made/", "new.txt", "sub/inner.txt"])
    t.check("in the Trash again", os.listdir(t.path("trash")), ["b.txt"])


def test_quitting_and_closing_with_an_edit(t):
    # Quitting, or closing its tab, with an edit not saved: Save does what the
    # edit asks, and then quits, or closes it.
    setup(t, "work")
    w = t.path("work")
    b = t.blit(w + "/a.txt")
    said = b("command:Edit the folder as text;remotewait;vim:Gonew.txt<Esc>;frame;answer:save;quit;remotewait;frame;settle;alive")
    t.check("quit: done first, then quit", ("new.txt" in tree(t, "work"), said[-1]), (True, "quitting"))
    b.close()
    b = t.blit(w + "/a.txt")
    b("command:Edit the folder as text;remotewait;vim:Gotwo.txt<Esc>;frame;answer:save;command:Close the tab;remotewait;frame;settle")
    t.check("closed: done first, then its tab closed", ("two.txt" in tree(t, "work"), b.last("dump")), (True, ">[a.txt*]"))
    b("vim:ix<Esc>;save;frame")
    t.check("and a later save closes nothing", b.last("dump"), ">[a.txt*]")
    b.close()


def test_all_or_nothing(t):
    # One that cannot be done (a folder that cannot be written in): none is,
    # and nothing goes to the Trash.
    setup(t, "work")
    w = t.path("work")
    os.makedirs(t.path("work/locked"))
    os.chmod(t.path("work/locked"), 0o555)
    try:
        out = t.once(
            "command:Edit the folder as text;remotewait;"
            "vim:4Gcclocked/a.txt<Esc>;vim:5Gdd;vim:Gonew.txt<Esc>;key:cmd+s;asked;remotewait;frame",
            w + "/a.txt",
        )
    finally:
        os.chmod(t.path("work/locked"), 0o755)
    t.check("said: nothing done", [l for l in out if l.startswith("blit: Nothing")], ["blit: Nothing done, as 1 cannot be: a.txt (Permission denied)"])
    t.check("the folder as it was", tree(t, "work"), [".hidden", "a.txt", "b.txt", "locked/", "sub/inner.txt"])
    t.check("nothing in the Trash", os.listdir(t.path("trash")), [])
    # And what was typed stays, to be put right and saved again.
    b = t.blit(w + "/a.txt")
    b("command:Edit the folder as text;remotewait;vim:Gonew.txt<Esc>;frame")
    typed = b.last("lsptext")
    os.chmod(w, 0o555)
    try:
        b("key:cmd+s;remotewait;frame")
        t.check("not done: the names typed kept", (b.last("lsptext"), "new.txt" in typed), (typed, True))
    finally:
        os.chmod(w, 0o755)
    b("key:cmd+s;remotewait;frame")
    t.check("saved again once it can be", "new.txt" in tree(t, "work"), True)


def test_what_is_not_done(t):
    setup(t, "work")
    w = t.path("work")
    out = t.once(
        "command:Edit the folder as text;remotewait;"
        "vim:4Gcca.txt<Esc>;key:cmd+s;"            # a name twice
        "vim:u;vim:3Gccb.txt<Esc>4Gcca.txt<Esc>;key:cmd+s;"  # names that change places
        "vim:uu;vim:1Gccsub.txt<Esc>;key:cmd+s;"  # a folder made a file
        "vim:u;vim:3Gcc../out.txt<Esc>;key:cmd+s;"  # not a name in the folder
        "vim:u;vim:3GJ;key:cmd+s;"                 # two lines made one
        "vim:u;vim:Gosub/<Esc>;key:cmd+s;"         # a name twice: one there already
        "vim:u;vim:4Gdd;vim:2GP;key:cmd+s;remotewait;dump",  # a line moved: nothing to do
        w + "/a.txt",
    )
    t.check("each said, and nothing done", [l for l in out if l.startswith("blit:")],
            ["blit: \"a.txt\" is named twice",
             "blit: names that change places are not done here: rename one to a name not in use first",
             "blit: \"sub\" cannot be made a file by renaming it",
             "blit: \"../out.txt\" is not a name in the folder",
             "blit: \"a.txt b.txt\" is a.txt and b.txt on one line: give each a line of its own",
             "blit: \"sub\" is named twice"])
    t.check("the folder as it was", tree(t, "work"), [".hidden", "a.txt", "b.txt", "sub/inner.txt"])


def test_saved_unchanged_then_renamed(t):
    # A save with nothing to do (an entry's line moved) lets the marks be
    # taken again: the next save knows each entry by where it is now.
    setup(t, "work")
    w = t.path("work")
    out = t.once("command:Edit the folder as text;remotewait;frame;vim:3Gdd;vim:p;key:cmd+s;remotewait;frame;lsptext;"
                 "vim:4Gcccc.txt<Esc>;key:cmd+s;asked;remotewait;frame", w + "/a.txt")
    t.check("a line moved, saved, then renamed: its file is",
            ([l for l in out if l.startswith(("Move", "Rename", "Make"))], tree(t, "work")), (["Rename a.txt to cc.txt"], [".hidden", "b.txt", "cc.txt", "sub/inner.txt"]))


def test_enter_on_a_line(t):
    setup(t, "work")
    w = t.path("work")
    out = t.once(
        "command:Edit the folder as text;remotewait;vim:gg;key:Return;remotewait;frame;dump;lsptext;"
        "vim:gg;key:Return;frame;dump;statusdump",
        w + "/a.txt",
    )
    t.check("a folder: in the same tab; a file: opened", [l for l in out if l.startswith((">[", "NORMAL"))],
            [">[a.txt sub/*]", ">[a.txt sub/ inner.txt*]", "NORMAL inner.txt | Ln 1, Col 1 Spaces: 4 LF Plain text"])
    t.check("(the folder's text)", [l for l in out if " / " in l], ["inner.txt / "])
    out = t.once("command:Edit the folder as text;key:Return;remotewait;frame;dump", w + "/a.txt")
    t.check("Enter before the folder is read: said, nothing opened", (any("still being read" in l for l in out), out[-1]), (True, ">[a.txt work/*]"))


def test_a_folder_on_another_machine(t):
    there = t.path("there")
    setup(t, "there/work")
    t.write("home/.ssh/config", "Host box\n    HostName example.invalid\n")
    t.env.update({"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": there, "HOME": t.path("home")})
    w = "ssh://box" + t.path("there/work")
    try:
        out = t.once("remotewait;command:Edit the folder as text;remotewait;frame;lsptext;vim:3Gccc.txt<Esc>;vim:4Gdd;key:cmd+s;remotewait;frame;lsptext",
                     w + "/a.txt")
        t.check("read and changed there, through its agent", [l for l in out if " / " in l or l.startswith("blit: All")],
                ["sub/ / .hidden / a.txt / b.txt / ", "blit: All 2 done", "sub/ / .hidden / c.txt / "])
        t.check("the folder there now", tree(t, "there/work"), [".hidden", "c.txt", "sub/inner.txt"])
    finally:
        import signal
        import subprocess
        for p in subprocess.run(["pgrep", "-f", os.path.join(there, ".cache")], stdout=subprocess.PIPE, text=True).stdout.split():
            try:
                os.kill(int(p), signal.SIGKILL)
            except ProcessLookupError:
                pass


def test_undone_on_another_machine(t):
    # The folder's edit there undone: what went to that machine's Trash taken
    # back out of it by its agent (kUntrash), its note let go; redone, sent
    # there again. An older agent (BLIT_AGENT_LEVEL) says nothing of where
    # it put it: it stays there, and that is said.
    there = t.path("there")
    setup(t, "there/work")
    t.write("home/.ssh/config", "Host box\n    HostName example.invalid\n")
    t.env.update({"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": there, "HOME": t.path("home"), "BLIT_STATE_DB": t.path("state/state.db")})
    t.env.pop("XDG_DATA_HOME", None)
    # (A Mac's Trash is the Finder's, with no note.)
    bin_files, bin_info = t.path("there/.Trash" if t.mac else "there/.local/share/Trash/files"), t.path("there/.local/share/Trash/info")
    w = "ssh://box" + t.path("there/work")

    def listed(d):
        return sorted(os.listdir(d)) if os.path.isdir(d) else []

    try:
        t.once("remotewait;command:Edit the folder as text;remotewait;frame;vim:3Gccc.txt<Esc>;vim:4Gdd;key:cmd+s;asked;remotewait;frame", w + "/a.txt")
        t.check("done there: b.txt in its Trash, with its note", (tree(t, "there/work"), listed(bin_files), listed(bin_info)),
                ([".hidden", "c.txt", "sub/inner.txt"], ["b.txt"], [] if t.mac else ["b.txt.trashinfo"]))
        out = t.once("remotewait;command:Undo the last change to files;remotewait;frame", w + "/sub/inner.txt")
        t.check("undone there: taken back out of its Trash", (tree(t, "there/work"), listed(bin_files), listed(bin_info)),
                ([".hidden", "a.txt", "b.txt", "sub/inner.txt"], [], []))
        t.check("said", [l for l in out if l.startswith("blit: Undone")], ["blit: Undone: the folder's edit: 1 file moved and 1 file sent to the Trash"])
        t.once("remotewait;command:Redo the last change to files;remotewait;frame", w + "/sub/inner.txt")
        t.check("redone: in its Trash again", (tree(t, "there/work"), listed(bin_files)), ([".hidden", "c.txt", "sub/inner.txt"], ["b.txt"]))
        # An older agent there.
        t.env["BLIT_AGENT_LEVEL"] = "13"
        t.once("remotewait;command:Undo the last change to files;remotewait;frame", w + "/sub/inner.txt")  # (where it went known: taken back by an agent of 14 only)
        for f in listed(bin_files):
            os.remove(os.path.join(bin_files, f))
        for f in listed(bin_info):
            os.remove(os.path.join(bin_info, f))
        t.write("there/work/b.txt", "b\n")
        if os.path.exists(t.path("there/work/c.txt")):
            os.rename(t.path("there/work/c.txt"), t.path("there/work/a.txt"))
        t.once("remotewait;command:Edit the folder as text;remotewait;frame;vim:4Gdd;key:cmd+s;asked;remotewait;frame", w + "/a.txt")
        out = t.once("remotewait;command:Undo the last change to files;remotewait;frame", w + "/sub/inner.txt")
        t.check("an older agent: it stays in the Trash there, and that is said", ([l for l in out if l.startswith("blit: Undone")], listed(bin_files)),
                (["blit: Undone: the folder's edit: 1 file sent to the Trash (b.txt stays in the Trash there: blit's agent on that machine is an older one, which did not say where it put it)"], ["b.txt"]))
    finally:
        import signal
        import subprocess
        for p in subprocess.run(["pgrep", "-f", os.path.join(there, ".cache")], stdout=subprocess.PIPE, text=True).stdout.split():
            try:
                os.kill(int(p), signal.SIGKILL)
            except ProcessLookupError:
                pass


def test_a_python_module_renamed(t):
    t.init(INIT)
    t.write("work/pyproject.toml", "[project]\nname = \"work\"\n")
    t.write("work/pkg/__init__.py", "")
    t.write("work/pkg/old.py", "thing = 1\n")
    t.write("work/pkg/sib.py", "from .old import thing\n")
    t.write("work/app.py", "import pkg.old\nfrom pkg import old, sib\nfrom pkg.old import thing  # pkg.old\n"
            "print(pkg.old.thing, \"pkg.old\", old.thing, f(old=1))\n")
    t.write("work/other.py", "import json\n")
    w = t.path("work")
    out = t.once(
        "command:Edit the folder as text;remotewait;vim:2Gccnew.py<Esc>;key:cmd+s;asked;remotewait;settle;frame;dump;"
        "key:Return;remotewait;statusdump",
        w + "/pkg/old.py",
    )
    t.check("said", [l for l in out if l.startswith("blit:")], ["blit: Done", "blit: Imports updated: 6 edits in 2 files"])
    t.check("the folder now", tree(t, "work/pkg"), ["__init__.py", "new.py", "sib.py"])
    t.check("the importers follow", open(t.path("work/app.py")).read(),
            "import pkg.new\nfrom pkg import new, sib\nfrom pkg.new import thing  # pkg.old\n"
            "print(pkg.new.thing, \"pkg.old\", new.thing, f(old=1))\n")
    t.check("in the package too", open(t.path("work/pkg/sib.py")).read(), "from .new import thing\n")
    t.check("the rest left alone", open(t.path("work/other.py")).read(), "import json\n")
