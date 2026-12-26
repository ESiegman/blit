"""Living on a desktop (src/app/appdesktop.cpp, buffer.cpp's save, fsio.cpp's
project_state, watch.cpp's polling, render.cpp's software fallback): a
save keeps what made the file its own (its mode, owner and group,
extended attributes, its other names, a link to it); Save with sudo writes
it as root through pkexec (a stand-in here, BLIT_SUDO) and says when it
could not; what blit makes for a project is kept in its state folder, not
in the project, unless project.state_in_repo; an input method's text being
composed is drawn at the cursor and the system told where that is; a chord
typed on a Russian layout is the key in its place on a US one; folders
polled where inotify is not to be had (panel.watch_poll, inotify's limit
reached: BLIT_INOTIFY_MAX stands in for the system's); the high-contrast
themes, look.colour_blind and look.reduce_motion; blit --doctor and
--software.

What needs a real desktop is not here: a real input method's preedit and
candidate window (fcitx5, IBus), pkexec's own prompt, the desktop portal's
file dialogs (zenity's way, which SDL takes when there is no portal, is
tried with a stand-in), GNOME's reduce-motion setting itself, a GPU whose
driver fails.
"""

import json
import os
import re
import stat
import sys

import drive

DOCEND = "key:cmd+Down" if sys.platform == "darwin" else "key:cmd+End"  # (the end of the file)

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"


def gbench():
    """Google Benchmark's JSON, one benchmark."""
    bms = [{"name": "BM_a", "run_name": "BM_a", "run_type": "iteration", "repetitions": 3, "iterations": 1000, "real_time": t_, "cpu_time": t_, "time_unit": "ns"} for t_ in (10, 11, 12)]
    return json.dumps({"context": {"date": "2026-12-03", "num_cpus": 8}, "benchmarks": bms})


def test_save_keeps_the_file(t):
    t.init(INIT)
    a = t.write("p/a.txt", "one\n", mode=0o640)
    os.link(a, t.path("p/hard.txt"))
    os.symlink("a.txt", t.path("p/link.txt"))
    t.once("frame;" + DOCEND + ";text:two;key:cmd+s;frame", t.path("p/link.txt"))
    t.check("saved through the link to the file it names", (os.path.islink(t.path("p/link.txt")), open(a).read()), (True, "one\ntwo\n"))
    t.check("its other name (a hard link) has the new text too: written where it is", (open(t.path("p/hard.txt")).read(), os.stat(a).st_ino == os.stat(t.path("p/hard.txt")).st_ino), ("one\ntwo\n", True))
    t.check("its mode kept", oct(stat.S_IMODE(os.stat(a).st_mode)), oct(0o640))
    # A file with one name: written beside itself and put in its place, its
    # mode, group (owner too, as root) and extended attributes kept.
    b = t.write("p/b.txt", "one\n", mode=0o604)
    has_xattr = hasattr(os, "setxattr")
    if has_xattr:
        try:
            os.setxattr(b, "user.blit.test", b"kept")
        except OSError:
            has_xattr = False  # (a file system without them: tmpfs without user_xattr)
    groups = os.getgroups()
    group = groups[-1] if groups else os.getgid()
    owner = 1234 if os.geteuid() == 0 else os.getuid()
    if os.geteuid() == 0:
        os.chown(b, owner, 4321)
        group = 4321
    else:
        os.chown(b, -1, group)
    ino = os.stat(b).st_ino
    t.once("frame;" + DOCEND + ";text:two;key:cmd+s;frame", b)
    st = os.stat(b)
    t.check("saved by putting a new file in its place", (open(b).read(), st.st_ino != ino), ("one\ntwo\n", True))
    t.check("its mode, owner and group kept", (oct(stat.S_IMODE(st.st_mode)), st.st_uid, st.st_gid), (oct(0o604), owner, group))
    if has_xattr:
        t.check("its extended attributes kept", os.getxattr(b, "user.blit.test"), b"kept")
    else:
        print("desktop: extended attributes not checked (none on this file system, or not Linux)")


