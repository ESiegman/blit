"""A Python project's environment checked ("Check the Python environment",
src/app/apppyenv.cpp): each fault planted in a real environment, made by
python3 -m venv and by uv, and named: a wheel for another Python or another
machine, a module that hides Python's own or a package's, an editable
install whose source has moved, or is another copy of the project. Then an
import's time as a flame graph ("Time a Python import…"), and the project's
types checked by the checker it is set up for, here (stand-ins for ty and
mypy, printing what they print) and as its language server
(tests/fake_lsp.cpp, asking for what ty asks).
"""

import json
import os
import re
import shutil
import subprocess
import sys
import zipfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import drive  # noqa: E402

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\n"


def venv(t, where, *more):
    """A real virtual environment, with no pip: its site-packages."""
    t.tool("python3")
    r = subprocess.run(["python3", "-m", "venv", "--without-pip", *more, t.path(where, ".venv")], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if r.returncode:
        t.skip("python3 -m venv: " + r.stdout.strip().split("\n")[-1])
    return site(t, where)


def site(t, where):
    return subprocess.run([t.path(where, ".venv/bin/python"), "-c", "import sysconfig; print(sysconfig.get_path('purelib'))"], stdout=subprocess.PIPE, text=True, check=True).stdout.strip()


def install(where, name, version, files, tag="py3-none-any", source=None):
    """A package as an installer leaves it (source: the folder it is an editable install of)."""
    info = os.path.join(where, "%s-%s.dist-info" % (name, version))
    os.makedirs(info)
    files = dict(files)
    if source:
        files["_%s.pth" % name] = source + "/src\n"
        with open(os.path.join(info, "direct_url.json"), "w") as f:
            json.dump({"url": "file://" + source, "dir_info": {"editable": True}}, f)
    record = []
    for rel, text in files.items():
        full = os.path.join(where, rel)
        os.makedirs(os.path.dirname(full), exist_ok=True)
        with open(full, "w") as f:
            f.write(text)
        record.append("%s,sha256=%s%d,%d" % (rel, name, len(text), len(text)))
    for rel, text in (("METADATA", "Metadata-Version: 2.1\nName: %s\nVersion: %s\n" % (name, version)), ("WHEEL", "Wheel-Version: 1.0\nTag: %s\n" % tag), ("RECORD", "\n".join(record) + "\n")):
        with open(os.path.join(info, rel), "w") as f:
            f.write(text)


def source(t, where, name):
    t.write(where + "/pyproject.toml", '[project]\nname = "%s"\nversion = "1"\n\n[build-system]\nrequires = ["uv_build"]\nbuild-backend = "uv_build"\n' % name)
    t.write(where + "/src/%s/__init__.py" % name, "")


def checked(t, where, front, until=" in the Python environment: see"):
    """What Problems has of the environment, a line each ("E FILE:LINE MESSAGE"), and what was said."""
    out = t.once("workdir:%s;frame;pywait;command:Check the Python environment;messagewait:%s;settle;frame;problemsdump;docdump:60;statusdump" % (t.path(where), until), t.path(where, front), size="1600x1000", env={"PYTHONPATH": ""})
    return " / ".join(out).replace(os.path.realpath(t.dir), "@").replace(t.dir, "@")


def test_plain_venv(t):
    t.init(INIT)
    sp = venv(t, "p")
    t.write("p/app.py", "import yaml\n")
    install(sp, "six", "1.0", {"six.py": "x = 1\n"})
    t.check("a sound one, said", "The Python environment is sound: 1 package" in checked(t, "p", "app.py", "is sound"), True)

    install(sp, "fast", "2.0", {"fast/__init__.py": ""}, tag="cp39-cp39-any")
    install(sp, "PyYAML", "6.0", {"yaml/__init__.py": ""})
    install(sp, "one", "1", {"both/__init__.py": "a = 1\n"})
    install(sp, "other", "1", {"both/__init__.py": "a = 100\n"})
    t.write("p/random.py", "x = 1\n")
    t.write("p/tools/yaml.py", "x = 1\n")
    t.write("p/tools/run.py", 'if __name__ == "__main__":\n    pass\n')
    source(t, "p/libs/moved", "moved")
    install(sp, "moved", "1", {}, source=t.path("p/moved"))
    source(t, "elsewhere/mine", "mine")
    source(t, "p/libs/mine", "mine")
    install(sp, "mine", "1", {}, source=t.path("elsewhere/mine"))
    got = checked(t, "p", "app.py")
    t.check("how many", "6 faults in the Python environment: see Problems" in got, True)
    t.check("a wheel for another Python", "fast 2.0 is built for CPython 3.9 (cp39-cp39-any); this is CPython 3" in got, True)
    t.check("and pip's way to put it right", re.search(r"/\.venv/bin/python\S* -m pip install --force-reinstall --no-cache-dir fast==2.0", got) is not None, True)
    t.check("a module that hides Python's own", "random.py hides Python's own random" in got, True)
    t.check("one that hides a package's, where a program is run from", "tools/yaml.py hides yaml of the package PyYAML" in got, True)
    t.check("two packages that write one file", "one and other both install both/__init__.py" in got, True)
    t.check("an editable install whose source has moved", "moved is installed from @/p/moved, which is not there any more" in got, True)
    t.check("and where it is now", "-m pip install -e @/p/libs/moved" in got, True)
    t.check("an editable install of another copy", "mine is installed from @/elsewhere/mine, not from libs/mine in this project" in got, True)
    t.check("on a page", "Built for another Python or system" in got and "Modules that hide others" in got, True)


def test_its_python_gone(t):
    # The interpreter an environment was made from taken away: python3 is
    # used instead, and says so.
    t.init(INIT)
    venv(t, "p")
    t.write("p/app.py", "x = 1\n")
    for n in os.listdir(t.path("p/.venv/bin")):
        if n.startswith("python"):
            os.remove(t.path("p/.venv/bin", n))
    os.symlink("/nowhere/bin/python3", t.path("p/.venv/bin/python"))
    t.check("said", "its Python is gone (it was made from the one in " in checked(t, "p", "app.py"), True)


def test_uv(t):
    # The same faults made by uv itself: a wheel for another machine and
    # Python put in with --python-platform, a package installed editable
    # and then moved.
    t.tool("python3")
    t.tool("uv")
    t.init(INIT)
    env = dict(os.environ, UV_CACHE_DIR=t.path("uvcache"), UV_OFFLINE="1", UV_NO_CONFIG="1")
    P = t.path("p")
    source(t, "p/lib", "movedlib")
    t.write("p/app.py", "x = 1\n")
    whl = t.path("fast-2.0-cp39-cp39-manylinux_2_17_aarch64.whl")
    with zipfile.ZipFile(whl, "w") as z:
        z.writestr("fast/__init__.py", "")
        z.writestr("fast/_c.cpython-39-aarch64-linux-gnu.so", "")
        z.writestr("fast-2.0.dist-info/METADATA", "Metadata-Version: 2.1\nName: fast\nVersion: 2.0\n")
        z.writestr("fast-2.0.dist-info/WHEEL", "Wheel-Version: 1.0\nGenerator: x\nRoot-Is-Purelib: false\nTag: cp39-cp39-manylinux_2_17_aarch64\n")
        z.writestr("fast-2.0.dist-info/RECORD", "fast/__init__.py,,\nfast/_c.cpython-39-aarch64-linux-gnu.so,,\nfast-2.0.dist-info/METADATA,,\nfast-2.0.dist-info/WHEEL,,\nfast-2.0.dist-info/RECORD,,\n")

    def uv(*args):
        r = subprocess.run(["uv", *args], cwd=P, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        if r.returncode:
            t.skip("uv %s: %s" % (args[0], r.stdout.strip().split("\n")[-1]))

    uv("venv", "--python", shutil.which("python3"), ".venv")
    uv("pip", "install", "--no-deps", "--python-version", "3.9", "--python-platform", "aarch64-manylinux_2_28", whl)
    uv("pip", "install", "-e", "lib")
    os.rename(P + "/lib", P + "/library")
    t.write("p/typing.py", "x = 1\n")
    got = checked(t, "p", "app.py")
    t.check("how many", "3 faults in the Python environment: see Problems" in got, True)
    t.check("a wheel for another Python and machine", "fast 2.0 is built for " in got and "cp39-cp39-manylinux_2_17_aarch64" in got.replace("\\", ""), True)
    t.check("uv's way to put it right", re.search(r"uv pip install --python \S+ --reinstall fast==2.0", got) is not None, True)
    t.check("an editable install whose source has moved", "movedlib is installed from @/p/lib, which is not there any more" in got, True)
    t.check("and where it is now", re.search(r"uv pip install --python \S+ -e @/p/library", got) is not None, True)
    t.check("a module that hides Python's own", "typing.py hides Python's own typing" in got, True)


def test_import_time(t):
    # The import on the cursor's line, offered; each module under the one
    # that imported it; one that fails part way.
    t.init(INIT)
    venv(t, "p")
    t.write("p/app.py", "import slowpkg\n")
    t.write("p/slowpkg/__init__.py", "import time\ntime.sleep(0.05)\nfrom slowpkg import deep\n")
    t.write("p/slowpkg/deep.py", "import time\ntime.sleep(0.3)\n")
    t.write("p/broken.py", "import slowpkg\nimport nosuchmodule\n")
    script = "workdir:%s;frame;pywait;command:Time a Python import…;%skey:Return;%s;settle;frame;profdump;statusdump"
    got = " / ".join(t.once(script % (t.path("p"), "", "messagewait:took"), t.path("p/app.py"), size="1600x900"))
    t.check("the import's module, by importtime", "slowpkg (imports) by python -X importtime" in got, True)
    t.check("what took it, the heaviest first", re.search(r"over 10%: slowpkg\.deep@deep\.py( slowpkg@__init__\.py)?;", got) is not None, True)
    got = " / ".join(t.once(script % (t.path("p"), "key:cmd+a;text:broken;", "messagewait:stopped"), t.path("p/app.py"), size="1600x900"))
    t.check("one that fails, said", "Importing broken stopped part way: ModuleNotFoundError: No module named 'nosuchmodule'" in got, True)
    t.check("and what it did import shown", "slowpkg.deep" in got, True)


TOOL = """#!/bin/sh
echo "$(basename "$0") $*" >>"%s"
cat <<'END'
%s
END
exit 1
"""


def test_types(t):
    t.init(INIT)
    venv(t, "p")
    log = t.path("ran")
    t.write("p/a.py", "import nosuch\n\n\nf(1)\n")
    t.write("p/.venv/bin/ty", TOOL % (log, "a.py:1:8: error[import-not-found] Cannot resolve imported module `nosuch`\nFound 1 diagnostic"), 0o755)
    t.write("p/.venv/bin/mypy", TOOL % (log, 'a.py:4:3: error: Argument 1 to "f" has incompatible type "int"; expected "str"  [arg-type]'), 0o755)
    script = "workdir:%s;frame;pywait;command:Check the project's types;settle;buildwait;settle;frame;problemsdump" % t.path("p")

    def ran():
        with open(log) as f:
            said = re.sub(r"\S*/\.venv/bin/python\S*", "PYTHON", f.read()).strip()
        os.remove(log)
        return said

    got = " / ".join(t.once(script, t.path("p/a.py")))
    t.check("the first there is: ty", ran(), "ty check --output-format concise --python PYTHON")
    t.check("its problems", "Cannot resolve imported module `nosuch`" in got, True)
    t.write("p/pyproject.toml", '[project]\nname = "p"\n\n[tool.typos]\nx = 1\n\n[tool.mypy]\nstrict = true\n')
    got = " / ".join(t.once(script, t.path("p/a.py")))
    t.check("the one the project is set up for: mypy", ran(), "mypy --show-column-numbers --show-error-codes --no-pretty --python-executable PYTHON .")
    t.check("its problems too", 'Argument 1 to "f" has incompatible type' in got, True)


def test_each_type_checker(t):
    # A project set up for two: both run, one after the other, the second
    # whatever the first found, and the problems of both are listed.
    t.init(INIT)
    venv(t, "p")
    log = t.path("ran")
    t.write("p/a.py", "import nosuch\n\n\nf(1)\n")
    a = t.path("p/a.py")
    MYPY = 'a.py:4:3: error: Argument 1 to "f" has incompatible type "int"; expected "str"  [arg-type]'
    PYRIGHT = a + '\n  %s:1:8 - error: Import "nosuch" could not be resolved (reportMissingImports)\n1 error, 0 warnings, 0 informations' % a
    TY = "a.py:1:8: error[unresolved-import] Cannot resolve imported module `nosuch`\nFound 1 diagnostic"
    for name, said in (("ty", TY), ("mypy", MYPY), ("pyright", PYRIGHT)):
        t.write("p/.venv/bin/" + name, TOOL % (log, said), 0o755)
    script = "workdir:%s;frame;pywait;command:Check the project's types;settle;buildwait;settle;frame;problemsdump;toastdump" % t.path("p")

    def ran():
        with open(log) as f:
            said = [l.split()[0] for l in f.read().splitlines() if l.strip()]
        os.remove(log)
        return said

    def found(got):
        return [w for w in ("has incompatible type", 'Import "nosuch" could not be resolved', "Cannot resolve imported module `nosuch`") if w in got]

    t.write("p/mypy.ini", "[mypy]\nstrict = True\n")
    t.write("p/pyproject.toml", '[project]\nname = "p"\n\n[tool.pyright]\nstrict = ["."]\n')
    got = " / ".join(t.once(script, a))
    t.check("mypy and pyright", (ran(), found(got)), (["mypy", "pyright"], ["has incompatible type", 'Import "nosuch" could not be resolved']))
    t.write("p/pyproject.toml", '[project]\nname = "p"\n\n[tool.ty.src]\nroot = "."\n\n[tool.mypy]\nstrict = true\n')
    got = " / ".join(t.once(script, a))
    t.check("mypy, by its file and its table, and ty", (ran(), found(got)), (["ty", "mypy"], ["has incompatible type", "Cannot resolve imported module `nosuch`"]))
    os.remove(t.path("p/.venv/bin/ty"))
    bare = t.path("bare")
    subprocess.run(["sh", "-c", '. "$1/without.sh" && without "$2" ty', "sh", t.here, bare], check=True)
    t.env["PATH"] = bare
    got = " / ".join(t.once(script, a))
    t.check("one of them not installed: said, and the other runs", (ran(), "The project is checked by ty, which is not installed" in got, found(got)), (["mypy"], True, ["has incompatible type"]))


def test_ty_serves(t):
    # Two servers installed: the first of blit's list; in a project with a
    # [tool.ty], ty, told the project's Python its own way.
    venv(t, "p")
    fake = os.path.join(os.path.dirname(t.binary), "blit_fakelsp")
    if not os.path.exists(fake):
        t.skip("no fake language server built")
    for name, asks in (("ty", "--once "), ("basedpyright-langserver", "")):
        t.write("bin/" + name, '#!/bin/sh\necho "%s $1" >>"%s"\nexec %s %s--section ty.configuration.environment.python --configured "%s"\n' % (name, t.path("began"), fake, asks, t.path("configured")), 0o755)
    init = t.write("lsp.lua", "blit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\nblit.opt.lsp.servers.pyright = { enabled = false }\nblit.opt.lsp.servers.ruff = { enabled = false }\n")
    env = {"PATH": t.path("bin") + os.pathsep + os.environ["PATH"], "BLIT_INIT": init}
    t.write("p/pyproject.toml", '[project]\nname = "p"\n')
    t.write("p/a.py", "x = 1\n")
    script = "workdir:%s;frame;lspsettle;pywait;frame;lspsettle;filewait:%s|.venv/bin/python;settle" % (t.path("p"), t.path("configured"))

    def began():
        with open(t.path("began")) as f:
            return f.read().split("\n")[0]

    t.once(script, t.path("p/a.py"), env=env)
    t.check("a project that says nothing: the first installed", began(), "basedpyright-langserver --stdio")
    os.remove(t.path("began"))
    os.remove(t.path("configured"))
    t.write("p/pyproject.toml", '[project]\nname = "p"\n\n[tool.ty.rules]\nx = "warn"\n')
    # (Its Python found only after ty has started, which reads its settings
    # no second time: started again.)
    os.rename(t.path("p/.venv/bin/python"), t.path("p/.venv/bin/python-itself"))
    t.write("p/.venv/bin/python", '#!/bin/sh\nsleep 2\nexec "${0}-itself" "$@"\n', 0o755)
    t.once(script, t.path("p/a.py"), env=env)
    t.check("one set up for ty: ty", began(), "ty server")
    with open(t.path("configured")) as f:
        got = f.read().replace(t.dir, "@").replace("python-itself", "python").splitlines()
    t.check("given the project's Python, once it is known", " ;; ".join(got), 'ty.configuration.environment.python = null ;; ty.configuration.environment.python = "@/p/.venv/bin/python"')
