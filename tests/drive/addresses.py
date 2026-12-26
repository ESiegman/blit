"""Commits and firmware images browsed as folders (git:// and fw://
addresses, src/core/treehost.hpp), in the window: a commit's files beside
the project without checking it out, and what is inside an image, in the
file tree, Go to file, Search in files and folders compared, and nothing
changed in either. The repository is made here; the images are
tests/nest's, which the real tools made.
"""

import lzma
import os
import re
import shutil
import subprocess
import sys
import time
import urllib.parse

import drive

INIT = "blit.opt.editor.restore = false\nblit.opt.lsp.enabled = false\nblit.opt.editor.modal = false\n"


def git(t, *args, cwd="work"):
    env = dict(t.env, GIT_AUTHOR_NAME="a", GIT_AUTHOR_EMAIL="a@a", GIT_COMMITTER_NAME="a", GIT_COMMITTER_EMAIL="a@a", GIT_CONFIG_NOSYSTEM="1")
    return subprocess.run(["git"] + list(args), cwd=t.path(cwd), env=env, check=True, capture_output=True, text=True).stdout.strip()


def repository(t):
    """work/, with two commits (v1, v2) and changes not committed; v1's hash."""
    t.init(INIT)
    t.write("work/README.md", "# One\n")
    t.write("work/src/app.c", "int main(void) { return 1; }  /* needle */\n")
    t.write("work/src/old.c", "/* the needle that went */\n")
    t.write("work/.gitignore", "/build/\n")
    git(t, "init", "-q", "-b", "main")
    git(t, "add", "-A")
    git(t, "commit", "-qm", "First of them")
    git(t, "tag", "v1")
    t.write("work/src/app.c", "int main(void) { return 2; }\n")
    git(t, "rm", "-q", "src/old.c")
    git(t, "add", "-A")
    git(t, "commit", "-qm", "Second")
    t.write("work/src/fresh.c", "int fresh;\n")
    t.write("work/build/app.o", "built")
    return git(t, "rev-parse", "v1")


def image(t, name, to=None):
    """One of tests/nest's images, unpacked, in work/."""
    from_ = os.path.join(t.here, "nest", name)
    to = t.path("work", to or name.removesuffix(".xz"))
    with (lzma.open if name.endswith(".xz") else open)(from_, "rb") as f, open(to, "wb") as g:
        g.write(f.read())
    return to


def address(scheme, of, rev=""):
    return "%s://%s%s" % (scheme, rev + "@" if rev else "", urllib.parse.quote(of, safe="-._~"))


def rows(b, *tops):
    """The tree's rows: each name, an address's shown after its number in
    tops ("1/etc/"), and how far down it is."""
    out = {}
    for row in re.findall(r" (.+?)@(\d+)(?= |$)", b.one("settle;frame;treedump").split(":", 1)[1]):
        name = row[0].lstrip(">*~")
        for i, top in enumerate(tops):
            if name.startswith(top + "/"):
                name = str(i + 1) + name[len(top) :]
        out[name] = int(row[1])
    return out


def folder(b, typed):
    """The keys that answer a box asking for a folder."""
    return "settle;key:ctrl+U;text:" + typed + ";settle;settle;key:Return;settle"


def differ(b):
    """The folders compared in front: their rows, once they are in."""
    for _ in range(100):
        got = b.one("foldercmpwait;settle;foldercmpdump")
        if got:
            break
        b("wait:50")  # (kept: blit's loop run in steps)
    return got


def opened(b, path):
    """A file opened: the tab's name, its text, and what is said of it."""
    b("open:" + path + ";remotewait;settle;frame")
    front = [n.endswith("*") for n in b.one("dump").strip(">[]").split(" ")].index(True)  # (no name here has a space)
    return b.one("tabsdump").split(" | ")[front], "\n".join(l[2:].lstrip("|") for l in b("docdump")[1:])


