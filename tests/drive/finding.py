"""Finding things: Go to file's preview beside (or under) the list, its
ranking by what has been used lately (frecency) and the commands run lately
first; pinned files on Option+1 to 4; and the file tree's marks (Git's
letters, problems, what .gitignore leaves out dimmed), the file in front
revealed, and names typed ahead. Through the real key and text events.

A preview is printed as where it is (beside the list, with the list's
width and the box's, or under it), its file and line, whether its colours
are in, and its first lines (">" before the line found).
"""

import os
import re
import shutil
import subprocess

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"
WIDE, NARROW = "2800x900", "1400x800"  # a box 105 columns wide (60% of the window), with the preview beside; 80, with it under


def fresh(t):
    """work/, made afresh, with nothing opened lately or kept of it."""
    w = t.path("work")
    shutil.rmtree(w, ignore_errors=True)
    shutil.rmtree(t.path("sessions"), ignore_errors=True)
    for f in ("recent", "commands"):
        if os.path.exists(t.path(f)):
            os.remove(t.path(f))
    t.write("work/src/main.cpp", "int main() {\n    return 0;\n}\n")
    t.write("work/src/deep/inner.txt", "deep down\n    indented needle line\nthe end\n")
    t.write("work/docs/notes.md", "notes about things\n")
    t.write("work/docs/more.md", "more notes\n")
    t.write("work/blob.bin", "a\0b\0c\n")
    t.write("work/README.md", "top\n")
    return w


def last(lines):
    return lines[-1] if lines else ""


def plain(got):
    """(Whether a file's colours are in depends on its grammar being installed here.)"""
    return got.replace(" coloured:", " plain:")


def run(t, script, size=NARROW, init=None, keep=False):
    """The last line the script prints, README.md open in work/ (afresh,
    unless `keep`: as the run before left it)."""
    w = t.path("work") if keep else fresh(t)
    env = {"BLIT_FRAME_ROOM": "0"}  # the box is a share of the whole window, so the window is the size given
    if init:
        env["BLIT_INIT"] = init
    return last(t.once("workdir:%s;frame;%s" % (w, script), w + "/README.md", size=size, env=env))


