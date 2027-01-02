"""A Windows machine over ssh, and a distribution in its WSL: its files with
their line endings, PowerShell in a terminal, a build with cl and its errors,
what is not blit's to do there said by name; and the distribution chosen from
wsl.exe's list. tests/fake-windows.py stands in for the machine (its C: is a
folder of the test's), and scripts for its programs; the real ones are tried
on a Windows machine of GitHub's (tests/windows_agent.py).
"""

import os
import re
import shutil
import sys
import tempfile
import time

import drive
from chained import kill, say, states

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\n"
MAIN = "#include <cstdio>\r\nint main() {\r\n    std::printf(\"hi\\n\");\r\n}\r\n"
LIST = "  NAME            STATE           VERSION\r\n* Ubuntu-24.04    Running         2\r\n  Debian          Stopped         2\r\n"

SCRIPTS = {
    # PowerShell: its prompt, and each line said back but for "where".
    "powershell": r'''[ "$1" = -NoLogo ] || exit 1
printf 'PS C:\\src\\app> '
while read -r l; do [ "$l" = where ] && pwd | sed "s|^$BLIT_FAKE_WINDOWS|C:|;s|/|\\\\|g" || echo "said: $l"; printf 'PS C:\\src\\app> '; done
''',
    # MSVC's words for an error, and its own copyright line.
    "cl.exe": r'''echo "Microsoft (R) C/C++ Optimizing Compiler Version 19.50 for x64"
echo "$1"
printf 'C:\\src\\app\\%s(3): error C2065: '"'missing'"': undeclared identifier\r\n' "$1"
printf 'lib\\old.cpp(1,5): warning C4996: '"'old'"': deprecated\r\n'
exit 2
''',
    # wsl.exe: its list in UTF-16, and a program run in a distribution.
    "wsl.exe": r'''echo "$*" >>"$BLIT_FAKE_WINDOWS/asked"
case "$1" in
    --list) cat "$BLIT_FAKE_WINDOWS/distros"; [ -s "$BLIT_FAKE_WINDOWS/distros" ] ;;
    -d) [ "$2" = Ubuntu-24.04 ] || { printf 'There is no distribution with the supplied name.\r\nError code: Wsl/Service/WSL_E_DISTRO_NOT_FOUND\r\n'; exit 255; }
        shift 3; HOME="$BLIT_FAKE_WSL_HOME"; export HOME; unset BLIT_FAKE_WINDOWS; exec "$@" ;;
esac
''',
    "apart": r'''shift
echo "apart" >>"$BLIT_FAKE_WINDOWS/asked"
exec </dev/null >/dev/null 2>&1
''',
}


class Box:
    """The machine "box": its C:, a project on it, and the home a distribution has."""

    def __init__(self, t):
        self.t = t
        self.c = t.path("c")
        self.app = os.path.join(self.c, "src", "app")
        self.linux = t.path("linux")
        for d in (self.c + "/bin", self.c + "/Users/me", self.app + "/lib", self.app + "/.vscode", self.linux + "/code"):
            os.makedirs(d)
        for name, script in SCRIPTS.items():
            t.write("c/bin/" + name, "#!/bin/sh\n" + script)
            os.chmod(os.path.join(self.c, "bin", name), 0o755)
        self.distros(LIST)
        self.put("main.cpp", MAIN)
        self.put("lib/old.cpp", "int old();\r\n")
        t.write("linux/code/a.cpp", "int linux;\n")
        t.init(INIT)
        self.short = tempfile.mkdtemp(prefix="w")
        t.env.update(
            {
                "BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"),
                "BLIT_FAKE_WINDOWS": self.c,
                "BLIT_FAKE_WSL_HOME": self.linux,
                "BLIT_FAKE_LOG": t.path("connections"),
                "BLIT_TEST_PYTHON": sys.executable,
                "BLIT_AGENT_RUN": os.path.join(self.short, "r"),
                "BLIT_AGENT_IDLE": "600",
            }
        )

    def put(self, rel, text):
        with open(os.path.join(self.app, rel), "w", newline="") as f:
            f.write(text)

    def got(self, rel):
        with open(os.path.join(self.app, rel), newline="") as f:
            return f.read()

    def distros(self, text):
        with open(self.c + "/distros", "wb") as f:
            f.write(text.encode("utf-16-le"))

    def asked(self):
        with open(self.c + "/asked") as f:
            return [re.sub(r"(--exec) .*", r"\1", l) for l in f.read().splitlines()]

    def connections(self):
        with open(self.t.path("connections")) as f:
            return len(f.read().splitlines())

    def end(self):
        import subprocess

        for home in (self.c, self.linux):
            r = subprocess.run(["pgrep", "-f", os.path.join(home, ".*blit-agent")], stdout=subprocess.PIPE, text=True)
            kill(*map(int, r.stdout.split()))
        shutil.rmtree(self.short, ignore_errors=True)