def test_a_commit(t):
    v1 = repository(t)
    work, top = t.path("work"), address("git", t.path("work"), v1)
    b = t.blit(t.path("work/README.md"), size="1600x900", cwd=work)
    try:
        b("key:cmd+B;settle;command:Git: Browse the files of a commit\u2026;settle;text:v1;settle;key:Return;remotewait;settle")
        got = rows(b, top)
        t.check("beside the project, open", list(got), ["build/", "src/", ".gitignore", "README.md", "1/", "1/src/", "1/.gitignore", "1/README.md"])
        t.check("nothing checked out", (os.path.exists(t.path("work/src/old.c")), git(t, "rev-parse", "--abbrev-ref", "HEAD")), (False, "main"))
        t.check("a file as it was, once gone", opened(b, top + "/src/old.c"), ("old.c", "/* the needle that went */"))
        t.check("the status bar says of what", "work at %s (read only)" % v1[:10] in b.one("statusdump"), True)
        b("text:typed")
        t.check("only to read", b("docdump")[1], "> |/* the needle that went */")

        # Found by name and by its text, in the commit and not in the project.
        t.check("Go to file", b.one("key:cmd+P;text:a;settle;findwait;finddump"), "names [a] 2 of 2 : >src/app.c README.md")
        t.check("its file opened", b.one("key:ctrl+U;text:app;findwait;key:Return;remotewait;settle;tabsdump"), "README.md | old.c | app.c")
        t.check("Search in files", b.one("key:cmd+shift+F;text:needle;settle;findwait;finddump"), "text [needle] 2 of 2 : >src/app.c:1:34 src/old.c:1:8")
        t.check("Return: the line", b.one("key:Down;key:Return;remotewait;settle;vimdump").split(" | ")[2:], ["1:8", "/* the needle that went */"])
        said = b("open:" + top + "/src/old.c;remotewait;settle;key:cmd+shift+F;settle;text:needle;findwait;key:cmd+shift+H;text:pin;findwait;key:cmd+Return;frame")
        t.check("replaced in none of them", (said, b.one("findwait;finddump").split(" : ")[0]), (["blit: work at %s is only to read: nothing is replaced" % v1[:10]], "text [needle] with> [pin] 2 of 2"))
        b("key:Escape")
        b("open:" + work + "/README.md;settle")
        t.check("the project's own search", b.one("key:cmd+shift+F;text:needle;settle;findwait;finddump"), "text [needle] 0 of 0 :")
        b("key:Escape")

        # Two files of one name: told apart.
        t.check("tabs of one name", (opened(b, top + "/README.md")[0], b.one("tabsdump").split(" | ")[0]), ("work at %s/README.md" % v1[:10], "work/README.md"))

        # The files opened from it are on show in the tree, as the project's are.
        got = rows(b, top)
        t.check("down to the files opened", [r for r in got if r.startswith("1/src/")], ["1/src/", "1/src/app.c", "1/src/old.c"])

        # Nothing is changed in it.
        x = drive.Layout(b("frame;layoutdump")).panel[0] + 60
        at = "click:%d,%d;settle;" % (x, got["1/README.md"])
        for key in ("F2", "Delete" if sys.platform != "darwin" else "cmd+Backspace", "cmd+N", "cmd+shift+N"):
            said = b(at + "key:" + key + ";settle;treedump;asked")
            t.check(key + " in it: refused", ([l for l in said if "only to read" in l], said[-1]), (["blit: work at %s is only to read" % v1[:10]], "nothing asked"))
        t.check("its menu: what looks at it", "New file" not in b.one("rclick:%d,%d;frame;contextdump" % (x, got["1/src/"])), True)
        t.check("and searches it", "Search in this folder" in b.one("contextdump"), True)
        b("key:Escape")
        t.check("still as it was", rows(b, top), got)
        t.check("and in git", (git(t, "status", "--porcelain"), git(t, "stash", "list")), ("?? src/fresh.c", ""))
        t.check("no server is asked, no connection made", (b.one("lspdump").split(" |")[0], b.one("remotedump")), ("no servers", "no connections"))

        # A tag, a branch, any name git knows, as they are typed; from the Git tab.
        t.check("typed, from the folder blit is in", opened(b, "git://HEAD/src/app.c"), ("work at HEAD/src/app.c", "int main(void) { return 2; }"))
        t.check("with its repository", opened(b, "git://%s@main/README.md" % work)[1], "# One")
        t.check("no such name", [l for l in b("open:git://v9/src/app.c;remotewait;settle;tabsdump") if "v9" in l], ["blit: There is no work at v9: git knows no such revision there"])
        b("git:browse:HEAD;remotewait;settle")
        t.check("from the Git tab", [n for n in rows(b, top, address("git", work, git(t, "rev-parse", "HEAD"))) if n.startswith("2")], ["2/", "2/src/", "2/.gitignore", "2/README.md"])
    finally:
        b.close()


