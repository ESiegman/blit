"""Debug bundles (src/app/appbundle.cpp): a stop saved on one machine as one
file and opened on another, which has neither the project, the debugger nor
the board. The debugger is a stand-in (tests/fakestop.py), the project, its
people and its secrets are made up, and the other machine is a blit with
folders and names of its own.
"""

import os
import re
import shutil
import subprocess
import sys
import tarfile

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
MAIN = """#include "secrets.h"

int read_sensor(int bus) {
    // join correct-horse-42, as casey does
    const char *wifi_pass = WIFI_PASS;
    return bus + wifi_pass[0];
}

int main(void) {
    for (;;)
        read_sensor(3);
}
"""
# What must be in no file of a bundle.
PRIVATE = ["correct-horse", "zebra-token-77", "casey", "bench-seven", "Falcon", "0x2b, 0x7e"]


def project(t, more=""):
    src = t.write("pump/src/main.c", MAIN)
    t.write("pump/src/secrets.h", '#define WIFI_PASS "correct-horse-42"\n')
    # (A program as its bytes are: the password in it, and where it was built.)
    t.write("pump/build/pump.bin", b"\0\1\2\3" + b"correct-horse-42\0" + t.path("pump").encode() + b"/src/main.c\0/home/casey/sdk\0" + b"\0" * 64)
    adapter = "%s %s %s%s" % (sys.executable, os.path.join(t.here, "fakestop.py"), src, more)
    t.write("pump/.blit/run.json", '{"configurations": [{"name": "pump", "program": "build/pump.bin", "env": {"API_TOKEN": "zebra-token-77"}, "debug": {"adapter": "%s"}}]}\n' % adapter)
    t.init(INIT + 'blit.opt.debug.bundle_leave_out = { "Falcon" }\n')
    return src


def save(t, dest, steps="", before="key:F5;debugwait:stopped;debugwait:answers;", env=None):
    e = {"USER": "casey", "LOGNAME": "casey", "MY_SECRET_TOKEN": "zebra-token-77"}
    e.update(env or {})
    # (Copied and pasted: a script's own items are split at the ; between steps.)
    typed = "open:%s;key:cmd+a;key:cmd+c;open:%s;" % (t.write("steps.txt", steps), t.path("pump/src/main.c")) if steps else ""
    return t.once("workdir:%s;" % t.path("pump") + typed + before + "command:Save the debug state as a bundle to share…;%skey:Return;key:cmd+a;text:%s;key:Return;messagewait:Saved the debug state;settle;embdump:bundle" % ("key:cmd+v;" if steps else "", dest),
                  t.path("pump/src/main.c"), size="1600x900", env=e, cwd=t.path("pump"))


def test_a_name_that_is_taken(t):
    """The bundle's name is taken: asked about, and the file there brought back by one undo."""
    project(t)
    dest = t.write("out/pump.blitdebug", "mine\n")
    out = t.once("workdir:%s;key:F5;debugwait:stopped;debugwait:answers;command:Save the debug state as a bundle to share…;key:Return;key:cmd+a;text:%s;key:Return;messagewait:Saved the debug state;settle;asked;command:Undo the last change to files;settle;frame" % (t.path("pump"), dest),
                 t.path("pump/src/main.c"), size="1600x900", cwd=t.path("pump"))
    t.check("asked", any("pump.blitdebug is there already, and blit has no record of writing it. Write over it?" in l for l in out) or out, True)
    t.check("back with one undo", open(dest).read(), "mine\n")


def test_memory_saved_over_a_file(t):
    """"Save the memory shown…", its name taken: the same question, and the same way back."""
    project(t, " memory")
    dest = t.write("out/mem.bin", "mine")
    b = t.blit(t.path("pump/src/main.c"), size="1600x900", cwd=t.path("pump"))
    try:
        b("workdir:%s;key:F5;debugwait:stopped;debugwait:answers;command:Show memory at\u2026;text:0x20000010, 32;key:Return;debugwait:answers;frame" % t.path("pump"))
        save = "command:Save the memory shown\u2026;key:ctrl+U;text:%s;key:Return;frame" % dest
        b("answer:no;" + save)
        t.check("asked, and left", (b.last("asked"), open(dest).read()), ("mem.bin is there already, and blit has no record of writing it. Write over it?", "mine"))
        b("answer:yes;" + save)
        t.check("written over", open(dest, "rb").read(), bytes(range(16, 48)))
        b("command:Undo the last change to files;settle;frame")
        t.check("back with one undo", open(dest).read(), "mine")
    finally:
        b.close()


