"""The project's Python (src/apppython.cpp): one for each project folder and
subproject (a folder in it with its own pyproject.toml, .venv, venv or
uv.lock), found on a worker and kept; looked at again when a venv comes or
goes (the watcher, or blit coming to the front) and when asked; pinned by
blit.opt.python.interpreter, or chosen from the status bar for the project
(kept in its session); named in the status bar; taken by the Python
console and the language servers (tests/fake_lsp.cpp, asking for
python.pythonPath as pyright does). The Pythons here are stand-ins (a
small script answering what blit asks a Python: its version, its path,
whether it has debugpy), so that what is shown is the same everywhere;
anything else they are asked to run, python3 runs.
"""

import glob
import os
import re
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import drive  # noqa: E402

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\n"

# venv.sh FOLDER VERSION [SECONDS]: a venv's stand-in Python. Asked what it
# is, it says VERSION (after SECONDS, if given), and writes its path to
# DIR/asked; asked to run anything else, it writes "ran", its path and what
# it was given to DIR/ran, and python3 runs it.
VENV_SH = r"""#!/bin/sh
mkdir -p "$1/bin" && printf 'home = /usr/bin\n' >"$1/pyvenv.cfg"
cat >"$1/bin/python" <<END
#!/bin/sh
if [ "\$1" = -c ]; then
    echo "\$0" >>"DIR/asked"
    [ -z "$3" ] || sleep $3
    printf '%s\n%s\n0\n' "$2" "\$0"
    exit 0
fi
echo "ran \$0 \$*" >>"DIR/ran"
exec python3 "\$@"
END
chmod +x "$1/bin/python"
"""


def setup(t):
    t.tool("python3")
    t.init(INIT)
    t.env["XDG_DATA_HOME"] = t.path("data")
    t.venv_sh = t.write("venv.sh", VENV_SH.replace("DIR", t.dir))
    # (python3's own, where it is the one: the PATH's)
    t.real = subprocess.run(["python3", "-c", "import sys; print(sys.version.split()[0])"], stdout=subprocess.PIPE, text=True).stdout.strip()


def venv(t, *args):
    subprocess.run(["sh", t.venv_sh] + list(args), check=True)


def check(t, what, got, want):
    """(Whether a grammar is installed is this machine's; python3's version too.)"""
    got = got.replace(" (no colours)", "")
    short = t.real.rsplit(".", 1)[0]
    got = re.sub(r"Python %s([ |])" % re.escape(short), r"Python V\1", got)
    got = re.sub(r" %s( |$)" % re.escape(t.real), r" V\1", got)
    t.check(what, got, want)


def join(lines):
    return " ;; ".join(lines)


def run(t, script, *files, init=None, env=None, size="1400x800", keep=lambda l: True):
    """What the run printed, the test's folder written @, its lines joined by " ;; "."""
    e = dict(env or {})
    if init:
        e["BLIT_INIT"] = init
    out = t.once(script, *files, size=size, env=e)
    return join(l.replace(t.dir, "@") for l in out if keep(l))


def read(t, name, sort=False):
    with open(t.path(name)) as f:
        lines = [l.replace(t.dir, "@") for l in f.read().splitlines()]
    return join(sorted(lines) if sort else lines)


def project(t):
    """A project: its .venv; a second folder of it (the same Python, asked once);
    a subproject with a pyproject.toml and no venv (the PATH's), and one with
    a venv of its own."""
    setup(t)
    P = t.path("p")
    venv(t, P + "/.venv", "3.99.1")
    venv(t, P + "/sub2/.venv", "3.98.2")
    t.write("p/sub/pyproject.toml", '[project]\nname = "sub"\n')
    for f in ("src/a.py", "tests/t.py", "sub/b.py", "sub2/c.py"):
        t.write("p/" + f, "x = 1\n")
    return P