def test_an_image(t):
    repository(t)
    work = t.path("work")
    flash, disk = image(t, "router.bin"), image(t, "root.ext4.xz")
    b = t.blit(t.path("work/README.md"), size="1600x900", cwd=work)
    try:
        b("key:cmd+B;settle;command:Browse the files inside an image\u2026;settle;key:ctrl+U;text:" + flash + ";key:Return;remotewait;settle")
        top, fs = address("fw", flash), address("fw", flash) + "/SquashFS@0x10000"
        t.check("a flash's parts, and what is in them", [n for n in rows(b, top) if n[0] == "1"], ["1/", "1/Linux-6.1.0/", "1/SquashFS@0x10000/", "1/Linux-6.1.0.uimage", "1/SquashFS@0x10000.squashfs"])
        t.check("a file in its filesystem", opened(b, fs + "/etc/motd"), ("motd", "hello from the inside"))
        t.check("found by name", b.one("key:cmd+P;text:osrel;settle;findwait;finddump"), "names [osrel] 1 of 1 : >SquashFS@0x10000/etc/os-release")
        t.check("and by its text", b.one("key:Escape;key:cmd+shift+F;text:from the inside;settle;findwait;finddump").split(" : ")[1], ">SquashFS@0x10000/etc/motd:1:7")
        b("key:Escape;open:" + top + "/SquashFS@0x10000.squashfs;remotewait;settle;frame")
        t.check("a part itself: the inspector", "SquashFS" in b.one("bindump"), True)

        # A disk's filesystem, by the file tree's menu.
        x = drive.Layout(b("frame;layoutdump")).panel[0] + 60
        menu = b.one("rclick:%d,%d;frame;contextdump" % (x, rows(b)["root.ext4"])).split(": ", 1)[1].split(" | ")
        b("key:Down;" * menu.index("Browse the files inside") + "key:Return;remotewait;settle")
        top2 = address("fw", disk)
        t.check("another kind", [n for n in rows(b, top, top2) if n[0] == "2"], ["2/", "2/a folder/", "2/bin/", "2/etc/", "2/lost+found/", "2/usr/"])
        t.check("its link, followed", opened(b, top2 + "/etc/os-release")[1].split("\n")[0], 'NAME="Test Linux"')
        b("text:x;key:cmd+s;settle")
        with open(disk, "rb") as f, lzma.open(os.path.join(t.here, "nest", "root.ext4.xz")) as g:
            t.check("the image is as it was", f.read() == g.read(), True)

        # What has nothing in it says so.
        t.check("nothing inside", [l for l in b("open:fw://" + work + "/README.md;remotewait;settle") if "inside" in l], ["blit: No filesystem, archive or image was found inside README.md"])
        t.check("a tree of it is not kept", len(rows(b, top, top2, address("fw", work + "/README.md"))), len(rows(b, top, top2)))
    finally:
        b.close()


def differ_after(b, script):
    """What blit says to a key in the folder compare in front, once it is done."""
    return [l for l in b(script + ";foldercmpwait;settle;frame") if l.startswith("blit: ")]


def read(path):
    with open(path) as f:
        return f.read()


