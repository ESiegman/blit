"""The Linux environments beside the containers: Distrobox, Lima, OrbStack
and a folder's Nix shells listed in the containers tab, each opened on the
folder open here with a terminal and a build in it; and a throwaway
container, with a copy of the folder, that leaves nothing behind. Every tool
is a stand-in (tests/fake-localenv.sh, tests/fake-docker.sh): no real
one is asked anything.
"""

import glob
import os
import re
import signal
import subprocess
import time

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
TOOLS = {"distrobox": "BLIT_DISTROBOX", "lima": "BLIT_LIMACTL", "orbstack": "BLIT_ORBCTL", "nix": "BLIT_NIX"}


def setup(t, **environments):
    """A folder to work in, and the tools there: lima={"dev": "running"}
    is Lima with one virtual machine. The others are not installed."""
    t.init(INIT)
    fake = os.path.join(t.here, "fake-localenv.sh")
    for which, variable in TOOLS.items():
        t.env[variable] = t.path("no", which)
        if which in environments:
            t.env[variable] = t.write("tools/" + which, '#!/bin/sh\nexec %s %s "$@"\n' % (fake, which), mode=0o755)
            for name, state in environments[which].items():
                t.write("envs/%s.%s" % (which, name), state + "\n")
    t.write("envs/bin/whereami", '#!/bin/sh\necho "in $IN"\n', mode=0o755)
    t.write("log", "")
    for d in ("home", "machine-home", "state"):
        os.makedirs(t.path(d), exist_ok=True)
    t.env.update(
        {
            "HOME": t.path("home"),
            "BLIT_FAKE_HOME": t.path("machine-home"),
            "BLIT_FAKE_ENV_STATE": t.path("envs"),
            "BLIT_FAKE_ENV_LOG": t.path("log"),
            "BLIT_DOCKER": t.path("no", "docker"),
            "BLIT_PODMAN": t.path("no", "podman"),
        }
    )
    t.write("proj/Makefile", "all:\n\t@echo \"built, $$(whereami)\"\n")
    t.write("proj/notes.txt", "hi\n")
    return os.path.realpath(t.path("proj"))


def asked(t):
    with open(t.path("log")) as f:
        return [l.rstrip("\n").replace(os.path.realpath(t.dir), "@").replace(t.dir, "@") for l in f]


def tidy(t, line):
    line = line.replace(os.path.realpath(t.dir), "@").replace(t.dir, "@")
    return re.sub(r"in [0-9.]+ (?:µs|ms|s)\]", "in T]", line)


def lines(t, got):
    return [tidy(t, l) for l in got if not l.startswith("[")]


def in_status(got, name):
    """Whether the status bar starts with `name`, after its icon where the font has one."""
    return any(l.removeprefix("\u21c4 ").startswith(name) for l in got)


def test_listed(t):
    p = setup(t, distrobox={"dev": "running", "old": "stopped"}, orbstack={"ubuntu": "running"}, nix={})
    t.write("proj/flake.nix", "{}\n")
    t.write("proj/shell.nix", "{}\n")
    got = lines(t, t.once("command:Show the containers;settle;containersdump;resultsdump", p))
    t.check("each kind's, by its own tool", got[-2],
            "Containers: %s | docker is not installed on %s (nor podman) | distrobox dev running | distrobox old exited | nix proj | nix proj#ci | nix proj | orbstack ubuntu running" % (t.machine, t.machine))
    text = re.sub(r" +", " ", got[-1])
    for what in (
        "|Distrobox|>● dev registry.fedoraproject.org/fedora-toolbox:41 Up 2 hours|○ old registry.fedoraproject.org/fedora-toolbox:41 Exited (0) 3 days ago|",
        "|OrbStack machines|● ubuntu ubuntu noble arm64 running|",
        "|Nix shells of the folder| proj flake.nix @/proj| proj#ci flake.nix @/proj| proj shell.nix @/proj/shell.nix|",
    ):
        t.check("under its name: " + what.split("|")[1], what in text or text, True)
    t.check("a tool that is not there is named, and the rest listed", text.endswith("|Not installed on %s: Lima" % t.machine) or text, True)