def fake_sudo(t, code=0):
    """A stand-in for pkexec: what it was asked to run, logged, and run (as this user)."""
    log = t.path("sudo.log")
    t.write("bin/fake-pkexec", '#!/bin/sh\necho "$@" >> %s\n%s' % (log, 'exec "$@"\n' if code == 0 else "exit %d\n" % code), mode=0o755)
    return t.path("bin/fake-pkexec"), log


def test_save_with_sudo(t):
    t.init(INIT)
    f = t.write("p/root.conf", "a = 1\n")
    sudo, log = fake_sudo(t)
    out = t.once("frame;" + DOCEND + ";text:b = 2;command:Save with sudo;settle;frame;lua:print('modified', blit.info().modified)", f, env={"BLIT_SUDO": sudo})
    t.check("written by the program asked for (pkexec's place), the file's text", open(f).read(), "a = 1\nb = 2")
    ran = open(log).read().split() if os.path.exists(log) else []
    t.check("as a shell's cat over the file, where it is", ran[:2] + ran[-1:], ["/bin/sh", "-c", f])
    t.check("said", [l for l in out if "as root" in l][-1:], ["blit: Saved root.conf as root (fake-pkexec)"])
    t.check("and the tab saved", [l for l in out if l.startswith("blit: modified")][-1:], ["blit: modified\tfalse"])
    # The disk full halfway: the file as it was, nothing left beside it.
    t.write("full/cat", "#!/bin/sh\nprintf 'a'\nexit 1\n", mode=0o755)
    t.write("bin/fake-pkexec", '#!/bin/sh\nPATH="%s:$PATH"\nexport PATH\nexec "$@"\n' % t.path("full"), mode=0o755)
    os.chmod(f, 0o640)
    out = t.once("frame;" + DOCEND + ";text:half;command:Save with sudo;settle;frame", f, env={"BLIT_SUDO": sudo})
    t.check("written halfway: said, the file as it was, nothing beside it",
            ([l for l in out if "as root" in l][-1:], open(f).read(), os.listdir(t.path("p"))), (["blit: Not saved as root (fake-pkexec): it ended with 1 and said nothing"], "a = 1\nb = 2", ["root.conf"]))
    # Its mode kept by the copy that takes its place; every name of a file with two still it.
    sudo, log = fake_sudo(t)
    os.link(f, t.path("p/hard.conf"))
    t.once("frame;" + DOCEND + ";text:0;command:Save with sudo;settle;frame", f, env={"BLIT_SUDO": sudo})
    t.check("a hard link: written in place", open(t.path("p/hard.conf")).read(), "a = 1\nb = 20")
    os.unlink(t.path("p/hard.conf"))
    t.once("frame;" + DOCEND + ";key:BackSpace;command:Save with sudo;settle;frame", f, env={"BLIT_SUDO": sudo})
    t.check("its mode kept", (open(f).read(), oct(stat.S_IMODE(os.stat(f).st_mode))), ("a = 1\nb = 2", oct(0o640)))
    sudo, log = fake_sudo(t, 126)
    out = t.once("frame;" + DOCEND + ";text:c = 3;command:Save with sudo;settle;frame", f, env={"BLIT_SUDO": sudo})
    t.check("its prompt dismissed: not saved, and said", ([l for l in out if "as root" in l][-1:], open(f).read()), (["blit: Not saved as root (fake-pkexec): called off"], "a = 1\nb = 2"))
    if os.geteuid() != 0:
        # (Its folder not writable either, as /etc's: a read-only file in a
        # folder this user can write in is saved by putting a new one in its
        # place, as it always was.)
        os.chmod(f, 0o444)
        os.chmod(t.path("p"), 0o555)
        try:
            out = t.once("frame;" + DOCEND + ";text:d;key:cmd+s;frame;finddump", f)
        finally:
            os.chmod(t.path("p"), 0o755)
        t.check("a file this user cannot write: saving as root offered", any("Save with sudo" in l for l in out), True)


