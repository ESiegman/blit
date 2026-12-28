"""The file tree and the disk: what another program changes there shown
without asking, rows chosen with Cmd+click and Shift+click, several
trashed at once, and rows dragged into a folder, through scripted mouse
and key events. Each case starts from the same folder, made again.

The tree is printed as its rows, each with where its middle is ("*"
chosen, ">" selected). The mouse positions are for a 16 x 31 pixel cell
(the default font at 13 pt on macOS), moved to where the frame puts the
tree; with another cell those cases are skipped.
"""

import os
import re
import shutil
import subprocess

import drive

INIT = "blit.opt.lsp.enabled = false\nblit.opt.editor.modal = false\nblit.opt.git.enabled = false\n"


def setup(t):
    t.init(INIT)
    t.env["BLIT_TRASH_DIR"] = t.path("bin")
    return t.path("work")


def fresh(t):
    """work/ with x, y and z, and sub/q.txt; the Trash empty."""
    shutil.rmtree(t.path("work"), ignore_errors=True)
    shutil.rmtree(t.path("bin"), ignore_errors=True)
    os.makedirs(t.path("bin"))
    for f in "xyz":
        t.write("work/%s.txt" % f, f + "\n")
    t.write("work/sub/q.txt", "q\n")


def files(root):
    """The files under a folder, as find . -type f | sort says them."""
    out = []
    for d, _, names in os.walk(root):
        for n in names:
            p = os.path.join(d, n)
            if os.path.isfile(p) and not os.path.islink(p):  # (-type f: not a link)
                out.append("./" + os.path.relpath(p, root))
    return "".join(f + " " for f in sorted(out))


def tree_lines(t, script, env=None):
    fresh(t)
    out = t.once("key:cmd+B;panel;%s;treedump" % script, t.path("work/x.txt"), size="1600x900", env=env)
    return [l for l in out if l.startswith("tree:") or "watchwait" in l]


# Where the rows are: the positions below are written for a tree whose first
# row is at 42 down and whose panel starts at the window's left edge, and are
# moved to where the frame puts them (moved()), the rows' own the same way.
OFF = [0, 0]


def where_rows(t):
    """The frame's offsets from the positions written below."""
    fresh(t)
    out = t.once("key:cmd+B;panel;frame;layoutdump;treedump", t.path("work/x.txt"), size="1600x900")
    lay = drive.Layout(out)
    tree = [l for l in out if l.startswith("tree:")]
    m = re.search(r" sub/@([0-9]+)", tree[-1] if tree else "")
    OFF[0] = lay.panel[0] if lay.panel else 0
    OFF[1] = int(m.group(1)) - 42 if m else 0


def moved(script):
    """A script's points moved by OFF."""
    return re.sub(r"\b(click|drag|rclick|mouse):([0-9]+),([0-9]+)", lambda m: "%s:%d,%d" % (m.group(1), int(m.group(2)) + OFF[0], int(m.group(3)) + OFF[1]), script)


def moved_rows(want):
    """A treedump's rows moved down by OFF."""
    return re.sub(r"@([0-9]+)", lambda m: "@%d" % (int(m.group(1)) + OFF[1]), want)


def check(t, name, script, want, disk=None):
    """The last line the script's "treedump" prints; then, if given, the files on disk afterwards."""
    script, want = moved(script), moved_rows(want)
    out = tree_lines(t, script)
    got = out[-1] if out else ""
    on_disk = files(t.path("work"))
    if t.printing:
        print("%s\n    %s\n    %s" % (name, got, on_disk))
        return
    t.check(name, got, want)
    if disk:
        t.check(name + " (on disk)", on_disk, disk)


def names(t, name, script, want):
    """As check, the rows' names only (with any font: these click nothing)."""
    out = tree_lines(t, script)
    t.check(name, re.sub(r"@[0-9]*", "", out[-1] if out else ""), want)