def test_why_not(t):
    p = setup(t, distrobox={}, nix={})
    t.write("proj/flake.nix", "{\n")
    got = lines(t, t.once("command:Show the containers;settle;containersdump", p, env={"BLIT_FAKE_NIX_FAIL": "syntax error, unexpected end of file"}))
    t.check("a flake Nix cannot read: still there", got[-1].split(" | ")[2:], ["nix proj"])
    text = lines(t, t.once("command:Show the containers;settle;resultsdump", p, env={"BLIT_FAKE_NIX_FAIL": "syntax error, unexpected end of file"}))[-1]
    t.check("with why", "error: syntax error, unexpected end of file" in text or text, True)


def opened(t, p, down, host, runs):
    """The environment `down` lines under the first opened from the containers
    tab, on the folder open: its file, a terminal and a build, in it."""
    b = t.blit(p)
    b("command:Show the containers;settle" + ";key:Down" * down)
    # (A key the tab takes is followed by its text, as a keyboard sends it.)
    got = lines(t, b("key:o;text:o;settle;remotewait;treewait;frame;statusdump;treedump"))
    t.check(host + ": the folder open there", any(l.startswith("tree: ") and "Makefile" in l and "notes.txt" in l for l in got) or got, True)
    t.check(host + ": named in the status bar", in_status(got, host + " ") or got, True)
    b("term;frame;termwait:$;text:whereami;key:Return")
    term = b("termwait:in %s;termdump" % runs[:16])  # (a long path is wrapped)
    t.check(host + ": a terminal in it", not any("termwait" in l for l in term) or term, True)
    built = lines(t, b("buildsettle;buildrun;buildwait;builddump:text"))
    t.check(host + ": a build in it", any("built, in %s|" % tidy(t, runs) in l for l in built) or built, True)
    b.close()


def test_distrobox(t):
    p = setup(t, distrobox={"dev": "running", "old": "stopped"})
    opened(t, p, 0, "distrobox:dev", "distrobox:dev")
    # One that is stopped is started by being let into.
    opened(t, p, 1, "distrobox:old", "distrobox:old")
    t.check("its agents kept apart, in the home both have", sorted(os.path.basename(d).rsplit("-", 1)[0] for d in glob.glob(t.path("home", ".cache", "blit", "distrobox-*"))), ["distrobox-dev", "distrobox-old"])


def test_lima(t):
    p = setup(t, lima={"dev": "running"})
    opened(t, p, 0, "lima:dev", "lima:dev")


def test_orbstack(t):
    p = setup(t, orbstack={"ubuntu": "running"})
    opened(t, p, 0, "orbstack:ubuntu", "orbstack:ubuntu")


def test_nix(t):
    p = setup(t, nix={})
    t.write("proj/flake.nix", "{}\n")
    opened(t, p, 0, "nix:proj", "nix:" + p)
    # (Another shell of the same flake, and a shell.nix.)
    opened(t, p, 1, "nix:proj#ci", "nix:" + p + "#ci")
    os.remove(t.path("proj", "flake.nix"))
    t.write("proj/shell.nix", "{}\n")
    opened(t, p, 0, "nix:proj", "nix:" + p + "/shell.nix")


def test_a_login_shells_files(t):
    # A login shell's files set PATH anew: the shells in a Nix shell are not such.
    p = setup(t, nix={})
    t.write("proj/flake.nix", "{}\n")
    t.write("home/.profile", "PATH=/usr/bin:/bin; export PATH\n")
    opened(t, p, 0, "nix:proj", "nix:" + p)


def test_the_folder_not_in_it(t):
    p = setup(t, lima={"dev": "running"})
    got = lines(t, t.once("command:Show the containers;settle;key:o;settle;remotewait;treewait;frame;statusdump", p, env={"BLIT_FAKE_ENV_LACKS": p}))
    t.check("its home folder, and why", [l for l in got if l.startswith("blit: ") and "home" in l], ["blit: @/proj is not in dev: its home folder is open"])
    t.check("open", in_status(got, "lima:dev ") or got, True)


