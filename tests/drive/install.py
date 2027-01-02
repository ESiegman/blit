"""Installing what a feature found missing (install.cpp, appinstall.cpp):
offered with an Install button on the message that says it is missing and
by "Install a missing program…"; the machine asked what it installs with
and whether its lists have the package, the owner asked with where it
comes from and how big it is; then run, sudo's password typed into blit's
box where sudo asks for one. Here the package manager, sudo and uv are
stand-ins (each logs its words), and the machine says it is Ubuntu
(BLIT_OS_RELEASE), so that nothing is installed for real.
"""

import os
import shutil
import subprocess
import sys
import time
import zipfile

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"

LOG = 'echo "$(basename "$0") $*" >> "$INSTALL_LOG"\n'
APT_CACHE = "#!/bin/sh\n" + LOG + """case "$1" in
  show) for p in "$@"; do case $p in hunspell|hunspell-en-us|python3-venv|ninja-build) echo "Package: $p"; echo "Size: 250000";; esac; done;;
  policy) echo "  Candidate: 1.7"; echo "     500 http://archive.example.org/ubuntu noble/main amd64 Packages";;
esac
"""
APT_GET = "#!/bin/sh\n" + LOG + """case "$1" in
  --print-uris) echo "'http://archive.example.org/h.deb' h.deb 250000 MD5Sum:0"; echo "'http://archive.example.org/e.deb' e.deb 500000 MD5Sum:0"; echo "'http://archive.example.org/d.deb' d.deb 50000 MD5Sum:0";;
  *) [ "$(id -u)" = 0 ] || [ -n "$FAKE_ROOT" ] || { echo "E: Could not open lock file - are you root?"; exit 100; }; echo "Setting up $3 ...";;
esac
"""
# sudo: asks a password (-n fails); -S reads it from its input, "pw" right.
SUDO = "#!/bin/sh\n" + LOG + """[ "$1" = -n ] && exit 1
while [ $# -gt 0 ]; do case $1 in -k|-S) shift;; -p) shift 2;; *) break;; esac; done
read -r pw
[ "$pw" = pw ] || { echo "Sorry, try again."; echo "sudo: 1 incorrect password attempt"; exit 1; }
FAKE_ROOT=1 exec "$@"
"""
UV = "#!/bin/sh\n" + LOG
OS_RELEASE = 'PRETTY_NAME="Ubuntu 24.04.5 LTS"\nNAME="Ubuntu"\nID=ubuntu\nID_LIKE=debian\n'


def setup(t, tools=("apt-get", "apt-cache", "sudo")):
    for name, text in (("apt-get", APT_GET), ("apt-cache", APT_CACHE), ("sudo", SUDO), ("uv", UV)):
        if name in tools:
            t.write("bin/" + name, text, 0o755)
    t.write("os-release", OS_RELEASE)
    t.init(INIT)
    t.env.update({"PATH": t.path("bin") + ":/usr/bin:/bin", "INSTALL_LOG": t.path("log"), "BLIT_OS_RELEASE": t.path("os-release"),
                  "BLIT_INSTALL_MANAGERS": "apt-get uv"})  # (only the stand-ins: not this machine's own brew or pacman)


def run(t, script, *files, **kw):
    return " ;; ".join(l.replace(t.dir, "@") for l in t.once(script, *files, size="1400x900", **kw) if not l.startswith("["))


def log(t):
    p = t.path("log")
    if not os.path.exists(p):
        return ""
    with open(p) as f:
        text = f.read()
    os.remove(p)
    return " ;; ".join(l.replace(t.dir, "@") for l in text.splitlines() if not l.startswith(("apt-cache", "apt-get --print-uris", "sudo -n true")))


def test_offered(t):
    setup(t)
    t.check("a program found missing: said, with Install on it; and listed by the command", run(t, "missing:hunspell;frame;toastdump;installdump"),
            "hunspell is not installed on %s [Install] ;; hunspell on %s" % (t.machine, t.machine))
    t.check("one blit knows no way to install: said as before, nothing offered", run(t, "missing:no-such-tool;frame;toastdump;installdump"),
            "no messages ;; nothing offered")