def test_what_another_program_changes(t):
    T = setup(t)
    names(t, "a file another program makes: shown", "lua:os.execute('echo n > %s/new.txt');watchwait" % T, "tree: sub/ new.txt x.txt y.txt z.txt")
    names(t, "a file another program removes: gone", "lua:os.execute('rm %s/y.txt');watchwait" % T, "tree: sub/ x.txt z.txt")
    # A tool writing its cache in the project (clangd's index, in .cache/clangd,
    # for minutes as it builds): not heard at all, so an idle window is left
    # idle. (The second watchwait hears nothing.)
    out = tree_lines(t, "lua:os.execute('mkdir -p {T}/.cache/clangd/index');watchwait;lua:os.execute('echo s > {T}/.cache/clangd/index/a.idx');watchwait:2000".format(T=T))
    got = re.sub(r"@[0-9]*", "", "".join(l + "#" for l in out))
    t.check("a cache written in the project: not heard", got, "watchwait: nothing heard#tree: .cache/ sub/ x.txt y.txt z.txt#")
    # (Where the folder's row is, with this font, to open it with a click.)
    out = [l for l in tree_lines(t, "frame") if l.startswith("tree:")]
    suby = re.sub(r".* sub/@([0-9]*).*", r"\1", out[-1] if out else "")
    opened = "click:60,%s;release;panel;" % suby
    names(t, "a file made in an open folder: shown in it", opened + "lua:os.execute('echo r > %s/sub/r.txt');watchwait" % T, "tree: >sub/ sub/q.txt sub/r.txt x.txt y.txt z.txt")
    names(
        t,
        "an open folder removed and made again: watched again",
        opened + "lua:os.execute('rm -rf {T}/sub && mkdir {T}/sub');watchwait;lua:os.execute('echo r > {T}/sub/r.txt');watchwait".format(T=T),
        "tree: >sub/ sub/r.txt x.txt y.txt z.txt",
    )
    names(
        t,
        "an open folder moved away and another made in its place: that one watched",
        opened + "lua:os.execute('mv {T}/sub {T}/gone && mkdir {T}/sub');watchwait;lua:os.execute('echo r > {T}/sub/r.txt');watchwait".format(T=T),
        "tree: gone/ >sub/ sub/r.txt x.txt y.txt z.txt",
    )
    # (Linux: more changes than inotify's queue holds while nothing is taken
    # from it, so that it overflows and what came after is lost.)
    if os.access("/proc/sys/fs/inotify/max_queued_events", os.R_OK):
        with open("/proc/sys/fs/inotify/max_queued_events") as f:
            many = f.read().strip()
        flood = "cd {T}/sub && seq {n} | xargs touch && seq {n} | xargs rm".format(T=T, n=many)
        names(t, "inotify's queue overflowing: everything read again", opened + "watchheld:%s && echo n > %s/new.txt;watchwait" % (flood, T), "tree: >sub/ sub/q.txt new.txt x.txt y.txt z.txt")
        names(
            t,
            "and an open folder moved away in what was lost: the one in its place watched",
            opened + "watchheld:{f} && mv {T}/sub {T}/gone && mkdir {T}/sub;watchwait;lua:os.execute('echo r > {T}/sub/r.txt');watchwait".format(f=flood, T=T),
            "tree: gone/ >sub/ sub/r.txt x.txt y.txt z.txt",
        )
    # (Linux: the desktop's Trash, with where each thing came from in info/,
    # written as a URL's path is; a name in info/ with nothing in files/ is
    # taken all the same.)
    if not t.mac:
        fresh(t)
        t.write("work/a%41b.txt", "t\n")
        t.write("xdg/Trash/info/a%41b.txt.trashinfo", "")
        t.once("key:cmd+B;panel;%skey:Down;key:Down;key:Delete;panel" % opened, t.path("work/x.txt"), size="1600x900", env={"BLIT_TRASH_DIR": "", "XDG_DATA_HOME": t.path("xdg")})
        info = [l for l in (open(t.path("xdg/Trash/info/a%41b 2.txt.trashinfo")).read().split("\n") if os.path.exists(t.path("xdg/Trash/info/a%41b 2.txt.trashinfo")) else []) if l.startswith("Path=")]
        got = files(t.path("xdg/Trash")) + "\n".join(info)
        t.check("the Trash on Linux", got, "./files/a%%41b 2.txt ./info/a%%41b 2.txt.trashinfo ./info/a%%41b.txt.trashinfo Path=%s/a%%2541b.txt" % T)


def test_the_name_box_keys(t):
    # A file's name being typed: Cmd+V pastes the clipboard's first line into
    # it, Cmd+C and Cmd+X take what is selected there; none of them, nor
    # Cmd+Z, is the open file's.
    T = setup(t)
    fresh(t)
    cmd = "cmd" if t.mac else "ctrl"
    b = t.blit(t.path("work/x.txt"), size="1600x900")
    b("frame;text:was ;key:Home;key:shift+End;key:{c}+C;key:cmd+shift+E;panel;key:cmd+N;frame;key:{c}+V;text:.txt;key:{c}+Z;key:Return;treewait;frame".format(c=cmd))
    t.check("pasted into the name, and typed after it", os.path.exists(T + "/was x.txt"), True)
    b("open:{T}/x.txt;key:cmd+shift+E;panel;key:cmd+N;frame;text:one.txt;key:{c}+A;key:{c}+X;text:two-;key:{c}+V;key:Return;treewait;frame;open:{T}/x.txt;frame".format(c=cmd, T=T))
    t.check("cut from it and pasted", os.path.exists(T + "/two-one.txt"), True)
    t.check("the open file's text left alone", "was x" in b.last("docdump:0").replace("|", ""), True)