def test_its_files(t):
    w = Box(t)
    try:
        b = t.blit("ssh://box/C:/src/app/main.cpp", size="1400x800")
        b("remotewait;frame")
        t.check("connected, as a Windows machine", states(b) + " " + b.one("remotedump").strip("; "), "box: ready box: ready Windows x86_64")
        t.check("asked first as any other machine, then in PowerShell's words", w.connections(), 2)
        b("text:// here;key:Return;key:cmd+S;remotewait;frame")
        drive.wait_for(lambda: "here" in w.got("main.cpp"))
        t.check("saved there, its line endings kept", w.got("main.cpp"), "// here\r\n" + MAIN)
        b.close()

        b = t.blit("ssh://box/C:/src/app/main.cpp", size="1400x800")
        b("remotewait;frame")
        t.check("known from then on: asked in PowerShell's words at once", (states(b), w.connections()), ("box: ready", 3))
        b.close()

        b = t.blit("ssh://box/C:/src/app", size="1400x800")
        b("remotewait;frame;key:cmd+P;frame;text:old;findwait;frame")
        t.check("a file found there", b.one("finddump"), "names [old] 1 of 1 : >lib/old.cpp")
        b.close()
    finally:
        w.end()


def test_a_terminal_and_a_build(t):
    w = Box(t)
    w.put(".vscode/tasks.json", """{ "version": "2.0.0", "tasks": [
      { "label": "compile", "type": "shell", "command": "echo not this one", "windows": { "command": "cl.exe", "args": ["main.cpp"] } } ] }""")
    try:
        b = t.blit("ssh://box/C:/src/app", size="1400x800")
        b("remotewait;key:ctrl+`;text:`;frame;termwait:PS C")
        b("text:hello;key:Return;termwait:said:")
        t.check("a terminal there is PowerShell", b.one("termtext").split("|")[1:], ["PS C:\\src\\app> hello", "said: hello", "PS C:\\src\\app>"])
        b("text:where;key:Return")
        told = lambda: b.one("termtext").split("|")[-2:]
        drive.wait_for(lambda: told()[0] == "C:\\src\\app" and told()[-1].endswith(">"))
        t.check("in the folder open", told(), ["C:\\src\\app", "PS C:\\src\\app>"])
        b.close()

        b = t.blit("ssh://box/C:/src/app", size="1400x800")
        b("remotewait;buildsettle;buildrun:compile;buildwait;frame")
        t.check("the task's part for Windows run, and cl's errors read as files there", b.one("problemsdump").split(" | ", 1)[1],
                "compile 2 \u00b7 failed (exit 2) | file main.cpp | >E 3 'missing': undeclared identifier | file lib/old.cpp | W 1:5 'old': deprecated")
        b("command:Go to the next problem;remotewait;frame")
        t.check("and gone to", b.one("vimdump") + b.one("title"), 'NORMAL |  | 3:1 |     std::printf("hi\\n");main.cpp — blit (ssh://box/C:/src/app)')
        b.close()
    finally:
        w.end()


def foot(b, has):
    """What the list of machines says under its rows, asked for WSL's."""
    b("command:Open a WSL distribution\u2026;frame")
    drive.wait_for(lambda: has in b.one("findfoot"))
    return b.one("findfoot")


def said(b, script, has):
    """What blit says of a command it does not do there."""
    lines = []

    def ask():
        a = b._send({"script": script})
        lines.extend(l for l in a.get("log", []) + a.get("out", []) if has in l)
        return bool(lines)

    ask()
    script = "wait:100;frame"
    drive.wait_for(ask)
    return lines[-1] if lines else ""