def test_offered_each_time(t):
    setup(t)
    t.check("needed again: offered again, one message of it at a time", run(t, "missing:hunspell;frame;missing:hunspell;frame;toastdump"),
            "hunspell is not installed on %s [Install]" % t.machine)


def test_one_message_for_one_program(t):
    setup(t)
    said = "No language server for CMake: none of hunspell or cmake-language-server is installed on %s (lsp.servers in Settings)" % t.machine
    shown = lambda script: run(t, script).split(" ;; ")[-1]
    t.check("said first, then offered: that message gets Install, no second one", shown("lua:blit.notify(%r, 'warn');missing:hunspell;frame;toastdump" % said),
            said + " [Install]")
    t.check("offered first, then said: the same", shown("missing:hunspell;frame;lua:blit.notify(%r, 'warn');frame;toastdump" % said),
            said + " [Install]")
    t.check("another program said missing: a message of its own", shown("missing:hunspell;frame;lua:blit.notify('hunspell-extra is not installed on %s', 'warn');frame;toastdump" % t.machine),
            "hunspell is not installed on %s [Install] | hunspell-extra is not installed on %s" % (t.machine, t.machine))


def test_asked_then_installed(t):
    setup(t)
    got = run(t, "missing:hunspell;toastclick;installwait;finddump;key:Return;installwait;finddump;text:pw;key:Return;installwait;installdump")
    for what in (">Install Not now", "ask  \"sudo's password on %s, to install hunspell\" []" % t.machine, "hunspell on %s (installed)" % t.machine):
        t.check("Install: the machine asked, the owner asked first; then sudo's password asked in blit's box, and it is installed: " + what, what in got, True)
    t.check("apt-get run with sudo, the password given to it", " ;; ".join(l.split(" /bin/sh")[0].strip() for l in log(t).split(" ;; ")),
            "sudo -k -S -p ;; apt-get install -y hunspell hunspell-en-us")


def test_where_from(t):
    setup(t)
    t.check("where it comes from and how much, its dependencies counted; each step, and which as root", run(t, "installplan:hunspell"),
            "from hunspell hunspell-en-us from archive.example.org (781.2 KB, 3 packages with what they need) | apt-get install hunspell hunspell-en-us (as root)")
    t.check("rocprof-compute's Python packages: a venv of blit's, by python3 where there is no uv", run(t, "installplan:rocprof-compute:python", env={"BLIT_INSTALL_MANAGERS": "apt-get"}),
            "from the packages of rocprof-compute's requirements.txt from PyPI, into a venv (~/.local/share/blit/venvs/rocprof-compute) | a venv of rocprof-compute's requirements.txt")


def test_escape_then_asked_again(t):
    # The question put away with Escape is no answer: Install asks it again.
    setup(t)
    got = run(t, "missing:hunspell;toastclick;installwait;finddump;key:Escape;frame;finddump;installdump;install:hunspell;installwait;finddump").split(" ;; ")
    asked = [i for i, l in enumerate(got) if ">Install Not now" in l]
    t.check("asked, put away, and asked again", (len(asked), "hunspell on %s" % t.machine in got), (2, True))
    t.check("nothing run", log(t), "")


def test_not_now_and_wrong_password(t):
    setup(t)
    run(t, "missing:hunspell;toastclick;installwait;key:Down;key:Return;installwait")
    t.check("Not now: nothing run", log(t), "")
    got = run(t, "missing:hunspell;toastclick;installwait;key:Return;installwait;text:nope;key:Return;installwait;installdump;messagewait:the password was not right")
    t.check("a wrong password: said, and offered again", got.split(" ;; ")[-1], "hunspell on %s" % t.machine)