def test_what_the_tree_did_undone(t):
    # A file sent to the Trash from the tree, or made there, is a change to
    # files: "Undo the last change to files" takes it back. The next row is
    # selected once one has gone.
    T = setup(t)
    undo = "command:Undo the last change to files;remotewait;treewait;frame"
    names(t, "to the Trash: the next row selected", "key:cmd+shift+E;panel;text:x;key:Delete;panel;frame", "tree: sub/ >y.txt z.txt")
    names(t, "again, and again: the one before, with none after", "key:cmd+shift+E;panel;text:x;key:Delete;panel;frame;key:Delete;panel;frame;key:Delete;panel;frame", "tree: >sub/")
    out = tree_lines(t, "key:cmd+shift+E;panel;text:y;key:Delete;panel;frame;%s" % undo)
    t.check("undone: out of the Trash again", (files(T), os.listdir(t.path("bin"))), ("./sub/q.txt ./x.txt ./y.txt ./z.txt ", []))
    tree_lines(t, "key:cmd+shift+E;panel;key:cmd+N;frame;text:deep/er/n.txt;key:Return;treewait;frame")
    t.check("a new file, its folders made on the way", files(T), "./deep/er/n.txt ./sub/q.txt ./x.txt ./y.txt ./z.txt ")
    tree_lines(t, "key:cmd+shift+E;panel;key:cmd+N;frame;text:deep/er/n.txt;key:Return;treewait;frame;" + undo)
    t.check("undone: none of them there", (files(T), os.path.exists(T + "/deep")), ("./sub/q.txt ./x.txt ./y.txt ./z.txt ", False))


def test_duplicated_and_copied(t):
    # A file or a folder copied beside itself, or into a folder with Option
    # (or Ctrl off a Mac) held as a drag ends: a change to files.
    T = setup(t)
    undo = "command:Undo the last change to files;treewait;frame"
    cmd = "cmd" if t.mac else "ctrl"
    tree = "key:cmd+shift+E;panel;"
    names(t, "Cmd+D: beside it, and chosen", tree + "text:x;key:%s+D;treewait;frame" % cmd, "tree: sub/ >x (2).txt x.txt y.txt z.txt")
    with open(T + "/x (2).txt") as f:
        t.check("the same in it", f.read(), "x\n")
    names(t, "again: the next number", tree + "text:x;key:%s+D;treewait;frame;text:x.;key:%s+D;treewait;frame" % (cmd, cmd), "tree: sub/ x (2).txt >x (3).txt x.txt y.txt z.txt")
    names(t, "a folder, from its menu", tree + "text:sub;key:shift+F10;frame;contextpick:Duplicate;treewait;frame", "tree: sub/ >sub (2)/ x.txt y.txt z.txt")
    t.check("and what is in it", files(T), "./sub (2)/q.txt ./sub/q.txt ./x.txt ./y.txt ./z.txt ")
    tree_lines(t, tree + "text:sub;key:%s+D;treewait;frame;%s" % (cmd, undo))
    t.check("undone: the copy in the Trash", (files(T), files(t.path("bin"))), ("./sub/q.txt ./x.txt ./y.txt ./z.txt ", "./sub (2)/q.txt "))
    tree_lines(t, tree + "text:sub;key:%s+D;treewait;frame;%s;command:Redo the last change to files;treewait;frame" % (cmd, undo))
    t.check("redone: copied again", files(T), "./sub (2)/q.txt ./sub/q.txt ./x.txt ./y.txt ./z.txt ")
    fresh(t)
    b = t.blit(T + "/x.txt", size="1600x900")
    said = b("workdir:%s;frame;text:typed;frame;command:Duplicate the file;treewait;frame;frame" % T)
    with open(T + "/x (2).txt") as f:
        t.check("the file in front, with changes not saved: as it was saved, and said", (f.read(), any("as last saved" in l for l in said)), ("x\n", True))
    t.check("its copy open", "x (2).txt*" in b.last("dump"), True)


