"""An earlier build chosen in one way (src/app/appbinearlier.cpp) for Size,
Compare and ABI: what blit's builds made kept at their commits, a commit that
was not built in a copy, or a file, each in the one question; for a host
program and for a board's firmware. The builds copy programs made before
(tests/binaries, tests/bindiff, tests/sizemap); the ABI checkers are
stand-ins that give what the real ones wrote of other libraries (tests/abi).
"""

import json
import os
import re
import shutil
import subprocess
import time

INIT = "blit.opt.lsp.enabled = false\nblit.opt.editor.modal = false\n"
NO_GIT = INIT + "blit.opt.git.enabled = false\n"
SIZES = "command:Compare the sizes with an earlier build…;settle;findwait;"
ABI = "command:Check the ABI against another build…;settle;findwait;"
BUILD = "command:Build the project;buildwait;settle;"
COMPARE = "command:Compare the firmware image with another build…;settle;findwait;"
WEEK = 7 * 86400
LAST_WEEK, NOW = 1_797_000_000, 1_797_000_000 + WEEK


def git(t, *args, at=NOW):
    env = dict(t.env, GIT_OPTIONAL_LOCKS="0", GIT_COMMITTER_DATE="%d +0000" % at, GIT_AUTHOR_DATE="%d +0000" % at)
    words = ["git", "-C", t.path("p"), "-c", "maintenance.auto=false", "-c", "gc.auto=0", *args]
    return subprocess.run(words, env=env, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True).stdout.strip()


def page(b):
    return b.one("bindump").split("|")[3:]


def front(b):
    """The inspector's tab in front, by the keys it says."""
    keys = b.one("bindump").split("|")[1].strip()
    for name, start in (("Size", "Enter opens and shuts"), ("Compare", "c another build"), ("ABI", "c an older build")):
        if keys.startswith(start):
            return name
    return keys


def stand_ins(t):
    a = os.path.join(t.here, "abi")
    for name, text in (("abidw", 'cp "%s/v1/libshape.abi" "$2"\n' % a), ("abidiff", 'cat "%s/shape.abidiff"\nexit 12\n' % a)):
        t.write("bin/" + name, "#!/bin/sh\n" + text)
        os.chmod(t.path("bin/" + name), 0o755)
    t.env["PATH"] = t.path("bin") + os.pathsep + t.env["PATH"]


def grown(t):
    """prog-x64.elf with a function of another size (hidden's, in .symtab)."""
    with open(os.path.join(t.here, "binaries", "prog-x64.elf"), "rb") as f:
        was = f.read()
    entry = bytes.fromhex("51160000000000001400000000000000")
    at = was.rfind(entry)
    return was, was[:at + 8] + b"\x18" + was[at + 9:]


def host(t):
    """A program of this kind of machine: each version, and what it is called."""
    was, now = grown(t)
    return [{"prog": was}, {"prog": now}], "prog", {"name": "prog", "program": "out/prog"}


def firmware(t):
    """A board's image, and the linker's map beside it."""
    def of(version, map_name):
        with open(os.path.join(t.here, "bindiff", "thumb-%s.elf" % version), "rb") as f, open(os.path.join(t.here, "sizemap", map_name), "rb") as m:
            return {"fw.elf": f.read(), "fw.map": m.read()}
    return [of("was", "before.map"), of("now", "gnu.map")], "fw.elf", {"name": "fw", "program": "out/fw.elf", "board": {"chip": "STM32F407VG"}}


def put(t, version):
    for name, data in version.items():
        with open(t.path("p/made/" + name), "wb") as f:
            f.write(data)


def setup(t, kind, init=INIT):
    """A repository whose build copies what its commit came with: one commit
    of last week, its own files in place."""
    t.tool("git"), t.tool("make")
    t.init(init)
    stand_ins(t)
    t.env.update({"GIT_CONFIG_GLOBAL": "/dev/null", "GIT_CONFIG_SYSTEM": "/dev/null", "BLIT_CACHE_DIR": t.path("cache"), "SHELL": "/bin/sh"})
    versions, name, config = kind(t)
    os.makedirs(t.path("p/made"))
    put(t, versions[0])
    t.write("p/main.c", "int main(void) { return 0; }\n")
    t.write("p/Makefile", "all:\n\tmkdir -p out\n\tcp made/* out/\n.PHONY: all\n")
    t.write("p/.gitignore", "out/\n")
    t.write("p/.blit/run.json", json.dumps({"configurations": [config]}))
    git(t, "init", "-q", "-b", "main")
    git(t, "config", "user.name", "Ada")
    git(t, "config", "user.email", "ada@example.invalid")
    git(t, "add", "-A")
    git(t, "commit", "-q", "-m", "Last week", at=LAST_WEEK)
    return versions, name


def second(t, version):
    put(t, version)
    git(t, "commit", "-q", "-a", "-m", "This week")


def blit(t):
    return t.blit(t.path("p/main.c"), size="1600x900", cwd=t.path("p"))


