"""The workbench's live tabs and diffs (milestone 24): docker's containers,
images and compose projects (a stand-in for docker, BLIT_DOCKER, answering
as docker's command line does: no real docker is asked anything), their
CPU and memory while the tab is on show, and what each key asks docker;
the Machine tab (this machine's CPU, memory and processes, looked at only
while it is on show; nothing is ended or killed), and who holds a port or
a device (stand-ins for lsof, ps and kill answer: no real process is
looked at, ended or started again); the disk use (a folder made here,
walked, its treemap and list, a folder shown and a file opened from it); the hex diff (two files'
bytes, two ELF files' sections and symbols, a binary file's diff in git);
two notebooks' cells and two PDFs' pages compared as text; docsets (made
here, as Dash and Zeal keep them) and other markups (through stand-ins for
their programs).
"""

import os
import random
import re
import shutil
import sqlite3
import json
import struct
import subprocess
import sys
import time

import drive

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"

DOCKER = r"""#!/bin/sh
# A stand-in for docker: containers api and db, each running or not as
# $STATE/NAME says; every call written to $LOG.
echo "$*" >>"$LOG"
st() { cat "$STATE/$1" 2>/dev/null || echo "$2"; }
row() {
    s=$(st "$1" "$3")
    if [ "$s" = running ]; then status="Up 2 hours"; else status="Exited (0) 3 days ago"; fi
    printf '{"ID":"%s0000000000000000","Names":"%s","Image":"%s","State":"%s","Status":"%s","Ports":"%s","RunningFor":"3 days ago"}\n' "$1" "$1" "$2" "$s" "$status" "$4"
}
case "$1" in
    ps) [ -f "$STATE/api.gone" ] || row api ubuntu:24.04 running "0.0.0.0:8080->80/tcp"; [ -f "$STATE/db.gone" ] || row db postgres:16 exited "" ;;
    images) echo '{"Repository":"ubuntu","Tag":"24.04","ID":"sha256:abcdef0123456789","Size":"78MB","CreatedSince":"2 weeks ago"}' ;;
    compose) echo '[{"Name":"web","Status":"running(2)","ConfigFiles":"/srv/web/compose.yaml"}]' ;;
    stats) [ "$(st api running)" = running ] && echo '{"Name":"api","CPUPerc":"1.50%","MemUsage":"20MiB / 1GiB"}' ;;
    events) exec sleep 60 ;;
    stop) echo exited >"$STATE/$2" ;;
    start|restart) echo running >"$STATE/$2" ;;
    rm) touch "$STATE/$3.gone" ;;
    inspect) echo '[{"Id":"api0000","Name":"/api","State":{"Running":true,"Pid":42}}]' ;;
esac
"""


def setup(t):
    t.init(INIT)
    os.makedirs(t.path("state"), exist_ok=True)
    t.write("log", "")
    docker = t.write("docker.sh", DOCKER, mode=0o755)
    env = dict(t.env)
    env.update({"BLIT_DOCKER": docker, "STATE": t.path("state"), "LOG": t.path("log")})
    # (No Linux environments beside them, whatever this machine has: localenv.py's.)
    env.update({v: t.path("no", v) for v in ("BLIT_DISTROBOX", "BLIT_LIMACTL", "BLIT_ORBCTL", "BLIT_NIX")})
    return env, t.write("x.txt", "x\n")


def asked(t):
    with open(t.path("log")) as f:
        return [l.strip() for l in f if not l.startswith(("ps ", "images", "compose ls", "stats", "events"))]


def test_containers(t):
    env, x = setup(t)
    got = t.once("command:Show the containers;containerswait:image ubuntu;containersdump;containerswait:1.50%;containersdump;settle;resultsdump", x, env=env)
    got = [l for l in got if not l.startswith("[")]
    t.check("the containers, compose projects and images, then a running one's CPU and memory (asked while on show)", got[:2],
            ["Containers: %s | api ubuntu:24.04 running | db postgres:16 exited | compose web running(2) | image ubuntu:24.04" % t.machine,
             "Containers: %s | api ubuntu:24.04 running 1.50%% 20MiB | db postgres:16 exited | compose web running(2) | image ubuntu:24.04" % t.machine])
    t.check("its lines", re.sub(r" +", " ", got[2]),
            re.sub(r" +", " ", "Containers: %s: Containers: %s  · 2 containers, 1 running|Enter logs · x shell · o open · s start/stop · r restart · D remove · i inspect · R again|"
                   "|>● api  ubuntu:24.04  Up 2 hours  1.50%%  20MiB  0.0.0.0:8080->80/tcp|○ db  postgres:16  Exited (0) 3 days ago||Compose projects|  web  running(2)  /srv/web/compose.yaml||Images|  ubuntu:24.04  sha256:abcde  78MB  2 weeks ago||Not installed on %s: Distrobox, Lima, OrbStack, Nix" % (t.machine, t.machine, t.machine)))


def test_container_actions(t):
    env, x = setup(t)
    got = t.once("command:Show the containers;containerswait:image ubuntu;key:s;containerswait:api ubuntu:24.04 exited;containersdump;key:s;containerswait:api ubuntu:24.04 running;"
                 "key:Down;key:shift+D;containerswait:!db postgres;containersdump", x, env=env)
    got = [re.sub(r" [0-9.]+% \S+", "", l) for l in got if not l.startswith("[") and l.startswith("Containers")]
    t.check("s stops a running one, and starts it again; D removes one (asked first)", got,
            ["Containers: %s | api ubuntu:24.04 exited | db postgres:16 exited | compose web running(2) | image ubuntu:24.04" % t.machine,
             "Containers: %s | api ubuntu:24.04 running | compose web running(2) | image ubuntu:24.04" % t.machine])
    t.check("what docker was asked", asked(t), ["stop api", "start api", "rm -f db"])