def test_save_with_sudo_as_any_save(t):
    # Its file changed on disk since it was read: asked about first, and what
    # was on disk kept in the local history; one in another encoding written
    # in it, and refused where that cannot hold the text.
    t.init(INIT)
    f = t.write("p/root.conf", "a = 1\n")
    sudo, log = fake_sudo(t)
    env = {"BLIT_SUDO": sudo, "BLIT_HISTORY_DIR": t.path("data")}
    b = t.blit(f, env=env)
    b("frame;%s;text:b = 2;frame" % DOCEND)
    t.write("p/root.conf", "a = 1 # another program\n")
    os.utime(f, (1, 1))
    out = b("command:Save with sudo;settle;frame;finddump")
    t.check("changed on disk: asked, nothing written", ([l for l in out if l.startswith("pick")], open(f).read()),
            (["pick [] (root.conf changed on disk since it was read here) 3 : >Save over it Compare with disk Revert to disk"], "a = 1 # another program\n"))
    b("key:Return;settle;frame")
    t.check("Save over it: written as root", (open(f).read(), os.path.exists(log)), ("a = 1\nb = 2", True))
    t.check("both texts in the local history", b.last("historydump"), "ss")
    path = t.path("p/latin.txt")
    with open(path, "wb") as g:
        g.write("caf\u00e9\n".encode("latin-1"))
    t.once("frame;%s;text:th\u00e9;command:Save with sudo;settle;frame" % DOCEND, path, env=env)
    with open(path, "rb") as g:
        t.check("a Latin-1 file: written as Latin-1", g.read(), "caf\u00e9\nth\u00e9".encode("latin-1"))
    out = t.once("frame;%s;text:\u20ac;command:Save with sudo;settle;frame" % DOCEND, path, env=env)
    with open(path, "rb") as g:
        t.check("a character it cannot hold: said, not written", (any("cannot be written in Latin-1" in l for l in out), g.read()), (True, "caf\u00e9\nth\u00e9".encode("latin-1")))


def test_a_file_named_on_the_command_line(t):
    # Opens as it would from the Files tab: a binary is not typed in, and
    # keeps its bytes; an array is a table; a Git LFS pointer is said.
    t.init(INIT)
    raw = b"\x01\x02\x00\x00words"
    path = t.path("p/blob.dat")
    os.makedirs(t.path("p"), exist_ok=True)
    with open(path, "wb") as g:
        g.write(raw)
    out = t.once("frame;text:x;save;frame;toastdump", path)
    with open(path, "rb") as g:
        t.check("a binary: refused, its bytes as they were", (any("looks binary" in l for l in out), g.read()), (True, raw))
    t.check("with the system's app offered", any("[Open with the system's app]" in l for l in out), True)
    t.write("p/gen.c", "// Code generated by a tool. DO NOT EDIT.\nint x;\n")
    out = t.once("frame;text:x;frame;lua:print(blit.info().modified)", t.path("p/gen.c"))
    t.check("a generated file: not typed in until allowed", out[-1:], ["blit: false"])
    t.write("p/big.png", "version https://git-lfs.github.com/spec/v1\noid sha256:%s\nsize 12345\n" % ("ab" * 32))
    out = t.once("frame;settle;frame", t.path("p/big.png"))
    t.check("a Git LFS pointer: said", any("Git LFS pointer" in l for l in out), True)