def start(t, b):
    b("workdir:" + t.path("p") + ";gitwait;buildsettle;frame")


def kept(t):
    """The builds kept, as their records say: (subject, whether it is all its commit's, files), the oldest first."""
    at = t.state(t.path("p"), "builds")
    out = []
    for d in sorted(os.listdir(at)) if os.path.isdir(at) else []:
        with open(os.path.join(at, d, "build.json")) as f:
            r = json.load(f)
        out.append((r["subject"], r["clean"], sorted(n for n in os.listdir(os.path.join(at, d)) if n != "build.json")))
    return out


def compared(t, b, name, at, says):
    """Each of the three asked, and answered with the one commit: what each compares with."""
    pick = "text:Last week;frame;key:Return;buildwait;settle;buildwait;settle;frame"
    b(SIZES + pick)
    t.check(says + ": Size, in one question", (front(b), page(b)[1].endswith("compared with %s at %s" % (name, at))), ("Size", True))
    b(COMPARE + pick)
    t.check(says + ": Compare, in one question", (front(b), page(b)[0].split("  ")[0]), ("Compare", "%s \u21c4 %s at %s" % (name, name, at)))
    b(ABI + pick + ";binwait:by libabigail;frame")
    t.check(says + ": ABI, in one question", (front(b), page(b)[0]), ("ABI", "%s at %s \u2192 %s: 11 break, 3 harmless  by libabigail" % (name, at, name)))


def kept_at_its_commit(t, kind):
    versions, name = setup(t, kind)
    b = blit(t)
    try:
        start(t, b)
        b(BUILD)
        second(t, versions[1])
        b("gitwait;" + BUILD)
        t.check("each build kept at its commit, its map with it", kept(t), [("Last week", True, sorted(versions[0])), ("This week", True, sorted(versions[1]))])
        at = git(t, "rev-parse", "--short", "HEAD~1")
        b("open:" + t.path("p/out/" + name) + ";settle;" + SIZES)
        rows = b.one("finddump")
        t.check("the list: last week's, not this very build, and any file", (at + "  Last week" in rows, "This week  \u00b7 kept" in rows, "Another file" in rows), (True, False, True))
        b("key:Escape;frame")
        compared(t, b, name, at, "kept")
        t.check("nothing was built for it", os.path.isdir(t.path("cache/abi")), False)
    finally:
        b.close()


def test_a_host_program_kept(t):
    kept_at_its_commit(t, host)


def test_a_firmware_kept(t):
    kept_at_its_commit(t, firmware)


def built_from_its_commit(t, kind):
    versions, name = setup(t, kind)
    second(t, versions[1])
    shutil.copytree(t.path("p/made"), t.path("p/out"))
    before = (git(t, "status", "--porcelain"), git(t, "rev-parse", "HEAD"), git(t, "worktree", "list"))
    b = blit(t)
    try:
        start(t, b)
        t.check("nothing is kept", kept(t), [])
        b(SIZES)
        t.check("what builds a commit is said first", "with: make" in b.one("findfoot"), True)
        b("key:Escape;frame")
        compared(t, b, name, git(t, "rev-parse", "--short", "HEAD~1"), "built")
        t.check("it is kept in its turn: built once", kept(t), [("Last week", True, sorted(versions[0]))])
        t.check("the project is as it was", (git(t, "status", "--porcelain"), git(t, "rev-parse", "HEAD"), git(t, "worktree", "list")), before)
    finally:
        b.close()


def test_a_host_program_built(t):
    built_from_its_commit(t, host)


def test_a_firmware_built(t):
    built_from_its_commit(t, firmware)


def test_what_is_kept(t):
    """A build before its commit, blit closed between; and nothing at 0."""
    versions, name = setup(t, host)
    b = blit(t)
    try:
        start(t, b)
        b(BUILD)
        put(t, versions[1])
        b(BUILD)
        t.check("one with changes is kept so", kept(t), [("Last week", True, ["prog"]), ("Last week", False, ["prog"])])
    finally:
        b.close()
    git(t, "commit", "-q", "-a", "-m", "This week")
    b = blit(t)
    try:
        start(t, b)
        t.write("old/prog", "no program\n")
        b("open:" + t.path("p/out/prog") + ";settle;key:5;settle;key:c;settle;findwait")
        rows = b.one("finddump")
        t.check("another blit offers them", "Last week  \u00b7 kept just now, main" in rows, True)
        t.check("committed since: of that commit", kept(t), [("Last week", True, ["prog"]), ("This week", True, ["prog"])])
        b("key:Escape;frame;command:Set an option\u2026;frame;key:Escape;frame")
    finally:
        b.close()
    t.init(INIT + "blit.opt.build.kept_mb = 0\n")
    put(t, versions[0])
    b = blit(t)
    try:
        start(t, b)
        b(BUILD)
        t.check("none more are kept at 0, those there stay", len(kept(t)), 2)
    finally:
        b.close()