def test_container_inspect(t):
    env, x = setup(t)
    got = t.once("command:Show the containers;containerswait:image ubuntu;key:i;settle;resultsdump", x, env=env)
    t.check("i: docker inspect as a JSON tree", [l for l in got if l.startswith("JSON")],
            ["JSON: inspect api: >▾ inspect api: […] 1 item|  ▸ [0]: {…} 3 keys"])


def test_containers_no_docker(t):
    env, x = setup(t)
    env["BLIT_DOCKER"] = t.path("nope")
    env["BLIT_PODMAN"] = t.path("nope")
    got = t.once("command:Show the containers;settle;containersdump", x, env=env)
    t.check("no docker (nor podman): said in the tab", [l for l in got if l.startswith("Containers")], ["Containers: %s | docker is not installed on %s (nor podman)" % (t.machine, t.machine)])


def test_containers_events(t):
    # The events' stream ends (docker restarted, the connection gone): the
    # list is looked at again and the events are listened to again; and one
    # that comes as the list is being looked at has it looked at once more.
    # (Here the second stream stops api, and starts it as the list that
    # brought is under way.)
    env, x = setup(t)
    ended = DOCKER.replace("    events) exec sleep 60 ;;", """    events)
        [ -f "$STATE/ended" ] || { touch "$STATE/ended"; exit 1; }
        echo exited >"$STATE/api"; touch "$STATE/slow"
        echo '{"Type":"container"}'
        while [ ! -f "$STATE/listing" ]; do sleep 0.05; done
        echo running >"$STATE/api"
        echo '{"Type":"container"}'
        exec sleep 60 ;;""").replace("    ps) ", """    ps) [ ! -f "$STATE/slow" ] || { rm "$STATE/slow"; "$0" ps "$@"; touch "$STATE/listing"; sleep 1; exit; }; """)
    env["BLIT_DOCKER"] = t.write("docker-ended.sh", ended, mode=0o755)
    got = t.once("command:Show the containers;containerswait:api ubuntu:24.04 exited;containerswait:api ubuntu:24.04 running;containersdump", x, env=env)
    t.check("shown as they are now", [re.sub(r" [0-9.]+% \S+", "", l)[:len("Containers: %s | api ubuntu:24.04 running" % t.machine)] for l in got if l.startswith("Containers")],
            ["Containers: %s | api ubuntu:24.04 running" % t.machine])
    t.check("no wait given up", [l for l in got if "containerswait" in l], [])
    with open(t.path("log")) as f:
        t.check("the events asked for again", len([l for l in f if l.startswith("events")]), 2)


PODMAN = r"""#!/bin/sh
# A stand-in for podman: its JSON as Podman writes it (one array; Names a
# list, Ports objects); every call written to $LOG.
echo "podman $*" >>"$LOG"
case "$1" in
    ps) echo '[{"Id":"feed0000000000000000","Names":["web"],"Image":"docker.io/library/nginx:latest","State":"running","Status":"Up 5 minutes","Ports":[{"host_ip":"","container_port":80,"host_port":8080,"range":1,"protocol":"tcp"}],"CreatedAt":"5 minutes ago"}]' ;;
    images) echo '[{"Id":"beef0000","Names":["docker.io/library/nginx:latest"],"Size":187000000,"CreatedSince":"3 weeks ago"}]' ;;
    stats) echo '[{"name":"web","cpu_percent":"2.25%","mem_usage":"12MB / 2GB"}]' ;;
    events) exec sleep 60 ;;
    stop) ;;
esac
"""


def test_containers_by_podman(t):
    # No docker, podman there: its containers and images listed (from its
    # own JSON), the tab says Podman, and a key asks podman, not docker.
    env, x = setup(t)
    env["BLIT_DOCKER"] = t.path("nope")
    env["BLIT_PODMAN"] = t.write("podman.sh", PODMAN, mode=0o755)
    got = t.once("command:Show the containers;containerswait:web;containersdump;containerswait:2.25%;containersdump;key:s;settle", x, env=env)
    lines = [l for l in got if l.startswith("Containers")]
    t.check("Podman's containers", bool(lines) and "Containers: %s (Podman)" % t.machine in lines[0] and "web" in lines[0] and "nginx:latest" in lines[0], True)
    t.check("its stats", bool(lines) and "2.25%" in lines[-1], True)
    with open(t.path("log")) as f:
        t.check("s asks podman to stop it", "podman stop web" in f.read().splitlines(), True)


def looks(line):
    m = re.search(r"\| (\d+) looks? \|", line)
    return int(m.group(1)) if m else -1


def test_processes_with_lines_in_their_commands(t):
    # Processes whose arguments hold new lines (python3 -c with a script): one
    # line each still, so a process's line is the one its keys act on, with
    # another such above it. (Busy, to be among the ones shown.)
    t.init(INIT)
    x = t.write("x.txt", "x\n")
    procs = [subprocess.Popen([sys.executable, "-c", "a = %d\nb = 2\nwhile a:\n    pass\n" % n], stdin=subprocess.DEVNULL) for n in (1, 2)]
    try:
        got = t.once("command:Show the machine;machinewait:3;" + ";".join("machinedump:go:%d;docdump:0" % p.pid for p in procs), x)
        for n, p in enumerate(procs, 1):
            line = [l for l in got if "a = %d b = 2 while a:" % n in l]
            t.check("the process's own line, its command on it", bool(line) and re.search(r"\b%d\b" % p.pid, line[0]) is not None or got, True)
    finally:
        for p in procs:
            p.kill()
            p.wait()