def test_state_kept_outside_the_project(t):
    t.init(INIT)
    t.write("p/new.json", gbench())
    p = t.path("p")
    t.once("workdir:%s;open:%s/new.json;frame;command:Keep the benchmark results…;frame;messagewait:Kept as" % (p, p), p + "/new.json", size="1400x700")
    kept = sorted(os.listdir(t.state(p, "bench"))) if os.path.isdir(t.state(p, "bench")) else []
    t.check("kept in blit's state folder, projects/<name>-<hash>/bench", [re.sub(r"^[0-9-]{17}", "WHEN", k) for k in kept], ["WHEN.json", "WHEN.meta"])
    t.check("nothing written into the project", os.path.exists(t.path("p/.blit")), False)
    t.init(INIT + "blit.opt.project.state_in_repo = true\n")
    t.once("workdir:%s;open:%s/new.json;frame;command:Keep the benchmark results…;frame;messagewait:Kept as" % (p, p), p + "/new.json", size="1400x700")
    t.check("project.state_in_repo: in the project's .blit/bench, as before", len(os.listdir(t.path("p/.blit/bench"))) if os.path.isdir(t.path("p/.blit/bench")) else 0, 2)
    # (Emptied first: kept results are named by the second, and these runs are quicker than that.)
    for k in os.listdir(t.path("p/.blit/bench")):
        os.remove(os.path.join(t.path("p/.blit/bench"), k))
    t.init(INIT)
    t.once("workdir:%s;open:%s/new.json;frame;command:Keep the benchmark results…;frame;messagewait:Kept as" % (p, p), p + "/new.json", size="1400x700")
    t.check("a project whose .blit/bench is there already: kept there (it was put there before)", len(os.listdir(t.path("p/.blit/bench"))), 2)


def test_input_method(t):
    t.init(INIT)
    f = t.write("a.txt", "hello\n")
    out = t.once("frame;key:End;preedit:\u306b\u307b\u3093|0|2;frame;imedump", f, size="800x400")
    got = [l for l in out if l.startswith("ime ")]
    m = re.match(r'ime "(.*)" start (-?\d+) length (-?\d+) area (-?\d+),(-?\d+) (\d+)x(\d+)$', got[-1] if got else "")
    t.check("what is composed, its chosen part", m.groups()[:3] if m else None, ("\u306b\u307b\u3093", "0", "2"))
    t.check("the system told where the cursor is, as wide as what is composed (six cells)", m is not None and int(m.group(4)) > 0 and int(m.group(5)) >= 0 and int(m.group(6)) > 0, True)
    out = t.once("frame;key:End;preedit:\u306b\u307b\u3093;text:\u65e5\u672c;frame;imedump;docdump:0", f, size="800x400")
    t.check("committed: typed, and nothing composed any more", ([l.split(" start")[0] for l in out if l.startswith("ime ")][-1:], any("hello\u65e5\u672c" in l for l in out)), (['ime ""'], True))
    out = t.once("frame;key:End;frame;imedump;key:Left;frame;imedump", f, size="800x400")
    areas = [re.search(r"area (-?\d+),", l).group(1) for l in out if l.startswith("ime ")]
    t.check("the place told again as the cursor moves", len(areas) == 2 and areas[0] != areas[1], True)


def test_non_latin_layout(t):
    t.init(INIT)
    f = t.write("a.txt", "one\n")
    # (Ctrl+С: the Cyrillic letter on the key where a US keyboard has C; Ctrl+A where it has A.)
    out = t.once("frame;key:cmd+U+0444@a;key:cmd+U+0441@c;" + DOCEND + ";key:cmd+U+043C@v;frame;docdump:5", f)
    t.check("Ctrl+Ф Ctrl+С ... Ctrl+М: select all, copy, paste, as the keys in their places", "one\n" in "\n".join(out) and "\n".join(out).count("one") >= 2, True)


