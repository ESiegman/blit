"""The project's Python (src/app/apppython.cpp): one for each project folder and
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
import signal
import subprocess
import sys
import threading
import time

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
    got = got.replace(" python3 V debugpy |", " python3 V |")  # (where this machine's python3 has debugpy)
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


def test_quitting_meanwhile(t):
    # Nor does the end of blit wait for a Python that does not answer (its
    # half minute is asked for here): the question is stopped.
    setup(t)
    S = t.path("stuck")
    venv(t, S + "/.venv", "3.97.0", "28")
    t.write("stuck/a.py", "x = 1\n")
    b = t.blit(S + "/a.py")
    b._send({"script": "workdir:%s;frame" % S})
    for _ in range(200):
        if os.path.exists(t.path("asked")):
            break
        time.sleep(0.05)
    asked, at = os.path.exists(t.path("asked")), time.monotonic()
    b.close()
    took = time.monotonic() - at
    t.check("asked; blit ends at once", [asked, "at once" if took < 14 else "%.0f s" % took], [True, "at once"])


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


def test_a_change_while_it_is_looked_for(t):
    # Another Python set while the project's is being asked (it takes its
    # time): looked at again after, not left as it was found.
    setup(t)
    P = t.path("slow")
    venv(t, P + "/.venv", "3.99.1", "2")
    venv(t, t.path("pinned"), "3.93.0")
    a = t.write("slow/a.py", "x = 1\n")
    got = run(t, "frame;lua:os.execute('sleep 1');lua:blit.opt.python.interpreter = '%s';pywait;frame;statusdump" % t.path("pinned/bin/python"), a)
    check(t, "the one set meanwhile", got, "a.py | Python 3.93 (pinned) Ln 1, Col 1 Spaces: 4 LF Python")


def test_a_pinned_python_that_is_gone(t):
    # The Python in the settings no longer there: said, by its path; and
    # still said when it goes while blit runs.
    P = project(t)
    venv(t, t.path("pinned"), "3.93.0")
    pin = t.write("pin.lua", INIT + 'blit.opt.python.interpreter = "%s"\n' % t.path("pinned/bin/python"))
    got = run(t, "workdir:%s;frame;pywait;frame;statusdump;lua:os.execute('rm -r %s');focus;pywait;frame;statusdump" % (P, t.path("pinned")), P + "/src/a.py", init=pin, size="2400x800")
    check(t, "gone", got, "src/a.py | Python 3.93 (pinned) Ln 1, Col 1 Spaces: 4 LF Python ;; src/a.py | The Python in the settings is gone: @/pinned/bin/python Ln 1, Col 1 Spaces: 4 LF Python")


def test_poetry_pixi_hatch(t):
    # Poetry's venv where Poetry keeps it (outside the project: `poetry env
    # info -p` says where), pixi's default environment in the project, and
    # Hatch's (`hatch env find`); each named so in the status bar. (poetry
    # and hatch are stand-ins on the PATH, saying where their venvs are.)
    setup(t)
    venv(t, t.path("cache/poetry-venv"), "3.89.0")
    venv(t, t.path("po/.pixi-not"), "3.0.0")  # (a folder that is not pixi's: left alone)
    venv(t, t.path("px/.pixi/envs/default"), "3.88.0")
    venv(t, t.path("cache/hatch-env"), "3.87.0")
    t.write("bin/poetry", '#!/bin/sh\n[ "$1 $2 $3" = "env info -p" ] && echo %s\n' % t.path("cache/poetry-venv"), 0o755)
    t.write("bin/hatch", '#!/bin/sh\n[ "$1 $2" = "env find" ] && echo %s\n' % t.path("cache/hatch-env"), 0o755)
    t.write("po/pyproject.toml", '[tool.poetry]\nname = "po"\n')
    t.write("po/poetry.lock", "")
    t.write("px/pixi.toml", '[project]\nname = "px"\n')
    t.write("ha/pyproject.toml", '[project]\nname = "ha"\n[tool.hatch.envs.default]\n')
    for d in ("po", "px", "ha"):
        t.write(d + "/a.py", "x = 1\n")
    env = {"PATH": t.path("bin") + os.pathsep + os.environ["PATH"]}
    out = []
    for d in ("po", "px", "ha"):
        out.append(run(t, "workdir:%s;frame;pywait;frame;statusdump" % t.path(d), t.path(d + "/a.py"), env=env))
    check(t, "Poetry's venv outside the project, pixi's, Hatch's", join(out),
          "a.py | Python 3.89 (poetry) Ln 1, Col 1 Spaces: 4 LF Python ;; a.py | Python 3.88 (pixi) Ln 1, Col 1 Spaces: 4 LF Python ;; a.py | Python 3.87 (hatch) Ln 1, Col 1 Spaces: 4 LF Python")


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
        "blit: Looking for Pythons… ;; >✓ Automatic: .venv 3.99.1 Python 3.91.0 · zqenv · @/p/zqenv/bin/python Python 3.92.0 · zqpin · @/p/zqpin/bin/python Python 3.99.1 · .venv · @/p/.venv/bin/python ;; src/a.py | Python 3.91 (chosen) Ln 1, Col 1 Spaces: 4 LF Python",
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
    t.write("p/PIL/Image.py", "import base64\ndef getmodebase(mode):\n    return 'RGB' if mode == 'CMYK' else 'L'\nclass Image:\n    mode = 'CMYK'\n    def convert(self, mode):\n        to = Image()\n        to.mode = mode\n        return to\n    def save(self, f, format=None):\n        if self.mode != 'RGB':\n            raise OSError('cannot write mode ' + self.mode + ' as PNG')\n        f.write(base64.b64decode(%r))\n    def show(self, title=None):\n        from PIL import ImageShow\n        ImageShow.viewers[0]().show(self, title=title)\n" % __import__("base64").b64encode(PNG).decode())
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



def test_what_blit_mpl_says(t):
    # blit_mpl on its own, as blit writes it, over stand-ins for the little of
    # matplotlib it is built on: whether the script waits at its end is as its
    # last show() asks, and what of an axes is told as points.
    import json
    import shutil
    import subprocess
    py = shutil.which("python3")
    if not py:
        t.skip("no python3")
    t.init("blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n")
    t.once("frame", t.write("x.txt", "x\n"))
    if not os.path.exists(t.path("cache/python/blit_mpl.py")):
        t.once("term:%s;frame" % t.path(""), t.path("x.txt"))
    for name, text in (("__init__", ""), ("backends/__init__", ""), ("backends/backend_agg", "class FigureCanvasAgg:\n    pass\n"),
                       ("_pylab_helpers", "class Gcf:\n    get_all_fig_managers = destroy_all = staticmethod(lambda: [])\n"),
                       ("backend_bases", "class FigureManagerBase:\n    pass\nclass _Backend:\n    export = staticmethod(lambda c: c)\n")):
        t.write("lib/matplotlib/%s.py" % name, text)
    t.write("said.py", """import json
import blit_mpl as m
waits = []
for a, k in (((), {}), ((), {"block": False}), ((), {}), ((False,), {}), ((), {"block": True})):
    m._BackendBlit.show(*a, **k)
    waits.append(m._wait_at_end)
class Offsets:
    def __init__(self, data): self.data = data
    def contains_branch(self, other): return self.data
class XY(list):
    def __getitem__(self, at): return [p[at[1]] for p in self]
class Drawn:
    def __init__(self, label, xy, data=True): self.label, self.xy, self.data = label, XY(xy), data
    def get_label(self): return self.label
    def get_offsets(self): return self.xy
    get_xydata = get_offsets
    def get_offset_transform(self): return Offsets(self.data)
class Axes:
    name, transData = "rectilinear", None
    collections = [Drawn("area", [(0, 0)], False), Drawn("dots", [(0, 0), (1, 2)])]
    def get_lines(self): return [Drawn("line", [(3, 4)])]
class Figure:
    def get_axes(self): return [Axes()]