def test_copied_across(t):
    """b and a in a folder compare: the row's file, or folder, put on the other side."""
    t.init(INIT)
    A, B = t.path("two/A"), t.path("two/B")
    t.write("two/A/same.txt", "same\n"), t.write("two/B/same.txt", "same\n")
    t.write("two/A/c.txt", "from A\n"), t.write("two/B/c.txt", "from B\n")
    t.write("two/A/d.txt", "A's d\n"), t.write("two/B/d.txt", "B's d\n")
    t.write("two/A/run.sh", "#!/bin/sh\n", 0o755)
    t.write("two/A/more/deep/x.txt", "x\n")
    os.symlink("deep/x.txt", A + "/more/link")
    t.write("two/B/late.txt", "late\n")
    t.write("two/A/mixed", "a file\n"), t.write("two/B/mixed/y.txt", "y\n")
    b = t.blit(B + "/d.txt", size="1400x900", cwd=A)
    try:
        b("command:Compare two folders\u2026;" + folder(b, A + "/") + ";" + folder(b, B + "/"))
        t.check("as they are", differ(b), "differ c.txt | differ d.txt | b-only late.txt | kind mixed | a-only more | a-only run.sh")
        b("key:b;foldercmpwait;settle")  # (on c.txt, the first)
        t.check("b: A's file in B, its row gone", (differ(b), read(B + "/c.txt"), read(A + "/c.txt")), ("differ d.txt | b-only late.txt | kind mixed | a-only more | a-only run.sh", "from A\n", "from A\n"))
        b("key:a;foldercmpwait;settle")  # (the cursor is on the next: d.txt)
        t.check("a: B's in A", (differ(b), read(A + "/d.txt")), ("b-only late.txt | kind mixed | a-only more | a-only run.sh", "B's d\n"))
        b("command:Undo the last change to files;settle")
        t.check("undone, as any change to files is", read(A + "/d.txt"), "A's d\n")
        b("key:r")
        t.check("r: compared again", differ(b), "differ d.txt | b-only late.txt | kind mixed | a-only more | a-only run.sh")
        b("foldercmpdump:go:run.sh;key:b;foldercmpwait;settle")
        t.check("one only in A, with what it may do", (differ(b), os.access(B + "/run.sh", os.X_OK)), ("differ d.txt | b-only late.txt | kind mixed | a-only more", True))
        b("foldercmpdump:go:more;key:b;foldercmpwait;settle")
        t.check("a folder, with all in it", (differ(b), read(B + "/more/deep/x.txt"), os.readlink(B + "/more/link")), ("differ d.txt | b-only late.txt | kind mixed", "x\n", "deep/x.txt"))
        t.check("a file and a folder of one name", (differ_after(b, "foldercmpdump:go:mixed;key:b"), os.path.isdir(B + "/mixed")), (["blit: mixed is a file on one side and a folder on the other: neither is copied over the other"], True))
        # One that came to be there since is not written over.
        t.write("two/A/late.txt", "A's own\n")
        t.check("there since: left alone", (differ_after(b, "foldercmpdump:go:late.txt;key:a"), read(A + "/late.txt")), (["blit: late.txt was not copied to A: there is one of that name in A now (r compares again)"], "A's own\n"))
        # B/d.txt, open in a tab: with changes not saved it is not written over.
        b("open:%s;key:End;text:mine;settle;command:Compare two folders\u2026;" % (B + "/d.txt") + folder(b, A + "/") + ";" + folder(b, B + "/"))
        differ(b)
        t.check("a tab's changes are not lost", (differ_after(b, "foldercmpdump:go:d.txt;key:b"), read(B + "/d.txt")), (["blit: d.txt in B has changes that are not saved: nothing is copied over it"], "B's d\n"))
    finally:
        b.close()