def there(t, script, *files):
    """A blit on the other machine: folders of its own, and none of this one's."""
    home = t.path("other")
    os.makedirs(home, exist_ok=True)
    env = {"HOME": home, "USER": "robin", "LOGNAME": "robin", "BLIT_CACHE_DIR": home + "/cache", "BLIT_STATE_DIR": home + "/state", "XDG_STATE_HOME": home + "/xstate", "XDG_CACHE_HOME": home + "/xcache"}
    return t.once(script, *files, size="1600x900", env=env, cwd=home)


def files_of(path):
    with tarfile.open(path) as tar:
        return {m.name: tar.extractfile(m).read() for m in tar.getmembers() if m.isfile()}


def page(out):
    return [l for l in out if l.startswith("emb: ")][-1]


def test_a_stop_saved_here_opens_there(t):
    project(t)
    dest = t.path("share/pump.blitbundle")
    got = save(t, dest, "flash the Falcon board; press the button; wait for casey", before="break:6;key:F5;debugwait:stopped;debugwait:answers;")
    t.check("said", any("Saved the debug state in" in l and "Look it over" in l for l in got), True)
    if not os.path.exists(dest):
        t.check("the file", got, "written")
        return
    f = files_of(dest)
    t.check("its files", [n for n in ("bundle.json", "README.txt", "stop.json", "stop.txt", "registers.txt", "program/pump.bin", "sources/src/main.c", "breakpoints-and-watches.txt", "logs/messages.txt", "project/blit/run.json") if n not in f], [])
    t.check("nothing private in any of them", [(n, p) for n, b in f.items() for p in PRIVATE + [t.dir] if p.encode() in b], [])
    t.check("a source as it was, but for that", f["sources/src/main.c"].decode(), MAIN.replace("correct-horse-42", "[left out]").replace("casey", "user"))
    t.check("the program's length", len(f["program/pump.bin"]), os.path.getsize(t.path("pump/build/pump.bin")))
    readme = f["README.txt"].decode()
    t.check("the steps", readme.split("Steps:\n")[1].split("\n\n")[0], "  1. flash the [left out] board\n  2. press the button\n  3. wait for user")
    t.check("the registers", f["registers.txt"].decode(), "Registers\n    r0 = [left out]\n    r1 = 0x00000003\n    sp = 0x20001f00\n    pc = 0x08000104\n")
    t.check("shown once it is saved", "Stopped: Bus fault" in page(got) and "read_sensor" in page(got), True)

    # The other machine: the project is gone, and so is its debugger.
    shutil.rmtree(t.path("pump"))
    got = there(t, "debugwait:stopped;debugwait:answers;frame;embdump:bundle;debugdump;debugrows:Call stack:4;debugrows:Variables:9", dest)
    j = " ;; ".join(got)
    t.check("its page", [w for w in ("pump.bin", "Steps", "2  press the button", "Call stack", "src/main.c:6", "Versions", "Taken out before it was saved") if w not in page(got)], [])
    t.check("stopped where it was", "stack: read_sensor@6 main@11" in j, True)
    t.check("its variables", re.search(r"count = 3", j) is not None and "[left out]" in j, True)
    t.check("nothing of the first machine", t.path("pump") in j, False)
    # Look around in it: a member opened, another thread, a register watched; what would run it is refused.
    got = there(t, "debugwait:stopped;debugwait:answers;debugpanel;debugpick:add;text:cfg.retries;key:Return;debugpick:add;text:$pc;key:Return;debugwait:answers;debugrows:Watch:4;command:Step over;settle;debugdump", dest)
    j = " ;; ".join(got)
    t.check("watches read from it", ("cfg.retries" in j and "= 5" in j, "0x08000104" in j), (True, True))
    t.check("still stopped: nothing runs", "stopped" in [l for l in got if "stack:" in l][-1], True)


def test_a_clean_demo_from_a_fresh_profile(t):
    # The demo of docs/media, on a machine where blit never ran: nothing of the
    # machine in what is saved, no link out of it, and nothing to look at.
    demo = t.path("demo")
    shutil.copytree(os.path.join(os.path.dirname(t.here), "docs/media/demo"), demo)
    src = t.path("demo/src/main.cpp")
    with open(src, "a") as o:
        o.write("// (the end)\n")
    t.write("demo/.blit/run.json", '{"configurations": [{"name": "demo", "program": "src/main.cpp", "debug": {"adapter": "%s %s %s"}}]}\n' % (sys.executable, os.path.join(t.here, "fakestop.py"), src))
    dest = t.path("out/demo.blitbundle")
    got = there(t, "workdir:%s;key:F5;debugwait:stopped;debugwait:answers;command:Save the debug state as a bundle to share…;key:Return;key:cmd+a;text:%s;key:Return;messagewait:Saved the debug state;settle;embdump:bundle" % (demo, dest), src)
    t.check("a fresh profile", os.path.exists(t.path("other/.config/blit/init.lua")), False)
    if not os.path.exists(dest):
        t.check("the file", got, "written")
        return
    f = files_of(dest)
    t.check("the demo in it", ("sources/src/main.cpp" in f, "stop.json" in f), (True, True))
    t.check("nothing of the machine", [(n, i) for n, b in f.items() for i, p in enumerate([t.dir, "robin"]) if p.encode() in n.encode() + b"\n" + b], [])
    t.check("no link out of it", [n for n, b in f.items() if re.search(rb"https?://", b)], [])
    t.check("nothing to look at", "Look at these" in page(got), False)


