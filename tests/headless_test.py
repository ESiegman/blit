#!/usr/bin/env python3
"""blit with no window, from the command line: tests/headless_test.py BLIT

  blit --lua FILE ARG...      its output, its arguments, its exit codes
  blit --headless             init.lua run, and whether it failed
  blit --lua-test PATH...     a passing and a failing test file's exit codes
  blit --diff a.elf b.elf     two small ELFs made here: the same, other, broken
  blit --offscreen --shot     on a Mac: a picture drawn leaves no shader files behind,
                              and needs no WindowServer

Each run has a scratch HOME and config of its own, so the user's init.lua
and plugins play no part (but for the case that gives one with --config).
"""

import os
import shutil
import struct
import subprocess
import sys
import tempfile

import testhome

testhome.ensure(sys.argv)
BLIT = os.path.abspath(sys.argv[1])
HERE = os.path.dirname(os.path.abspath(__file__))
failed = 0


def check(what, ok, detail=""):
    global failed
    if not ok:
        failed += 1
        print("FAIL: %s\n%s" % (what, detail))


scratch = tempfile.mkdtemp(prefix="blit_headless_")
env = dict(os.environ, HOME=scratch, XDG_CONFIG_HOME=os.path.join(scratch, "config"), XDG_DATA_HOME=os.path.join(scratch, "data"),
           BLIT_PLUGIN_DIR=os.path.join(scratch, "plugins"))
env.pop("BLIT_INIT", None)


def run(*args, cwd=scratch):
    p = subprocess.run([BLIT, *args], cwd=cwd, env=env, capture_output=True, text=True, timeout=120, stdin=subprocess.DEVNULL)
    return p.returncode, p.stdout, p.stderr


def write(name, text, mode="w"):
    path = os.path.join(scratch, name)
    with open(path, mode) as f:
        f.write(text)
    return path


def say(rc, out, err):
    return "rc %d\nstdout: %s\nstderr: %s" % (rc, out, err)