def test_each_folder(t):
    P = project(t)
    got = run(
        t,
        "workdir:%s;frame;pywait;frame;statusdump;open:%s/tests/t.py;frame;pywait;frame;statusdump;open:%s/sub2/c.py;frame;pywait;frame;statusdump;open:%s/sub/b.py;frame;pywait;frame;statusdump;pydump" % (P, P, P, P),
        P + "/src/a.py",
    )
    check(
        t,
        "each folder its project's Python, a subproject's its own: in the status bar",
        got,
        "src/a.py | Python 3.99 (.venv) Ln 1, Col 1 Spaces: 4 LF Python ;; tests/t.py | Python 3.99 (.venv) Ln 1, Col 1 Spaces: 4 LF Python ;; sub2/c.py | Python 3.98 (.venv) Ln 1, Col 1 Spaces: 4 LF Python ;; sub/b.py | Python V Ln 1, Col 1 Spaces: 4 LF Python ;; @/p/src = @/p (.venv) @/p/.venv/bin/python 3.99.1 | @/p/sub = @/p/sub (PATH) python3 V | @/p/sub2 = @/p/sub2 (.venv) @/p/sub2/.venv/bin/python 3.98.2 | @/p/tests = @/p (.venv) @/p/.venv/bin/python 3.99.1",
    )
    check(t, "the project's Python asked once for its two folders", read(t, "asked", sort=True), "@/p/.venv/bin/python ;; @/p/sub2/.venv/bin/python")


def test_nothing_waits(t):
    # Nothing waits for it: a Python slow to answer, the file shown meanwhile
    # without it, and with it once it has answered. (The stand-in's six
    # seconds, and within:2000, are time itself: what is tested is that the
    # main thread does not wait for it, by a margin a slow machine keeps.)
    setup(t)
    S = t.path("slow")
    venv(t, S + "/.venv", "3.97.0", "6")
    t.write("slow/a.py", "x = 1\n")
    got = run(t, "workdir:%s;clock;frame;key:Down;frame;within:2000;statusdump;pywait;frame;statusdump" % S, S + "/a.py")
    check(t, "a Python slow to answer: nothing waits for it", got, "within 2000 ms ;; a.py | Ln 2, Col 1 Spaces: 4 LF Python ;; a.py | Python 3.97 (.venv) Ln 2, Col 1 Spaces: 4 LF Python")


def test_looked_at_again(t):
    # Looked at again: a venv made in the folder, and taken away, as the
    # watcher hears; one made in a folder that is not watched, when blit comes
    # to the front; and the interpreter asked again only when asked for.
    setup(t)
    W = t.path("w")
    t.write("w/w.py", "x = 1\n")
    v = t.venv_sh
    got = run(
        t,
        "workdir:%s;key:cmd+B;panel;frame;pywait;frame;statusdump;watchheld:sh %s %s/.venv 3.96.0;watchwait;pywait;frame;statusdump;watchheld:rm -rf %s/.venv;watchwait;pywait;frame;statusdump" % (W, v, W, W),
        W + "/w.py",
    )
    check(
        t,
        "a venv made, then taken away: heard, and the status bar follows",
        got,
        "w.py | Python V Ln 1, Col 1 Spaces: 4 LF Python ;; w.py | Python 3.96 (.venv) Ln 1, Col 1 Spaces: 4 LF Python ;; w.py | Python V Ln 1, Col 1 Spaces: 4 LF Python",
    )
    F = t.path("f")
    t.write("f/pyproject.toml", '[project]\nname = "f"\n')
    t.write("f/f.py", "x = 1\n")
    got = run(
        t,
        "frame;pywait;frame;statusdump;lua:os.execute('sh %s %s/.venv 3.95.0');focus;pywait;frame;statusdump;lua:os.execute('sh %s %s/.venv 3.94.0');focus;pywait;frame;statusdump;command:Find the project's Python again;pywait;frame;statusdump" % (v, F, v, F),
        F + "/f.py",
    )
    check(
        t,
        "made where nothing watches: found when blit comes to the front; asked again when asked to be",
        got,
        "f.py | Python V Ln 1, Col 1 Spaces: 4 LF Python ;; f.py | Python 3.95 (.venv) Ln 1, Col 1 Spaces: 4 LF Python ;; f.py | Python 3.95 (.venv) Ln 1, Col 1 Spaces: 4 LF Python ;; f.py | Python 3.94 (.venv) Ln 1, Col 1 Spaces: 4 LF Python",
    )