def test_copied_with_a_drag(t):
    T = setup(t)
    cell_or_skip(t)
    drag = "click:60,73;drag:70,60;drag:60,42;"
    check(t, "with Option held at its end: copied into the folder", drag + "release:alt;treewait;panel", "tree: sub/@42 x.txt@57 y.txt@73 z.txt@88", "./sub/q.txt ./sub/y.txt ./x.txt ./y.txt ./z.txt ")
    if not t.mac:
        check(t, "with Ctrl", drag + "release:cmd;treewait;panel", "tree: sub/@42 x.txt@57 y.txt@73 z.txt@88", "./sub/q.txt ./sub/y.txt ./x.txt ./y.txt ./z.txt ")
    check(t, "where one of its name is: beside it", "lua:os.execute('echo old > %s/sub/y.txt');" % T + drag + "release:alt;treewait;panel", "tree: sub/@42 x.txt@57 y.txt@73 z.txt@88", "./sub/q.txt ./sub/y (2).txt ./sub/y.txt ./x.txt ./y.txt ./z.txt ")
    check(t, "two chosen", "click:60,57;release;click:60,88,1,cmd;release;click:60,88;drag:70,70;drag:60,42;release:alt;treewait;panel", "tree: sub/@42 x.txt@57 y.txt@73 z.txt@88", "./sub/q.txt ./sub/x.txt ./sub/z.txt ./x.txt ./y.txt ./z.txt ")
    check(t, "a folder into itself: not copied", "click:60,42;release;panel;click:60,42;drag:70,70;drag:60,57;release:alt;treewait;panel", "tree: >sub/@42 sub/q.txt@57 x.txt@73 y.txt@88 z.txt@104", "./sub/q.txt ./x.txt ./y.txt ./z.txt ")


def test_moved_to_another_disk(t):
    # A folder that is as if on a disk of its own (BLIT_FAR_FOLDER): what a
    # rename cannot reach is copied there and deleted here.
    T = setup(t)
    cell_or_skip(t)
    env = {"BLIT_FAR_FOLDER": T + "/sub"}
    drag = moved("click:60,73;drag:70,60;drag:60,42;release;treewait;panel;frame")
    undo = ";command:Undo the last change to files;treewait;frame"
    tree_lines(t, drag, env=env)
    t.check("a file dragged there", files(T), "./sub/q.txt ./sub/y.txt ./x.txt ./z.txt ")
    tree_lines(t, drag + undo, env=env)
    t.check("undone: back here", files(T), "./sub/q.txt ./x.txt ./y.txt ./z.txt ")
    tree_lines(t, "key:cmd+shift+E;panel;text:y;key:F2;key:%s+A;text:sub/n.txt;key:Return;treewait;panel;frame" % ("cmd" if t.mac else "ctrl"), env=env)
    t.check("a rename to a path there", files(T), "./sub/n.txt ./sub/q.txt ./x.txt ./z.txt ")
    fresh(t)
    b = t.blit(T + "/x.txt", size="1600x900", env=env)
    b(moved("key:cmd+B;panel;click:60,57;drag:70,50;drag:60,42;release;treewait;panel;frame;frame"))
    b("key:Escape;frame;text:more ;frame;save;frame")
    with open(T + "/sub/x.txt") as f:
        t.check("its tab follows it", ("more" in f.read(), os.path.exists(T + "/x.txt")), (True, False))


def test_an_open_file_another_program_writes(t):
    T = setup(t)
    fresh(t)
    out = t.once("key:cmd+B;panel;lua:os.execute('echo changed > %s/x.txt');watchwait;docdump:0" % T, t.path("work/x.txt"), size="1600x900")
    t.check("the open file another program writes: read again", out[-1] if out else "", "> |changed")
    # (The new file put in its place, as git and most editors do: one written
    # over where it is shows through the tab's mapping of it on Linux.)
    fresh(t)
    out = [l for l in t.once("key:cmd+B;panel;text:mine ;lua:os.execute('echo changed > {T}/x.new && mv {T}/x.new {T}/x.txt');watchwait;docdump:0".format(T=T), t.path("work/x.txt"), size="1600x900") if l != ""]
    t.check(
        "the open file with changes another program writes: kept, and said",
        "".join(l + "#" for l in out[-2:]),
        "blit: x.txt changed on disk: its changes here are kept, and saving asks first (Compare with disk shows the two)#> mine |x#",
    )
    # Written over where it is: the tab's text stays as it was (it is copied at
    # the first edit; before, the new text showed through on Linux).
    fresh(t)
    out = [l for l in t.once("key:cmd+B;panel;text:mine ;lua:os.execute('echo changed > %s/x.txt');watchwait;docdump:0" % T, t.path("work/x.txt"), size="1600x900") if l != ""]
    t.check("the open file with changes written over where it is: its text kept", out[-1] if out else "", "> mine |x")


