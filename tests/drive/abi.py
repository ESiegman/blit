"""The binary inspector's ABI tab (src/editor/binabitab.cpp) and the commands
that lead to it (src/app/appbinabi.cpp): a library against an older build's
file and against what an earlier commit builds, what breaks in the tab and
in the Problems list, each gone to in the source. The checkers are stand-ins
that give what the real ones wrote of these two libraries (tests/abi,
make.sh); where the real ones are installed, they are run too. How each
one's report is judged is tests/binabi_test.cpp's.
"""

import os
import re
import shutil
import subprocess
import sys

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
# The page's first line, by the machine's key for it.
TOP = "key:cmd+Up;" if sys.platform == "darwin" else "key:ctrl+Home;"
CHECKERS = ("abidw", "abidiff", "abi-dumper", "abi-compliance-checker")


def stand_ins(t):
    """The four programs, in a folder put first on the PATH."""
    a = os.path.join(t.here, "abi")
    # (Which of the two versions a file is, by a function only the second has.)
    which = 'if grep -q added_one "$f"; then v=v2; else v=v1; fi\n'
    for name, text in (
        ("abidw", 'f=$3\n%scp "%s/$v/libshape.abi" "$2"\n' % (which, a)),
        ("abidiff", 'cat "%s/shape.abidiff"\nexit 12\n' % a),
        ("abi-dumper", 'f=$1\n%scp "%s/$v/libshape.dump" "$3"\n' % (which, a)),
        ("abi-compliance-checker", 'for a; do last=$a; done\ncp "%s/shape.xml" "$last"\nexit 1\n' % a),
    ):
        t.write("bin/" + name, "#!/bin/sh\n" + text)
        os.chmod(t.path("bin/" + name), 0o755)
    t.env["PATH"] = t.path("bin") + os.pathsep + t.env["PATH"]


def version(t, v, to):
    """One version's sources and library in a folder: inc/, src/ and out/."""
    a = os.path.join(t.here, "abi", v)
    for d in ("inc", "src"):
        shutil.copytree(os.path.join(a, d), os.path.join(to, d), dirs_exist_ok=True)
    os.makedirs(os.path.join(to, "out"), exist_ok=True)
    shutil.copy(os.path.join(a, "libshape.so"), os.path.join(to, "out"))


def page(b):
    return b.one("bindump").split("|")[3:]


def has(lines, start):
    return next((l for l in lines if l.startswith(start)), None)


def place(b):
    """The file in front, as the status bar names it, and its line."""
    said = b.one("statusdump").split(" | ")
    return said[0], re.search(r"Ln \d+, Col \d+", said[1]).group(0)


def test_another_build(t):
    t.init(INIT)
    stand_ins(t)
    p, old = t.path("p"), t.path("old")
    version(t, "v2", p)
    version(t, "v1", old)
    b = t.blit(p + "/src/shape.cpp", size="1600x900", cwd=p)
    try:
        # (From a source file: the project's one library.)
        b("workdir:" + p + ";command:Check the ABI against another build\u2026;binwait:;settle;frame;key:ctrl+U;text:" + old + "/out/libshape.so;key:Return;binwait:by libabigail;frame")
        lines = page(b)
        t.check("what it comes to", lines[0], "libshape.so \u2192 libshape.so: 11 break, 3 harmless  by libabigail")
        t.check("the library's name", lines[1], "Still known as libshape.so.1: programs already built load this one, and break")
        t.check("a function gone, a field moved, one only new", (has(lines, "  removed  int removed_one"), has(lines, "  changed  struct Point"), has(lines, "  added    int added_one")),
                ("  removed  int removed_one(int)  shape.cpp:10", "  changed  struct Point  shape.h:5", "  added    int added_one(int)  shape.cpp:13"))
        at = lines.index("  changed  struct Point  shape.h:5")
        t.check("what changed in it, and who uses it", [l.strip() for l in lines[at + 1:at + 5]],
                ["'int x' offset changed from 0 to 8 bytes", "'char tag' offset changed from 4 to 12 bytes", "'double weight' offset changed from 8 to 0 bytes", "used by double weigh(const Point*)"])
        problems = b.one("problemsdump")
        t.check("the breaks in Problems, the harmless not", ("ABI break: struct Point: 'int x' offset changed from 0 to 8 bytes, and 2 more" in problems, "removed_one(int) was removed (the older libshape.so has it here)" in problems, "added_one" in problems), (True, True, False))
        b("key:v;frame")
        t.check("v: only what breaks", (has(page(b), "Harmless"), has(page(b), "3 harmless")), (None, "3 harmless, left out: v shows them"))
        b("key:v;frame;key:/;frame;text:point;key:Return;frame")
        t.check("the filter", [l for l in page(b) if l.startswith("  changed") or l.startswith("  removed")], ["  changed  struct Point  shape.h:5"])
        # Its source: as it is, and as it was.
        n = page(b).index("  changed  struct Point  shape.h:5") + 3
        b(TOP + "key:Down;" * n + "key:Return;settle;frame")
        t.check("Enter: its source", place(b), ("inc/shape.h", "Ln 5, Col 1"))
    finally:
        b.close()