def test_no_way_here(t):
    setup(t, tools=())
    t.env["BLIT_INSTALL_MANAGERS"] = "no-such-manager"  # (not this machine's own apt-get in /usr/bin)
    got = run(t, "installplan:hunspell")
    t.check("a machine with none of its package managers: why, by name", got.startswith("no way: blit knows no way to install hunspell on %s (" % t.machine) and
            got.endswith("): it has none of pacman, apt, dnf, zypper, apk, brew, port, the package managers that have it"), True)
    got = run(t, "missing:hunspell;toastclick;installwait;messagewait:blit knows no way to install hunspell on")
    t.check("and so after Install", "messagewait:" in got, False)


def test_stopped(t):
    # One that hangs is stopped: from its message, or the command's list.
    # (sudo's too: what runs as root ends with it.)
    for stop in ("toastclick", "command:Install a missing program\u2026;finddump;key:Return"):
        setup(t)
        t.write("bin/apt-get", APT_GET.replace('echo "Setting up', 'echo $$ >"$INSTALL_LOG.pid"; exec sleep 60; echo "Setting up'), 0o755)
        got = run(t, "missing:hunspell;toastclick;installwait;key:Return;installwait;text:pw;key:Return;wait:1500;frame;toastdump;%s;installwait;frame;toastdump;installdump" % stop)
        t.check("under way: said, with Stop on it", "Installing hunspell on %s\u2026 [Stop]" % t.machine in got, True)
        t.check("stopped, and said", "Stopped installing hunspell on %s: some of it may be there" % t.machine in got, True)
        t.check("offered again", got.split(" ;; ")[-1], "hunspell on %s" % t.machine)
        with open(t.path("log.pid")) as f:
            pid = int(f.read())
        for _ in range(50):  # (the watcher as root looks each second)
            if not running(pid):
                break
            time.sleep(0.1)
        t.check("what it ran has ended", running(pid), False)


def running(pid):
    try:
        os.kill(pid, 0)
    except OSError:
        return False
    return True


def test_another_language(t):
    # The package manager's words read in English, whatever blit runs in.
    setup(t)
    t.write("bin/apt-cache", APT_CACHE.replace('  show) ', '  show) [ "$LC_ALL" = C ] || { echo "Paquet : hunspell"; exit 0; }; '), 0o755)
    t.check("where from and how much, in French", run(t, "installplan:hunspell", env={"LANG": "fr_FR.UTF-8"}).split(" | ")[0],
            "from hunspell hunspell-en-us from archive.example.org (781.2 KB, 3 packages with what they need)")


def test_meson_and_conan(t):
    setup(t, tools=("uv",))
    for name in ("meson", "conan"):
        got = run(t, "missing:%s;frame;toastdump;installplan:%s" % (name, name))
        t.check("%s: offered, by uv" % name, ("[Install]" in got, "uv tool install %s" % name in got or "from %s" % name in got), (True, True))


def test_python_packages(t):
    setup(t, tools=("uv",))
    t.write("rocm/bin/rocprof-compute", "#!/bin/sh\n", 0o755)
    t.write("rocm/libexec/rocprofiler-compute/requirements.txt", "pandas==2.2.3\n")
    t.env["PATH"] = t.path("rocm", "bin") + ":" + t.env["PATH"]
    got = run(t, "missing:rocprof-compute:python;frame;toastdump;toastclick;installwait;finddump;key:Return;installwait;installdump")
    for what in ("rocprof-compute's Python packages are not installed on %s [Install]" % t.machine, ">Install Not now", "into a venv with uv's Python 3.12",
                 "rocprof-compute's Python packages on %s (installed)" % t.machine):
        t.check("rocprof-compute's Python packages, blit's venv of its requirements.txt by uv: " + what, what in got, True)
    t.check("uv's venv, then its packages", log(t),
            'uv venv --allow-existing --python 3.12 %s/.local/share/blit/venvs/rocprof-compute ;; uv pip install --python %s/.local/share/blit/venvs/rocprof-compute/bin/python -r @/rocm/bin/../libexec/rocprofiler-compute/requirements.txt'
            % (t.home, t.home))