def test_what_cleaning_leaves_is_pointed_at(t):
    # The user's name in capitals in a source: the file and the line said, the name not.
    src = project(t)
    with open(src, "a") as o:
        o.write("#define CASEY_BOARD 1\n")
    got = save(t, t.path("odd.blitbundle"))
    t.check("its place and kind", re.search(r"Look at these before you share it\W+sources/src/main\.c:%d +a user's name" % (MAIN.count("\n") + 1), page(got)) is not None, True)
    t.check("not itself", "CASEY" in page(got), False)
    t.check("and said", any("the page lists what still seems private" in l for l in got), True)


def test_the_page_opens_files(t):
    project(t)
    dest = t.path("pump.blitbundle")
    save(t, dest)
    # (On the stack's first line: its source at the line, not to be written; a file of the list.)
    got = there(t, "debugwait:stopped;debugwait:answers;title;settle", dest)
    st = [l for l in got if "main.c" in l]
    t.check("the frame's source", bool(st), True)
    old = [d for d in os.listdir(t.path("other/cache/bundles"))]
    t.check("taken out once", len(old), 1)
    src = t.path("other/cache/bundles", old[0], "sources/src/main.c")
    t.check("to read only", os.stat(src).st_mode & 0o222, 0)


def test_nothing_stopped_and_what_is_no_bundle(t):
    project(t)
    dest = t.path("idle.tar.gz")
    got = save(t, dest, before="")
    f = files_of(dest)
    t.check("no stop in it, and it says so", ("stop.json" in f, "A stop: the program was not paused" in f["README.txt"].decode()), (False, True))
    t.check("nothing private", [(n, p) for n, b in f.items() for p in PRIVATE if p.encode() in b], [])
    # Its commit, from a folder not trusted: git asked without the programs its .git/config names.
    t.tool("git")
    marker = t.path("fsmonitor-ran")
    for args in (["init", "-q"], ["add", "src/main.c"], ["-c", "user.name=casey", "-c", "user.email=c@x.invalid", "commit", "-qm", "one"], ["config", "core.fsmonitor", "touch '%s'; true" % marker]):
        subprocess.run(["git"] + args, cwd=t.path("pump"), check=True)
    save(t, t.path("commit.tar.gz"), before="", env={"BLIT_TRUST_PROJECTS": None})
    readme = files_of(t.path("commit.tar.gz"))["README.txt"].decode()
    t.check("the commit it is from, and nothing of its git's run", (re.search(r"commit:? +[0-9a-f]{12}", readme) is not None, os.path.exists(marker)), (True, False))
    # (By the command: a bundle under any name.)
    got = there(t, "command:Open a debug bundle…;key:cmd+a;text:%s;key:Return;settle;embdump:bundle;debugdump" % dest)
    t.check("opened by the command", ("Not in it" in page(got), any(l.startswith("idle") for l in got)), (True, True))
    bad = t.write("bad.blitbundle", "not a bundle")
    got = there(t, "settle;toastdump", bad)
    t.check("one that is none", any("Cannot open bad.blitbundle" in l for l in got), True)
    evil = t.path("evil.blitbundle")
    with tarfile.open(evil, "w:gz") as tar:
        for name, text in (("bundle.json", '{"blit_bundle": 1, "name": "x", "files": [{"path": "../../../out.txt", "what": "out"}]}'), ("../../../out.txt", "out")):
            p = t.write("one", text)
            tar.add(p, arcname=name)
    got = there(t, "settle;embdump:bundle", evil)
    t.check("one that reaches outside its folder", ("out.txt" in page(got), os.path.exists(t.path("other/out.txt")), os.path.exists(t.path("out.txt"))), (False, False, False))


def test_a_session_that_ends_meanwhile(t):
    # The debugger goes as its variables are read: what was read is saved, and says it is not all.
    project(t, " die")
    dest = t.path("cut.blitbundle")
    got = save(t, dest, before="key:F5;debugwait:stopped;")
    t.check("saved all the same", os.path.exists(dest), True)
    if os.path.exists(dest):
        t.check("and it says so", "Not all of it" in files_of(dest)["stop.txt"].decode(), True)
    else:
        t.check("said", got, "")