def test_preview(t):
    t.init(INIT)
    t.check("a wide window: the box 60% of it, the preview beside the list", run(t, "key:cmd+P;text:inner;findpreview", WIDE), "beside 42/105 src/deep/inner.txt plain: 1 deep down | 2     indented needle line | 3 the end")
    t.check("a narrow one: under the list", run(t, "key:cmd+P;text:inner;findpreview"), "under src/deep/inner.txt plain: 1 deep down | 2     indented needle line | 3 the end")
    t.check("Down: the next file's", plain(run(t, "key:cmd+P;text:md;key:Down;findpreview", WIDE)), "beside 42/105 docs/more.md plain: 1 more notes")
    t.check("a line found in files: the file around it, the line marked", run(t, "key:cmd+shift+F;text:needle;findpreview", WIDE), "beside 52/105 src/deep/inner.txt:2 plain: 1 deep down | >2     indented needle line | 3 the end")
    t.check("a binary file: said so", run(t, "key:cmd+P;text:blob;findpreview", WIDE), "beside 42/105 blob.bin (A binary file)")
    fresh(t)
    with open(t.write("work/docs/wide.txt", ""), "wb") as f:  # (its first letter's bytes have a newline's in them)
        f.write(b"\xff\xfe" + "\u0a0a\nround the h\u00f6rn\n".encode("utf-16-le"))
    t.check("a UTF-16 one is text", run(t, "key:cmd+shift+F;text:h\u00f6rn;findpreview", WIDE, keep=True), "beside 52/105 docs/wide.txt:2 plain: 1 \u0a0a | >2 round the h\u00f6rn")
    t.check("the commands: none", run(t, "key:cmd+shift+p;findpreview", WIDE), "no preview")
    off = t.write("off.lua", INIT + "blit.opt.search.preview = false\n")
    t.check("search.preview = false: none", run(t, "key:cmd+P;text:inner;findpreview", WIDE, init=off), "no preview")
    listed = subprocess.run([t.binary, "--grammars"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, env=t.env).stdout
    if re.search(r"(?m)^ *cpp +installed", listed):
        t.check("a file with a grammar: coloured", run(t, "key:cmd+P;text:main;findpreview", WIDE), "beside 42/105 src/main.cpp coloured: 1 int main() { | 2     return 0; | 3 }")


def test_frecency(t):
    t.init(INIT)
    t.check(
        "nothing typed: the files open, the one used last first, the one in front last",
        run(t, "key:cmd+P;text:notes;key:Return;key:cmd+P;text:inner;key:Return;key:cmd+P;text:more;key:Return;key:cmd+P;finddump"),
        "names [] 4 of 6 : Open: >src/deep/inner.txt docs/notes.md README.md docs/more.md",
    )
    # A file used often, in a session before, comes first among those as good
    # as it (here, with nothing open or opened lately to say otherwise).
    W = t.path("work")
    fresh(t)
    t.once("folder:{W};open:{W}/docs/more.md;open:{W}/README.md;open:{W}/docs/more.md;open:{W}/README.md;open:{W}/docs/more.md;quit".format(W=W), size=NARROW)
    os.remove(t.path("recent"))
    t.check("used more often: first", last(t.once("folder:%s;frame;key:cmd+W;key:cmd+W;key:cmd+P;text:md;finddump" % W, size=NARROW)), "names [md] 3 of 3 : >docs/more.md README.md docs/notes.md")


def test_recent_commands(t):
    t.init(INIT)
    fresh(t)
    t.env["BLIT_STATE_DB"] = t.path("state/state.db")  # (where they are kept)
    W = t.path("work")
    script = "workdir:%s;frame;key:cmd+shift+p;text:toggle soft wrap;key:Return;key:cmd+shift+p;finddump" % W
    got = last(t.once(script, W + "/README.md", size=NARROW))
    t.check("a command run, found by the name it had (Toggle soft wrap): first of those listed with nothing typed", re.sub(r" .*", "", got.split(">", 1)[1]) if ">" in got else got, "Soft")
    got = last(t.once("workdir:%s;frame;key:cmd+shift+p;finddump" % W, W + "/README.md", size=NARROW))
    t.check("and the next time", re.sub(r" .*", "", got.split(">", 1)[1]) if ">" in got else got, "Soft")


def test_pinned(t):
    t.init(INIT)
    t.check("Option+0 pins the file in front", run(t, "key:cmd+P;text:notes;key:Return;key:alt+0;pinsdump"), "pins: 1=notes.md")
    t.check("and again unpins it", run(t, "key:cmd+P;text:notes;key:Return;key:alt+0;key:alt+0;pinsdump"), "pins: none")
    t.check("Option+1 goes to it", run(t, "key:cmd+P;text:notes;key:Return;key:alt+0;key:cmd+P;text:inner;key:Return;key:alt+1;dump"), ">[README.md notes.md* inner.txt]")
    t.check("four at most", run(t, "key:alt+0;key:cmd+P;text:notes;key:Return;key:alt+0;key:cmd+P;text:more;key:Return;key:alt+0;key:cmd+P;text:inner;key:Return;key:alt+0;key:cmd+P;text:main;key:Return;key:alt+0;pinsdump"), "pins: 1=README.md 2=notes.md 3=more.md 4=inner.txt")
    t.check("listed first with nothing typed", run(t, "key:cmd+P;text:notes;key:Return;key:alt+0;key:cmd+P;finddump"), "names [] 2 of 6 : Pinned: >docs/notes.md Open: README.md")
    five = "lua:blit.opt.pins.max = 5;key:alt+0;key:cmd+P;text:notes;key:Return;key:alt+0;key:cmd+P;text:more;key:Return;key:alt+0;key:cmd+P;text:inner;key:Return;key:alt+0;key:cmd+P;text:main;key:Return;key:alt+0;pinsdump"
    t.check("pins.max lets more be pinned", run(t, five).rsplit(" ", 1)[0], "pins: 1=README.md 2=notes.md 3=more.md 4=inner.txt")
    t.check("pins.max: a fifth", run(t, five).count("="), 5)
    t.check("Edit the pinned files: a line taken away, saved", run(t, "key:alt+0;key:cmd+P;text:notes;key:Return;key:alt+0;command:Edit the pinned files;frame;text:ggdd;text::w;key:Return;pinsdump"), "pins: 1=notes.md")
    W = t.path("work")
    fresh(t)
    t.once("folder:{W};open:{W}/docs/notes.md;key:alt+0;quit".format(W=W), size=NARROW)
    t.check("kept with the folder's session", last(t.once("folder:%s;frame;pinsdump" % W, size=NARROW)), "pins: 1=notes.md")


GIT_INIT = "blit.opt.lsp.enabled = false\nblit.opt.editor.modal = false\n"


def git(t, *args):
    subprocess.run(["git", "-C", t.path("repo")] + list(args), env=t.env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=True)


def repo(t):
    """repo/: a.txt, b.txt and sub/d.txt committed, then a.txt and sub/d.txt changed, c.txt new, build/ ignored."""
    t.tool("git")
    shutil.rmtree(t.path("repo"), ignore_errors=True)
    t.env.update({"GIT_CONFIG_GLOBAL": "/dev/null", "GIT_CONFIG_SYSTEM": "/dev/null"})
    for f in ("a.txt", "b.txt", "sub/d.txt"):
        t.write("repo/" + f, f + "\n")
    t.write("repo/.gitignore", "build/\n")
    git(t, "init", "-q", "-b", "main")
    git(t, "-c", "user.name=t", "-c", "user.email=t@example.invalid", "add", "-A")
    git(t, "-c", "user.name=t", "-c", "user.email=t@example.invalid", "-c", "commit.gpgsign=false", "commit", "-q", "-m", "Start")
    t.write("repo/a.txt", "changed\n")
    t.write("repo/sub/d.txt", "changed\n")
    t.write("repo/c.txt", "new\n")
    t.write("repo/build/out.o", "built\n")
    return t.path("repo")


def test_tree_marks(t):
    t.init(GIT_INIT)
    R = repo(t)
    got = last(t.once("key:cmd+B;panel;gitwait;frame;treemarks", R + "/b.txt", size="1600x900"))
    t.check("Git's letters, a dot on a folder with changes under it, what is ignored", got, "marks: ~build/ sub/[•] .gitignore a.txt[M] b.txt c.txt[U]")


def test_reveal(t):
    t.init(INIT + "blit.opt.editor.modal = false\n")
    t.write("work/x.txt", "x\n")
    t.write("work/sub/q.txt", "q\n")
    t.write("work/Makefile", "all:\n")  # (what makes work/ the project, and the tree's top)
    got = last(t.once("key:cmd+B;panel;frame;panel;frame;treedump", t.path("work/sub/q.txt"), size="1600x900"))
    t.check("the file in front: its folder opened", re.sub(r"@[0-9]*", "", got), "tree: sub/ sub/q.txt Makefile x.txt")
    off = t.write("off.lua", INIT + "blit.opt.editor.modal = false\nblit.opt.panel.reveal = false\n")
    got = last(t.once("key:cmd+B;panel;frame;panel;frame;treedump", t.path("work/sub/q.txt"), size="1600x900", env={"BLIT_INIT": off}))
    t.check("panel.reveal = false: left shut", re.sub(r"@[0-9]*", "", got), "tree: sub/ Makefile x.txt")


def test_renaming_in_the_tree(t):
    t.init(INIT + "blit.opt.editor.modal = false\n")

    def tree(script):
        shutil.rmtree(t.path("work"), ignore_errors=True)
        for f in ("x.txt", "sub/q.txt"):
            t.write("work/" + f, f + "\n")
        got = last(t.once("key:cmd+shift+E;panel;text:x;%s;key:Return;treewait;frame;treedump" % script, t.path("work/x.txt"), size="1600x900"))
        return re.sub(r"@[0-9]*", "", got)

    t.check("F2: the name selected, not its extension, so typing replaces it", tree("key:F2;text:y"), "tree: sub/ >y.txt")
    t.check("an arrow key: typed onto where it goes", tree("key:F2;key:Right;text:2"), "tree: sub/ >x2.txt")
    t.check("Cmd+A: all of it", tree("key:F2;key:cmd+A;text:notes.md"), "tree: sub/ >notes.md")
    t.check("Backspace: what is selected goes", tree("key:F2;key:Backspace;text:z"), "tree: sub/ >z.txt")


def test_type_ahead(t):
    t.init(INIT + "blit.opt.editor.modal = false\n")
    for f in ("x.txt", "y.txt", "yy.txt", "z.txt", "sub/q.txt"):
        t.write("work/" + f, f + "\n")

    def sel(script):
        got = last(t.once("key:cmd+shift+E;panel;%s;treedump" % script, t.path("work/x.txt"), size="1600x900"))
        m = re.search(r" >([^@ ]*)", got)
        return m.group(1) if m else got

    t.check("a letter: the first name it starts", sel("text:y"), "y.txt")
    t.check("the same letter again: the next", sel("text:y;text:y"), "yy.txt")
    t.check("more letters: the name they start", sel("text:z;text:x"), "z.txt")
    t.check("either case", sel("text:Z"), "z.txt")
    # (wait:1100: past the second after which a letter starts a new name, time itself.)
    t.check("round the end", sel("text:z;wait:1100;text:s"), "sub/")
    t.check("after a second, a new name", sel("text:y;wait:1100;text:x"), "x.txt")