def test_machine(t):
    t.init(INIT)
    x = t.write("x.txt", "x\n")
    got = [l for l in t.once("command:Show the machine;machinewait:2;machinedump;command:Go to the next tab;frame;wait:4000;"  # (kept: wait:4000, time in which it should not look)
                             "command:Go to the next tab;machinedump;machinewait:+1;machinedump;machinedump:top;key:shift+K;machinedump:killed", x)
           if not l.startswith("[")]
    shown = [l for l in got if l.startswith("Machine")]
    t.check("its CPU, memory and processes, looked at once a second", re.sub(r"\| \d+ looks? \|", "| N looks |", shown[0]) if shown else got,
            "Machine: %s | N looks | cores some | memory some of it used | by cpu some | by memory some" % t.machine)
    t.check("at least the two looks waited for", looks(shown[0]) >= 2 if shown else got, True)
    t.check("not looked at while another tab is in front (a look under way as it went, and one as it came back, at most)", len(shown) >= 2 and looks(shown[1]) - looks(shown[0]) <= 2 or got, True)
    t.check("looked at again once in front", len(shown) >= 3 and looks(shown[2]) > looks(shown[1]) or got, True)
    t.check("K on a line with no process: nothing ended", [l for l in got if "No process" in l or l.startswith("killed")], ["blit: No process on this line", "killed: "])


# Stand-ins for lsof, ps and kill (who holds a port or device): OpenOCD
# holding :3333 and a terminal program holding a serial port's device, as
# long as $STATE/alive is there; kill writes what it was asked to $LOG,
# takes alive away on a signal, and finds no process for kill -0 once it
# has. ps says what the process was started as: a harmless echo.
LSOF = r"""#!/bin/sh
echo "lsof $*" >>"$LOG"
case "$*" in
*"-d cwd"*) printf 'p4242\nfcwd\nn%s\n' "$HERE" ;;
*"-i :3333"*) [ -f "$STATE/alive" ] && printf 'p4242\ncopenocd\nLeren\nf5u\ntIPv4\nPTCP\nn127.0.0.1:3333\nTST=LISTEN\n'
    printf 'p4300\ncarm-none-eabi-gdb\nLeren\nf9u\ntIPv4\nPTCP\nn127.0.0.1:51234->127.0.0.1:3333\nTST=ESTABLISHED\n' ;;
*/dev/ttyFAKE0*) printf 'p77\ncpicocom\nLeren\nf3u\ntCHR\nn/dev/ttyFAKE0\n' ;;
esac
exit 0
"""
KILL = r"""#!/bin/sh
echo "kill $*" >>"$LOG"
if [ "$1" = -0 ]; then [ -f "$STATE/alive" ]; exit $?; fi
rm -f "$STATE/alive"
exit 0
"""
PS = r"""#!/bin/sh
echo "ps $*" >>"$LOG"
echo "echo restarted-openocd  (it's one)"
"""
# (Its arguments, as /proc has them: two, and the second holds spaces and a quote.)
OD = r"""#!/bin/sh
printf " 65 63 68 6f 00 72 65 73 74 61 72 74 65 64 2d 6f\n 70 65 6e 6f 63 64 20 20 28 69 74 27 73 20 6f 6e\n 65 29 00\n"
"""


def holders_env(t):
    os.makedirs(t.path("bin"), exist_ok=True)
    os.makedirs(t.path("state"), exist_ok=True)
    t.write("state/alive", "")
    t.write("log", "")
    for name, text in (("lsof", LSOF), ("kill", KILL), ("ps", PS), ("od", OD)):
        t.write("bin/" + name, text, mode=0o755)
    env = dict(t.env)
    env.update({"PATH": t.path("bin") + os.pathsep + t.env.get("PATH", os.environ.get("PATH", "")), "STATE": t.path("state"), "LOG": t.path("log"), "HERE": t.dir})
    return env


def test_who_holds(t):
    t.init(INIT)
    env = holders_env(t)
    x = t.write("x.txt", "x\n")
    got = [l for l in t.once("command:Who holds a port or device…;text::3333;key:Return;holdwait;machinedump:holders;"
                             "machinedump:go:4300;key:shift+K;holdwait;machinedump:killed;machinedump:holders;"
                             "command:Who holds a port or device…;text:/dev/ttyFAKE0;key:Return;holdwait;machinedump:holders;"
                             "command:Who holds a port or device…;text:openocd;key:Return;settle;frame;finddump", x, env=env)
           if not l.startswith("[")]
    holders = [l for l in got if l.startswith(("Who holds", "nothing asked"))]
    t.check("the port's holders, lsof's", holders[0] if holders else got,
            "Who holds :3333 · lsof · K ends one, R restarts it, H asks of another | PID USER FD COMMAND HOLDS | "
            "4242 eren 5u openocd TCP 127.0.0.1:3333 (LISTEN) | 4300 eren 9u arm-none-eabi-gdb TCP 127.0.0.1:51234->127.0.0.1:3333 (ESTABLISHED)")
    t.check("K on one: ended through kill (the stand-in), and asked again", [l for l in got if l.startswith("killed")], ["killed: 4300 TERM"])
    with open(t.path("log")) as f:
        log = [l.strip() for l in f]
    t.check("what kill was asked", [l for l in log if l.startswith("kill")], ["kill -TERM 4300"])
    t.check("asked again: OpenOCD gone with its alive", holders[1] if len(holders) > 1 else got,
            "Who holds :3333 · lsof · K ends one, R restarts it, H asks of another | PID USER FD COMMAND HOLDS | "
            "4300 eren 9u arm-none-eabi-gdb TCP 127.0.0.1:51234->127.0.0.1:3333 (ESTABLISHED)")
    t.check("a device", holders[2] if len(holders) > 2 else got,
            "Who holds /dev/ttyFAKE0 · lsof · K ends one, R restarts it, H asks of another | PID USER FD COMMAND HOLDS | 77 eren 3u picocom /dev/ttyFAKE0")
    t.check("neither a port nor a device: said", ("[openocd]" in got[-1], "(Not a port (:3333, udp:5353) nor a device's path (/dev/ttyACM0): openocd)" in got[-1]), (True, True))