def test_pinned(t):
    # Pinned by the settings: a path (over the project's .venv), one in the
    # project ("zqpin/bin/python"), and a command; changed while blit runs.
    P = project(t)
    venv(t, t.path("pinned"), "3.93.0")
    venv(t, P + "/zqpin", "3.92.0")
    pin = t.write("pin.lua", INIT + 'blit.opt.python.interpreter = "%s"\n' % t.path("pinned/bin/python"))
    got = run(
        t,
        "workdir:%s;frame;pywait;frame;statusdump;lua:blit.opt.python.interpreter = 'zqpin/bin/python';pywait;frame;statusdump;lua:blit.opt.python.interpreter = 'python3';pywait;frame;statusdump;lua:blit.opt.python.interpreter = '';pywait;frame;statusdump" % P,
        P + "/src/a.py",
        init=pin,
    )
    check(
        t,
        "pinned: a path, one in the project, a command, and none again",
        got,
        "src/a.py | Python 3.93 (pinned) Ln 1, Col 1 Spaces: 4 LF Python ;; src/a.py | Python 3.92 (pinned) Ln 1, Col 1 Spaces: 4 LF Python ;; src/a.py | Python V (pinned) Ln 1, Col 1 Spaces: 4 LF Python ;; src/a.py | Python 3.99 (.venv) Ln 1, Col 1 Spaces: 4 LF Python",
    )


def sessions(t):
    out = []
    for f in sorted(glob.glob(t.path("sessions", "*"))):
        with open(f) as s:
            out += [l for l in s.read().splitlines() if l.startswith("python\t")]
    return out


def test_chosen_from_the_status_bar(t):
    # Chosen from the status bar (a click on it lists the Pythons there are):
    # kept in the project's session, and back when the project is opened again.
    P = project(t)
    venv(t, P + "/zqpin", "3.92.0")
    venv(t, P + "/zqenv", "3.91.0")
    kept = t.write("kept.lua", "".join(l + "\n" for l in INIT.splitlines() if "restore" not in l))
    got = run(t, "folder:%s;open:%s/src/a.py;frame;pywait;frame;statusclick:Python 3.99;pywait;finddump;text:zqenv;key:Return;pywait;frame;statusdump;quit" % (P, P), init=kept)
    # (Of the list, the venvs in the project, and the row the one chosen is on;
    # the others there are are this machine's.)
    got = re.sub(r" ;; pick [^;]* : ", " ;; ", got, count=1)
    records = got.split(" ;; ")
    if len(records) > 1:
        w = records[1].split(" Python ")
        records[1] = "".join((" Python " if i > 0 else "") + x for i, x in enumerate(w) if re.search(r"@/p/|Automatic", x))
    got = " ;; ".join(records)
    check(
        t,
        "the list: the project's venvs among them; one chosen",
        got,
        "blit: Looking for Pythons… ;; >Automatic Python 3.91.0 · zqenv · @/p/zqenv/bin/python Python 3.92.0 · zqpin · @/p/zqpin/bin/python Python 3.99.1 · .venv · @/p/.venv/bin/python ;; src/a.py | Python 3.91 (chosen) Ln 1, Col 1 Spaces: 4 LF Python",
    )
    check(t, "kept in the project's session", join(l.replace(t.dir, "@") for l in sessions(t)), "python\t@/p\t@/p/zqenv/bin/python")
    got = run(t, "frame;pywait;frame;statusdump;statusclick:Python 3.91;pywait;text:Automatic;key:Return;pywait;frame;statusdump;quit", P, init=kept, keep=lambda l: not l.startswith("blit: "))
    check(t, "back with the project; Automatic gives it back to the project", got, "src/a.py | Python 3.91 (chosen) Ln 1, Col 1 Spaces: 4 LF Python ;; src/a.py | Python 3.99 (.venv) Ln 1, Col 1 Spaces: 4 LF Python")
    check(t, "and none kept", join(sessions(t)), "")