def test_ppk2_helper(t):
    # The PPK2 helper's ppk2-api and pyserial (appppk2.cpp): what and from
    # where said before anything is fetched; a venv of blit's by uv, of the
    # requirements.txt blit wrote beside the helper.
    setup(t, tools=("uv",))
    t.env["HOME"] = t.path("home")
    t.write("home/.local/share/blit/ppk2/requirements.txt", "ppk2-api==0.9.2\npyserial==3.5\n")
    t.check("what, and from where", run(t, "installplan:blit-ppk2:python"),
            "from ppk2-api 0.9.2 (GPL-2.0, 16 KB) and pyserial 3.5 (91 KB) from PyPI, into a venv with uv's Python 3.12 (~/.local/share/blit/venvs/blit-ppk2) | a venv of blit-ppk2's requirements.txt")
    got = run(t, "missing:blit-ppk2:python;frame;toastdump;toastclick;installwait;key:Return;installwait;installdump")
    t.check("offered, and installed", ["the PPK2 helper's Python packages are not installed on %s [Install]" % t.machine in got,
                                       "the PPK2 helper's Python packages on %s (installed)" % t.machine in got], [True, True])
    t.check("uv's venv, then its pins", log(t),
            "uv venv --allow-existing --python 3.12 @/home/.local/share/blit/venvs/blit-ppk2 ;; uv pip install --python @/home/.local/share/blit/venvs/blit-ppk2/bin/python -r @/home/.local/share/blit/ppk2/requirements.txt")


# The project's own Python (.venv/bin/python): what blit asks it, answered by
# a stand-in that has no package, and a pip that notes what it is given and
# puts that package's program beside it. python3, the PATH's, has none either.
VENV_PYTHON = """#!/bin/sh
case "$1 $2" in
  "-m pip") echo "$(basename "$0") $*" >> "$INSTALL_LOG"; for p in "$@"; do :; done; printf '#!/bin/sh\\n' > "${0%/*}/$p"; chmod +x "${0%/*}/$p"; echo "Successfully installed $p";;
  "-c "*blit-exe=*) printf 'blit-exe=%s\\nblit-prefix=%s\\n' "$0" "${0%/bin/*}"; echo blit-venv; [ -e "${0%/bin/*}/no-pip" ] || echo blit-pip;;
  "-c "*debugpy*) printf '3.99.1\\n%s\\n0\\n' "$0";;
  "-c "*sysconfig*) echo;;
  *) exit 1;;
esac
"""
NO_PACKAGES = """#!/bin/sh
case "$1 $2" in
  "-c "*blit-exe=*) printf 'blit-exe=/usr/bin/python3\\nblit-prefix=/usr\\nblit-managed\\nblit-pip\\n';;
  "-c "*debugpy*) printf '3.98.1\\n/usr/bin/python3\\n0\\n';;
  "-m can"*) echo "/usr/bin/python3: Error while finding module specification for 'can.logger' (ModuleNotFoundError: No module named 'can')" >&2; exit 1;;
  *) exit 1;;
esac
"""
PROJECT = {"pyproject.toml": '[project]\nname = "p"\nversion = "1"\n', "fast.pyx": "def f(int n):\n    return n\n",
           "counter.v": "module counter(input clk, input en, output reg q);\nalways @(posedge clk) q <= en;\nendmodule\n", "files.f": "counter.v\n"}


def python_project(t, venv=True):
    setup(t, tools=("apt-get", "apt-cache"))
    t.env["BLIT_TRUST_PROJECTS"] = "0"  # (trusted: an environment's own Python is run)
    t.env["BLIT_PROGRAM_DIRS"] = ""  # (nor what this machine has in its other folders)
    for name, text in PROJECT.items():
        t.write("p/" + name, text)
    t.write("bin/python3", NO_PACKAGES, 0o755)
    if venv:
        t.write("p/.venv/bin/python", VENV_PYTHON, 0o755)