def test_polling(t):
    t.init(INIT + 'blit.opt.panel.watch_poll = "always"\n')
    w = t.path("work")
    for n in ("x.txt", "sub/q.txt"):
        t.write("work/" + n, n + "\n")
    env = {"BLIT_WATCH_POLL_MS": "300"}
    out = t.once("key:cmd+B;panel;lua:os.execute('echo n > %s/new.txt');watchwait;treedump" % w, t.path("work/x.txt"), size="1600x900", env=env)
    tree = [l for l in out if l.startswith("tree:")]
    t.check("panel.watch_poll = \"always\": a file made, seen by looking", re.sub(r"@[0-9]*", "", tree[-1] if tree else ""), "tree: sub/ new.txt x.txt")
    if sys.platform == "darwin":
        return  # (a Mac's folders are watched with FSEvents: no inotify, no limit on its watches)
    # The limit on inotify's watches reached (here at none, as if the system's): the rest polled, and said how to raise it.
    t.init(INIT)
    out = t.once("key:cmd+B;panel;frame;lua:os.execute('echo r > %s/r.txt');watchwait;treedump" % w, t.path("work/x.txt"), size="1600x900",
                 env=dict(env, BLIT_INOTIFY_MAX="0"))
    said = [l for l in out if "max_user_watches" in l]
    t.check("inotify's limit reached: said, with the sysctl", bool(said) and "sudo sysctl fs.inotify.max_user_watches=" in said[0], True)
    tree = [l for l in out if l.startswith("tree:")]
    t.check("and the folder past it polled: its new file seen", " r.txt" in (tree[-1] if tree else ""), True)


def test_looks(t):
    t.init(INIT + 'blit.opt.theme.dark = "high-contrast-dark"\nblit.opt.theme.light = "high-contrast-light"\n')
    f = t.write("a.txt", "x\n")
    out = t.once("frame;lua:print(blit.opt.theme.dark, blit.opt.theme.light)", f)
    t.check("the high-contrast themes, dark and light, known (no warning)", ([l for l in out if "high-contrast-dark" in l and "high-contrast-light" in l][-1:], any("unknown theme" in l for l in out)),
            (["blit: high-contrast-dark\thigh-contrast-light"], False))
    t.init(INIT + "blit.opt.look.colour_blind = true\nblit.opt.look.reduce_motion = \"on\"\n")
    out = t.once("frame;lua:print(blit.opt.look.colour_blind, blit.opt.look.reduce_motion)", f)
    t.check("look.colour_blind and look.reduce_motion taken", [l for l in out if l.startswith("blit: true")][-1:], ["blit: true\ton"])
    t.init(INIT + "blit.opt.look.reduce_motion = \"sometimes\"\n")
    out = t.once("frame", f)
    t.check("a reduce_motion it does not know: said", any('look.reduce_motion should be "system", "on" or "off"' in l for l in out), True)