def test_a_program_the_build_did_not_make(t):
    """Made before the build that is over began: of which sources, nobody can tell."""
    setup(t, host)
    t.write("p/Makefile", "out/prog: made/prog\n\tmkdir -p out\n\tcp made/prog out/prog\n")
    git(t, "commit", "-q", "-a", "-m", "By its date")
    b = blit(t)
    try:
        start(t, b)
        b(BUILD)
        t.check("made by it: kept", kept(t), [("By its date", True, ["prog"])])
        time.sleep(1.1)
        t.write("p/notes.md", "notes\n")
        git(t, "add", "-A")
        git(t, "commit", "-q", "-m", "Only notes")
        b("gitwait;" + BUILD)
        t.check("not made by it: nothing more is", kept(t), [("By its date", True, ["prog"])])
    finally:
        b.close()


def test_a_file_or_a_commit_typed(t):
    versions, name = setup(t, host)
    git(t, "tag", "v1.0")
    second(t, versions[1])
    shutil.copytree(t.path("p/made"), t.path("p/out"))
    os.makedirs(t.path("old"))
    with open(t.path("old/other"), "wb") as f:
        f.write(versions[0]["prog"])
    b = blit(t)
    try:
        start(t, b)
        b("open:" + t.path("p/out/prog") + ";settle;" + COMPARE + "text:" + t.path("old/other") + ";frame")
        t.check("a file's path typed in the same list", re.sub(r" \(.*\)", "", b.one("finddump")).strip(), "pick [%s] 0 :" % t.path("old/other"))
        b("key:Return;settle;frame")
        t.check("compared with it", page(b)[0].split("  ")[0], "prog \u21c4 other")
        b(COMPARE + "text:no-such;frame;key:Return;settle;frame")
        t.check("neither a file nor a commit: said, the list kept", ("There is no file no-such, nor a commit Git knows as that" in b.one("findfoot"), b.one("findprompt")), (True, "Compare prog with"))
        b("key:Escape;key:Escape;frame;" + COMPARE + "text:v1.0~0;frame;key:Return;settle;buildwait;settle;frame")
        t.check("a commit by what Git calls it", page(b)[0].split("  ")[0], "prog \u21c4 prog at v1.0~0")
        b(COMPARE + "text:Another file;frame;key:Return;settle;frame;key:ctrl+U;text:" + t.path("old/other") + ";key:Return;settle;frame")
        t.check("or chosen from the disk", page(b)[0].split("  ")[0], "prog \u21c4 other")
    finally:
        b.close()


def test_a_commit_that_does_not_build(t):
    versions, name = setup(t, host, NO_GIT)
    t.write("p/Makefile", "all:\n\tfalse\n.PHONY: all\n")
    git(t, "commit", "-q", "-a", "-m", "Broken")
    t.write("p/Makefile", "all:\n\tmkdir -p out\n\tcp made/* out/\n.PHONY: all\n")
    second(t, versions[1])
    shutil.copytree(t.path("p/made"), t.path("p/out"))
    b = blit(t)
    try:
        start(t, b)
        b("open:" + t.path("p/out/prog") + ";settle;" + COMPARE + "text:Broken;frame;key:Return;settle;buildwait;settle;frame")
        t.check("said, with what to do", [l for l in b("toastdump") if "did not build, so there is nothing to compare prog with" in l and "Change the command" in l] != [], True)
        t.check("nothing of it is kept", kept(t), [])
        # (Git is off in blit: the last commits are listed all the same.)
        b("open:" + t.path("p/out/prog") + ";settle;" + COMPARE + "text:Last week;frame;key:Return;settle;buildwait;settle;frame")
        t.check("another commit is, after it", page(b)[0].split("  ")[0], "prog \u21c4 prog at " + git(t, "rev-parse", "--short", "HEAD~2"))
    finally:
        b.close()


def test_maps_a_blit_before_kept(t):
    """A board's maps by date, as they were kept: still to choose for Size."""
    versions, name = setup(t, firmware)
    shutil.copytree(t.path("p/made"), t.path("p/out"))
    for n, v in (("20261203-142233-01.map", versions[1]["fw.map"]), ("20261201-090000-01.map", versions[0]["fw.map"])):
        at = os.path.join(t.state(t.path("p"), "sizes", "fw"), n)
        os.makedirs(os.path.dirname(at), exist_ok=True)
        with open(at, "wb") as f:
            f.write(v)
    with open(t.path("p/out/fw.map"), "wb") as f:
        f.write(versions[1]["fw.map"])
    b = blit(t)
    try:
        start(t, b)
        b(SIZES)
        rows = b.one("finddump")
        t.check("the one that differs, and not this build's", ("2026-12-01 09:00:00  \u00b7 its map alone" in rows, "2026-12-03" in rows), (True, False))
        b("text:its map alone;frame;key:Return;settle;frame")
        t.check("compared with it, by region", (front(b), page(b)[1]), ("Size", "from fw.map (GNU ld map), compared with fw.elf of 2026-12-01 09:00:00"))
        b(COMPARE)
        t.check("not for Compare, which needs the program", "its map alone" in b.one("finddump"), False)
    finally:
        b.close()