def cell_or_skip(t):
    fresh(t)
    info = subprocess.run([t.binary, "--offscreen", "1600x900", "--info", t.path("work/x.txt")], env=t.env, cwd=t.dir, capture_output=True, text=True).stdout
    if "cell 16 x 31 px" not in info:
        t.skip("the cell size here is not the one the mouse positions were written for")
    where_rows(t)


def test_rows_chosen_trashed_and_dragged(t):
    T = setup(t)
    cell_or_skip(t)
    check(t, "as it starts", "frame", "tree: sub/@42 x.txt@57 y.txt@73 z.txt@88")
    check(
        t,
        "a file made in an open .github folder: shown (that is not git's own folder)",
        "lua:os.execute('mkdir {T}/.github');watchwait;click:60,42;release;panel;lua:os.execute('echo w > {T}/.github/ci.yml');watchwait".format(T=T),
        "tree: >.github/@42 .github/ci.yml@57 sub/@73 x.txt@88 y.txt@104 z.txt@119",
    )
    check(t, "Cmd+click: one more chosen", "click:60,57;release;click:60,88,1,cmd;release", "tree: sub/@42 *x.txt@57 y.txt@73 >*z.txt@88")
    check(t, "Cmd+click on one chosen: not any more", "click:60,57;release;click:60,88,1,cmd;release;click:60,57,1,cmd;release", "tree: sub/@42 x.txt@57 y.txt@73 >z.txt@88")
    check(t, "Shift+click: the rows from the selected one", "click:60,57;release;click:60,88,1,shift;release", "tree: sub/@42 *x.txt@57 *y.txt@73 >*z.txt@88")
    check(t, "a plain click: one again", "click:60,57;release;click:60,88,1,shift;release;click:60,42;release", "tree: >sub/@42 x.txt@57 y.txt@73 z.txt@88")
    check(t, "two chosen, trashed together", "click:60,57;release;click:60,88,1,cmd;release;key:cmd+Backspace;panel", "tree: sub/@42 >y.txt@57", "./sub/q.txt ./y.txt ")
    check(t, "a file dragged onto a folder: moved into it", "click:60,73;drag:70,60;drag:60,42;release;panel", "tree: sub/@42 x.txt@57 z.txt@73", "./sub/q.txt ./sub/y.txt ./x.txt ./z.txt ")
    check(t, "the chosen ones dragged onto a folder: all moved", "click:60,57;release;click:60,88,1,cmd;release;click:60,88;drag:70,70;drag:60,42;release;panel", "tree: sub/@42 y.txt@57", "./sub/q.txt ./sub/x.txt ./sub/z.txt ./y.txt ")
    check(
        t,
        "a file dragged onto a folder with a link of its name (to nothing) in it: not put over the link",
        "lua:os.execute('ln -s nowhere %s/sub/y.txt');click:60,73;drag:70,60;drag:60,42;release;panel" % T,
        "tree: sub/@42 x.txt@57 >y.txt@73 z.txt@88",
        "./sub/q.txt ./x.txt ./y.txt ./z.txt ",
    )
    # (One of three chosen has its name in the folder already: the other two
    # moved all the same, and one notice says so and why that one was not.)
    fresh(t)
    out = t.once(moved("key:cmd+B;panel;lua:os.execute('echo old > %s/sub/y.txt');click:60,57;release;click:60,88,1,shift;release;click:60,88;drag:70,70;drag:60,42;release;panel;treedump" % T), t.path("work/x.txt"), size="1600x900")
    picked = set()  # (grep -A1 '^blit: \|^tree:': each, and the line after it; "--" between those apart)
    for i, l in enumerate(out):
        if l.startswith("blit: ") or l.startswith("tree:"):
            picked.update(k for k in (i, i + 1) if k < len(out))
    got, last = "", None
    for i in sorted(picked):
        got += ("--#" if last is not None and i != last + 1 else "") + out[i] + "#"
        last = i
    disk = files(t.path("work"))
    if t.printing:
        print("some of those chosen dragged onto a folder\n    %s\n    %s" % (got, disk))
    else:
        t.check("some of those chosen dragged onto a folder: the others moved, and said", got, moved_rows('blit: 2 of 3 moved into sub; not moved:#"y.txt" is already in sub#tree: sub/@42 y.txt@57#'))
        t.check("some of those chosen dragged onto a folder: the others moved, and said (on disk)", disk, "./sub/q.txt ./sub/x.txt ./sub/y.txt ./sub/z.txt ./y.txt ")
    # (A folder, opened, and a file in it chosen with it, the file first.)
    both = "lua:os.execute('mkdir %s/dest');watchwait;click:60,57;release;panel;click:60,73;release;click:60,57,1,cmd;release" % T
    check(t, "a folder dragged with a file in it chosen too: the file stays in it", both + ";click:60,73;drag:70,60;drag:60,42;release;panel", "tree: dest/@42 x.txt@57 y.txt@73 z.txt@88", "./dest/sub/q.txt ./x.txt ./y.txt ./z.txt ")
    check(t, "and trashed together: the same", both + ";key:cmd+Backspace;panel", "tree: dest/@42 >x.txt@57 y.txt@73 z.txt@88", "./x.txt ./y.txt ./z.txt ")
    if not t.printing:
        t.check("trashed together: in the Trash", files(t.path("bin")), "./sub/q.txt ")
    check(t, "a file from an open folder dropped below the rows: moved to the top", "click:60,42;release;panel;click:60,57;drag:70,100;drag:60,300;release;panel", "tree: sub/@42 >q.txt@57 x.txt@73 y.txt@88 z.txt@104", "./q.txt ./x.txt ./y.txt ./z.txt ")
    check(t, "a file dropped in its own folder: nothing", "click:60,57;drag:70,70;drag:60,88;release;panel", "tree: sub/@42 >x.txt@57 y.txt@73 z.txt@88", "./sub/q.txt ./x.txt ./y.txt ./z.txt ")