# Each Python package with the feature that misses it, and the file in front.
MISSED = (
    ("cython", "command:Annotate the Cython file (cython -a)", "fast.pyx"),
    ("mutmut", "command:Run mutation testing (mutmut, mull)", "fast.pyx"),
    ("pip-audit", "command:Check the packages for known vulnerabilities", "fast.pyx"),
    ("cocotb", "command:Write a cocotb testbench for a module…;frame;key:Return", "counter.v"),
    ("python-can", "command:Watch the CAN bus…;key:cmd+a;text:pcan:PCAN_USBBUS1;key:Return;settle;key:Return", "fast.pyx"),
)


def test_python_packages_offered_where_missed(t):
    # Cython, mutmut, pip-audit, cocotb and python-can, each missed by its
    # feature: Install on that message, and it goes into the project's own
    # environment by that one's pip.
    for package, does, file in MISSED:
        python_project(t)
        got = run(t, "workdir:%s;frame;%s;messagewait:%s;installwait;frame;toastdump;toastclick;installwait;finddump;key:Return;installwait;installdump" % (t.path("p"), does, "cocotb is not installed on" if package == "cocotb" else "installed on"), t.path("p/" + file), cwd=t.path("p"))
        shown = [m for l in got.split(" ;; ") for m in l.split(" | ") if m.endswith(" [Install]") and not m.startswith("verilator is")]  # (the linter's, for the .v file)
        t.check(package + ": one message says so, with Install on it", [package in m.lower() and "installed on " + t.machine in m for m in shown] or got, [True])
        t.check(package + ": where from, and where to, asked first", "PyPI's " + package + ", into the project's environment, " in got and ">Install Not now" in got, True)
        t.check(package + ": installed", "%s on %s (installed)" % (package, t.machine) in got, True)
        t.check(package + ": by the project's own pip, and nothing else", log(t), "python -m pip install --disable-pip-version-check " + package)
        shutil.rmtree(t.path("p"))


def test_python_packages_where_to(t):
    python_project(t)
    key = "installplan:mutmut in " + t.path("p/.venv/bin/python")
    t.check("the project's environment, by its pip", run(t, key), "from PyPI's mutmut, into the project's environment, @/p/.venv | python -m pip install mutmut")
    t.write("p/.venv/no-pip", "")
    got = run(t, key)
    t.check("an environment with no pip, and no uv: said", "has no pip, and there is no uv on " + t.machine in got, True)
    t.write("bin/uv", UV, 0o755)
    t.check("by uv", run(t, key), "from PyPI's mutmut, into the project's environment, @/p/.venv | uv pip install mutmut")
    # The system's own Python takes none (PEP 668): another way where there is one, else what to do.
    got = run(t, "installplan:mutmut in python3")
    t.check("the system's Python: left alone", "no way: " in got and "is the system's own Python" in got and "python3 -m venv .venv" in got, True)
    t.check("one that works from anywhere: uv's", "uv tool install pip-audit" in run(t, "installplan:pip-audit in python3"), True)
    t.check("nothing was installed to find out", log(t), "")


def test_toolchains_absent(t):
    # The report lists what it looked for and did not find, with Install where
    # blit has a way; blit --doctor prints the same list.
    setup(t)
    t.env["BLIT_PROGRAM_DIRS"] = ""
    for name in ("sh", "sed", "awk", "head", "tr", "cat", "basename", "dirname", "id", "uname"):
        os.symlink(shutil.which(name), t.path("bin/" + name))
    t.env["PATH"] = t.path("bin")  # (none of this machine's compilers)
    show = "command:Show the toolchains and PATH;settle;frame;"
    text = "\n".join(t.once(show + "lua:print(blit.text(blit.buf()))", cwd=t.path("")))

    def absent(text):
        rows = text[text.index("\nabsent ") + 1:].split("\n")
        return [l[12:].strip() for l in rows[:next(i for i, l in enumerate(rows) if i and not l.startswith(" " * 12))]]

    tab = absent(text)
    ways = {l.split()[0]: l.split(None, 1)[1] for l in tab}
    t.check("one apt has", ways.get("ninja"), "blit can install it")
    t.check("one it has not", ways.get("arm-none-eabi-gdb"), "not on PATH; blit knows no way to install it here")
    doctor = subprocess.run([t.binary, "--doctor"], env=dict(t.env, BLIT_OFFSCREEN="1"), cwd=t.path(""), capture_output=True, text=True, timeout=120).stdout
    t.check("blit --doctor: the same ones", absent(doctor), tab)
    line = next(i for i, l in enumerate(text[text.index("The compilers, debuggers"):].split("\n"), 1) if l[12:].split()[:1] == ["ninja"])
    got = run(t, show + "command:Go to line…;text:%d;key:Return;frame;key:Return;installwait;toastdump;finddump" % line)
    t.check("Enter on it: how it is installed, asked", ">Install Not now" in got and "ninja-build from archive.example.org" in got or got, True)
    t.check("nothing was installed to find out", "apt-get install" in log(t), False)