def test_who_holds_asked_twice(t):
    # One asked while the one before is still being looked for: its answer
    # is what is shown, whichever comes last.
    t.init(INIT)
    env = holders_env(t)
    t.write("bin/lsof", LSOF.replace('*"-i :3333"*) ', '*"-i :3333"*) while [ ! -f "$STATE/go" ]; do sleep 0.05; done; '), mode=0o755)
    ask = "command:Who holds a port or device…;text:%s;key:Return;"
    got = [l for l in t.once(ask % ":3333" + ask % "/dev/ttyFAKE0" + "wait:300;lua:os.execute('touch " + t.path("state/go") + "');holdwait;wait:1200;frame;machinedump:holders", t.write("x.txt", "x\n"), env=env)
           if l.startswith("Who holds")]
    t.check("the device's holders under the device's name", got[-1:], ["Who holds /dev/ttyFAKE0 · lsof · K ends one, R restarts it, H asks of another | PID USER FD COMMAND HOLDS | 77 eren 3u picocom /dev/ttyFAKE0"])


def test_who_holds_restart(t):
    t.init(INIT)
    env = holders_env(t)
    x = t.write("x.txt", "x\n")
    got = [l for l in t.once("command:Who holds a port or device…;text::3333;key:Return;holdwait;machinedump:go:4242;key:shift+R;holdwait;"
                             "machinedump:relaunched;machinedump:holders;buildtextwait:restarted-openocd;builddump:text;machinedump:top;key:shift+R", x, env=env)
           if not l.startswith("[")]
    t.check("R: what it was started as, in its folder", [l for l in got if l.startswith("relaunched")], ["relaunched: echo 'restarted-openocd  (it'\\''s one)' @ " + t.dir])
    with open(t.path("log")) as f:
        log = [l.strip() for l in f]
    t.check("ended first, then waited for", [l for l in log if l.startswith("kill")][:2], ["kill -TERM 4242", "kill -0 4242"])
    t.check("asked first", [l for l in got if l.startswith("asked")] or "(scripted: yes)", "(scripted: yes)")
    t.check("started again in a terminal tab, as it was", [l.split("|[")[0] for l in got if "restarted-openocd" in l and not l.startswith("relaunched")][:1], ["|restarted-openocd  (it's one)"])
    t.check("asked again once it was started", [l for l in got if l.startswith("Who holds")],
            ["Who holds :3333 · lsof · K ends one, R restarts it, H asks of another | PID USER FD COMMAND HOLDS | "
             "4300 eren 9u arm-none-eabi-gdb TCP 127.0.0.1:51234->127.0.0.1:3333 (ESTABLISHED)"])
    t.check("R on a line holding nothing", [l for l in got if "holding it" in l], ["blit: No process holding it on this line"])


def test_who_holds_from_proc(t):
    """Where there is no lsof (a Linux machine), who holds a port is read
    from /proc and ps: here a port this test listens on, its own."""
    if not os.path.exists("/proc/net/tcp"):
        t.skip("no /proc/net/tcp on %s (not Linux)" % t.machine)
    import socket
    t.init(INIT)
    os.makedirs(t.path("bin"), exist_ok=True)
    for name in ("sh", "cat", "find", "ps"):  # (a PATH with no lsof on it)
        os.symlink(shutil.which(name), t.path("bin/" + name))
    env = dict(t.env)
    env["PATH"] = t.path("bin")
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    try:
        s.bind(("127.0.0.1", 0))
        s.listen(1)
        port = s.getsockname()[1]
        x = t.write("x.txt", "x\n")
        got = [l for l in t.once("command:Who holds a port or device…;text::%d;key:Return;holdwait;machinedump:holders" % port, x, env=env) if l.startswith("Who holds")]
    finally:
        s.close()
    rows = got[0].split(" | ")[2:] if got else []
    t.check("read from /proc", got[0].split(" | ")[0] if got else got, "Who holds :%d · /proc · K ends one, R restarts it, H asks of another" % port)
    t.check("this test's own process, listening", [r.split(" ", 1)[0] == str(os.getpid()) and r.endswith("TCP 127.0.0.1:%d (LISTEN)" % port) for r in rows], [True])


