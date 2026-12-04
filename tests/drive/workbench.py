"""The workbench's live tabs and diffs (milestone 24): docker's containers,
images and compose projects (a stand-in for docker, BLIT_DOCKER, answering
as docker's command line does: no real docker is asked anything), their
CPU and memory while the tab is on show, and what each key asks docker;
the Machine tab (this machine's CPU, memory and processes, looked at only
while it is on show; nothing is ended or killed); the hex diff (two files'
bytes, two ELF files' sections and symbols, a binary file's diff in git).
"""

import os
import random
import re
import shutil
import struct
import subprocess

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
    return env, t.write("x.txt", "x\n")


def asked(t):
    with open(t.path("log")) as f:
        return [l.strip() for l in f if not l.startswith(("ps ", "images", "compose ls", "stats", "events"))]


def test_containers(t):
    env, x = setup(t)
    got = t.once("command:Show the containers;containerswait:image ubuntu;containersdump;containerswait:1.50%;containersdump;resultsdump", x, env=env)
    got = [l for l in got if not l.startswith("[")]
    t.check("the containers, compose projects and images, then a running one's CPU and memory (asked while on show)", got[:2],
            ["Containers: %s | api ubuntu:24.04 running | db postgres:16 exited | compose web running(2) | image ubuntu:24.04" % t.machine,
             "Containers: %s | api ubuntu:24.04 running 1.50%% 20MiB | db postgres:16 exited | compose web running(2) | image ubuntu:24.04" % t.machine])
    t.check("its lines", re.sub(r" +", " ", got[2]),
            re.sub(r" +", " ", "Containers: %s: Containers: %s  · 2 containers, 1 running|Enter logs · x shell · o open · s start/stop · r restart · D remove · i inspect · R again|"
                   "|>● api  ubuntu:24.04  Up 2 hours  1.50%%  20MiB  0.0.0.0:8080->80/tcp|○ db  postgres:16  Exited (0) 3 days ago||Compose projects|  web  running(2)  /srv/web/compose.yaml||Images|  ubuntu:24.04  sha256:abcde  78MB  2 weeks ago" % (t.machine, t.machine)))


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
    got = t.once("command:Show the containers;settle;containersdump", x, env=env)
    t.check("no docker: said in the tab", [l for l in got if l.startswith("Containers")], ["Containers: %s | docker is not installed on %s" % (t.machine, t.machine)])


def looks(line):
    m = re.search(r"\| (\d+) looks? \|", line)
    return int(m.group(1)) if m else -1


def test_machine(t):
    t.init(INIT)
    x = t.write("x.txt", "x\n")
    got = [l for l in t.once("command:Show the machine;machinewait:2;machinedump;command:Go to the next tab;frame;wait:4000;"
                             "command:Go to the next tab;machinedump;wait:2500;machinedump;machinedump:top;key:shift+K;machinedump:killed", x)
           if not l.startswith("[")]
    shown = [l for l in got if l.startswith("Machine")]
    t.check("its CPU, memory and processes, looked at once a second", re.sub(r"\| \d+ looks? \|", "| N looks |", shown[0]) if shown else got,
            "Machine: %s | N looks | cores some | memory some of it used | by cpu some | by memory some" % t.machine)
    t.check("at least the two looks waited for", looks(shown[0]) >= 2 if shown else got, True)
    t.check("not looked at while another tab is in front (a look under way as it went, and one as it came back, at most)", len(shown) >= 2 and looks(shown[1]) - looks(shown[0]) <= 2 or got, True)
    t.check("looked at again once in front", len(shown) >= 3 and looks(shown[2]) > looks(shown[1]) or got, True)
    t.check("K on a line with no process: nothing ended", [l for l in got if "No process" in l or l.startswith("killed")], ["blit: No process on this line", "killed: "])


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
    pa, pb = t.write("a.bin", a), t.write("b.bin", b)
    got = t.once("command:Compare the bytes with another file\u2026;frame;text:%s;key:Return;hexdiffwait;hexdiffdump;key:];key:c;hexdiffdump;key:];key:c;hexdiffdump;key:[;key:c;hexdiffdump" % pb, pa)
    dumps = [l for l in got if " | at: " in l]
    first = "2 changes, 1 and 6 bytes | at: @@ a.bin 0x000001f4 (1 byte)  b.bin 0x000001f4 (1 byte)"
    second = "2 changes, 1 and 6 bytes | at: @@ a.bin 0x000007d0 (0 bytes)  b.bin 0x000007d0 (5 bytes)"
    t.check("a byte changed and five put in: two changes, the cursor on the first; ]c and [c", dumps, [first, second, second, first])
    t.check("past the last: said", [l for l in got if l.startswith("blit: The last change")], ["blit: The last change"])
    got = t.once("command:Compare the bytes with another file\u2026;frame;text:%s;key:Return;hexdiffwait;hexdiffdump" % t.write("c.bin", a), pa)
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
    pa, pb = t.write("old/motor.elf", d), t.write("new/motor.elf", bytes(b))
    got = t.once("command:Compare the bytes with another file\u2026;frame;text:%s;key:Return;hexdiffwait;hexdiffdump" % pb, pa)
    t.check("two ELF files: their sections' and symbols' sizes, and the section and function of each change", [l for l in got if " | at: " in l],
            ["1 change, 2 and 2 bytes | sections changed 0 | symbols changed 0 | at: @@ motor.elf 0x%08x (2 bytes)  B 0x%08x (2 bytes)  \u00b7 .text  \u00b7 in main+0x10" % (off + 0x10, off + 0x10)])


def test_hex_diff_in_git(t):
    t.tool("git")
    t.init(INIT)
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