def test_the_console(t):
    # The Python console: the subproject's Python of the file in front.
    P = project(t)
    run(t, "workdir:%s;open:%s/sub2/c.py;command:Open the Python console;termwait:>>>" % (P, P), P + "/src/a.py")
    check(t, "the console: the subproject's Python", read(t, "ran"), "ran @/p/sub2/.venv/bin/python ")


def configured(t, n):
    """What the server wrote down of its answers, once it has n lines (each answer's three at once)."""
    def lines():
        try:
            with open(t.path("configured")) as f:
                return f.read().splitlines()
        except OSError:
            return []

    drive.wait_for(lambda: len(lines()) >= n)
    return join(l.replace(t.dir, "@") for l in lines())


def test_the_language_server(t):
    # The language server for Python files is told the project's Python
    # (python.pythonPath, pyright's; pylsp's jedi environment), with its own
    # settings kept: once it is known, when it is known only after the server
    # has started (asked again, as pyright asks). (One on another machine:
    # tests/remote.sh.)
    fake = os.path.join(os.path.dirname(t.binary), "blit_fakelsp")
    if not os.access(fake, os.X_OK):
        t.skip("no %s" % fake)
    P = project(t)
    t.write("p/pyproject.toml", '[project]\nname = "p"\n')
    lsp = t.write(
        "lsp.lua",
        """blit.opt.git.enabled = false
blit.opt.editor.modal = false
blit.opt.editor.restore = false
blit.opt.lsp.servers.fakepy = { command = { "%s", "--section", "python.pythonPath", "--section", "python.analysis.mine", "--section", "pylsp.plugins.jedi.environment", "--configured", "%s" }, languages = { "python" }, roots = { "pyproject.toml" }, settings = '{"python": {"analysis": {"mine": "kept"}}}' }
"""
        % (fake, t.path("configured")),
    )
    # (Known before: the console asks for the project's. The server is told
    # its settings once it has started, and asks for them again then: its
    # file waited for, the blit kept meanwhile.)
    b = t.blit(size="1400x800", env={"BLIT_INIT": lsp})
    b("workdir:%s;command:Open the Python console;termwait:>>>;open:%s/src/a.py;frame;lspsettle" % (P, P))
    check(
        t,
        "the server told the project's Python from the start, its own settings kept",
        configured(t, 6),
        'python.pythonPath = "@/p/.venv/bin/python" ;; python.analysis.mine = "kept" ;; pylsp.plugins.jedi.environment = "@/p/.venv/bin/python" ;; python.pythonPath = "@/p/.venv/bin/python" ;; python.analysis.mine = "kept" ;; pylsp.plugins.jedi.environment = "@/p/.venv/bin/python"',
    )
    b.close()
    S = t.path("slow")
    venv(t, S + "/.venv", "3.97.0", "2")
    t.write("slow/a.py", "x = 1\n")
    t.write("slow/pyproject.toml", '[project]\nname = "s"\n')
    os.remove(t.path("configured"))
    b = t.blit(S + "/a.py", size="1400x800", env={"BLIT_INIT": lsp})
    b("workdir:%s;frame;lspsettle;pywait" % S)
    check(
        t,
        "known after the server started: told then",
        configured(t, 9),
        'python.pythonPath = null ;; python.analysis.mine = "kept" ;; pylsp.plugins.jedi.environment = null ;; python.pythonPath = null ;; python.analysis.mine = "kept" ;; pylsp.plugins.jedi.environment = null ;; python.pythonPath = "@/slow/.venv/bin/python" ;; python.analysis.mine = "kept" ;; pylsp.plugins.jedi.environment = "@/slow/.venv/bin/python"',
    )