def test_doctor_and_software(t):
    import subprocess
    t.init(INIT)
    env = dict(t.env, BLIT_REDUCE_MOTION="1")
    r = subprocess.run([t.binary, "--doctor"], env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=120, cwd=t.dir)
    heads = [l.split()[0] for l in r.stdout.splitlines() if l and not l.startswith(" ")]
    want = ["display", "gpu", "drawing", "fontconfig", "folders", "login", "motion", "screen"] + ([] if sys.platform == "darwin" else ["input", "inotify", "as", "dialogs"])
    t.check("--doctor: --info's, then the display, input method, drawing, fonts, limits, folders, login env, motion", [w for w in want if w not in heads], [])
    t.check("the desktop asking for less motion (BLIT_REDUCE_MOTION here): animations off", any(l.startswith("motion ") and "animations off" in l for l in r.stdout.splitlines()), True)
    t.check("where state is kept", any(l.strip().startswith("state  " + t.path("state")) for l in r.stdout.splitlines()), True)
    # The toolchains: a gcc and g++ that disagree first on PATH, another gcc
    # behind them, and an empty entry (the current folder).
    for d, name, said in (("tc1", "gcc", "gcc (GCC) 14.2.1"), ("tc1", "g++", "g++ (GCC) 13.1.0"), ("tc2", "gcc", "gcc (GCC) 12.0.0")):
        t.write(f"{d}/{name}", f"#!/bin/sh\necho '{said}'\n")
        os.chmod(t.path(f"{d}/{name}"), 0o755)
    env = dict(t.env, PATH=t.path("tc1") + ":" + t.path("tc2") + "::" + t.env.get("PATH", os.environ.get("PATH", "")))
    r = subprocess.run([t.binary, "--doctor"], env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=120, cwd=t.dir)
    lines = r.stdout.splitlines()
    heads = [l.split()[0] for l in lines if l and not l.startswith(" ")]
    t.check("--doctor: then the toolchains, their mismatches and PATH", [w for w in ("toolchains", "mismatches", "PATH") if w not in heads], [])
    t.check("gcc: the first on PATH, its version", any(l.split()[-3:] == ["gcc", "14.2.1", t.path("tc1/gcc")] for l in lines), True)
    t.check("and the copy it hides", any(l.strip() == "hides " + t.path("tc2/gcc") for l in lines), True)
    t.check("gcc and g++ disagree", any(l.strip().endswith(f"gcc 14.2.1 ({t.path('tc1/gcc')}), g++ 13.1.0 ({t.path('tc1/g++')})") for l in lines), True)
    t.check("PATH's empty entry", any(l.strip().startswith("! an empty entry: the current folder") for l in lines), True)
    t.check("gcc in two of PATH's folders", any(l.strip().startswith(f"gcc: {t.path('tc1')}, hides {t.path('tc2')}") for l in lines), True)
    if sys.platform == "darwin":
        return
    r = subprocess.run([t.binary, "--software", "--doctor"], env=t.env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=120, cwd=t.dir)
    line = [l for l in r.stdout.splitlines() if l.startswith("drawing ")]
    r = subprocess.run([t.binary, "--doctor"], env=dict(t.env, BLIT_SUDO="/opt/my-doas"), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=120, cwd=t.dir)
    t.check("as root: the program BLIT_SUDO names, as a save uses", [" ".join(l.split()) for l in r.stdout.splitlines() if l.startswith("as root")], ["as root /opt/my-doas (Save with sudo)"])
    # A desktop portal running: Linux keeps only the first 15 characters of its name.
    t.write("bin/xdg-desktop-portal", "#!/bin/sh\nread x\n", mode=0o755)
    p = subprocess.Popen([t.path("bin/xdg-desktop-portal")], stdin=subprocess.PIPE)
    try:
        r = subprocess.run([t.binary, "--doctor"], env=t.env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=120, cwd=t.dir)
        t.check("a portal running: found", [l.split()[1:3] for l in r.stdout.splitlines() if l.startswith("dialogs")], [["xdg-desktop-portal", "running;"]])
    finally:
        p.stdin.close()
        p.wait()
    t.check("--software: drawn with the CPU", line[-1:], ["drawing     with the CPU (lavapipe), as asked"])


def test_the_systems_file_dialog(t):
    # files.native_dialogs: Cmd+O asks in the system's dialog, through SDL;
    # here its zenity way (SDL_FILE_DIALOG_DRIVER), with a stand-in zenity
    # that answers with the file it is given. With none to be had, blit's
    # own box asks, and says why.
    t.init(INIT + "blit.opt.files.native_dialogs = true\n")
    a = t.write("p/a.txt", "picked\n")
    asked = t.path("asked")
    path = t.path("bin") + os.pathsep + os.environ.get("PATH", "")
    if sys.platform != "darwin":  # (zenity's way is the Unix desktops'; the Mac has only its own panel, never shown with no window)
        unix_dialogs(t, a, asked, path)
    before = open(asked).read() if os.path.exists(asked) else ""
    out = t.once("frame;key:cmd+o;frame;finddump", t.path("p/b.txt"), env={"PATH": path})
    t.check("no window and no driver named (a scripted run): blit's own box, no dialog", (out[-1].startswith("open [") if out else False, (open(asked).read() if os.path.exists(asked) else "") == before), (True, True))