def test_disk_use(t):
    t.init(INIT)
    t.env["BLIT_TRASH_DIR"] = t.path("bin")
    t.write("proj/build/blit", "b" * 300000)
    t.write("proj/build/obj/a.o", "o" * 90000)
    t.write("proj/src/main.c", "int main(void) { return 0; }\n" * 2000)
    t.write("proj/README.md", "# hi\n")
    os.symlink(t.path("proj/build/blit"), t.path("proj/link"))
    got = [l for l in t.once("workdir:%s;command:Show the disk use;diskwait;diskdump;diskdump:boxes;diskdump:hover:src;diskdump;"
                             "diskdump:click:build;diskdump;diskdump:go:obj;key:Return;diskdump;key:BackSpace;key:BackSpace;diskdump;"
                             "diskdump:click:src;diskdump:reveal:main.c;settle;frame;settle;treedump;diskdump:click:main.c;tabsdump" % t.path("proj"), t.path("proj/README.md"))
           if not l.startswith("[")]
    # (Sizes left out: what a folder's own blocks take differs from disk to disk.)
    disk = [re.sub(r"\d+(\.\d)? [KMG]?B", "N", re.sub(r" \d+\.\d%", "", l)) for l in got if l.startswith("Disk use of")]
    help = " | Enter: a folder shown, a file opened · Backspace: up · r: in the file tree · d: to the Trash · g: walk again · the mouse: the same on the treemap"
    top = "Disk use of %s · N in 5 files | proj N, 5 files" % t.path("proj")
    t.check("walked: everything under it, build folders too, largest first, the link not followed (its own few bytes)",
            disk[0] if disk else got, top + " | N build/ (2 files) | N src/ (1 file) | N README.md | N link" + help)
    # (A link takes no blocks on most disks, its target kept in the inode;
    # on some (btrfs under rootless Podman's overlay, CI's Arch box) a block,
    # and then it has its box.)
    link_box = " | link WxH" if os.lstat(t.path("proj/link")).st_blocks else ""
    t.check("the treemap: a box each but an empty link's, the largest the biggest", re.sub(r"\d+x\d+", "WxH", [l for l in got if l.startswith("build ")][0]) if any(l.startswith("build ") for l in got) else got,
            "build WxH | src WxH | README.md WxH" + link_box)
    t.check("hovering over a box: its path and size said", disk[1] if len(disk) > 1 else got, top + " | ▸ src/ N, 1 file | N build/ (2 files) | N src/ (1 file) | N README.md | N link" + help)
    t.check("clicking a folder's box: the folder shown", disk[2] if len(disk) > 2 else got,
            "Disk use of %s · N in 5 files | proj › build N, 2 files · Backspace goes up | N blit | N obj/ (1 file)" % t.path("proj") + help)
    t.check("Enter on a folder's line: it is shown", disk[3] if len(disk) > 3 else got,
            "Disk use of %s · N in 5 files | proj › build › obj N, 1 file · Backspace goes up | N a.o" % t.path("proj") + help)
    t.check("Backspace twice: up to the top", disk[4] if len(disk) > 4 else got, disk[0] if disk else "")
    t.check("r: shown in the file tree", [re.sub(r"@\d+", "", l) for l in got if l.startswith("tree:")], ["tree: build/ src/ src/main.c link README.md"])
    # Walked again while a folder is shown: that folder still, though the
    # nodes are numbered anew; gone, the one above it. Its tab closed and
    # asked for in another: filled.
    b = t.blit(t.path("proj/README.md"))
    b("workdir:%s;command:Show the disk use;diskwait;frame;diskdump:click:build;diskdump:go:obj;key:Return;frame" % t.path("proj"))
    t.write("proj/aaa/new.txt", "n" * 900000)
    where = lambda: b.last("diskdump").split(" | ")[1]
    b("key:g;diskwait;frame")
    t.check("g: walked again, the same folder shown", where().split(" \u203a ")[1:2] + [where().split(" \u203a ")[-1].split()[0]], ["build", "obj"])
    os.unlink(t.path("proj/build/obj/a.o"))
    os.rmdir(t.path("proj/build/obj"))
    b("key:g;diskwait;frame")
    t.check("gone: the folder above it", where().split(" \u203a ")[-1].split()[0], "build")
    again = b.last("key:cmd+w;command:Show the disk use;frame;lsptext")
    t.check("its tab closed, asked for again: filled", again.startswith("Disk use of ") and "%  blit" in again, True)
    # d: moved to the Trash (a stand-in), the list going on without it, and brought back.
    b("workdir:%s;command:Show the disk use;diskwait;frame;key:BackSpace;frame" % t.path("proj"))
    rows = lambda s: [x.split("% ")[1].split(" (")[0] for x in b.last("%s;frame;diskdump" % s).split(" | ") if "% " in x]
    before = rows("frame")
    out = b("diskdump:go:src;key:d;frame")
    t.check("to the Trash: said, and there", (any("Moved src to the Trash" in l for l in out), os.path.exists(t.path("proj/src")), sorted(os.listdir(t.path("bin")))[:1] != []), (True, False, True))
    t.check("the list without it, no walk needed", (before, rows("frame")), (["aaa/", "build/", "src/", "README.md", "link"], ["aaa/", "build/", "README.md", "link"]))
    b("command:Undo the last change to files;settle;frame")
    t.check("undone: back", os.path.exists(t.path("proj/src/main.c")), True)
    # (A walk long enough to be stopped: 20000 files. One that ended first
    # all the same is walked again.)
    os.makedirs(t.path("many/files"))
    for n in range(20000):
        os.close(os.open(t.path("many/files/%d" % n), os.O_CREAT | os.O_WRONLY))
    b("workdir:%s;command:Show the disk use;diskwait;frame" % t.path("many"))
    for _ in range(5):
        b("key:g;command:Stop a background job\u2026;key:Return;diskwait;frame")
        stopped = "stopped" in b.last("diskdump")
        if stopped:
            break
    t.check("a walk stopped from the background jobs", stopped, True)
    b.close()
    # Another folder's: nothing of the first while it is walked; done, the tab
    # says so by itself. A tab in front of it takes the clicks.
    t.write("two/only.txt", "x" * 9000)
    b = t.blit(t.path("proj/README.md"))
    b("workdir:%s;command:Show the disk use;diskwait;frame" % t.path("proj"))
    now = b.last("workdir:%s;command:Show the disk use;diskdump" % t.path("two"))
    t.check("another folder: the first one's not shown as its own", ("two" in now, "build/" in now), (True, False))
    b("diskwait;frame")
    now = b.last("diskdump")
    t.check("done: its own, in the tab", ("only.txt" in now, "build/" in now), (True, False))
    b.close()
    t.check("clicking a file's box: the file opened", [l for l in got if "main.c" in l and "|" in l and not l.startswith(("Disk", "tree"))], ["README.md | Disk use | main.c"])