def test_keys(t):
    p = setup(t, distrobox={"box": "stopped"}, lima={"vm": "running"})
    b = t.blit(p)
    got = lines(t, b("command:Show the containers;settle;key:Down;key:Down;key:Down;key:s;settle;containersdump;key:o;key:x;key:s;settle;containersdump;key:r;settle;containersdump"))
    dumps = [l.split(" | ")[2:] for l in got if l.startswith("Containers")]
    t.check("s stops one and starts it, r starts it again", dumps, [["distrobox box exited", "lima vm " + s] for s in ("stopped", "running", "running")])
    t.check("one that is not running is not opened", [l for l in got if "not running" in l], ["blit: vm is not running (s starts it)"] * 2)
    t.check("what Lima was asked", [l for l in asked(t) if l.startswith("lima ") and "list" not in l],
            ["lima stop vm", "lima start --tty=false vm", "lima stop vm", "lima start --tty=false vm"])
    got = b("key:i;settle;resultsdump")
    t.check("i: what it is", any("inspect vm" in l for l in got) or got, True)
    got = b("command:Show the containers;settle;key:x;text:x;frame;text:whereami;key:Return;termwait:in lima:vm;termdump")
    t.check("x: a shell in it, by its own tool", not any("termwait" in l for l in got) or got, True)
    got = lines(t, b("command:Show the containers;settle;key:Up;key:Up;key:Up;key:i;settle;key:shift+D;settle;containersdump"))
    t.check("Distrobox has no more to say", "blit: Distrobox has nothing more to say of box" in got or got, True)
    t.check("D removes one", got[-1].split(" | ")[2:], ["lima vm running"])
    t.check("(asked so)", "distrobox rm --yes --force box" in asked(t) or asked(t), True)


# The throwaway container.


def throwaway(t):
    p = setup(t)
    t.write("images", "ubuntu:24.04\nalpine:3.20\n")
    t.env.update(
        {
            "BLIT_DOCKER": os.path.join(t.here, "fake-docker.sh"),
            "BLIT_FAKE_DOCKER_STATE": t.path("docker"),
            "BLIT_FAKE_DOCKER_LOG": t.path("log"),
            "BLIT_FAKE_DOCKER_IMAGES": t.path("images"),
            "BLIT_THROWAWAY_FOLDER": os.path.realpath(t.dir) + "/work",
        }
    )
    t.write("proj/Makefile", "all:\n\t@cat notes.txt; echo wrong > made.txt; echo changed > notes.txt\n")
    t.write("proj/.gitignore", "big/\n")
    t.write("proj/big/thing", "not copied\n")
    t.write("proj/a b/new.c", "int x;\n")
    git = ["git", "-C", p, "-c", "user.name=T", "-c", "user.email=t@example.com", "-c", "init.defaultBranch=main"]
    subprocess.run(git + ["init", "-q"], check=True)
    subprocess.run(git + ["add", "Makefile", "notes.txt", ".gitignore"], check=True)
    subprocess.run(git + ["commit", "-qm", "first"], check=True)
    return p


def folder(p):
    """Every file under p but git's own, with its text."""
    out = {}
    for at, dirs, files in os.walk(p):
        if ".git" in dirs:
            dirs.remove(".git")
        for f in files:
            with open(os.path.join(at, f)) as h:
                out[os.path.relpath(os.path.join(at, f), p)] = h.read()
    return out


def left(t):
    """What there still is of a throwaway container: it, its folder, an image
    fetched, and any file of blit's that names it."""
    out = os.listdir(t.path("docker")) + (["work"] if os.path.exists(t.path("work")) else [])
    with open(t.path("images")) as f:
        out += [i for i in f.read().split() if i not in ("ubuntu:24.04", "alpine:3.20")]
    for at, _, files in os.walk(t.dir):
        for f in files:
            if at == t.dir and f == "log":
                continue
            try:
                with open(os.path.join(at, f), "rb") as h:
                    text = h.read()
            except FileNotFoundError:  # (removed since the folder was listed: it is going)
                continue
            if b"blit-throwaway-" in text:
                out.append(os.path.relpath(os.path.join(at, f), t.dir))
    return out


def gone(t):
    """The same once it has had a few seconds to go: blit does not wait for it as it ends."""
    end = time.monotonic() + 20
    while left(t) and time.monotonic() < end:
        time.sleep(0.05)
    return left(t)


OPEN = "command:Open a throwaway container…;settle;"