def test_compared(t):
    v1 = repository(t)
    work = t.path("work")
    flash, disk = image(t, "router.bin"), image(t, "root.ext4.xz")
    ask = "command:Compare two folders\u2026;"
    b = t.blit(t.path("work/README.md"), size="1600x900", cwd=work)
    try:
        # A commit and the project as it is: what git ignores is no difference.
        b(ask + folder(b, "git://v1@" + work) + ";key:Return;settle")
        t.check("a commit with the project", (differ(b), b.one("tabsdump").split(" | ")[-1]), ("b-only root.ext4 | b-only router.bin | differ src/app.c | b-only src/fresh.c | a-only src/old.c", "work at v1 \u21c4 work (folders)"))
        b(ask + folder(b, "git://v1@" + work) + ";" + folder(b, "git://main@" + work))
        t.check("with another commit", differ(b), "differ src/app.c | a-only src/old.c")
        b("key:Return;remotewait;settle;frame")
        t.check("a row opened: its two texts", ("return 1" in str(b("docdump:20")), "return 2" in str(b("docdump:20"))), (True, True))
        # A folder that only one side has: said, not opened as an empty file.
        os.makedirs(t.path("pair/a/new"), exist_ok=True)
        t.write("pair/a/new/x.txt", "x\n")
        os.makedirs(t.path("pair/b"), exist_ok=True)
        b(ask + folder(b, t.path("pair/a/")) + ";" + folder(b, t.path("pair/b/")))
        got = differ(b)
        tabs = b.one("tabsdump")
        t.check("a folder only in one", got, "a-only new")
        t.check("Return on it says so", (b("key:Return;settle;frame"), b.one("tabsdump")), (["blit: new is a folder, only in A: there is nothing to compare it with"], tabs))
        t.check("nothing of B's to copy to A", (b("key:a;settle;frame"), differ(b)), (["blit: new is only in A: there is nothing to copy there"], "a-only new"))
        # What a commit has, copied into the project; never into the commit.
        b(ask + folder(b, "git://v1@" + work) + ";" + folder(b, work + "/"))
        b("foldercmpdump:go:src/old.c;key:b;foldercmpwait;settle")
        t.check("a commit's file copied out", (differ(b).count("src/old.c"), read(work + "/src/old.c")), (0, git(t, "show", "v1:src/old.c") + "\n"))
        os.remove(work + "/src/old.c")
        b("foldercmpdump:go:src/fresh.c")
        t.check("a commit is only to read", b("key:a;settle;frame"), ["blit: A is only to read: nothing is copied there"])
        # The same files packed as SquashFS in a flash and on an ext4 disk, whose lost+found has nothing in it.
        b(ask + folder(b, address("fw", flash) + "/SquashFS@0x10000/") + ";" + folder(b, "fw://" + disk + "/"))
        t.check("an image with another, of another kind", differ(b), "same")
    finally:
        b.close()


def test_started_with(t):
    """An address on the command line, and the folder there again the next time."""
    v1 = repository(t)
    work = t.path("work")
    t.check("a file", t.once("remotewait;settle;tabsdump;docdump", "git://v1/src/old.c", cwd=work)[0::2], ["old.c", "> |/* the needle that went */"])
    t.init(INIT.replace("blit.opt.editor.restore = false\n", ""))
    top = address("git", work, v1)
    got = t.once("remotewait;settle;settle;frame;treedump", "git://%s/src" % v1, cwd=work)
    t.check("a folder: beside the one worked in", [n in got[-1] for n in (" src/@", " " + top + "/src/@", "/src/old.c@")], [True, True, True])
    t.once("open:%s/src;remotewait;settle;settle;open:%s/src/old.c;remotewait;settle;frame;quit" % (top, top), work, size="1600x900", cwd=work)
    b = t.blit(work, size="1600x900", cwd=work)
    try:
        b("remotewait;settle;settle")
        t.check("there again, its tab too", ("1/src/" in rows(b, top), b.one("tabsdump")), (True, "old.c"))
        t.check("and to be taken out", "1/" in b("command:Remove a folder added beside the project\u2026;settle;key:Return;settle;frame;treedump")[-1].replace(top, "1"), False)
    finally:
        b.close()


def test_a_large_commit(t):
    """50,000 files in 500 folders: browsed in under a second."""
    t.init(INIT)
    t.write("work/a.txt", "a\n")
    text = ["commit refs/heads/main\ncommitter a <a@a> 1700000000 +0000\ndata 0"]
    for i in range(50000):
        text.append("M 100644 inline src/d%d/file%d.c\ndata 6\n%05d\n" % (i % 500, i, i))
    git(t, "init", "-q", "-b", "main")
    subprocess.run(["git", "fast-import", "--quiet"], cwd=t.path("work"), env=t.env, input="\n".join(text) + "\n", text=True, check=True)
    top = address("git", t.path("work"), git(t, "rev-parse", "main"))
    b = t.blit(t.path("work/a.txt"), size="1600x900", cwd=t.path("work"))
    try:
        b("key:cmd+B;settle")
        from_ = time.time()
        b("open:" + top + "/;remotewait;settle")
        took = time.time() - from_
        t.check("its top listed", "1/src/" in rows(b, top), True)
        t.check("in under a second", took < 1 * drive.SLOWDOWN, True)
        opened(b, top + "/src/d7/file7.c")
        t.check("found among them", b.one("key:cmd+P;text:file49999;settle;findwait;finddump"), "names [file49999] 1 of 1 : >src/d499/file49999.c")
    finally:
        b.close()