def archives(t):
    """work/ with a.zip, b.tar.gz, c.tar.zst and d.whl (a zip by another name), each
    holding top.txt and in/deep.txt; one zip with a path that leaves its folder."""
    import io
    import tarfile
    import zipfile

    fresh(t)
    files_in = {"top.txt": b"top\n", "in/deep.txt": b"deep\n"}
    for name in ("a.zip", "d.whl"):
        with zipfile.ZipFile(t.path("work/" + name), "w", zipfile.ZIP_DEFLATED) as z:
            for p, b in files_in.items():
                z.writestr(p, b)
    for name, mode in (("b.tar.gz", "w:gz"), ("c.tar", "w")):
        with tarfile.open(t.path("work/" + name), mode) as tf:
            for p, b in files_in.items():
                info = tarfile.TarInfo(p)
                info.size = len(b)
                tf.addfile(info, io.BytesIO(b))
    try:
        from compression import zstd

        with open(t.path("work/c.tar"), "rb") as f:
            packed = zstd.compress(f.read())
        with open(t.path("work/c.tar.zst"), "wb") as f:
            f.write(packed)
    except ImportError:
        pass
    os.remove(t.path("work/c.tar"))
    with zipfile.ZipFile(t.path("work/bad.zip"), "w") as z:
        z.writestr("../escaped.txt", b"no\n")
        z.writestr("fine.txt", b"yes\n")