def test_throwaway(t):
    p = throwaway(t)
    before = folder(p)
    b = t.blit(p)
    got = lines(t, b(OPEN + "text:alpine;key:Return;throwawaywait:alpine:3.20;settle;remotewait;treewait;frame;statusdump;throwawaydump"))
    t.check("one made", re.sub("[0-9a-f]{6}", "NAME", got[-1]), "blit-throwaway-NAME alpine:3.20")
    t.check("said", "blit: On a copy of proj, in a throwaway container of alpine:3.20: it goes, with what is changed in it, when it is closed or blit quits" in got or got, True)
    copy = folder(t.path("work"))
    t.check("the folder's files in it, but for what git ignores", copy, {k: v for k, v in before.items() if not k.startswith("big/")})
    t.check("and git's own", os.path.exists(t.path("work", ".git", "HEAD")), True)
    got = lines(t, b("buildsettle;buildrun;buildwait;builddump:text;term;frame;termwait:$;text:cat made.txt;key:Return;termwait:wrong"))
    t.check("a build in it", any("hi|" in l for l in got) or got, True)
    t.check("a terminal there", not any("termwait" in l for l in got) or got, True)
    t.check("the folder here as it was", folder(p), before)
    got = lines(t, b(OPEN))
    t.check("not one in another", "blit: The folder is in a throwaway container already" in got or got, True)
    got = lines(t, b("command:Close the throwaway container;settle;frame;statusdump;throwawaydump;treewait;treedump"))
    t.check("closed", "blit: The throwaway container of alpine:3.20 is gone" in got and "no throwaway container" in got or got, True)
    t.check("the folder open again", "Makefile" in got[-1] and not re.search("blit-throwaway", got[-1]) or got, True)
    t.check("nothing about a lost connection", [l for l in got if "lost" in l.lower()], [])
    b.close()
    t.check("nothing left", gone(t), [])
    t.check("the folder as it was", folder(p), before)
    with open(t.path("log")) as f:
        t.check("nothing of the folder mounted", re.findall(r"(?:--mount|--volume| -v ).*", f.read()), [])


def test_throwaway_when_blit_ends(t):
    p = throwaway(t)
    up = OPEN + "text:%s;key:Return;throwawaywait:%s;settle;remotewait;treewait;frame;open:%s/notes.txt;remotewait;settle;"
    work = lambda b: re.search(r"blit-throwaway-\S+", b.last("throwawaydump")).group(0)
    b = t.blit(p)
    b(up % ("alpine", "alpine", p))
    name = work(b)
    b("open:docker://%s%s/notes.txt;remotewait;settle;text:X;frame;quit" % (name, t.env["BLIT_THROWAWAY_FOLDER"]))
    b.close()
    t.check("quit: nothing left", gone(t), [])
    # Killed: nothing of blit's runs any more to see to it.
    b = t.blit(p)
    b(up % ("busybox:1", "busybox:1", p))
    with open(t.path("images")) as f:
        t.check("an image typed is fetched", "busybox:1" in f.read(), True)
    os.kill(b.proc.pid, signal.SIGKILL)
    b.proc.wait()
    t.check("killed: nothing left, the image fetched for it neither", [f for f in gone(t) if f not in ("state/log", "work")], [])


def test_throwaway_not_made(t):
    p = throwaway(t)
    got = lines(t, t.once(OPEN + "text:nope/x;key:Return;settle;throwawaydump", p))
    t.check("an image there is not: why", got[-2:], [
        "blit: No throwaway container of nope/x: Error response from daemon: pull access denied for nope/x, repository does not exist", "no throwaway container"])
    got = lines(t, t.once(OPEN, p, env={"BLIT_FAKE_DOCKER_DOWN": "1"}))
    t.check("docker not running", got[-1:], ["blit: Cannot connect to the Docker daemon at unix:///var/run/docker.sock. Is the docker daemon running?"])
    got = lines(t, t.once(OPEN + "command:Close the throwaway container", p, env={"BLIT_DOCKER": t.path("no", "docker")}))
    t.check("neither docker nor podman, and none to close", got[-2:], ["blit: docker is not installed on %s (nor podman)" % t.machine, "blit: There is no throwaway container"])
    t.check("nothing left", gone(t), [])


def test_throwaway_by_podman(t):
    p = throwaway(t)
    env = {"BLIT_PODMAN": t.env["BLIT_DOCKER"], "BLIT_DOCKER": t.path("no", "docker")}
    got = lines(t, t.once(OPEN + "text:ubuntu;key:Return;throwawaywait:ubuntu;settle;remotewait;treewait;frame;statusdump;treedump", p, env=env))
    t.check("where docker is not", in_status(got, "podman:blit-throwaway-") or got, True)
    t.check("its files", any(l.startswith("tree: ") and "notes.txt" in l for l in got) or got, True)
    t.check("nothing left", gone(t), [])