def test_not_installed(t):
    # What would run it not installed (python3, for a folder with no venv; uv,
    # for a uv project): the status bar says so in its place, naming the machine.
    setup(t)
    bare = t.path("bare")
    subprocess.run(["sh", "-c", '. "$1/without.sh" && without "$2" python3 uv', "sh", t.here, bare], check=True)
    t.write("nopy/a.py", "x = 1\n")
    t.write("nouv/a.py", "x = 1\n")
    t.write("nouv/uv.lock", "")
    # (Wide enough that "this machine", longer than "this Mac", leaves the status bar all its parts.)
    got = run(t, "workdir:%s;frame;pywait;frame;statusdump;open:%s;frame;pywait;frame;statusdump" % (t.path("nopy"), t.path("nouv/a.py")), t.path("nopy/a.py"), size="1800x800", env={"PATH": bare})
    got = re.sub(r"[^ ]*/nouv/a\.py \|", "nouv/a.py |", got)
    check(
        t,
        "python3, uv not installed: said in the status bar",
        got,
        "a.py | python3 is not installed on %s Ln 1, Col 1 Spaces: 4 LF Python ;; nouv/a.py | uv is not installed on %s Ln 1, Col 1 Spaces: 4 LF Python" % (t.machine, t.machine),
    )


# A PNG of one red pixel (for the Plots tab's stand-ins).
PNG = bytes.fromhex("89504e470d0a1a0a0000000d4948445200000001000000010806000000"
                    "1f15c4890000000d49444154789c63f8cfc0f01f0005000201e5274ade0000000049454e44ae426082")


def test_plots_tab(t):
    # The Plots tab: what a Python process started in blit's terminal shows
    # lands there (blit_mpl, inherited with MPLBACKEND and BLIT_PLOTS):
    # PIL's Image.show and OpenCV's imshow, through stand-ins for them here
    # (the sitecustomize beside blit_mpl hooks each as it is imported), and
    # blit_mpl's own send; [ and ] step through them, x drops one.
    import shutil
    py = shutil.which("python3")
    if not py:
        t.skip("no python3")
    t.write("p/PIL/__init__.py", "")
    t.write("p/PIL/ImageShow.py", "viewers = []\nclass Viewer:\n    pass\ndef register(v, order=1):\n    viewers.insert(0, v)\n")
    t.write("p/PIL/Image.py", "import base64\nclass Image:\n    def save(self, f, format=None):\n        f.write(base64.b64decode(%r))\n    def show(self, title=None):\n        from PIL import ImageShow\n        ImageShow.viewers[0]().show(self, title=title)\n" % __import__("base64").b64encode(PNG).decode())
    t.write("p/cv2.py", "class _B(bytes):\n    def tobytes(self):\n        return bytes(self)\nimport base64\ndef imencode(ext, image):\n    return True, _B(base64.b64decode(%r))\ndef imshow(name, image):\n    raise SystemExit('a window of its own')\ndef waitKey(ms=0):\n    raise SystemExit('waited')\n" % __import__("base64").b64encode(PNG).decode())
    t.write("p/show.py", "from PIL import Image\nImage.Image().show(title='pillow')\nimport cv2\ncv2.imshow('frame', None)\ncv2.waitKey(0)\nimport blit_mpl\nblit_mpl.send_png(%r, 'own')\nprint('done')\n" % PNG)
    t.init("blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n")
    # A shell whose prompt is known, so the command is typed once it is up
    # (the user's own, with a home of the test's, may not show "$", or may
    # ask its first-run questions first: zsh's). No job control (+m): on a
    # Mac under load an interactive shell's job now and then fails to take
    # the terminal ("Cannot set tty process group"), and is never run.
    t.env["BLIT_TERM_SHELL"] = "exec env PS1='$ ' %s -i +m" % ("/bin/dash" if t.mac else "/bin/sh")
    p = t.path("p")
    out = t.once("workdir:%s;term:%s;termlast:$;text:%s show.py;key:Return;termwait:done;termdump;plotswait:3;frame;plotsdump;key:cmd+alt+Right;frame;tabsdump;key:[;frame;plotsdump;tabsdump;key:x;frame;plotsdump" % (p, p, py), p + "/show.py", size="1400x800")
    got = [l for l in out if "plots" in l or "Plots" in l]
    t.check("PIL's, OpenCV's and its own: in the Plots tab, the newest shown", got[0] if got else "", "3 plots pillow frame >own")
    t.check("its tab", got[1] if len(got) > 1 else "", "Plots 3/3: own")
    t.check("[: the one before", got[2:4], ["3 plots pillow >frame own", "Plots 2/3: frame"] if len(got) > 3 else got)
    t.check("x: dropped", got[4] if len(got) > 4 else "", "2 plots pillow >own")
    import glob
    t.check("(the figures Python wrote, for blit to take: two left once x dropped one)", len(glob.glob(t.path("cache/plots/*/*.png"))), 2)