# Stand-ins for what installing ESP-IDF runs: curl (Espressif's release, a
# zip the test made, or another file), sha256sum (what blit wants, said of
# that zip alone), and a Python that has venv and is the tests' own.
IDF_CURL = "#!/bin/sh\n" + LOG + """while [ $# -gt 1 ]; do [ "$1" = -o ] && out=$2; shift; done; cp "$IDF_ZIP" "$out"
"""
IDF_SUM = """#!/bin/sh
if cmp -s "$1" "$IDF_GOOD"; then echo "07572e75dd4ea96aea493af1614f3314ea90c5e205259b485d2c809e8d45986d  $1"; else echo "00  $1"; fi
"""
IDF_PYTHON = """#!/bin/sh
case "$2" in *ensurepip*) exit 0;; esac
exec "%s" "$@"
"""
IDF_TOOLS = """import os, sys
tools = os.environ.get("IDF_TOOLS_PATH") or os.path.expanduser("~/.espressif")
with open(os.environ["INSTALL_LOG"], "a") as f:
    f.write("idf_tools.py %s (%s)\\n" % (" ".join(sys.argv[1:]), os.path.basename(os.environ["IDF_PATH"])))
if sys.argv[1] == "install-python-env":
    os.makedirs(tools + "/python_env/idf6.1_py3.13_env/bin")
    with open(tools + "/python_env/idf6.1_py3.13_env/bin/python", "w") as f:
        f.write("#!/bin/sh\\necho 'export IDF_SET=1'\\n")
    os.chmod(tools + "/python_env/idf6.1_py3.13_env/bin/python", 0o755)
"""


def idf_setup(t, target="esp32s3"):
    """A machine with no ESP-IDF, and an ESP-IDF project for a chip."""
    setup(t, tools=())
    t.write("bin/curl", IDF_CURL, 0o755)
    t.write("bin/sha256sum", IDF_SUM, 0o755)
    t.write("bin/python3", IDF_PYTHON % sys.executable, 0o755)
    t.write("bin/idf.py", "#!/bin/sh\necho \"idf.py $* with IDF_SET=$IDF_SET\"\n", 0o755)
    for name in ("cmake", "ninja"):
        t.write("bin/" + name, "#!/bin/sh\n", 0o755)
    top = "esp-idf-v6.1.1/"
    with zipfile.ZipFile(t.path("idf.zip"), "w") as z:
        def add(name, text, mode):
            i = zipfile.ZipInfo(top + name)
            i.external_attr = mode << 16
            z.writestr(i, text)
        add("tools/idf.py", "", 0o100755)
        add("tools/idf_tools.py", IDF_TOOLS, 0o100755)
        add("tools/cmake/version.cmake", "set(IDF_VERSION_MAJOR 6)\nset(IDF_VERSION_MINOR 1)\n", 0o100644)
        add("examples/link.sh", "../tools/idf.py", 0o120755)
    t.write("fw/CMakeLists.txt", "cmake_minimum_required(VERSION 3.22)\ninclude($ENV{IDF_PATH}/tools/cmake/project.cmake)\nproject(blink)\n")
    if target:
        t.write("fw/sdkconfig", 'CONFIG_IDF_TARGET="%s"\n' % target)
    t.env.update({"HOME": t.path("home"), "IDF_ZIP": t.path("idf.zip"), "IDF_GOOD": t.path("idf.zip"), "BLIT_INSTALL_MANAGERS": "no-such-manager"})
    os.makedirs(t.path("home"), exist_ok=True)