print(json.dumps([waits, m._series_of(Figure())]))
""")
    env = dict(os.environ, PYTHONPATH=t.path("cache/python") + os.pathsep + t.path("lib"), PYTHONDONTWRITEBYTECODE="1")
    ran = subprocess.run([py, "-S", t.path("said.py")], env=env, capture_output=True, text=True)
    waits, series = json.loads(ran.stdout) if ran.returncode == 0 else (ran.stderr, "")
    t.check("the last show() says whether its end waits", waits, [True, False, True, False, True])
    t.check("fill_between's area is no point at 0, 0; a scatter's are", series, "0\tline\t3.0\t4.0\n0\tdots\t0.0,1.0\t0.0,2.0\n")


def grey_png(w, h):
    import struct
    import zlib

    def chunk(k, d):
        return struct.pack(">I", len(d)) + k + d + struct.pack(">I", zlib.crc32(k + d))
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 0, 0, 0, 0)) + chunk(b"IDAT", zlib.compress((b"\0" + b"\x80" * w) * h)) + chunk(b"IEND", b"")


def test_a_drag_and_a_new_figure(t):
    # Figures put in the folder as blit_mpl does. Brushed: a gap in the line
    # (NaN) is no point. A figure that comes while one is dragged ends the drag.
    import glob
    t.init("blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n")
    b = t.blit(t.write("x.txt", "x\n"), size="1400x800")
    try:
        b("term:%s;frame;settle" % t.path(""))
        folder = (glob.glob(t.path("cache/plots/*/")) + [""])[0]

        def put(name, lim):
            with open(folder + name + ".axes", "w") as f:
                f.write("0 0 0 600 300 %s linear linear\n" % lim)
            with open(folder + name + ".data", "w") as f:
                f.write("0\tLine 1\t1.0,2.0,3.0\t1.0,nan,3.0\n")
            with open(folder + name + ".title", "w") as f:
                f.write(name[-1])
            with open(folder + name + ".part", "wb") as f:
                f.write(grey_png(600, 300))
            os.rename(folder + name + ".part", folder + name + ".png")
        pid = os.getpid()
        put("1-%d-1" % pid, "0 4 0 4")
        b("plotswait:1;frame;settle;frame")
        m = re.match(r"axes 0 at (\d+),(\d+),(\d+),(\d+) x 0\.\.4 ", b.last("plotsaxes"))
        t.check("its axes, where drawn", bool(m), True)
        if not m:
            return
        x0, y0, x1, y1 = (int(g) for g in m.groups())
        out = b("click:%d,%d,shift;drag:%d,%d,shift;release;frame" % (x0 + 2, y0 + 2, x1 - 2, y1 - 2))
        t.check("brushed: the two points there are", [l for l in out if "brushed" in l], ["blit: 2 points brushed: copied, x and y a line each"])
        xm, ym = (x0 + x1) // 2, (y0 + y1) // 2

        # (Within one script, for the button to stay held: the new figure is put there once the first is asked for its limits.)
        def come():
            for _ in range(200):
                if os.path.exists(folder + "1-%d-1.in" % pid):
                    return put("2-%d-2" % pid, "10 20 10 20")
                time.sleep(0.05)
        coming = threading.Thread(target=come)
        coming.start()
        got = b.last("click:%d,%d;drag:%d,%d;drag:%d,%d;plotswait:2;frame;settle;frame;drag:%d,%d;drag:%d,%d;plotsaxes" % (xm, ym, xm + 20, ym, xm + 40, ym, xm + 60, ym, xm + 80, ym))
        coming.join()
        t.check("(dragged: its limits asked for)", os.path.exists(folder + "1-%d-1.in" % pid), True)
        t.check("the new figure's limits as they came", " x 10..20 y 10..20" in got or got, True)
        t.check("nothing asked of it", os.path.exists(folder + "2-%d-2.in" % pid), False)
    finally:
        b.close()


def test_a_live_figure(t):
    # A matplotlib figure stays live while its script waits at its end, as
    # a window would: dragged in its axes it pans, the wheel zooms about
    # the mouse, two clicks go back home, each drawn again by matplotlib
    # in the process (blit_mpl's thread); the mouse over it says where it
    # is in the data; q lets it go, and the script ends.
    import shutil
    import subprocess
    py = shutil.which("python3")
    if not py or subprocess.run([py, "-c", "import matplotlib"], capture_output=True).returncode != 0:
        t.skip("no matplotlib")
    t.write("p/fig.py", "import matplotlib.pyplot as plt\nfig, ax = plt.subplots()\nax.plot([0, 10], [0, 100])\n"
            "ax.set_xlim(0, 10)\nax.set_ylim(0, 100)\nax.set_title('line')\nplt.show()\nopen('done', 'w').close()\n")
    t.init("blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n")
    t.env["BLIT_TERM_SHELL"] = "exec env PS1='$ ' %s -i +m" % ("/bin/dash" if t.mac else "/bin/sh")
    p = t.path("p")
    b = t.blit(p + "/fig.py", size="1400x800")
    try:
        b("workdir:%s;term:%s;termlast:$;text:%s fig.py;key:Return;plotswait:1;termwait:live;frame;frame" % (p, p, py))
        t.check("shown, and live", b.last("plotsdump"), "1 plots >line*")
        axes = b.last("plotsaxes")
        for _ in range(50):  # (where its axes are drawn: once the figure has been laid out, a frame or two on)
            if not axes.startswith("axes 0 at 0,0,0,0"):
                break
            axes = b.last("wait:100;frame;plotsaxes")  # (kept: a poll, matplotlib drawing it in its own time)
        m = re.match(r"axes 0 at (\d+),(\d+),(\d+),(\d+) x 0\.\.10 y 0\.\.100$", axes)
        t.check("its axes, where drawn, and their limits", bool(m), True)
        if not m:
            print(axes)
            return
        x0, y0, x1, y1 = (int(g) for g in m.groups())
        cx, cy = (x0 + x1) // 2, (y0 + y1) // 2
        at = re.search(r" ; at x=([-0-9.e]+) y=([-0-9.e]+)$", b.last("mouse:%d,%d;frame;plotsaxes" % (cx, cy)))
        t.check("the mouse over it: where, in the data (its middle, to a pixel or two)", bool(at) and abs(float(at.group(1)) - 5) < 0.3 and abs(float(at.group(2)) - 50) < 3, True)
        t.check("a click by its line's end: its data tip (what matplotlib drew)", b.last("click:%d,%d;release;frame" % (x1 - 2, y0 + 2)), "blit: Line 1: x=10, y=100 (point 2)")
        lims = lambda got: [float(v) for v in re.search(r" x ([-0-9.e]+)\.\.([-0-9.e]+) y ([-0-9.e]+)\.\.([-0-9.e]+)", got).groups()]

        def after(script, was):
            """The axes' limits once the figure has been drawn again with others than `was`."""
            got = b.last(script + ";frame;plotsaxes")
            for _ in range(100):
                if lims(got) != was:
                    break
                got = b.last("wait:100;frame;plotsaxes")  # (kept: a poll, matplotlib drawing it in its own time)
            return lims(got)
        panned = after("click:%d,%d;drag:%d,%d;release" % (cx, cy, cx - (x1 - x0) // 10, cy), [0, 10, 0, 100])
        t.check("dragged a tenth of the way left: panned a tenth to the right", [round(v) for v in panned], [1, 11, 0, 100])
        zoomed = after("mouse:%d,%d;wheel:1" % (cx, cy), panned)
        t.check("the wheel: closer by a tenth, about the mouse", (round(zoomed[1] - zoomed[0], 2), panned[0] < zoomed[0] < zoomed[1] < panned[1]),
                (round((panned[1] - panned[0]) / 1.1, 2), True))
        # (The first click may draw the figure again before the two are
        # taken as one: home is waited for, not the first change.)
        home = after("click:%d,%d,2" % (cx, cy), zoomed)
        for _ in range(50):
            if home == [0, 10, 0, 100]:
                break
            home = lims(b.last("wait:100;frame;plotsaxes"))  # (kept: a poll, matplotlib drawing it in its own time)
        t.check("two clicks: home", home, [0, 10, 0, 100])
        out = b("key:q;settle;plotsdump")
        t.check("q: let go", [re.sub(r"@\d+", "", l) for l in out], ["blit: The figure is let go", "1 plots >line"])
        for _ in range(100):
            if os.path.exists(t.path("p/done")):
                break
            time.sleep(0.1)
        t.check("and the script ends", os.path.exists(t.path("p/done")), True)
    finally:
        b.close()


PYSPY_DUMP = r'''[
 {"pid": PID, "thread_id": 1, "thread_name": "MainThread", "os_thread_id": 11, "active": true, "owns_gil": true,
  "frames": [{"name": "crunch", "filename": "@/p/work.py", "module": null, "short_filename": "work.py", "line": 3,
              "locals": [{"name": "n", "addr": 1, "arg": true, "repr": "5"}, {"name": "total", "addr": 2, "arg": false, "repr": "10"}], "is_entry": false},
             {"name": "<module>", "filename": "@/p/work.py", "module": null, "short_filename": "work.py", "line": 7,
              "locals": [], "is_entry": true}]},
 {"pid": PID, "thread_id": 2, "thread_name": "worker", "os_thread_id": 12, "active": false, "owns_gil": false,
  "frames": [{"name": "wait", "filename": "<frozen threading>", "module": null, "short_filename": "threading", "line": 359,
              "locals": [{"name": "self", "addr": 3, "arg": true, "repr": "<Condition>"}], "is_entry": false},
             {"name": "loop", "filename": "@/p/work.py", "module": null, "short_filename": "work.py", "line": 5,
              "locals": [{"name": "q", "addr": 4, "arg": true, "repr": null}], "is_entry": false}]}
]
'''


def test_what_this_process_is_doing(t):
    # "Show what this process is doing…": a Python process chosen, py-spy's
    # dump of it (--json --locals) shown in the Debug tab as a stop is: its
    # threads (the one with the GIL said), each one's stack and each frame's
    # locals; "Dump again" takes another, "Close" ends it. Nothing is
    # attached. (py-spy here is a stand-in that prints a dump; one that
    # cannot read the process says why.)
    setup(t)
    t.write("p/work.py", "def crunch(n):\n    total = n * 2\n    return total\n\ndef loop(q):\n    return q\ncrunch(5)\n")
    target = subprocess.Popen(["python3", "-c", "import time; time.sleep(120)", "blit-pyspy-target"])
    try:
        t.write("dump.json", PYSPY_DUMP.replace("PID", str(target.pid)).replace("@", t.dir))
        t.write("bin/py-spy", "#!/bin/sh\necho \"$@\" >> %s\ncat %s\n" % (t.path("asked"), t.path("dump.json")), mode=0o755)
        env = {"PATH": t.path("bin") + ":" + os.environ["PATH"]}
        pick = "command:Show what this process is doing…;settle;text:%d  python3;key:Return;settle;" % target.pid  # (the processes are listed on a worker)
        got = run(t, pick + "debugdump;debugrows:Threads:3;debugrows:Variables:4;debugpick:threads:2;debugdump;debugrows:Call stack:3;key:shift+F5;debugdump", env=env)
        t.check("its threads, the main one's stack and the frame's locals",
                got.split(" ;; ")[:3],
                ["stopped (py-spy dump); threads: 2, #1 shown; stack: crunch@3 <module>@7; vars: n=5 total=10",
                 "Threads 2 | \u25b8 MainThread (has the GIL) py-spy dump | worker (idle)",
                 "Variables | Locals | n = 5 | total = 10"])
        t.check("another thread: its stack, a frame of no file's passed over", got.split(" ;; ")[3:5],
                ["stopped (py-spy dump); threads: 2, #2 shown; stack: wait loop@5; vars: q=?", "Call stack 2 | wait | \u25b8 loop work.py:5"])
        t.check("closed", got.split(" ;; ")[5:], ["idle"])
        with open(t.path("asked")) as f:
            t.check("what py-spy was asked", f.read().strip(), "dump --json --locals --pid %d" % target.pid)
        t.write("bin/py-spy", "#!/bin/sh\necho 'Error: Permission Denied: Try running again with elevated permissions' >&2\nexit 1\n", mode=0o755)
        got = run(t, pick + "messagewait:py-spy dump;debugdump", env=env)
        t.check("one it cannot read: why, said", got, "blit: py-spy dump of %d: Error: Permission Denied: Try running again with elevated permissions ;; idle" % target.pid)
    finally:
        target.kill()
        target.wait()


def free_port():
    import socket
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    return port


def listening(port, seconds=20):
    """Something listens on the port (as /proc/net/tcp says, or on a Mac a
    bind there refused: a connection made to see would be debugpy's one
    client)."""
    import socket
    import time
    if not os.path.exists("/proc/net/tcp"):
        def taken():
            s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            try:
                s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
                s.bind(("127.0.0.1", port))
                return False
            except OSError:
                return True
            finally:
                s.close()
        return drive.wait_for(taken, seconds=seconds, step=0.1)
    until = time.time() + seconds
    while time.time() < until:
        for name in ("/proc/net/tcp", "/proc/net/tcp6"):
            try:
                with open(name) as f:
                    for line in f.readlines()[1:]:
                        parts = line.split()
                        if int(parts[1].rsplit(":", 1)[1], 16) == port and parts[3] == "0A":
                            return True
            except OSError:
                pass
        time.sleep(0.1)
    return False


def has_debugpy():
    return subprocess.run(["python3", "-c", "import debugpy"], capture_output=True).returncode == 0


def test_debugpy_listening(t):
    # "Attach to debugpy listening…": a program started with `python -m
    # debugpy --listen host:port`, connected to; a breakpoint in it stopped
    # at; Shift+F5 lets it go on. (Where python3 has debugpy.)
    setup(t)
    if not has_debugpy():
        t.skip("no debugpy for python3")
    t.write("d/loop.py", "import time\nn = 0\nwhile True:\n    n += 1\n    time.sleep(0.05)\n")
    port = free_port()
    prog = subprocess.Popen(["python3", "-m", "debugpy", "--listen", "127.0.0.1:%d" % port, t.path("d/loop.py")], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        t.check("debugpy listening", listening(port), True)
        got = run(t, "workdir:%s;break:4;command:Attach to debugpy listening…;text:127.0.0.1:%d;key:Return;debugwait:stopped;debugdump;key:shift+F5;debugwait:idle;debugdump" % (t.path("d"), port), t.path("d/loop.py"))
        got = re.sub(r"n=\d+", "n=N", got)
        t.check("connected, stopped at the breakpoint, let go", got, "stopped (breakpoint); stack: <module>@4; vars: special variables= n=N time=<module 'time' (built-in)> ;; idle")
        t.check("and it goes on", prog.poll(), None)
    finally:
        prog.kill()
        prog.wait()


def test_debugpy_children_and_modules(t):
    # A program run as a module ("-m pkg.main" as the program) under debugpy;
    # the child process it starts is a session of its own, stopped at a
    # breakpoint in the child's code, beside the parent's.
    setup(t)
    if not has_debugpy():
        t.skip("no debugpy for python3")
    t.write("m/pkg/__init__.py", "")
    t.write("m/pkg/main.py", "import subprocess\nimport sys\n\nsubprocess.run([sys.executable, '-c', 'import pkg.child'])\nprint('parent done')\n")
    t.write("m/pkg/child.py", "x = 41\nx += 1\nprint('child', x)\n")
    M = t.path("m")
    got = run(t, "workdir:%s;break:2;debug:program=-m pkg.main;key:F5;debugwait:stopped;debugdump;key:F5;debugwait:idle;debugdump" % M, t.path("m/pkg/child.py"))
    got = re.sub(r"Subprocess \d+", "Subprocess PID", got)
    t.check("the child's own session, stopped in its code", got.split(" ;; ")[0],
            "sessions: *Subprocess PID stopped, pkg.main running; stopped (breakpoint); stack: <module>@2 <module>; vars: special variables= x=41")


def test_console_variables(t):
    # "Show the Python console's variables": the console's Python (its own
    # prompt here) lists its names (a line of blit's typed into it), in a
    # table as the notebook's Variables are; Enter on one: its value, as a
    # table.
    setup(t)
    t.write("c/a.py", "x = 1\n")
    C = t.path("c")
    start = "workdir:%s;command:Open the Python console;termwait:>>>;text:n = 3;key:Return;termlast:>>>;text:rows = [[1, 2], [3, 4]];key:Return;termlast:>>>;" % C
    out = t.once(start + "command:Show the Python console's variables;cppwait;tablewait;frame;tabledump;tabsdump", C + "/a.py", size="1400x800")
    dumped = [l for l in out if l.startswith("Variables: Python console")]
    t.check("its names: what each is, its length, its value", dumped[-1] if dumped else out[-4:], "Variables: Python console (2) 2 rows 4 cols ',' | cursor 1,1 | cols nameT typeT shape# valueT | rows 1:n,int,,3 2:rows,list,2,[[1, 2], [3, 4]]")
    t.check("its tab", any("Variables: Python console (2)" in l for l in out), True)
    # The console's own names are left as they are (blit's line imports csv, os
    # and types for itself); one whose shape is no tuple, or cannot be looked
    # at, is listed with the others.
    t.write("c/odd.py", "class A:\n    shape = 5\n    __repr__ = lambda s: 'A'\nclass B:\n    shape = property(lambda s: 1 / 0)\n    __repr__ = lambda s: 'B'\n    __len__ = lambda s: 7\na, b, csv = A(), B(), 'mine'\n")
    odd = "workdir:%s;command:Open the Python console;termwait:>>>;text:from odd import *;key:Return;termlast:>>>;" % C
    show = "command:Show the Python console's variables;cppwait;tablewait;frame;tabledump;"
    out = t.once(odd + show + "command:Close the tab;" + show, C + "/a.py", size="1400x800")
    dumped = [l.split(" | rows ")[1] for l in out if l.startswith("Variables: Python console")]
    t.check("no shape, a shape that fails, and a name blit's own line imports: each listed, twice the same", dumped, ["1:a,A,,A 2:b,B,7,B 3:csv,str,,'mine'"] * 2)
    out = t.once(start + "command:Show the Python console's variables;cppwait;tablewait;frame;key:Down;key:Return;cppwait;tablewait;frame;tabledump;tabsdump", C + "/a.py", size="1400x800")
    dumped = [re.sub(r"blit-console-value-[0-9]+-[0-9]+", "blit-console-value", l) for l in out if l.startswith("blit-console-value")]
    t.check("Enter on rows: its value as a table", dumped[-1] if dumped else out[-4:], "blit-console-value.csv 2 rows 2 cols ',' | cursor 1,1 | cols 0# 1# | rows 1:1,2 2:3,4")
    # A dict of columns, each converted once however many rows there are; the shorter ones end in empty cells.
    start = "workdir:%s;command:Open the Python console;termwait:>>>;text:cols = {'a': [1, 2, 3], 'b': ('x', 'y'), 'c': range(100000)};key:Return;termlast:>>>;" % C
    out = t.once(start + "command:Show the Python console's variables;cppwait;tablewait;frame;key:Return;cppwait;tablewait;frame;tabledump", C + "/a.py", size="1400x800")
    dumped = [re.sub(r"blit-console-value-[0-9]+-[0-9]+", "blit-console-value", l) for l in out if l.startswith("blit-console-value")]
    t.check("a dict of columns", dumped[-1][:len("blit-console-value.csv 100000 rows 3 cols ',' | cursor 1,1 | cols a# bT c# | rows 1:1,x,0 2:2,y,1 3:3,,2 4:,,3 ")] if dumped else out[-4:],
            "blit-console-value.csv 100000 rows 3 cols ',' | cursor 1,1 | cols a# bT c# | rows 1:1,x,0 2:2,y,1 3:3,,2 4:,,3 ")


def test_a_busy_console(t):
    # Code for a console that does not read for a while (a busy machine; here
    # its Python is stopped): it runs once the console has read it. The Return
    # that runs it, in one read with the paste, would be a part of the paste:
    # the code left at the prompt. What is sent after it runs after it.
    setup(t)
    C, pid = t.path("busy"), t.path("busy/pid")
    t.write("busy/a.py", "# %%\nfirst = 6 * 7\nfor i in range(2):\n    first += i\n\n# %%\nprint('it is', first)\n")
    b = t.blit(C + "/a.py", size="1400x800")
    b("workdir:%s;command:Open the Python console;termwait:>>>;text:open('%s', 'w').write(str(__import__('os').getpid()));key:Return;termlast:>>>" % (C, pid))
    drive.wait_for(lambda: os.path.exists(pid) and read(t, "busy/pid"))
    python = int(read(t, "busy/pid"))

    def stopped(script, then):
        os.kill(python, signal.SIGSTOP)
        try:
            b(script + ";wait:600")
        finally:
            os.kill(python, signal.SIGCONT)
        return b(then)

    out = stopped("command:Show the Python console's variables", "cppwait;tablewait;frame;tabledump")
    t.check("asked for its names while it does not read", out[-1:], ["Variables: Python console (0) 0 rows 4 cols ',' | cursor 1,1 | cols nameT typeT shapeT valueT | rows"])
    run = "open:%s/a.py;command:Run the cell (# %%%%)" % C
    out = stopped("command:Close the tab;%s;%s" % (run, run), "command:Open the Python console;termwait:it is 43;termlast:>>>;termtext")
    t.check("two cells, a block and a line: each run, in their order", "it is 43" in out[-1] and out[-1].rstrip("|").endswith(">>>"), True)
    b.close()


def test_debugpy_value_as_a_table(t):
    # "Show the value at the cursor" with the program paused under debugpy:
    # the value written as CSV by the program, in the frame shown, and
    # opened in the table view (a list of records, an array of two
    # dimensions); t on a variable in the Debug tab does the same; one that
    # is no table, said. (Where python3 has debugpy and numpy.)
    setup(t)
    if not has_debugpy() or subprocess.run(["python3", "-c", "import numpy"], capture_output=True).returncode != 0:
        t.skip("no debugpy or numpy for python3")
    t.write("v/vals.py", "import numpy as np\nrows = [{'a': 1, 'b': 2.5}, {'a': 3, 'c': 'x'}]\narr = np.arange(6).reshape(2, 3)\nword = 'hi'\ndone = 1\n")
    V = t.path("v")
    start = "workdir:%s;break:5;debug:program=%s/vals.py;key:F5;debugwait:stopped;" % (V, V)
    out = t.once(start + "vim:2G0;command:Show the value at the cursor;debugwait:answers;tablewait;frame;tabledump;tabsdump", V + "/vals.py", size="1400x800")
    dumped = [re.sub(r"blit-value-[0-9]+-[0-9]+", "blit-value", l) for l in out if l.startswith("blit-value-")]
    t.check("a list of records: a column each key, its cells", dumped[-1] if dumped else out[-3:], "blit-value.csv 2 rows 3 cols ',' | cursor 1,1 | cols a# b. cT | rows 1:1,2.5, 2:3,,x")
    t.check("its tab, named by the expression", any("Value: rows" in l for l in out), True)
    out = t.once(start + "vim:3G0;command:Show the value at the cursor;debugwait:answers;tablewait;frame;tabledump", V + "/vals.py", size="1400x800")
    dumped = [re.sub(r"blit-value-[0-9]+-[0-9]+", "blit-value", l) for l in out if l.startswith("blit-value-")]
    t.check("an array: a column each of its columns", dumped[-1] if dumped else out[-3:], "blit-value.csv 2 rows 4 cols ',' | cursor 1,1 | cols index# 0# 1# 2# | rows 1:0,0,1,2 2:1,3,4,5")
    out = t.once(start + "vim:4G0;command:Show the value at the cursor;messagewait:not a table", V + "/vals.py", size="1400x800")
    t.check("a string: no table, said", any("word: TypeError: not a table: builtins.str" in l for l in out), True)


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
    time.sleep(1)  # (deliberate: a while in which an ended process must draw nothing)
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
    t.env["PYTHONPATH"] = "/opt/mine"  # (the login's there, as its profile would set it)
    b = t.blit(size="1400x800")
    b("workdir:ssh://box%s/proj;term;frame;termwait:$;text:echo $PYTHONPATH > path;key:Return;termlast:$" % T)
    for _ in range(100):
        if os.path.exists(T + "/proj/path") and os.path.getsize(T + "/proj/path"):
            break
        time.sleep(0.1)
    with open(T + "/proj/path") as f:
        path = f.read().strip().split(":")
    t.check("blit's folder put before the login's PYTHONPATH there, not in its place", (path[0], path[-1]), (T + "/.cache/blit/python", "/opt/mine"))
    out = b("text:echo plots=$BLIT_PLOTS;key:Return;termwait:plots=;termlast:$;termdump")
    far = sorted(glob.glob(T + "/.cache/blit/plots/*"))
    t.check("blit_mpl and a folder for the figures there", (os.path.isfile(T + "/.cache/blit/python/blit_mpl.py"), len(far)), (True, 1))
    t.check("given to the programs blit starts there", bool(far) and ("plots=" + far[0]) in "".join((out[-1] if out else "").split("|")), True)
    # (Two blits' folders on that path, this one's own from the environment
    # the stand-in ssh passes on: a library shown with is hooked, once.)
    os.makedirs(T + "/proj/hooked/PIL")
    with open(T + "/proj/hooked/PIL/__init__.py", "w"):
        pass
    with open(T + "/proj/hooked/PIL/ImageShow.py", "w") as f:
        f.write("class Viewer:\n    pass\n\n\nviewers = []\n\n\ndef register(viewer, order=1):\n    viewers.append(viewer)\n")
    with open(T + "/proj/hooked/ask.py", "w") as f:
        f.write("from PIL import ImageShow\nwith open('hooked/said', 'w') as f:\n    f.write('%d viewer' % len(ImageShow.viewers))\nprint('asked' + '.')\n")
    b("text:%s hooked/ask.py;key:Return;termwait:asked.;termlast:$" % py)
    said = ""
    if os.path.exists(T + "/proj/hooked/said"):
        with open(T + "/proj/hooked/said") as f:
            said = f.read()
    t.check("with another blit's folder on the path too: PIL hooked, and once", (len([d for d in path if d.endswith("/python")]), said), (2, "1 viewer"))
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


def test_a_live_figure_on_another_machine(t):
    # plt.show() there waits as it does here: the figure pans and zooms by
    # the process there, a click says its data tip, q lets the script end;
    # and one whose process is killed there is a picture from then on.
    import shutil
    import subprocess
    import time
    py = shutil.which("python3")
    if not py or subprocess.run([py, "-c", "import matplotlib"], capture_output=True).returncode != 0:
        t.skip("no matplotlib")
    T = t.path("there")
    os.makedirs(T + "/proj", exist_ok=True)
    with open(T + "/proj/fig.py", "w") as f:
        f.write("import os, sys\nimport matplotlib.pyplot as plt\nopen('pid', 'w').write(str(os.getpid()))\nfig, ax = plt.subplots()\nax.plot([0, 10], [0, 100])\n"
                "ax.set_xlim(0, 10)\nax.set_ylim(0, 100)\nax.set_title(sys.argv[1])\nplt.show()\nopen('done', 'w').close()\n")
    t.env["BLIT_SSH"] = os.path.join(t.here, "fake-ssh.sh")
    t.env["BLIT_FAKE_HOME"] = T
    t.env["BLIT_TERM_SHELL"] = "exec env PS1='$ ' %s -i +m" % ("/bin/dash" if t.mac else "/bin/sh")
    t.init("blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n")
    b = t.blit(size="1400x800")
    try:
        def until(script, good):
            got = b.last(script)
            for _ in range(150):
                if good(got):
                    break
                got = b.last("wait:100;" + script)  # (kept: a poll, matplotlib drawing it in its own time)
            return got
        b("workdir:ssh://box%s/proj;term;frame;termwait:$;text:%s fig.py line;key:Return;plotswait:1;termwait:live;frame;frame" % (T, py))
        t.check("shown, and live", b.last("plotsdump"), "1 plots >line*")
        axes = until("frame;plotsaxes", lambda a: re.match(r"axes 0 at [1-9]", a))
        m = re.match(r"axes 0 at (\d+),(\d+),(\d+),(\d+) x 0\.\.10 y 0\.\.100$", axes)
        t.check("its axes came with it", bool(m) or axes, True)
        x0, y0, x1, y1 = (int(g) for g in m.groups())
        cx, cy = (x0 + x1) // 2, (y0 + y1) // 2
        t.check("a click by its line's end: its data tip", b.last("click:%d,%d;release;frame" % (x1 - 2, y0 + 2)), "blit: Line 1: x=10, y=100 (point 2)")
        b("click:%d,%d;drag:%d,%d;release;frame" % (cx, cy, cx - (x1 - x0) // 10, cy))
        t.check("dragged: panned", until("frame;plotsaxes", lambda a: " x 1.0" in a or " x 0.9" in a).split(" y ")[-1].split(" ;")[0], "0..100")
        t.check("drawn again there", until("frame;plotsdump", lambda a: "@" in a) != "1 plots >line*", True)
        out = b("key:q;settle;plotsdump")
        t.check("q: let go", [re.sub(r"@\d+", "", l) for l in out], ["blit: The figure is let go", "1 plots >line"])
        for _ in range(100):
            if os.path.exists(T + "/proj/done"):
                break
            time.sleep(0.1)
        t.check("and the script there ends", os.path.exists(T + "/proj/done"), True)
        b("key:cmd+alt+Left;frame;termlast:$;text:%s fig.py two;key:Return;plotswait:2;termwait:live;frame;frame" % py)
        t.check("a second one, live", b.last("plotsdump").endswith(">two*"), True)
        with open(T + "/proj/pid") as f:
            os.kill(int(f.read()), 9)
        time.sleep(2.1)  # (kept: a figure's process is looked for every 2 seconds at most)
        until("frame;plotsaxes", lambda a: re.match(r"axes 0 at [1-9]", a))
        b("click:%d,%d;release;frame" % (cx, cy))
        t.check("its process killed there: a picture", until("frame;plotsdump", lambda a: not a.endswith("*")).endswith(">two"), True)
    finally:
        b.close()


def test_zoomed_out_without_end(t):
    # A logarithmic axis zoomed out until its limits are no numbers a figure
    # can have: it stays at the last that are, and still answers.
    import shutil
    import subprocess
    import time
    py = shutil.which("python3")
    if not py or subprocess.run([py, "-c", "import matplotlib"], capture_output=True).returncode != 0:
        t.skip("no matplotlib")
    t.write("p/fig.py", "import matplotlib.pyplot as plt\nfig, ax = plt.subplots()\nax.loglog([1, 10], [1, 100])\nax.set_xlim(1, 10)\nax.set_ylim(1, 100)\nax.set_title('log')\nplt.show()\nopen('done', 'w').close()\n")
    t.init("blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n")
    t.env["BLIT_TERM_SHELL"] = "exec env PS1='$ ' %s -i +m" % ("/bin/dash" if t.mac else "/bin/sh")
    p = t.path("p")
    b = t.blit(p + "/fig.py", size="1400x800")
    try:
        b("workdir:%s;term:%s;termlast:$;text:%s fig.py;key:Return;plotswait:1;termwait:live;frame;frame" % (p, p, py))
        axes = b.last("plotsaxes")
        for _ in range(100):
            if re.match(r"axes 0 at [1-9]", axes):
                break
            axes = b.last("wait:100;frame;plotsaxes")  # (kept: a poll, matplotlib drawing it in its own time)
        x0, y0, x1, y1 = (int(g) for g in re.match(r"axes 0 at (\d+),(\d+),(\d+),(\d+) ", axes).groups())
        out = b.last("mouse:%d,%d;%s;frame;plotsaxes" % ((x0 + x1) // 2, (y0 + y1) // 2, ";".join(["wheel:-1"] * 90)))
        t.check("its limits are numbers still", "inf" not in out and "nan" not in out and " 0.." not in out or out, True)
        # (A limit matplotlib refuses, written by hand: the thread goes on.)
        name = os.path.splitext(glob.glob(t.path("cache/plots/*/*.png"))[0])[0]
        with open(name + ".in", "a") as f:
            f.write("lim 0 inf nan 1 2\nlim x\n")
        b("click:%d,%d,2;frame" % ((x0 + x1) // 2, (y0 + y1) // 2))
        home = ""
        for _ in range(100):
            home = b.last("wait:100;frame;plotsaxes")  # (kept: a poll, matplotlib drawing it in its own time)
            if " x 1..10 y 1..100" in home:
                break
        t.check("home again", " x 1..10 y 1..100" in home or home, True)
        b("key:q;settle")
        for _ in range(100):
            if os.path.exists(t.path("p/done")):
                break
            time.sleep(0.1)
        t.check("and q ends the script", os.path.exists(t.path("p/done")), True)
    finally:
        b.close()


# A venv's stand-in Python that lists its packages as pip would (the rest
# as venv.sh's: its version when asked, python3 for anything else).
PIP_PYTHON = r"""#!/bin/sh
if [ "$1" = -c ]; then
    printf '3.12.1\n%s\n0\n' "$0"
    exit 0
fi
if [ "$1 $2 $3" = "-m pip list" ]; then
    echo '[{"name": "numpy", "version": "1.26.4"}, {"name": "Requests", "version": "2.31.0"}, {"name": "extra_thing", "version": "0.1"}]'
    exit 0
fi
exec python3 "$@"
"""


def test_packages_and_dependencies(t):
    # "Show the Python packages": the project's Python's (pip's list)
    # beside its lock file's pins, those that differ said; "Add the
    # import's package to the project": the import's distribution (cv2:
    # opencv-python), added the project's way (uv add, in a uv project).
    setup(t)
    t.write("pk/.venv/bin/python", PIP_PYTHON, 0o755)
    t.write("pk/.venv/pyvenv.cfg", "home = /usr/bin\n")
    t.write("pk/uv.lock", 'version = 1\n\n[[package]]\nname = "numpy"\nversion = "2.0.0"\n\n[[package]]\nname = "requests"\nversion = "2.31.0"\n\n[[package]]\nname = "rich"\nversion = "13.7.0"\n')
    t.write("pk/pyproject.toml", '[project]\nname = "pk"\n')
    a = t.write("pk/a.py", "import os\nimport cv2.data\n")
    t.write("bin/uv", '#!/bin/sh\necho "uv $*" >> %s\n' % t.path("uv.log"), 0o755)
    env = {"PATH": t.path("bin") + os.pathsep + os.environ["PATH"]}
    got = run(t, "workdir:%s;frame;pywait;command:Show the Python packages;settle;frame;pytools:packages" % t.path("pk"), a, env=env, keep=lambda l: not l.startswith("blit: "))
    check(t, "the packages, against uv.lock", got,
          "3 packages installed for pk · uv.lock: 1 differ | x: remove the package  i: install as locked  r: read again |  | package      installed     locked | extra_thing  0.1           - | numpy        1.26.4        2.0.0   differs | Requests     2.31.0        2.31.0 |  | Locked, not installed: rich 13.7.0")
    run(t, "workdir:%s;frame;pywait;vim:2G;command:Add the import's package to the project;buildwait" % t.path("pk"), a, env=env)
    t.check("uv add, its distribution's name", open(t.path("uv.log")).read(), "uv add opencv-python\n")
    # A namespace's package, by what is imported from it; one that is not known is not guessed at.
    a = t.write("pk/b.py", "from google.protobuf import message\nfrom google import (protobuf)\nfrom google import maps\n")
    os.remove(t.path("uv.log"))
    out = run(t, "workdir:%s;frame;pywait;vim:1G;command:Add the import's package to the project;buildwait;vim:2G;command:Add the import's package to the project;buildwait;vim:3G;command:Add the import's package to the project;buildwait" % t.path("pk"), a, env=env)
    t.check("a namespace's package", open(t.path("uv.log")).read(), "uv add protobuf\nuv add protobuf\n")
    t.check("not known: said", "Several packages share the name google: blit does not know which one has google.maps" in str(out), True)
    # A uv project by its build backend alone; and asked for while its Python
    # is still looked for, the package goes to that project, whatever is in
    # front by then.
    t.write("bin/uv", '#!/bin/sh\n[ "$1" = add ] && echo "$PWD: uv $*" >> %s\n' % t.path("uv.log"), 0o755)
    os.remove(t.path("uv.log"))
    venv(t, t.path("one/.venv"), "3.99.1", "2")
    venv(t, t.path("two/.venv"), "3.98.1")
    for n in ("one", "two"):
        t.write(n + "/pyproject.toml", '[project]\nname = "%s"\n\n[build-system]\nrequires = ["uv_build"]\nbuild-backend = "uv_build"\n' % n)
        t.write(n + "/a.py", "import rich\n")
    run(t, "frame;command:Add the import's package to the project;open:%s;frame;pywait;buildwait" % t.path("two/a.py"), t.path("one/a.py"), env=env)
    t.check("added to the project it was asked for", read(t, "uv.log").replace(os.path.realpath(t.dir), "@"), "@/one: uv add rich")


def test_a_wheel_built_and_shown(t):
    # "Build the Python package": uv build (a stand-in, making a wheel in
    # dist/), then what is in the wheel shown: its METADATA's name, version
    # and dependencies, and each file.
    setup(t)
    venv(t, t.path("wh/.venv"), "3.12.1")
    t.write("wh/pyproject.toml", '[project]\nname = "wh"\nversion = "0.1"\n')
    t.write("wh/uv.lock", "version = 1\n")
    a = t.write("wh/wh/__init__.py", "X = 1\n")
    t.write("bin/uv", r"""#!/bin/sh
[ "$1" = build ] || exit 1
mkdir -p dist
python3 - <<'END'
import zipfile
with zipfile.ZipFile("dist/wh-0.1-py3-none-any.whl", "w") as z:
    z.writestr("wh/__init__.py", "X = 1\n")
    z.writestr("wh-0.1.dist-info/METADATA", "Metadata-Version: 2.1\nName: wh\nVersion: 0.1\nRequires-Dist: numpy>=1.20\n\nA long description.\n")
END
echo built
""", 0o755)
    env = {"PATH": t.path("bin") + os.pathsep + os.environ["PATH"]}
    got = run(t, "workdir:%s;frame;pywait;command:Build the Python package;buildwait;settle;frame;pytools:wheel" % t.path("wh"), a, env=env, keep=lambda l: not l.startswith("blit: "))  # (the wheel found and read on workers)
    check(t, "built, and the wheel's contents", got.split(" ;; ")[-1], "wh-0.1-py3-none-any.whl | Name: wh | Version: 0.1 | Requires-Dist: numpy>=1.20 |  | 2 files, 98 bytes |         92  wh-0.1.dist-info/METADATA |          6  wh/__init__.py")


def test_a_pytest_fixture(t):
    # "Go to the pytest fixture": the name at the cursor, defined as a
    # fixture in the conftest.py above the test's folder.
    setup(t)
    t.write("fx/conftest.py", "import pytest\n\n\n@pytest.fixture\ndef db():\n    return {}\n")
    f = t.write("fx/tests/test_a.py", "def test_x(db, tmp_path):\n    assert db == {}\n")
    got = run(t, "workdir:%s;frame;vim:1G12|;command:Go to the pytest fixture;frame;statusdump" % t.path("fx"), f)
    check(t, "the conftest.py's fixture", got, "conftest.py | Ln 5, Col 1 Spaces: 4 LF Python")
    got = run(t, "workdir:%s;frame;vim:1G20|;command:Go to the pytest fixture" % t.path("fx"), f)
    check(t, "pytest's own, said", got, "blit: tmp_path is pytest's own fixture")


def test_notebook_outputs_stripped(t):
    # "Strip notebook outputs in commits": a git filter of blit's (no
    # nbstripout here), the commit without outputs, the file with them; and
    # python.strip_outputs: saved without them.
    setup(t)
    t.tool("git")
    nb = '{"cells": [{"cell_type": "code", "execution_count": 3, "metadata": {}, "outputs": [{"name": "stdout", "output_type": "stream", "text": ["hi\\n"]}], "source": ["print(\\"hi\\")"]}], "metadata": {}, "nbformat": 4, "nbformat_minor": 5}\n'
    p = t.path("nb")
    t.write("nb/n.ipynb", nb)
    g = lambda *a: subprocess.run(["git", "-C", p] + list(a), stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, env=dict(os.environ, GIT_CONFIG_GLOBAL="/dev/null")).stdout
    g("init", "-q")
    run(t, "workdir:%s;frame;gitwait;command:Strip notebook outputs in commits;messagewait:committed without their outputs" % p, t.path("nb/n.ipynb"), env={"BLIT_NO_NBSTRIPOUT": "1"})
    g("add", "n.ipynb")
    g("-c", "user.name=a", "-c", "user.email=a@example.invalid", "commit", "-q", "-m", "nb")
    import json as _json
    committed = _json.loads(g("show", "HEAD:n.ipynb"))["cells"][0]
    t.check("committed without outputs; the file keeps them", (committed["outputs"], committed["execution_count"], '"hi\\n"' in open(t.path("nb/n.ipynb")).read()), ([], None, True))
    # In a folder with a quote and a % in its name; and what git says when it cannot.
    q = t.path("it's 5%f")
    t.write("it's 5%f/n.ipynb", nb)
    g = lambda *a: subprocess.run(["git", "-C", q] + list(a), stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, env=dict(os.environ, GIT_CONFIG_GLOBAL="/dev/null")).stdout
    g("init", "-q")
    strip = "frame;gitwait;command:Strip notebook outputs in commits;messagewait:"
    t.write("it's 5%f/.git/config.lock", "")
    got = run(t, strip + "Cannot set the filter up", t.path("it's 5%f/n.ipynb"), env={"BLIT_NO_NBSTRIPOUT": "1"})
    t.check("why it could not", "could not lock config file" in got, True)
    os.remove(t.path("it's 5%f/.git/config.lock"))
    run(t, strip + "committed without their outputs", t.path("it's 5%f/n.ipynb"), env={"BLIT_NO_NBSTRIPOUT": "1"})
    g("add", "n.ipynb")
    t.check("a quote and a % in the folder's name", _json.loads(g("show", ":n.ipynb") or "{}").get("cells", [{}])[0].get("outputs"), [])
    run(t, "lua:blit.opt.python.strip_outputs = true;open:%s;mdwait;vim:1GA ;save" % t.path("nb/n.ipynb"))
    saved = _json.loads(open(t.path("nb/n.ipynb")).read())["cells"][0]
    t.check("python.strip_outputs: saved without them", (saved["outputs"], saved["execution_count"]), ([], None))


VALGRIND_XML = """<?xml version="1.0"?>
<valgrindoutput>
<error>
  <unique>0x1</unique>
  <kind>InvalidRead</kind>
  <what>Invalid read of size 4</what>
  <stack>
    <frame><ip>0x1</ip><obj>/lib/libc.so.6</obj><fn>memcpy</fn></frame>
    <frame><ip>0x2</ip><obj>@/vg/prog</obj><fn>main</fn><dir>@/vg</dir><file>main.c</file><line>7</line></frame>
  </stack>
  <auxwhat>Address 0x4a is 0 bytes inside a block of size 8 free&apos;d</auxwhat>
  <stack>
    <frame><ip>0x3</ip><obj>@/vg/prog</obj><fn>drop</fn><dir>@/vg</dir><file>main.c</file><line>3</line></frame>
  </stack>
</error>
</valgrindoutput>
"""


def test_packages_removed_and_installed(t):
    # In the Packages tab, x takes the package on the cursor's line out of the
    # project (asked first; one the lock file does not have only out of the
    # environment), i installs what is locked; the tab is read again after.
    setup(t)
    pk = t.path("pk")
    t.write("pk/list", '[{"name": "numpy", "version": "1.26.4"}, {"name": "Requests", "version": "2.31.0"}, {"name": "extra_thing", "version": "0.1"}]')
    t.write("pk/.venv/bin/python", PIP_PYTHON.replace("echo '[{\"name\": \"numpy\", \"version\": \"1.26.4\"}, {\"name\": \"Requests\", \"version\": \"2.31.0\"}, {\"name\": \"extra_thing\", \"version\": \"0.1\"}]'", "cat %s/list" % pk).replace('if [ "$1 $2 $3" = "-m pip list" ]', 'case "$1 $2 $3" in "-m pip uninstall") echo "pip $*" >> %s/log; exit 0;; "-m pip --version") exit 0;; esac\nif [ "$1 $2 $3" = "-m pip list" ]' % pk), 0o755)
    t.write("pk/.venv/pyvenv.cfg", "home = /usr/bin\n")
    t.write("pk/uv.lock", 'version = 1\n\n[[package]]\nname = "numpy"\nversion = "2.0.0"\n\n[[package]]\nname = "requests"\nversion = "2.31.0"\n')
    t.write("pk/pyproject.toml", '[project]\nname = "pk"\n')
    a = t.write("pk/a.py", "import os\n")
    now = '[{"name": "numpy", "version": "2.0.0"}, {"name": "Requests", "version": "2.31.0"}]'
    t.write("bin/uv", "#!/bin/sh\necho \"uv $*\" >> %s/log\n[ \"$1\" != sync ] || echo '%s' > %s/list\n" % (pk, now, pk), 0o755)
    env = {"PATH": t.path("bin") + os.pathsep + os.environ["PATH"]}
    show = "workdir:%s;frame;pywait;command:Show the Python packages;settle;frame;" % pk
    on = lambda n: "lua:blit.set_cursor(%d, 1);frame;" % n
    out = run(t, show + on(1) + "key:x;settle;" + on(7) + "answer:no;key:x;settle;asked;answer:yes;key:x;buildwait;settle;" + on(5) + "command:Remove the Python package;buildwait;settle;frame", a, env=env)
    t.check("no package on the line: said", "Put the cursor on a package's line first" in str(out), True)
    t.check("asked first, and no is no", "Remove Requests from pk?" in str(out), True)
    t.check("each its way", read(t, "pk/log"), "uv remove Requests ;; pip -m pip uninstall -y extra_thing")
    os.remove(t.path("pk/log"))
    got = run(t, show + "key:i;buildwait;pywait;settle;frame;pytools:packages", a, env=env, keep=lambda l: "installed for" in l)
    t.check("as locked", read(t, "pk/log"), "uv sync --frozen --inexact")
    t.check("read again", "2 packages installed for pk \u00b7 uv.lock: as locked |" in str(got), True)
    os.remove(t.path("pk/uv.lock"))
    t.write("pk/pyproject.toml", '[project]\nname = "pk"\n')
    out = run(t, show + "command:Install the locked Python packages;buildwait;settle;frame", a, env=env)
    t.check("no lock file: said", "pk has no lock file" in str(out), True)


def test_valgrind(t):
    # "Run under Valgrind": the program the Debug tab would start, under
    # valgrind (a stand-in here, writing its XML report), its errors as
    # problems, at the first frame in a file of the project's.
    setup(t)
    t.write("vg/main.c", "int main(void) {\n\n\n\n\n\n  return 0;\n}\n")
    prog = t.write("vg/prog", "#!/bin/sh\nexit 0\n", 0o755)
    t.write("vg-report.xml", VALGRIND_XML.replace("@", t.dir))
    t.write("bin/valgrind", '#!/bin/sh\nfor a; do case "$a" in --xml-file=*) cp %s "${a#--xml-file=}";; esac; done\n' % t.path("vg-report.xml"), 0o755)
    env = {"PATH": t.path("bin") + os.pathsep + os.environ["PATH"]}
    got = run(t, "workdir:%s;frame;debug:program=%s;command:Run the program under Valgrind's memcheck;buildwait;settle;frame;pytools:valgrind;problemsdump" % (t.path("vg"), prog), t.path("vg/main.c"), env=env, keep=lambda l: not l.startswith("blit: "))
    check(t, "the report's error, in main.c", got, "1 errors ;; button: ▶ Run the file | Valgrind 1 | file main.c | >▸E 7 Invalid read of size 4 (in main)")
    # Another of its tools, chosen: its own flags, its own group beside memcheck's.
    t.write("bin/valgrind", '#!/bin/sh\necho "$1 $2" >> %s\nfor a; do case "$a" in --xml-file=*) cp %s "${a#--xml-file=}";; esac; done\n' % (t.path("vg.log"), t.path("vg-report.xml")), 0o755)
    got = run(t, "workdir:%s;frame;debug:program=%s;command:Run the program under Valgrind's memcheck;buildwait;settle;command:Run the program under a Valgrind tool\u2026;text:helgr;key:Return;buildwait;settle;frame;problemsdump" % (t.path("vg"), prog), t.path("vg/main.c"), env=env)
    t.check("the tools asked for", read(t, "vg.log"), "--tool=memcheck --leak-check=full ;; --tool=helgrind --xml=yes")
    t.check("each its own errors", ["Valgrind 1" in str(got), "Valgrind's helgrind 1" in str(got)], [True, True])


def test_toml_schemas(t):
    # taplo (a stand-in: the fake language server, under its name) is told
    # to check pyproject.toml against its schema, from SchemaStore.
    fake = os.path.join(os.path.dirname(t.binary), "blit_fakelsp")
    if not os.access(fake, os.X_OK):
        t.skip("no %s" % fake)
    setup(t)
    t.write("bin/taplo", '#!/bin/sh\nexec %s --section evenBetterToml.schema.enabled --section evenBetterToml.schema.associations --configured %s\n' % (fake, t.path("configured")), 0o755)
    f = t.write("tm/pyproject.toml", '[project]\nname = "tm"\n')
    init = t.write("lsp.lua", "blit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\n")
    run(t, "workdir:%s;frame;lspsettle;filewait:%s|pyproject.json" % (t.path("tm"), t.path("configured")), f, env={"PATH": t.path("bin") + os.pathsep + os.environ["PATH"]}, init=init)
    got = configured(t, 2)
    check(t, "the schema of pyproject.toml, SchemaStore's", got.split(" ;; ")[0] + " ;; " + ("pyproject.json" in got and "yes" or got), "evenBetterToml.schema.enabled = true ;; yes")


def test_python_import_graph(t):
    # "Show the Python import graph": the project's modules and imports
    # (arch_deps' Python imports), a cycle, and .importlinter's contracts:
    # a lower layer importing a higher one, an error in Problems.
    setup(t)
    t.write("g/shop/__init__.py", "")
    t.write("g/shop/api.py", "from shop import domain\n")
    t.write("g/shop/domain.py", "import shop.db\n")
    t.write("g/shop/db.py", "x = 1\nfrom shop import domain\n")
    t.write("g/.importlinter", "[importlinter]\nroot_package = shop\n\n[importlinter:contract:one]\nname = Layered\ntype = layers\nlayers =\n    shop.api\n    shop.domain\n    shop.db\n")
    got = t.once("workdir:%s;frame;command:Show the Python import graph;settle;frame;diagramwait;diagramtab;key:t;settle;frame;docdump:40;problemsdump;statusdump" % t.path("g"), t.path("g/shop/api.py"))
    j = re.sub(r"\s+", " ", " / ".join(got))
    t.check("said", "4 Python modules, 1 import cycle, 1 import breaks a contract" in j, True)
    t.check("a diagram tab, painted", "tab Python imports" in j and "diagram painted" in j, True)
    t.check("the cycle's modules, said", "shop.db: imports 2, imported by 1 \u00b7 in a cycle" in j and "shop.domain: imports 1, imported by 2 \u00b7 in a cycle" in j, True)
    t.check("the cycle in its tables (t)", "shop.db, shop.domain" in j, True)
    t.check("what to cut in it", "cut shop.db → shop.domain at shop/db.py:2" in j, True)
    t.check("the contract, broken", "Layered (layers): broken by 1" in j, True)
    t.check("in Problems", "contract \"Layered\" forbids" in j or "shop.db imports shop.domain" in j, True)
    # The import the team accepted: shown so, and no error.
    with open(t.path("g/.importlinter"), "a") as f:
        f.write("ignore_imports =\n    shop.db -> shop.domain\n")
    got = t.once("workdir:%s;frame;command:Show the Python import graph;settle;frame;diagramwait;diagramtab;key:t;settle;frame;docdump:40;problemsdump;statusdump" % t.path("g"), t.path("g/shop/api.py"))
    j = re.sub(r"\s+", " ", " / ".join(got))
    t.check("ignore_imports: accepted", "0 imports break contracts, 1 accepted" in j and "Layered (layers): kept, 1 accepted" in j and "accepted (ignore_imports): shop.db imports shop.domain" in j, True)
    t.check("and not in Problems", "\"Layered\" forbids" in j, False)


def test_regex_tester(t):
    # "Try a regular expression (Python's re)…": the file in front, Python's
    # own re, each match's line and groups.
    setup(t)
    f = t.write("rx/conf.ini", "alpha=1\n# none here\nbeta=22\n")
    got = t.once("workdir:%s;frame;command:Try a regular expression (Python's re)…;text:(?P<key>\\w+)=(\\d+);key:Return;settle;frame;docdump:20;statusdump" % t.path("rx"), f)
    j = " / ".join(got)
    t.check("said", "2 matches" in j, True)
    t.check("the page: lines and groups", "alpha=1" in j and "beta" in j and "22" in j and "key" in j, True)
    got = t.once("workdir:%s;frame;command:Try a regular expression (Python's re)…;text:(a;key:Return;settle;frame;finddump" % t.path("rx"), f)
    t.check("a pattern that will not compile, said under it", "does not compile: missing )" in " / ".join(got), True)


def test_known_vulnerable_packages(t):
    # pip-audit over the requirements file (a stand-in printing what
    # pip-audit 2.9 printed for these pins, cut down: tests/vulnscan), each
    # advisory a Problems row at the line that names its package, and the
    # page; neither tool installed: said how to get one.
    t.init(INIT)
    here = os.path.dirname(os.path.abspath(__file__))
    fixture = os.path.join(here, "..", "vulnscan")
    with open(os.path.join(fixture, "requirements.txt")) as f:
        t.write("va/requirements.txt", f.read())
    t.write("bin/pip-audit", '#!/bin/sh\necho "$*" >> "%s"\ncase "$*" in *--disable-pip*) cat "%s"; exit 1 ;; esac\nexit 2\n' % (t.path("pa.log"), os.path.join(fixture, "pip-audit.json")), 0o755)
    t.write("bin/git", "#!/bin/sh\nexit 1\n", 0o755)  # (not a repository: the folder worked in)
    env = {"PATH": t.path("bin") + ":/usr/bin:/bin"}
    P = t.path("va")
    out = t.once("workdir:%s;frame;command:Check the packages for known vulnerabilities;messagewait:advisories;settle;problemsdump;docdump:8" % P, P + "/requirements.txt", env=env)
    t.check("said", [l for l in out if l.startswith("blit: 4")], ["blit: 4 advisories in 3 packages (pip-audit): see Problems"])
    rows = [l for l in out if l.startswith("button:")][-1:]
    t.check("each at its package's line", rows[0].split("| file ")[-1][:120] if rows else out,
            "requirements.txt | >W 2 jinja2 2.10: PYSEC-2021-66 (CVE-2020-28493), This affects the package jinja2 from 0.0.0 and before 2.11.3"[:120])
    t.check("the page", [l.lstrip("> |") for l in out if l.lstrip("> |").startswith(("# Known", "Checked by", "4 advisories"))][:3],
            ["# Known-vulnerable packages", "Checked by pip-audit (requirements.txt).", "4 advisories in 3 packages."])
    t.check("pip-audit given the pinned file as it is", open(t.path("pa.log")).read().split("\n")[0], "-f json --progress-spinner off --no-deps --disable-pip -r requirements.txt")
    os.remove(t.path("bin/pip-audit"))
    out = t.once("workdir:%s;frame;command:Check the packages for known vulnerabilities;messagewait:installed" % P, P + "/requirements.txt", env=env)
    t.check("neither installed", [l for l in out if l.startswith("blit: Neither")],
            ["blit: Neither osv-scanner nor pip-audit is installed (brew install osv-scanner, or pip install pip-audit for Python's packages)"])


def test_cython_is_the_projects(t):
    # cython -a by the project's own environment (its cython beside its
    # Python), once the folder is trusted; until then the PATH's. Run in
    # blit's own folder, so a module beside the .pyx is not what it imports.
    setup(t)
    P = t.path("c")
    venv(t, P + "/.venv", "3.99.1")
    fake = '#!/bin/sh\necho "%s in $PWD" >>"' + t.path("cythons") + '"\nwhile [ $# -gt 1 ]; do [ "$1" = -o ] && echo "<pre>nothing</pre>" >"${2%%.c}.html"; shift; done\n'
    t.write("c/.venv/bin/cython", fake % "the project's", mode=0o755)
    t.write("bin/cython", fake % "the PATH's", mode=0o755)
    x = t.write("c/fast.pyx", "def f(int x):\n    return x\n")
    env = {"PATH": t.path("bin") + os.pathsep + os.environ["PATH"]}
    go = "workdir:%s;frame;command:Annotate the Cython file (cython -a);messagewait:every line is C" % P
    for trusted, whose in (("0", "the project's"), (None, "the PATH's")):
        got = run(t, go, x, env=dict(env, BLIT_TRUST_PROJECTS=trusted))
        t.check("trusted: annotated" if trusted else "not trusted: too", "fast.pyx: every line is C" in got or got, True)
        with open(t.path("cythons")) as f:
            who, where = f.read().splitlines()[-1].split(" in ")
        t.check("by %s, not in the project's folder" % whose, [who, where.startswith(t.path("cache") + "/")], [whose, True])