# A stand-in for a figure drawn at the size asked for: a PNG of w x h
# (grey), made by blit_mpl's send_drawn; the process waits until the test
# says it may end (a file "end" beside it, 60 s at most).
SIZED = r'''import os, struct, sys, time, zlib
import blit_mpl

def png(w, h, scale):
    w, h = (w or 64), (h or 48)
    def chunk(k, d):
        return struct.pack(">I", len(d)) + k + d + struct.pack(">I", zlib.crc32(k + d) & 0xffffffff)
    rows = b"".join(b"\x00" + b"\x80" * (w * 3) for _ in range(h))
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b"")

blit_mpl.send_drawn("sized", png)
print("shown")
sys.stdout.flush()
for _ in range(600):
    if os.path.exists("end"):
        break
    time.sleep(0.1)
print("ended")
'''


def plot_size(t):
    """The size of the newest figure Python wrote (its PNG's header)."""
    import glob
    import struct
    pngs = sorted(glob.glob(t.path("cache/plots/*/*.png")))
    if not pngs:
        return None
    with open(pngs[-1], "rb") as f:
        return struct.unpack(">II", f.read(24)[16:24])


def test_plots_drawn_again_at_a_new_size(t):
    # A figure is drawn again at the Plots tab's new size by the process that
    # showed it, while it lives (blit_mpl's thread watching the size file),
    # the same figure in the tab read again; once it has ended, its picture
    # stays as it was (and is scaled).
    import shutil
    import time
    py = shutil.which("python3")
    if not py:
        t.skip("no python3")
    t.write("p/sized.py", SIZED)
    t.init("blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n")
    t.env["BLIT_TERM_SHELL"] = "exec env PS1='$ ' %s -i +m" % ("/bin/dash" if t.mac else "/bin/sh")
    p = t.path("p")
    b = t.blit(p + "/sized.py", size="1400x800", cwd=p)
    b("workdir:%s;term:%s;termlast:$;text:%s sized.py;key:Return;termwait:shown;plotswait:1;frame" % (p, p, py))
    first = plot_size(t)
    t.check("drawn at the tab's size", first is not None and first[0] > 300 and first[1] > 300, True)
    b("key:cmd+alt+Right;command:Make the split wider;command:Make the split wider;command:Make the split wider;frame")
    wider = None
    for _ in range(100):
        b("frame")
        wider = plot_size(t)
        if wider and wider[0] > first[0]:
            break
        time.sleep(0.1)
    t.check("the split made wider: drawn again, wider, the same height", (wider[0] > first[0], wider[1] == first[1]) if wider else None, (True, True))
    for _ in range(50):  # (read again once blit hears of it, on a thread)
        out = b("frame;plotsdump;imagedump")
        if wider and any(("PNG %dx%d" % wider) in l for l in out):
            break
        time.sleep(0.1)
    t.check("the same figure, not another", [l for l in out if "plots" in l], ["1 plots >sized"])
    t.check("read again: the tab shows it at its new size", any(("PNG %dx%d" % wider) in l for l in out), True)
    t.write("p/end", "")
    b("key:cmd+alt+Left;termwait:ended;command:Make the split narrower;command:Make the split narrower;frame")
    time.sleep(1)
    b("frame")
    t.check("its process ended: not drawn again", plot_size(t), wider)
    b.close()