def test_esp_idf(t):
    # ESP-IDF, for the chip of the project that needs it: offered on the
    # message that a build has, asked first with what is fetched and how
    # big; then the build runs, with nothing else to do.
    idf_setup(t)
    at = "workdir:%s;frame;" % t.path("fw")
    got = run(t, at + "buildrun:Build;buildwait;frame;toastdump;toastclick;installwait;finddump")
    for what in ("ESP-IDF is not installed on %s (not in IDF_PATH, ~/esp or ~/.espressif) [Install]" % t.machine, ">Install (it fetches"):
        t.check("a build with no ESP-IDF: " + what, what in got, True)
    t.check("the question says how much in all", ">Install (it fetches about 608 MB) Not now" in run(t, at + "buildrun:Build;buildwait;toastclick;installwait;finddump"), True)
    t.check("nothing fetched before the answer", (log(t), os.path.exists(t.path("home/esp"))), ("", False))
    t.check("what is fetched, from where and how big: the project's chip's alone", run(t, "installplan:esp-idf:esp32s3"),
            "from ESP-IDF 6.1.1 (Apache-2.0, 312.7 MB) from github.com, into ~/esp; its tools for the ESP32-S3 (about 238.4 MB) and its Python packages (about 60 MB) from Espressif and PyPI; unpacked, some GB on disk"
            " | fetch https://github.com/espressif/esp-idf/releases/download/v6.1.1/esp-idf-v6.1.1.zip | idf_tools.py install --targets=esp32s3, install-python-env")
    # (Another file than the one blit knows: nothing of it is kept.)
    t.write("junk", "not it")
    got = run(t, at + "buildrun:Build;buildwait;toastclick;installwait;key:Return;installwait;messagewait:its SHA-256 differs;installdump", env={"IDF_ZIP": t.path("junk")})
    t.check("a file that is not the release: not installed, nothing left of it", (got.split(" ;; ")[-1], os.listdir(t.path("home/esp"))), ("ESP-IDF on %s" % t.machine, []))
    log(t)
    got = run(t, at + "buildrun:Build;buildwait;toastclick;installwait;key:Return;installwait;installdump;settle;buildrun:Build;buildwait;builddump:text")
    t.check("installed, and the build that needed it runs", ("ESP-IDF on %s (installed)" % t.machine in got, "idf.py build with IDF_SET=1" in got), (True, True))
    t.check("its tools for that chip, and its Python environment", [l for l in log(t).split(" ;; ") if l.startswith("idf_tools")],
            ["idf_tools.py install --targets=esp32s3 (esp-idf-v6.1.1)", "idf_tools.py install-python-env --features=core (esp-idf-v6.1.1)"])
    top = t.path("home/esp/esp-idf-v6.1.1")
    t.check("its files' modes and links kept, nothing else in ~/esp", (os.access(top + "/tools/idf.py", os.X_OK), os.path.islink(top + "/examples/link.sh"), os.listdir(t.path("home/esp"))),
            (True, True, ["esp-idf-v6.1.1"]))