def unix_dialogs(t, a, asked, path):
    """The zenity way, with the stand-in: the file it gives opened; with no
    zenity, blit's own box, and why."""
    t.write("bin/zenity", '#!/bin/sh\nif [ "$1" = "--version" ]; then echo 4.0.1; exit 0; fi\necho "$@" >> "%s"\nprintf "%%s\\n" "%s"\n' % (asked, a), 0o755)
    out = t.once("frame;key:cmd+o;settle;frame;tabsdump", t.path("p/b.txt"), env={"PATH": path, "SDL_FILE_DIALOG_DRIVER": "zenity"})
    t.check("the system's dialog asked, and the file it gave opened", "a.txt" in (out[-1] if out else ""), True)
    t.check("asked for a file", "--file-selection" in (open(asked).read() if os.path.exists(asked) else ""), True)
    os.makedirs(t.path("nobin"), exist_ok=True)
    # (a PATH of nothing: /usr/bin has a zenity of its own on a desktop's Linux, as Arch's with GNOME's or Hyprland's tools)
    out = t.once("frame;key:cmd+o;messagewait:file dialog;frame;finddump", t.path("p/b.txt"), env={"PATH": t.path("nobin"), "SDL_FILE_DIALOG_DRIVER": "zenity"})
    said = [l for l in out if "file dialog" in l]
    t.check("none to be had: blit's own box, and why", (said[-1:] and said[-1].startswith("blit: The system's file dialog could not be shown") and said[-1].endswith(": blit's own instead"), out[-1].startswith("open [") if out else False), (True, True))


def test_open_with_the_systems_app(t):
    # The opener is never run here (BLIT_NO_OPEN, and no window): what it would be given is said.
    t.init(INIT)

    def opened(*files, script="command:Open with the system's app;settle;frame;asked;askeddefault", **kw):
        return [l.replace(t.dir, "~") for l in t.once("frame;" + script, *files, **kw) if l.startswith(("opens with", "blit: ", "It is a program", "Cancel"))]

    raw = b"\x01\x02\x00\x00words"
    os.makedirs(t.path("p"), exist_ok=True)
    for name in ("clip.mov", "tool.dat", "Setup.EXE", "notes.txt"):
        with open(t.path("p", name), "wb") as g:
            g.write(b"\x7fELF" + raw if name == "tool.dat" else raw)
    os.chmod(t.path("p/tool.dat"), 0o755)
    os.chmod(t.path("p/notes.txt"), 0o755)  # (as on a disk with no rights of its own: no program for that)
    mov = "opens with the system's app: ~/p/clip.mov"
    t.check("a binary", opened(t.path("p/clip.mov"))[:1], [mov])
    t.check("from its hex view", opened(t.path("p/clip.mov"), script="command:Open the file as hex;frame;command:Open with the system's app;settle")[:1], [mov])
    t.check("rights alone make no program", [l for l in opened(t.path("p/notes.txt")) if "may run it" in l], [])
    for name in ("tool.dat", "Setup.EXE"):
        got = opened(t.path("p", name))
        t.check(name + ": asked first, as it is a program", (any("may run it" in l for l in got), "Cancel" in got, "opens with the system's app: ~/p/" + name in got), (True, True, True))
    t.check("no file", opened(), ["blit: The tab in front has no file to open with the system's app"])
    at = "workdir:%s;command:Show or hide the side panel;panel;frame;" % t.path("p")
    out = t.once(at + "layoutdump;treedump", t.path("p/clip.mov"), size="1000x600")
    row = re.search(r" clip\.mov@([0-9]+)", next(l for l in out if l.startswith("tree:")))
    got = opened(t.path("p/clip.mov"), script=at + "rclick:%d,%s;contextpick:Open with the system's app;settle" % (drive.Layout(out).panel[0] + 60, row.group(1)), size="1000x600")
    t.check("from the file tree", got[:1], [mov])