def test_plots_from_another_machine(t):
    # A Python process blit starts on another machine (here its terminal,
    # through tests/fake-ssh.sh) gets blit_mpl there too: written to blit's
    # folder there, with a folder there for its figures, which blit watches
    # and fetches each from into the Plots tab here; the tab's size is
    # written there, and a figure is drawn again there at its new size.
    import shutil
    import time
    py = shutil.which("python3")
    if not py:
        t.skip("no python3")
    T = t.path("there")
    os.makedirs(T + "/proj", exist_ok=True)
    with open(T + "/proj/sized.py", "w") as f:
        f.write(SIZED)
    t.env["BLIT_SSH"] = os.path.join(t.here, "fake-ssh.sh")
    t.env["BLIT_FAKE_HOME"] = T
    t.env["BLIT_TERM_SHELL"] = "exec env PS1='$ ' %s -i +m" % ("/bin/dash" if t.mac else "/bin/sh")
    t.init("blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n")
    b = t.blit(size="1400x800")
    out = b("workdir:ssh://box%s/proj;term;frame;termwait:$;text:echo plots=$BLIT_PLOTS;key:Return;termwait:plots=;termlast:$;termdump" % T)
    far = sorted(glob.glob(T + "/.cache/blit/plots/*"))
    t.check("blit_mpl and a folder for the figures there", (os.path.isfile(T + "/.cache/blit/python/blit_mpl.py"), len(far)), (True, 1))
    t.check("given to the programs blit starts there", bool(far) and ("plots=" + far[0]) in "".join((out[-1] if out else "").split("|")), True)
    b("text:%s sized.py;key:Return;termwait:shown;plotswait:1;frame" % py)
    def size_of(path):
        import struct
        with open(path, "rb") as f:
            return struct.unpack(">II", f.read(24)[16:24])
    there = sorted(glob.glob(far[0] + "/*.png")) if far else []
    here = sorted(glob.glob(t.path("cache/plots/*/*.png")))
    t.check("drawn there at the size written there, fetched here into the Plots tab", (len(there), len(here), b("plotsdump")),
            (1, 1, ["1 plots >sized"]))
    first = size_of(here[0]) if here else None
    b("key:cmd+alt+Right;command:Make the split wider;command:Make the split wider;command:Make the split wider;frame")
    wider = first
    for _ in range(100):
        b("frame")
        wider = size_of(here[0]) if here else None
        if wider and first and wider[0] > first[0]:
            break
        time.sleep(0.1)
    t.check("the split made wider: drawn again there, fetched again", bool(wider and first and wider[0] > first[0]), True)
    out = b("key:x;frame;plotsdump")
    for _ in range(50):
        if not glob.glob(far[0] + "/*.png"):
            break
        time.sleep(0.1)
    t.check("x: dropped here, and put aside there (its process draws it no more)", (out, len(glob.glob(far[0] + "/*.png")), len(glob.glob(far[0] + "/*.dropped"))), (["0 plots"], 0, 1))
    with open(T + "/proj/end", "w"):
        pass
    b.close()