def test_the_other_checker(t):
    t.init(INIT)
    stand_ins(t)
    p, old = t.path("p"), t.path("old")
    version(t, "v2", p)
    version(t, "v1", old)
    b = t.blit(p + "/out/libshape.so", size="1600x900", cwd=p)
    try:
        b("settle;binwait:Sections;key:8;frame")
        t.check("nothing compared yet", [l.strip() for l in page(b) if l.endswith("  installed")], ["\u25cf libabigail  installed", "\u25cb abi-compliance-checker  installed"])
        b("key:m;frame;key:Down;key:Return;frame;key:c;frame;key:ctrl+U;text:" + old + "/out/libshape.so;key:Return;binwait:by abi-compliance-checker;frame")
        lines = page(b)
        t.check("the same three, judged alike", (has(lines, "  removed  removed_one"), has(lines, "  changed  struct Point"), has(lines, "  added    added_one")),
                ("  removed  removed_one(int)  shape.cpp:10", "  changed  struct Point  shape.h:5", "  added    added_one(int)  shape.cpp:13"))
        t.check("under what they do", [l.split()[0] for l in lines if l and not l.startswith(" ") and l.split()[0] in ("Breaks", "May", "Harmless")], ["Breaks", "Harmless"])
        b("key:r;settle;binwait:by abi-compliance-checker;frame")
        t.check("r: read again, compared again by the same", page(b)[0].endswith("by abi-compliance-checker"), True)
    finally:
        b.close()


def git(t, where, *args):
    r = subprocess.run(["git", "-C", where, "-c", "user.name=t", "-c", "user.email=t@t.invalid", *args], env=t.env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    return r.stdout.strip()


def test_a_commit(t):
    t.init(INIT)
    stand_ins(t)
    t.env["SHELL"] = "/bin/sh"
    # A repository whose build copies the library its commit came with.
    p = t.path("p")
    version(t, "v1", p)
    os.makedirs(p + "/kept")
    os.replace(p + "/out/libshape.so", p + "/kept/library")
    t.write("p/Makefile", "all:\n\tmkdir -p out\n\tcp kept/library out/libshape.so\n.PHONY: all\n")
    t.write("p/.gitignore", "out/\n")
    git(t, p, "init", "-q")
    git(t, p, "add", "-f", ".")
    git(t, p, "commit", "-qm", "The first version")
    git(t, p, "tag", "v1.0")
    version(t, "v2", p)
    os.replace(p + "/out/libshape.so", p + "/kept/library")
    git(t, p, "add", "-f", "kept", "inc", "src")
    git(t, p, "commit", "-qm", "The second")
    os.makedirs(p + "/out", exist_ok=True)
    shutil.copy(p + "/kept/library", p + "/out/libshape.so")
    before = (git(t, p, "status", "--porcelain"), git(t, p, "rev-parse", "HEAD"))
    b = t.blit(p + "/src/shape.cpp", size="1600x900", cwd=p)
    try:
        b("workdir:" + p + ";buildsettle;command:Check the ABI against an earlier commit\u2026;buildwait;settle;binwait:;settle;frame")
        rows = b.one("finddump")
        t.check("the commits, a tag with its own", "The first version" in rows and "tag: v1.0" in rows, True)
        b("text:first version;frame;key:Return;settle;frame;key:Return;buildwait;settle;binwait:by libabigail;frame")
        lines = page(b)
        t.check("against that commit's build", lines[0], "libshape.so at v1.0 \u2192 libshape.so: 11 break, 3 harmless  by libabigail")
        t.check("in Problems, by the commit's name", "removed_one(int) was removed (libshape.so at v1.0 has it here)" in b.one("problemsdump"), True)
        t.check("the project is as it was", (git(t, p, "status", "--porcelain"), git(t, p, "rev-parse", "HEAD")), before)
        # Something gone: its source as that commit has it.
        n = lines.index("  removed  int removed_one(int)  shape.cpp:10") + 3
        b(TOP + "key:Down;" * n + "key:Return;settle;frame")
        t.check("where a function that is gone was", (place(b)[0].split("/")[-2:], place(b)[1]), (["src", "shape.cpp"], "Ln 10, Col 1"))
    finally:
        b.close()


def test_the_real_ones(t):
    if not all(shutil.which(c) for c in CHECKERS):
        return
    t.init(INIT)
    p, old = t.path("p"), t.path("old")
    version(t, "v2", p)
    version(t, "v1", old)
    b = t.blit(p + "/out/libshape.so", size="1600x900", cwd=p)
    try:
        for keys, name in (("", "libabigail"), ("key:m;frame;key:Down;key:Return;frame;", "abi-compliance-checker")):
            b("settle;binwait:Sections;key:8;frame;" + keys + "key:c;frame;key:ctrl+U;text:" + old + "/out/libshape.so;key:Return;binwait:by " + name + ";frame")
            lines = page(b)
            gone = "removed_one(int)  shape.cpp:10"
            t.check(name + ", run", ([l.startswith("  removed  ") for l in lines if l.endswith(gone)], has(lines, "  changed  struct Point") is not None), ([True], True))
    finally:
        b.close()