def blob(n, seed):
    r = random.Random(seed)
    return bytes(r.randrange(256) for _ in range(n))


def two_blobs():
    """Bytes, and the same with one changed and five put in."""
    a = blob(4096, 1)
    b = bytearray(a)
    b[500] ^= 0xFF
    b[2000:2000] = b"HELLO"
    return a, bytes(b)


def test_hex_diff(t):
    t.init(INIT)
    a, b = two_blobs()
    pa = t.write("a.bin", a)
    t.write("b.bin", b)
    got = t.once("command:Compare the bytes with another file\u2026;frame;text:b.bin;frame;key:Return;hexdiffwait;hexdiffdump;key:];key:c;hexdiffdump;key:];key:c;hexdiffdump;key:[;key:c;hexdiffdump", pa)
    dumps = [l for l in got if " | at: " in l]
    first = "2 changes, 1 and 6 bytes | at: @@ a.bin 0x000001f4 (1 byte)  b.bin 0x000001f4 (1 byte)"
    second = "2 changes, 1 and 6 bytes | at: @@ a.bin 0x000007d0 (0 bytes)  b.bin 0x000007d0 (5 bytes)"
    t.check("a byte changed and five put in: two changes, the cursor on the first; ]c and [c", dumps, [first, second, second, first])
    t.check("past the last: said", [l for l in got if l.startswith("blit: The last change")], ["blit: The last change"])
    t.write("c.bin", a)
    got = t.once("command:Compare the bytes with another file\u2026;frame;text:c.bin;frame;key:Return;hexdiffwait;hexdiffdump", pa)
    t.check("the same bytes", [l for l in got if " | at: " in l], ["0 changes, 0 and 0 bytes | at: a.bin \u21c4 c.bin  \u00b7 the same 4096 bytes"])


def elf_text(d):
    """An ELF32's .text section: its offset in the file and its size."""
    shoff, = struct.unpack_from("<I", d, 0x20)
    size, num, strndx = struct.unpack_from("<HHH", d, 0x2E)
    strtab = struct.unpack_from("<10I", d, shoff + strndx * size)[4]
    for i in range(num):
        name, _, _, _, off, n = struct.unpack_from("<6I", d, shoff + i * size)
        if d[strtab + name:d.index(b"\0", strtab + name)] == b".text":
            return off, n


def test_hex_diff_elf(t):
    t.init(INIT)
    d = open(os.path.join(t.here, "elf", "motor-m0.elf"), "rb").read()
    off, _ = elf_text(d)
    b = bytearray(d)
    b[off + 0x10] ^= 0xFF
    b[off + 0x11] ^= 0xFF
    pa = t.write("motor.elf", d)
    t.write("motor2.elf", bytes(b))
    got = t.once("command:Compare the bytes with another file\u2026;frame;text:motor2.elf;frame;key:Return;hexdiffwait;hexdiffdump", pa)
    t.check("two ELF files: their sections' sizes, the function edited at one size, and the section and function of each change", [l for l in got if " | at: " in l],
            ["1 change, 2 and 2 bytes | sections changed 0 | symbols changed 1 | at: @@ motor.elf 0x%08x (2 bytes)  motor2.elf 0x%08x (2 bytes)  \u00b7 .text  \u00b7 in main+0x10" % (off + 0x10, off + 0x10)])


def test_hex_diff_in_git(t):
    t.tool("git")
    t.init(INIT.replace("git.enabled = false", "git.enabled = true"))
    env = dict(t.env)
    env.update({"GIT_CONFIG_GLOBAL": "/dev/null", "GIT_CONFIG_SYSTEM": "/dev/null"})
    repo = t.path("repo")
    os.makedirs(repo, exist_ok=True)
    a, b = two_blobs()
    t.write("repo/fw.bin", a)
    for args in (["init", "-q", "-b", "main"], ["add", "fw.bin"], ["-c", "user.name=t", "-c", "user.email=t@example.com", "commit", "-qm", "one"]):
        subprocess.run(["git", "-C", repo] + args, env=env, check=True, stdout=subprocess.DEVNULL)
    p = t.write("repo/fw.bin", b)
    got = t.once("frame;gitwait;command:Git: Compare the file with;frame;text:HEAD;key:Return;hexdiffwait;hexdiffdump", p, env=env)
    t.check("a binary file's diff in git: as bytes", [l for l in got if " | at: " in l], ["2 changes, 1 and 6 bytes | at: @@ HEAD 0x000001f4 (1 byte)  now 0x000001f4 (1 byte)"])