def test_archives_as_folders(t):
    T = setup(t)
    has_zstd = True
    try:
        from compression import zstd  # noqa: F401
    except ImportError:
        has_zstd = False

    def run(script, fresh_ones=True):
        if fresh_ones:
            archives(t)
        return t.once("key:cmd+B;panel;%s" % script, t.path("work/x.txt"), size="1600x900")

    def tree(out):
        rows = [l for l in out if l.startswith("tree:")]
        return re.sub(r"@\d+", "", rows[-1]) if rows else ""

    out = run("treedump")
    zst = "c.tar.zst/ " if has_zstd else ""
    t.check("archives listed as folders", tree(out), "tree: a.zip/ b.tar.gz/ bad.zip/ " + zst + "d.whl/ sub/ x.txt y.txt z.txt")
    out = run("panelopen:a.zip;treedump;panelopen:a.zip/in;treedump")
    t.check("a zip opened: its folders, then its files", tree(out), "tree: a.zip/ a.zip/in/ a.zip/in/deep.txt a.zip/top.txt b.tar.gz/ bad.zip/ " + zst + "d.whl/ sub/ x.txt y.txt z.txt")
    for name in ["b.tar.gz", "d.whl"] + (["c.tar.zst"] if has_zstd else []):
        out = run("panelopen:%s;panelopen:%s/in;treedump" % (name, name))
        t.check("%s opened" % name, " ".join(w for w in tree(out).split() if w.startswith(name)), "%s/ %s/in/ %s/in/deep.txt %s/top.txt" % ((name,) * 4))
    # Enter on a file in one: taken out to the cache, opened there, read only.
    out = run("panelopen:b.tar.gz;panelopen:b.tar.gz/in;panelopen:b.tar.gz/in/deep.txt;archivewait;frame;tabsdump;lsptext;key:x;lsptext")
    t.check("Enter on a file in it: its tab", "x.txt | deep.txt" in out, True)
    t.check("and its text, read only", [l for l in out if l.startswith("deep")], ["deep / ", "deep / "])
    # Extract to…: the box, with a folder by its name beside it.
    out = run("extract:a.zip;frame;finddump")
    t.check("Extract to…: asked where, a new folder by its name beside it", [l for l in out if l.startswith("folder [")], ["folder [%s/a] 1 : >+a" % T])
    run("extractto:a.zip|%s/out;archivewait" % T)
    t.check("all of it extracted", files(T + "/out"), "./in/deep.txt ./top.txt ")
    # Into a folder with files of the same names: asked which are to stay.
    with open(T + "/out/top.txt", "w") as g:
        g.write("mine\n")
    os.remove(T + "/out/in/deep.txt")
    out = run("extractto:a.zip|%s/out;archivewait;frame;finddump;key:Return;archivewait" % T, False)
    t.check("files there already: asked", [l for l in out if l.startswith("pick")], ["pick [] 2 : >Keep it, extract the rest Replace it"])
    t.check("kept, the rest extracted", (open(T + "/out/top.txt").read(), files(T + "/out")), ("mine\n", "./in/deep.txt ./top.txt "))
    run("extractto:a.zip|%s/out;archivewait;frame;key:Escape;archivewait" % T, False)
    t.check("Esc: nothing written", open(T + "/out/top.txt").read(), "mine\n")
    run("extractto:a.zip|%s/out;archivewait;frame;key:Down;key:Return;archivewait" % T, False)
    t.check("replaced when that is chosen", open(T + "/out/top.txt").read() != "mine\n", True)
    os.makedirs(T + "/a")
    out = run("extract:a.zip;frame;finddump", False)
    t.check("a folder of its name there already: a new one offered", [l for l in out if l.startswith("folder [")], ["folder [%s/a 2] 2 : >+a 2 a/" % T])
    os.rmdir(T + "/a")
    run("extractto:c.tar.zst/in|%s/part;archivewait" % T if has_zstd else "extractto:b.tar.gz/in|%s/part;archivewait" % T)
    t.check("a folder of it extracted: the folder, with what is in it", files(T + "/part"), "./in/deep.txt ")
    run("extractto:bad.zip|%s/bad;archivewait" % T)
    t.check("nothing extracted outside the folder", files(T + "/bad") + str(os.path.exists(T + "/escaped.txt")), "./fine.txt False")


def clip(b):
    """What was copied last, whole (the clipboard history's own rows are cut)."""
    return b.last("lua:print(blit.clipboard_history()[1])").removeprefix("blit: ")


def test_a_files_path_copied(t):
    T = setup(t)
    fresh(t)
    b = t.blit(T + "/x.txt", size="1600x900")
    b("workdir:%s;open:%s/sub/q.txt;frame;key:Down;frame" % (T, T))
    b("command:Copy the file's path;frame")
    t.check("the full path", clip(b), T + "/sub/q.txt")
    b("command:Copy the file's path in the project;frame")
    t.check("from the project folder", clip(b), "sub/q.txt")
    b("command:Copy the file's path and line;frame")
    t.check("and with the cursor's line", clip(b), "sub/q.txt:2")
    other = t.write("elsewhere/o.txt", "o\n")
    b("open:%s;frame;command:Copy the file's path in the project;frame" % other)
    t.check("a file outside the project: in full", clip(b), other)
    out = b("command:New scratch tab;frame;command:Copy the file's path;frame")
    t.check("a tab with no file: said", any("has no file" in l for l in out), True)
    # The tree's menu, for the row it is on.
    b("open:%s/x.txt;key:cmd+shift+E;panel;text:sub;frame;key:shift+F10;frame;contextpick:Copy the path in the project;frame;key:Escape" % T)
    t.check("a folder's, from the tree's menu", clip(b), "sub")