def test_what_is_not_there(t):
    w = Box(t)
    w.put(".blit/run.json" if os.makedirs(w.app + "/.blit") is None else "", '{ "configurations": [ { "name": "app", "program": "app.exe" } ] }')
    w.put("app.exe", "MZ")
    try:
        b = t.blit("ssh://box/C:/src/app", size="1400x800")
        b("remotewait;buildsettle;frame")
        t.check("the debugger", said(b, "command:Start or continue debugging;frame", "Windows"),
                "blit: blit does not debug on a Windows machine: programs are built and run on box, and debugged in a WSL distribution there (Open a WSL distribution\u2026)")
        b.close()

        w.put("Makefile", "all:\n\tcl main.cpp\n")
        b = t.blit("ssh://box/C:/src/app", size="1400x800")
        b("remotewait;buildsettle;frame")
        t.check("a clean environment", said(b, "command:Build in a clean environment;frame", "Windows"), "blit: blit makes no clean environment on a Windows machine")
        b.close()

        b = t.blit("ssh://box/C:/src/app/main.cpp", size="1400x800")  # (asked of the machine of the file in front)
        b("remotewait;frame")
        t.check("the CPU topology", said(b, "command:Show the CPU topology;frame", "Windows"), "blit: blit does not read the CPU topology of a Windows machine: box")
        b("command:Show the machine;frame;text:box;key:Return;frame;command:Who holds a port or device\u2026;text::3333;key:Return;holdwait;frame")
        t.check("who holds a port", "does not see who holds a file or a port of a Windows machine" in b.one("machinedump:holders") + b.one("docdump:60"), True)
        b.close()
    finally:
        w.end()


def test_a_wsl_distribution(t):
    w = Box(t)
    try:
        b = t.blit("ssh://box/C:/src/app", size="1400x800")
        b("remotewait;frame;command:Open a WSL distribution\u2026;frame")
        drive.wait_for(lambda: "Ubuntu" in b.one("finddump"))
        t.check("its distributions, each with its home and the folder in front", b.one("finddump").split(" : ", 1)[1].split(" Servers")[0],
                "WSL distributions on box >Ubuntu-24.04  on box Ubuntu-24.04  /mnt/c/src/app  on box Debian  on box Debian  /mnt/c/src/app  on box")
        t.check("and how each is", b.one("findnotes").split(" | ")[1:5],
                ["WSL distribution, Running, WSL 2, the default", "WSL distribution, the folder in front", "WSL distribution, Stopped, WSL 2", "WSL distribution, the folder in front"])
        b("key:Return;frame;remotewait;findwait;frame")
        t.check("its folder is chosen, from its user's home on", b.one("finddump").split("]")[0], "folder [wsl://Ubuntu-24.04@box/~/")
        b("key:Return;frame")
        drive.wait_for(lambda: b("frame") is not None and "wsl:" in states(b) and "ready" in states(b).split("wsl:")[1])
        t.check("the one chosen opens, through its machine", states(b), "box: ready; wsl:Ubuntu-24.04@box: ready")
        b("wait:300;remotewait;frame")
        t.check("at its user's home", b.one("title"), "untitled — blit (wsl://Ubuntu-24.04@box" + w.linux + ")")
        t.check("kept running there, as wsl.exe was asked", sorted(set(w.asked())), ["--list --verbose", "-d Ubuntu-24.04 --exec", "apart"])
        b.close()

        b = t.blit("wsl://Ubuntu-24.04@box" + w.linux + "/code/a.cpp", size="1400x800", env={"BLIT_TERM_SHELL": "exec env PS1='$ ' /bin/sh -i"})
        b("remotewait;frame;text:// in it;key:Return;key:cmd+S;remotewait;frame")
        drive.wait_for(lambda: "in it" in open(w.linux + "/code/a.cpp").read())
        t.check("a file of its", open(w.linux + "/code/a.cpp").read(), "// in it\nint linux;\n")
        b("key:ctrl+`;text:`;frame;termwait:$")
        t.check("a terminal there: the distribution's own shell", say(b, "echo home:$HOME", "home:/"), "home:" + w.linux)
        b.close()

        b = t.blit("wsl://none@box/home/me")
        b("remotewait;frame")
        t.check("one that is not there: in wsl.exe's words", states(b), "box: ready; wsl:none@box: failed: cannot connect to wsl:none@box: There is no distribution with the supplied name.")
        b.close()

        w.distros("")
        b = t.blit("ssh://box/C:/src/app")
        b("remotewait;frame")
        t.check("none installed: said", foot(b, "WSL distribution is"), "No WSL distribution is installed on box (wsl --install -d Ubuntu, in a terminal there)")
        b.close()
    finally:
        w.end()


def test_a_machine_with_no_windows(t):
    w = Box(t)
    del t.env["BLIT_FAKE_WINDOWS"]
    t.env["BLIT_FAKE_HOME"] = w.linux
    try:
        b = t.blit("ssh://box" + w.linux + "/code")
        b("remotewait;frame")
        t.check("WSL asked of a Linux machine", foot(b, "WSL is"), "box is not a Windows machine: WSL is Windows's")
        b.close()
        b = t.blit("wsl://Ubuntu@box/home/me")
        b("remotewait;frame")
        t.check("a distribution on one", states(b), "box: ready; wsl:Ubuntu@box: failed: box has no wsl.exe: it is not a Windows machine")
        b.close()
    finally:
        w.end()