def test_hex_diff_in_git_of_a_deleted_file(t):
    """A binary file, a notebook and a PDF gone from the disk: the change shown, all of it taken out."""
    t.tool("git")
    t.init(INIT.replace("git.enabled = false", "git.enabled = true"))
    env = dict(t.env)
    env.update({"GIT_CONFIG_GLOBAL": "/dev/null", "GIT_CONFIG_SYSTEM": "/dev/null"})
    repo = t.path("repo")
    os.makedirs(repo, exist_ok=True)
    files = {"fw.bin": blob(4096, 1), "n.ipynb": notebook([("code", "x = 1", None)])}
    want = {"fw.bin": "1 change, 4096 and 0 bytes | at: @@ HEAD 0x00000000 (4096 bytes)  now (none) 0x00000000 (0 bytes)", "n.ipynb": "1 cells \u2192 0  \u00b7 0 changed, 0 added, 1 taken out"}
    if t.mac or shutil.which("pdftotext", path=t.env.get("PATH")):
        files["d.pdf"], want["d.pdf"] = pdf(["Hello one", "Hello two"]), "2 pages \u2192 0  \u00b7 0 changed, 0 added, 2 taken out"
    for name, text in files.items():
        t.write("repo/" + name, text)
    for args in (["init", "-q", "-b", "main"], ["add", "."], ["-c", "user.name=t", "-c", "user.email=t@example.com", "commit", "-qm", "one"]):
        subprocess.run(["git", "-C", repo] + args, env=env, check=True, stdout=subprocess.DEVNULL)
    for name in files:
        p = t.path("repo/" + name)
        b = t.blit(p, env=env)
        b("frame;gitwait")
        os.remove(p)
        b("command:Git: Compare the file with;frame;text:HEAD;key:Return;hexdiffwait")
        got = b.last("hexdiffdump")
        t.check(name, got if name == "fw.bin" else got.split(" | at: ")[0], want[name])
        b.close()


def test_hex_diff_asked_again(t):
    """Another file of the same name compared while the first is still being: the tab keeps the second's answer."""
    t.init(INIT)
    big = random.Random(1).randbytes(6 << 20)
    pa = t.write("a.bin", big)
    t.write("one/b.bin", random.Random(2).randbytes(6 << 20))
    t.write("two/b.bin", big[:-1])
    pick = "command:Compare the bytes with another file\u2026;frame;text:%s/b.bin;frame;key:Return;"
    got = t.once(pick % "one" + "command:Go to the previous tab;" + pick % "two" + "hexdiffwait;hexdiffdump;settle;hexdiffdump", pa)
    dumps = [l.split(" | at: ")[0] for l in got if " | at: " in l]
    t.check("the second's, and still once the first is over", dumps or got[-3:], ["1 change, 1 and 0 bytes"] * 2)


def notebook(cells):
    """A notebook's JSON: cells of (kind, source, output text or None)."""
    out = []
    for kind, source, said in cells:
        c = {"cell_type": kind, "metadata": {}, "source": source}
        if kind == "code":
            c.update({"execution_count": 1, "outputs": [] if said is None else [{"name": "stdout", "output_type": "stream", "text": said}]})
        out.append(c)
    return json.dumps({"cells": out, "metadata": {"language_info": {"name": "python"}}, "nbformat": 4, "nbformat_minor": 5}, indent=1) + "\n"


def diff_lines(got):
    """The lines of the tab in front (resultsdump), each as it is."""
    tab = [l for l in got if l.startswith(("a.ipynb", "a.pdf"))]
    return tab[-1].split(": ", 1)[1].split("|") if tab else []


def test_notebook_diff(t):
    t.init(INIT)
    a = t.write("a.ipynb", notebook([("code", "x = 1\nprint(x)", "1\n"), ("markdown", "# Title", None), ("code", "print(2)", "2\n")]))
    t.write("b.ipynb", notebook([("code", "x = 1\nprint(x)", "1\n"), ("markdown", "# Title, again", None), ("code", "print(2)", "two\n"), ("code", "y = 3", None)]))
    got = t.once("command:Compare with another file\u2026;frame;text:b.ipynb;frame;key:Return;hexdiffwait;hexdiffdump;resultsdump", a)
    t.check("two notebooks: their cells counted (a cell's output changed is not a cell changed)", [re.sub(r" \| at: .*", "", l) for l in got if " | at: " in l],
            ["3 cells \u2192 4  \u00b7 1 changed, 1 added, 0 taken out"])
    t.check("the cursor on the first change", [l.split(" | at: ")[1][:4] for l in got if " | at: " in l], ["@@ -"])
    lines = diff_lines(got)
    t.check("their cells' text, and the outputs, as lines", [l for l in lines if l[:1] in "+-" and not l.startswith("@")],
            ["-# Title", "+# Title, again", "-#> 2", "+#> two", "+# %%", "+y = 3"])


def pdf(pages):
    """A PDF of pages each with a line of text (Helvetica), its offsets right."""
    objs = ["<< /Type /Catalog /Pages 2 0 R >>", None, "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>"]
    kids = []
    for text in pages:
        stream = "BT /F1 24 Tf 72 700 Td (%s) Tj ET" % text
        objs.append("<< /Length %d >>\nstream\n%s\nendstream" % (len(stream), stream))
        objs.append("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Resources << /Font << /F1 3 0 R >> >> /Contents %d 0 R >>" % len(objs))
        kids.append("%d 0 R" % len(objs))
    objs[1] = "<< /Type /Pages /Kids [%s] /Count %d >>" % (" ".join(kids), len(pages))
    out = b"%PDF-1.4\n"
    offsets = []
    for i, o in enumerate(objs):
        offsets.append(len(out))
        out += ("%d 0 obj\n%s\nendobj\n" % (i + 1, o)).encode()
    xref = len(out)
    out += ("xref\n0 %d\n0000000000 65535 f \n" % (len(objs) + 1)).encode()
    for o in offsets:
        out += ("%010d 00000 n \n" % o).encode()
    out += ("trailer\n<< /Size %d /Root 1 0 R >>\nstartxref\n%d\n%%%%EOF\n" % (len(objs) + 1, xref)).encode()
    return out