try:
    # --lua: print() to stdout, the arguments in arg and ..., exit 0.
    write("args.lua", 'print("n", #arg, arg[0], ...)\nprint(type(blit), type(blit.notify))\n')
    rc, out, err = run("--lua", "args.lua", "one", "two words")
    check("--lua: exit 0", rc == 0, say(rc, out, err))
    check("--lua: arguments", out.splitlines()[:2] == ["n\t2\targs.lua\tone\ttwo words", "table\tfunction"], say(rc, out, err))
    rc2, out2, _ = run("--headless", "--lua", "args.lua")
    check("--headless --lua: the same", rc2 == 0 and out2.startswith("n\t0\targs.lua"), say(rc2, out2, ""))

    # Tasks (blit.async) are waited for; one that fails is exit 1.
    write("task.lua", 'blit.async(function()\n  blit.async.sleep(20)\n  local r = blit.async.system({"echo", "hi"})\n  print(r.code, blit.trim(r.stdout))\n  if arg[1] then error("late") end\nend)\nprint("first")\n')
    rc, out, err = run("--lua", "task.lua")
    check("--lua: a task waited for", rc == 0 and out == "first\n0\thi\n", say(rc, out, err))
    rc, out, err = run("--lua", "task.lua", "fail")
    check("--lua: a task that fails: exit 1", rc == 1 and "task.lua:5: late" in err, say(rc, out, err))

    # An error: its message and traceback on stderr, exit 1; and one that does not load.
    write("boom.lua", 'print("before")\nerror("kaboom")\nprint("after")\n')
    rc, out, err = run("--lua", "boom.lua")
    check("error: exit 1", rc == 1, say(rc, out, err))
    check("error: stdout up to it", out == "before\n", say(rc, out, err))
    check("error: stderr says where", "boom.lua:2: kaboom" in err and "traceback" in err, say(rc, out, err))
    write("bad.lua", "local x = = 1\n")
    rc, out, err = run("--lua", "bad.lua")
    check("syntax error: exit 1", rc == 1 and "bad.lua:1:" in err, say(rc, out, err))
    rc, out, err = run("--lua", "missing.lua")
    check("missing script: exit 2", rc == 2 and "missing.lua" in err, say(rc, out, err))

    # os.exit chooses the code; blit.notify goes to stderr.
    write("exit.lua", 'blit.notify("a message")\nprint("bye")\nos.exit(tonumber(arg[1]) or arg[1] == "true")\n')
    rc, out, err = run("--lua", "exit.lua", "7")
    check("os.exit(7)", rc == 7 and out == "bye\n" and "a message" in err, say(rc, out, err))
    rc, out, err = run("--lua", "exit.lua", "true")
    check("os.exit(true)", rc == 0, say(rc, out, err))

    # init.lua runs first (--config), and its blit table is the script's.
    init = write("init.lua", "blit.opt['editor.tab_width'] = 3\nfrom_init = 'yes'\n")
    write("seeinit.lua", "print(from_init, blit.opt['editor.tab_width'])\n")
    rc, out, err = run("--config", init, "--lua", "seeinit.lua")
    check("init.lua first", rc == 0 and out == "yes\t3\n", say(rc, out, err))
    rc, out, err = run("--config", init, "--clean", "--lua", "seeinit.lua")
    check("--clean: no init.lua", rc == 0 and out.startswith("nil\t"), say(rc, out, err))

    # --headless alone: 0 when init.lua runs clean, 1 when it fails.
    rc, out, err = run("--config", init, "--headless")
    check("--headless: init.lua clean", rc == 0, say(rc, out, err))
    broken = write("broken.lua", "error('init broke')\n")
    rc, out, err = run("--config", broken, "--headless")
    check("--headless: init.lua failed", rc == 1 and "init broke" in err, say(rc, out, err))

    # --lua-test: tests/lua passes, tests/headless/failing_test.lua does not.
    rc, out, err = run("--lua-test", os.path.join(HERE, "lua"))
    check("--lua-test: passing", rc == 0 and " 0 failed" in out, say(rc, out, err))
    rc, out, err = run("--lua-test", os.path.join(HERE, "headless", "failing_test.lua"))
    check("--lua-test: failing", rc == 1 and "1 passed, 2 failed" in out and "FAIL  fails" in out and "expected {1, 3}, got {1, 2}" in out,
          say(rc, out, err))
    os.makedirs(os.path.join(scratch, "empty"), exist_ok=True)
    rc, out, err = run("--lua-test", "empty")
    check("--lua-test: none found", rc == 1 and "no *_test.lua" in err, say(rc, out, err))
    rc, out, err = run("--lua", "empty")
    check("--lua: a folder is not a script: exit 2, and why", rc == 2 and "blit: cannot read empty: " in err, say(rc, out, err))
    # A folder that holds a link to itself: each test run once.
    os.makedirs(os.path.join(scratch, "loop"), exist_ok=True)
    write("loop/one_test.lua", 'test("one", function() end)\n')
    os.symlink(".", os.path.join(scratch, "loop", "again"))
    rc, out, err = run("--lua-test", "loop")
    check("--lua-test: a link back to its folder", rc == 0 and "1 passed" in out, say(rc, out, err))
    rc, out, err = run("--lua-test", "nowhere")
    check("--lua-test: no such folder", rc == 2, say(rc, out, err))

    # --diff of two ELFs: printed, 0 when the same, 1 when not, 2 when one is broken.
    def elf(text_size, symbols):
        # An ELF64 x86-64 executable: .text, .symtab, .strtab, .shstrtab.
        strtab = b"\0"
        symtab = b"\0" * 24
        for name, size in symbols:
            symtab += struct.pack("<IBBHQQ", len(strtab), 0x12, 0, 1, 0x1000, size)
            strtab += name.encode() + b"\0"
        shstr = b"\0.text\0.symtab\0.strtab\0.shstrtab\0"
        body = [b"\x90" * text_size, symtab, strtab, shstr]
        offs, at = [], 64
        for b in body:
            offs.append(at)
            at += len(b)
        pad = (8 - at % 8) % 8
        shoff = at + pad
        sh = b"\0" * 64
        for (name, typ, flags, link, info, align, ent), off, b in zip(
                [(1, 1, 6, 0, 0, 16, 0), (7, 2, 0, 3, 1, 8, 24), (15, 3, 0, 0, 0, 1, 0), (23, 3, 0, 0, 0, 1, 0)], offs, body):
            sh += struct.pack("<IIQQQQIIQQ", name, typ, flags, 0, off, len(b), link, info, align, ent)
        head = b"\x7fELF" + bytes([2, 1, 1]) + b"\0" * 9
        head += struct.pack("<HHIQQQIHHHHHH", 2, 62, 1, 0x1000, 0, shoff, 0, 64, 0, 0, 64, 5, 4)
        return head + b"".join(body) + b"\0" * pad + sh

    a = write("a.elf", elf(64, [("main", 40), ("old", 8)]), "wb")
    b = write("b.elf", elf(80, [("main", 56), ("new", 4)]), "wb")
    rc, out, err = run("--diff", "a.elf", "a.elf")
    check("--diff ELF: same", rc == 0 and "identical" in out, say(rc, out, err))
    rc, out, err = run("--diff", a, b)
    check("--diff ELF: differ", rc == 1, say(rc, out, err))
    for part in ["~ .text", "64 -> 80  (+16)", "~ main", "40 -> 56  (+16)", "- old", "+ new", "totals:"]:
        check("--diff ELF: says " + part, part in out, out)
    write("cut.elf", elf(64, [])[:40], "wb")
    rc, out, err = run("--diff", "a.elf", "cut.elf")
    check("--diff ELF: broken one, 2", rc == 2 and "cut.elf" in err, say(rc, out, err))

    # On a Mac, drawing leaves no folder in com.apple.gpuarchiver, which
    # nothing ever empties (each MTLBinaryArchive that is added to leaves one).
    # The suffix gives this run a cache folder of macOS's of its own.
    if sys.platform == "darwin":
        # A run with no window never asks for the WindowServer, which draws
        # the user's screen (it is killed here if it does): it draws, has its
        # menus and a clipboard.
        kept_out = '(version 1)(allow default)(deny mach-lookup (global-name-regex #"^com\\.apple\\.(windowserver|CARenderServer)") (with send-signal SIGKILL))'
        write("seen.txt", "some text\n")
        p = subprocess.run(["sandbox-exec", "-p", kept_out, BLIT, "--clean", "--offscreen", "800x600", "--shot", "seen.bmp", "--script",
                            "menudump:File;key:cmd+a;key:cmd+c;key:End;key:cmd+v", "seen.txt"], cwd=scratch, env=env, capture_output=True, text=True, timeout=120, stdin=subprocess.DEVNULL)
        shot = os.path.join(scratch, "seen.bmp")
        check("--offscreen --shot: without the WindowServer", p.returncode == 0 and os.path.exists(shot) and os.path.getsize(shot) > 800 * 600 * 3 and "Open a folder" in p.stdout + p.stderr,
              say(p.returncode, p.stdout, p.stderr))
    if sys.platform == "darwin":
        suffix = "blit-headless-%d" % os.getpid()
        cache = os.path.join(subprocess.run(["getconf", "DARWIN_USER_CACHE_DIR"], capture_output=True, text=True, check=True).stdout.strip(), suffix)
        env["DIRHELPER_USER_DIR_SUFFIX"] = suffix
        try:
            rc, out, err = run("--offscreen", "800x500", "--shot", "shot.bmp", write("drawn.txt", "drawn\n"))
            check("a picture drawn with Metal", rc == 0 and os.path.getsize(os.path.join(scratch, "shot.bmp")) > 0, say(rc, out, err))
            made = os.listdir(cache) if os.path.isdir(cache) else []
            check("the run used the cache folder given to it", "com.apple.metal" in made, repr(made))
            left = os.path.join(cache, "com.apple.gpuarchiver")  # (made by macOS, empty)
            left = os.listdir(left) if os.path.isdir(left) else []
            check("drawing leaves nothing in com.apple.gpuarchiver", not left, repr(left))
        finally:
            del env["DIRHELPER_USER_DIR_SUFFIX"]
            shutil.rmtree(cache, ignore_errors=True)

finally:
    shutil.rmtree(scratch, ignore_errors=True)

if failed:
    print("%d failed" % failed)
    sys.exit(1)
print("headless: all passed")