def test_the_file_in_front_renamed(t):
    T = setup(t)
    fresh(t)
    b = t.blit(T + "/x.txt", size="1600x900")
    rename = "command:Rename the file\u2026;panel;treewait;frame;frame"
    b("workdir:%s;open:%s/sub/q.txt;frame;%s;text:r;key:Return;treewait;frame;frame" % (T, T, rename))
    t.check("its name typed over in the tree, the ending kept", files(T), "./sub/r.txt ./x.txt ./y.txt ./z.txt ")
    b("text:typed ;save;frame")
    with open(T + "/sub/r.txt") as f:
        t.check("the keyboard is the text's again, and the tab the file's", f.read(), "typed q\n")
    lay = b("layoutdump")
    b("%s;key:Escape;frame;text:Z;frame" % rename)
    t.check("Esc: the name as it was, the panel as it was", (files(T), b("layoutdump") == lay), ("./sub/r.txt ./x.txt ./y.txt ./z.txt ", True))
    t.check("and what is typed next is the text's", "Z" in b.last("docdump:0"), True)
    b("save;command:Undo the last change to files;treewait;frame")
    t.check("undone with the other changes to files", files(T), "./sub/q.txt ./x.txt ./y.txt ./z.txt ")
    # Outside the tree's folder: asked for in the box.
    out = t.write("elsewhere/o.txt", "o\n")
    b("open:%s;frame;command:Rename the file\u2026;frame;key:%s+A;text:in/p.txt;key:Return;settle;frame" % (out, "cmd" if t.mac else "ctrl"))
    t.check("one outside the folder: moved to the path typed, its folder made", files(t.path("elsewhere")), "./in/p.txt ")
    b("text:P;save;frame")
    with open(t.path("elsewhere/in/p.txt")) as f:
        t.check("its tab follows", f.read(), "Po\n")
    t.write("elsewhere/in/taken.txt", "kept\n")
    said = b("command:Rename the file\u2026;frame;key:%s+A;text:taken.txt;key:Return;settle;frame" % ("cmd" if t.mac else "ctrl"))
    with open(t.path("elsewhere/in/taken.txt")) as f:
        t.check("a name that is taken: refused, and that file kept", (f.read(), any("Not renamed" in l for l in said)), ("kept\n", True))


def test_esc_and_the_rows_chosen(t):
    # Esc lets go of the rows chosen first, the panel keeping the keyboard;
    # the next one is the editor's.
    setup(t)
    where_rows(t)
    pick = moved("click:60,58;release;click:60,73,cmd;release;frame;")
    chosen = lambda script: [re.sub(r"@[0-9]*", "", l) for l in tree_lines(t, script)][-1]
    t.check("two chosen", chosen(pick).count("*"), 2)
    t.check("Esc: neither, the row selected kept", (chosen(pick + "key:Escape;frame;").count("*"), chosen(pick + "key:Escape;frame;").count(">")), (0, 1))
    t.check("and the panel has the keyboard still", chosen(pick + "key:Escape;key:Down;frame;") != chosen(pick + "key:Escape;frame;"), True)
    t.check("Esc again: the editor has it", chosen(pick + "key:Escape;key:Escape;key:Down;frame;"), chosen(pick + "key:Escape;frame;"))


def test_the_root_folder(t):
    # The folder / opened: a file under it shown in the tree, named from it.
    T = setup(t)
    fresh(t)
    out = [l for l in t.once("workdir:/;key:cmd+B;panel;open:%s/y.txt;frame;panel;frame;panel;frame;treedump" % T, size="1600x900") if l.startswith("tree:")]
    rows = re.sub(r"@[0-9]*", "", out[-1] if out else "").split(" ")
    t.check("down to the file in front, by its path from /", [r for r in rows if r.endswith("work/y.txt")], [T.lstrip("/") + "/y.txt"])


def test_files_no_longer_open(t):
    # A file outside the folder is heard only while a tab has it open.
    T = setup(t)
    fresh(t)
    log = t.write("logs/run.log", "one\n")
    more = "lua:os.execute('echo more >> %s');watchwait;" % log
    out = t.once("workdir:%s;key:cmd+B;panel;open:%s;frame;%streedump" % (T, log, more), t.path("work/x.txt"), size="1600x900")
    t.check("open: heard", [l for l in out if "nothing heard" in l], [])
    out = t.once("workdir:%s;key:cmd+B;panel;open:%s;frame;key:cmd+W;frame;frame;%streedump" % (T, log, more.replace("watchwait", "watchwait:2000")), t.path("work/x.txt"), size="1600x900")
    t.check("closed: not", [l for l in out if "nothing heard" in l], ["watchwait: nothing heard"])