def test_pdf_diff(t):
    t.init(INIT)
    if not t.mac and not shutil.which("pdftotext", path=t.env.get("PATH")):
        t.skip("pdftotext (poppler) not installed on " + t.machine)
    a = t.write("a.pdf", pdf(["Hello one", "Hello two"]))
    t.write("b.pdf", pdf(["Hello one", "Hello 2", "Hello three"]))
    got = t.once("command:Compare with another file\u2026;frame;text:b.pdf;frame;key:Return;hexdiffwait;hexdiffdump;resultsdump", a)
    t.check("two PDFs: their pages' text, the pages counted", [re.sub(r" \| at: .*", "", l) for l in got if " | at: " in l],
            ["2 pages \u2192 3  \u00b7 1 changed, 1 added, 0 taken out"])
    lines = diff_lines(got)
    t.check("the text that changed", [l for l in lines if l[:1] in "+-" and not l.startswith("@")],
            ["-Hello two", "+Hello 2", "+\u2500\u2500 page 3 \u2500\u2500", "+Hello three"])


PREVIEW = "command:Preview beside the file (Markdown, a notebook, or an SVG's picture)"


def docset(t, name, entries, pages):
    """A docset as Dash and Zeal keep one, in t.dir/docsets: its entries (name, type, path) and its pages (path, HTML)."""
    d = t.path("docsets", name + ".docset")
    t.write(os.path.join(d, "Contents", "Info.plist"), "<plist><dict><key>CFBundleName</key><string>%s</string></dict></plist>\n" % name)
    for path, html in pages:
        t.write(os.path.join(d, "Contents", "Resources", "Documents", path), html)
    db = sqlite3.connect(os.path.join(d, "Contents", "Resources", "docSet.dsidx"))
    db.execute("CREATE TABLE searchIndex(id INTEGER PRIMARY KEY, name TEXT, type TEXT, path TEXT)")
    db.executemany("INSERT INTO searchIndex(name, type, path) VALUES (?, ?, ?)", entries)
    db.commit()
    db.close()


def test_docsets(t):
    t.init(INIT.replace("modal = false", "modal = true"))
    docset(t, "Vectors", [("vecfunc", "Function", "<dash_entry_name=vecfunc>vec.html#vecfunc"), ("Vec", "Type", "vec.html")],
           [("vec.html", "<html><head><title>The vec page</title></head><body><h1 id=vecfunc>vecfunc</h1><p>Makes a vector.</p></body></html>")])
    env = dict(t.env, BLIT_DOCSETS=t.path("docsets"))
    c = t.write("a.c", "int main(void) { vecfunc(1); }\n")
    got = [l for l in t.once("command:Search the docsets\u2026;settle;frame;finddump;text:Vec;frame;key:Return;settle;frame;tabsdump", c, env=env) if not l.startswith("[")]
    t.check("Search the docsets: their entries (name, type, docset)", [l for l in got if l.startswith("pick")][:1], ["pick [] 2 : >vecfunc  \u00b7 Function  \u00b7 Vectors Vec  \u00b7 Type  \u00b7 Vectors"])
    t.check("one chosen: its page in the Docs tab", got[-1:], ["Docs: The vec page"])
    got = [l for l in t.once("frame;vim:/vecfunc<CR>;vim:K;settle;frame;tabsdump", c, env=env) if not l.startswith(("[", "blit: "))]
    t.check("K in C: the name's entry, after DevDocs' sets (none here)", got[-1:], ["Docs: vecfunc"])
    got = [l for l in t.once("command:Search the docsets\u2026;settle;frame", c) if l.startswith("blit: ")]
    t.check("none: said, where they were looked for and what to use meanwhile", [l.startswith("blit: No docsets in ") and "Search the documentation" in l for l in got if "Reading the docsets" not in l], [True])


def test_markups(t):
    t.init(INIT)
    t.write("bin/rst2html5", "#!/bin/sh\nprintf '<html><head><title>From rst</title></head><body><h1>Title</h1><p>%s</p></body></html>' \"$(cat | tr '\\n' ' ')\"\n", 0o755)
    t.write("bin/pandoc", "#!/bin/sh\ncat >/dev/null\nprintf '<html><head><title>pandoc %s</title></head><body><p>read</p></body></html>' \"$*\"\n", 0o755)
    os.makedirs(t.path("empty"), exist_ok=True)
    env = dict(t.env, PATH=t.path("bin") + ":/usr/bin:/bin")
    rst = t.write("x.rst", "Title\n=====\n\nSome *text*.\n")
    got = [l for l in t.once(PREVIEW + ";settle;frame;tabsdump;markupdump", rst, env=env) if not l.startswith(("[", "blit: "))]
    t.check("reStructuredText through docutils (rst2html), into the Docs tab", got[-2:], ["Docs: From rst", "markup: rst2html5"])
    # Quitting while one is being read: at once, its program stopped.
    t.write("slow/rst2html5", "#!/bin/sh\n: >%s\nexec sleep 60\n" % t.path("reading"), 0o755)
    b = t.blit(rst, env=dict(env, PATH=t.path("slow") + ":/usr/bin:/bin"))
    b(PREVIEW + ";frame")
    drive.wait_for(lambda: os.path.exists(t.path("reading")))
    began = time.monotonic()
    b.close()
    t.check("gone within a few seconds, as it should be", [time.monotonic() - began < 20, b.proc.returncode], [True, 0])
    org = t.write("x.org", "* A heading\n")
    got = [l for l in t.once(PREVIEW + ";settle;frame;tabsdump;markupdump", org, env=env) if not l.startswith(("[", "blit: "))]
    t.check("Org through pandoc", got[-2:], ["Docs: pandoc -f org -t html5 -s", "markup: pandoc"])
    adoc = t.write("x.adoc", "= A title\n")
    got = [l for l in t.once(PREVIEW + ";settle;frame", adoc, env=dict(t.env, PATH=t.path("empty"))) if l.startswith("blit: x.adoc")]
    t.check("its program not installed: said (and not installed)", got, ["blit: x.adoc: asciidoctor is not installed on %s" % t.machine])