def test_esp_idf_tools(t):
    # An ESP-IDF that is there without its tools: those alone.
    idf_setup(t, "esp32c6")
    with zipfile.ZipFile(t.path("idf.zip")) as z:
        z.extractall(t.path("home/esp"))
    t.write("home/esp/esp-idf-v6.1.1/tools/tools.json", '{"tools": [{"name": "openocd-esp32", "install": "always", "supported_targets": ["all"], "versions": [{"name": "v1", "status": "recommended", '
            + ", ".join('"%s": {"size": 3145728}' % p for p in ("macos", "macos-arm64", "linux-amd64", "linux-arm64")) + "}]}]}")
    at = "workdir:%s;frame;" % t.path("fw")
    got = run(t, at + "buildrun:Build;buildwait;frame;toastdump;toastclick;installwait;key:Return;installwait;installdump")
    for what in ("ESP-IDF's tools and Python environment are not installed on %s: ~/esp/esp-idf-v6.1.1/install.sh sets them up [Install]" % t.machine, "ESP-IDF's tools on %s (installed)" % t.machine):
        t.check("an ESP-IDF without its tools: " + what, what in got, True)
    t.check("nothing of ESP-IDF itself fetched", log(t).split(" ;; "),
            ["idf_tools.py install --targets=esp32c6 (esp-idf-v6.1.1)", "idf_tools.py install-python-env --features=core (esp-idf-v6.1.1)"])
    t.check("and how much, by its own list", "its tools for the ESP32-C6 (3 MB) and its Python packages (about 60 MB) from" in run(t, at + "buildpanel;installplan:esp-idf:esp32c6\n" + t.path("home/esp/esp-idf-v6.1.1")), True)


def test_esp_idf_another_chip(t):
    # Set to a chip whose compiler was not installed: said as that, and its
    # tools offered (idf.py's words, ESP-IDF 6.1.1's).
    idf_setup(t)
    with zipfile.ZipFile(t.path("idf.zip")) as z:
        z.extractall(t.path("home/esp"))
    t.write("home/.espressif/python_env/idf6.1_py3.13_env/bin/python", "#!/bin/sh\n", 0o755)
    t.write("bin/idf.py", "#!/bin/sh\ncat <<E\nExecuting \"cmake -G Ninja -DIDF_TARGET=esp32c6 .\"...\n"
            "CMake Error at %s/tools/cmake/project.cmake:717 (__project):\n  The CMAKE_C_COMPILER:\n\n    riscv32-esp-elf-gcc\n\n  is not a full path and was not found in the PATH.\nE\nexit 2\n" % t.path("home/esp/esp-idf-v6.1.1"), 0o755)
    got = run(t, "workdir:%s;frame;buildpanel;buildrun:Build;buildwait;frame;toastdump;builddump:rows" % t.path("fw"))
    t.check("said on its row, with an Install", ("ESP-IDF's tools are not installed on %s [Install]" % t.machine in got, "ESP-IDF's tools for the ESP32-C6 are not installed" in got), (True, True))


def test_arduino_and_platformio(t):
    # arduino-cli and PlatformIO, by the package managers that have them.
    setup(t, tools=("uv",))
    t.write("bin/brew", "#!/bin/sh\n" + LOG, 0o755)
    t.env["BLIT_INSTALL_MANAGERS"] = "brew uv"
    t.write("blink/blink.ino", "void setup() {}\nvoid loop() {}\n")
    t.write("pio/platformio.ini", "[env:s3]\nplatform = espressif32\nboard = esp32-s3-devkitc-1\nframework = arduino\n")
    for folder, program, name in (("blink", "arduino-cli", "arduino-cli"), ("pio", "pio", "PlatformIO")):
        # (Where the machine has the program itself, the build would run it: found missing by hand there.)
        there = shutil.which(program, path="/usr/bin:/bin:/usr/local/bin:/opt/homebrew/bin")
        found = "missing:" + program if there else "buildrun:Build;buildwait"
        name = program if there else name
        got = run(t, "workdir:%s;frame;%s;frame;toastdump;toastclick;installwait;key:Return;installwait;installdump" % (t.path(folder), found))
        t.check("%s: offered on the build that needs it, and installed" % name, ("%s is not installed on %s" % (name, t.machine) in got, "[Install]" in got, "%s on %s (installed)" % (name, t.machine) in got),
                (True, True, True))
    t.check("by Homebrew and by uv", [l for l in log(t).split(" ;; ") if "install" in l], ["brew install arduino-cli", "uv tool install platformio"])
    t.check("how big, where the manager does not say", run(t, "installplan:arduino-cli"), "from arduino-cli from Homebrew (about 10 MB; each board's core is fetched on its own) | brew install arduino-cli")
