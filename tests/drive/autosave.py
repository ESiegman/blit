"""Files saved by themselves (editor.autosave): when their tab or blit is
left, or once nothing has been typed in them for a while; and what is
never written that way: a file changed, gone or read-only on disk, one not
there yet, a script half typed."""

import os
import stat

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = %s\nblit.opt.editor.autosave = '%s'\nblit.opt.editor.autosave_ms = 150\n"


def start(t, how, modal="false"):
    t.init(INIT % (modal, how))
    a, b = t.write("a.txt", "one\n"), t.write("b.txt", "two\n")
    return a, b


def read(path):
    with open(path) as f:
        return f.read()


def test_off_nothing_is_saved(t):
    a, b = start(t, "off")
    t.once("frame;text:X;frame;open:%s;frame;blur;wait:400;autosavewait" % b, a)
    t.check("off: the file as it was", read(a), "one\n")


def test_a_pause_saves(t):
    a, b = start(t, "pause")
    w = t.blit(a)
    w("frame;text:X;frame;autosavewait;frame")
    t.check("typed, then a pause: saved", read(a), "Xone\n")
    t.check("and its tab says so", w.last("dump:tabs").find("\u25cf"), -1)
    w("text:Y  ;frame;autosavewait")
    t.check("again; the spaces just typed are not trimmed from under the caret", read(a), "XY  one\n")
    w("key:%s+Z;frame;autosavewait" % ("cmd" if t.mac else "ctrl"))
    t.check("undo goes back past it, and is saved too", read(a), "Xone\n")


def test_a_pause_saves_the_file_left(t):
    # (A tab left before the pause was over: saved behind the one in front,
    # which keeps the keyboard.)
    a, b = start(t, "pause")
    w = t.blit(a, b)
    w("open:%s;frame;text:X;frame;open:%s;frame;autosavewait;frame;text:Y;frame;autosavewait;frame" % (a, b))
    t.check("both written, each its own text", (read(a), read(b)), ("Xone\n", "Ytwo\n"))


def test_insert_mode_is_not_ended(t):
    a, b = start(t, "pause", "true")
    w = t.blit(a, b)
    w("open:%s;frame;text:iX;frame;autosavewait" % a)
    t.check("saved while in Insert mode", (read(a), w.last("vimdump").split(" ")[0]), ("Xone\n", "INSERT"))
    # (Left with changes, and Insert mode begun in the other before the pause is over.)
    w("text:Y;key:Escape;open:%s;frame;text:iZ;frame;wait:500" % b)
    t.check("another's file waits for Insert mode here to end", (read(a), read(b), w.last("vimdump").split(" ")[0]), ("Xone\n", "Ztwo\n", "INSERT"))
    w("key:Escape;frame;wait:50;frame")
    t.check("then it is saved", read(a), "XYone\n")


def test_leaving_saves(t):
    a, b = start(t, "focus")
    w = t.blit(a)
    w("frame;text:X;frame;wait:400")
    t.check("typed and still there: not saved", read(a), "one\n")
    w("open:%s;frame;wait:20" % b)
    t.check("another tab in front: saved", read(a), "Xone\n")
    t.check("and that tab stays in front", w.last("dump:tabs").count("*"), 1)
    w("text:Y;frame;key:cmd+shift+E;panel;frame;wait:20")
    t.check("the keyboard to the file tree: saved", read(b), "Ytwo\n")
    w("key:cmd+shift+E;panel;frame;text:Z;frame;blur;wait:20")
    t.check("another program in front: saved", read(b), "YZtwo\n")


def test_what_is_never_saved_so(t):
    a, b = start(t, "pause")
    w = t.blit(a)
    # Changed on disk since: the text there kept, said once, and nothing asked.
    w("frame")
    t.write("a.txt", "another program's\n")
    out = [l for l in w("text:X;frame;autosavewait;frame;text:Y;frame;autosavewait;frame") if "changed on disk" in l]
    t.check("changed on disk: not written over", (read(a), len(out)), ("another program's\n", 1))
    t.check("and no box asks", w.last("finddump").startswith("pick"), False)
    # Gone from the disk: not made again.
    w = t.blit(b)
    w("frame")
    os.remove(b)
    w("text:X;frame;autosavewait")
    t.check("deleted meanwhile: not written back", os.path.exists(b), False)
    # Not there yet: its first save is one's own.
    new = t.path("new.txt")
    w = t.blit(new)
    w("frame;text:X;frame;autosavewait")
    t.check("a file not on disk yet: not made", os.path.exists(new), False)
    w("save;frame;text:Y;frame;autosavewait")
    t.check("and saved by itself from then on", read(new).rstrip("\n"), "XY")
    # Read-only.
    ro = t.write("ro.txt", "kept\n")
    os.chmod(ro, stat.S_IRUSR)
    w = t.blit(ro)
    out = w("frame;text:X;frame;autosavewait;finddump")
    t.check("a read-only file: left as it is, and nothing asked", (read(ro), out[-1].startswith("pick")), ("kept\n", False))
    # blit's own settings, half typed.
    init = t.path("init.lua")
    was = read(init)
    w = t.blit(init)
    w("frame;text:blit.opt.;frame;autosavewait")
    t.check("init.lua at a pause: not saved, so not run", read(init), was)


def test_a_maximized_split_stays_so(t):
    # The file left is in a split behind the one that has all the room.
    a, b = start(t, "pause")
    w = t.blit(a)
    w("frame;command:Split to the right;frame;open:%s;frame;text:X;frame;command:Go to the split on the left;frame;command:Maximize the split (on or off);frame" % b)
    lay = w("layoutdump")
    w("autosavewait;frame")
    t.check("the one behind saved", read(b), "Xtwo\n")
    t.check("the splits as they were", w("layoutdump"), lay)
