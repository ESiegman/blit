"""The one list of machines: ssh's hosts, containers, pods, batch jobs'
nodes and WSL distributions, each found by its own tool on this machine and
on those connected, opened from it; what it says where there are none; and
"Show the machine" and the Targets cards, which go by the machine a tab is
on. Every machine and tool is a stand-in (tests/fake-ssh.sh, fake-docker.sh,
fake-kubectl.sh, fake-srun.sh, fake-windows.py).
"""

import os

import drive
from chained import Way, stand_ins, states
from windowsmachine import Box

ALL = "command:Open a machine…;frame"


def no_others(t):
    """No tool of this machine's own asked: none there but the stand-ins."""
    for v in ("DOCKER", "PODMAN", "KUBECTL", "DISTROBOX", "LIMACTL", "ORBCTL", "NIX"):
        t.env.setdefault("BLIT_" + v, t.path("no", v.lower()))
    t.env["HOME"] = t.path("me")
    t.write("me/.ssh/config", "Host box lab\n")


def setup(t, squeue='echo "48211|n4|1:04|main|train net"\n'):
    w = Way(t)
    t.env["BLIT_KUBECTL"] = os.path.join(t.here, "fake-kubectl.sh")
    t.write("state/dev.api-7d9f", "true\n")
    no_others(t)
    return w, stand_ins(w, squeue)


def looked(b):
    """Until every program asked has answered."""
    drive.wait_for(lambda: "Looking" not in b.one("findfoot") and " 0 :" not in b.one("finddump"))


def found(b, typed):
    """The list's rows that have what is typed, and their notes."""
    looked(b)
    b("key:cmd+a;text:%s;frame" % typed)
    return b.one("finddump").split(" : ", 1)[-1] + " -- " + b.one("findnotes")


def foot(b, command, has):
    b("command:%s;frame" % command)
    drive.wait_for(lambda: has in b.one("findfoot"))
    return b.one("findfoot")


def test_every_machine_in_one_list(t):
    w, env = setup(t)
    try:
        b = t.blit(w.path("ssh://box"), size="1600x900", env=env)
        b("remotewait;frame;" + ALL)
        t.check("one list", b.one("findprompt"), "Open a machine")
        t.check("a host", found(b, "lab"), ">lab -- ssh")
        t.check("a container, here and on the machine in front", found(b, "dev on box"), ">dev  on box dev/api-7d9f  on box -- Docker, ubuntu:24.04, Up 2 hours | Kubernetes pod, n3")
        t.check("a pod", found(b, "api on box"), ">dev/api-7d9f  on box -- Kubernetes pod, n3")
        t.check("a job's node", found(b, "train on box"), ">48211  train net  n4  on box -- Slurm job's node, main 1:04")
        b("key:Return;remotewait;frame")
        t.check("the node opens, at the folder in front", states(b), "box: ready; slurm:48211@box: ready")
        b.close()

        b = t.blit(size="1600x900", env=env)
        b("frame;command:Open a container…;frame")
        looked(b)
        t.check("a command opens it at its kind", b.one("finddump").split(" : ", 1)[1].startswith("Containers on %s >dev Servers box lab" % t.machine), True)
        b("key:Return;remotewait;findwait;frame")
        t.check("its folder is chosen, from its home on", b.one("finddump").split("]")[0], "folder [docker://dev/~/")
        b("key:Return;remotewait;frame")
        t.check("and it opens", states(b), "docker:dev: ready")
        b(ALL)
        looked(b)
        b("text:api;frame;key:Return;remotewait;findwait;frame;key:Return;remotewait;frame")
        t.check("a pod too", states(b), "docker:dev: ready; k8s:dev+api-7d9f: ready")
        b(ALL + ";text:k8s://dev+api-7d9f;frame")
        t.check("an address typed", b.one("finddump").split(" : ", 1)[1], ">k8s://dev+api-7d9f")
        b("key:Return;remotewait;findwait;frame")
        t.check("goes there", b.one("finddump").split("]")[0], "folder [k8s://dev+api-7d9f/~/")
        b("key:Escape;command:Connect to a server…;frame;text:me@far;frame")
        t.check("a host ssh's settings do not name, typed", b.one("finddump").split(" : ", 1)[1] + " -- " + b.one("findnotes"), ">me@far -- as typed: ssh")
        b.close()
    finally:
        w.end()


def test_what_is_not_there(t):
    w, env = setup(t, 'echo "no controller" >&2\nexit 1\n')
    try:
        t.env["BLIT_FAKE_DOCKER_DOWN"] = "1"
        b = t.blit(size="1900x900", env=env)
        t.check("no batch job could be listed: squeue's words", foot(b, "Open a job's node…", "could not").startswith("The jobs on %s could not be listed: no controller" % t.machine), True)
        t.check("the other machines are there all the same", b.one("finddump").split(" : ", 1)[1].startswith("Jobs' nodes on %s squeue could not list them: no controller Servers >box lab" % t.machine), True)
        t.check("docker's daemon not running", foot(b, "Open a container…", "containers on").startswith("The containers on %s could not be listed: Cannot connect to the Docker daemon" % t.machine), True)
        b("key:Escape;" + ALL)
        looked(b)
        t.check("in the whole list, a row that says why", b.one("finddump").split(" : ", 1)[1].startswith("Servers >box lab Containers on %s docker could not list them: Cannot connect" % t.machine), True)
        b.close()

        # A cluster that lets one namespace be listed: that one's.
        t.write("state/default.web", "true\n")
        b = t.blit(size="1600x900", env=dict(env, BLIT_FAKE_KUBE_ONE="1"))
        b("frame;" + ALL)
        t.check("the pods of the one namespace that may be asked", found(b, "web"), ">default/web -- Kubernetes pod, n3")
        b.close()
    finally:
        w.end()


def test_the_machine_of_the_tab(t):
    w, env = setup(t)
    try:
        for name, how, label, what in (
            ("a host's", "ssh://box", "box", "ssh"),
            ("a container's", "docker://dev", "docker:dev", "Docker container"),
            ("a pod's", "k8s://dev+api-7d9f", "k8s:dev+api-7d9f", "Kubernetes pod"),
            ("a job's node's", "slurm://48211@box", "slurm:48211@box", "Slurm job's node"),
        ):
            b = t.blit(w.path(how), size="1400x900", env=env)
            b("remotewait;frame;command:Show the machine;frame")
            t.check(name + " tab: its machine first, with what it is", b.one("finddump") + " -- " + b.one("findnotes"), "pick [] 2 : >%s %s -- %s | " % (label, t.machine, what))
            b("key:Return;frame;machinewait:1;frame")
            t.check(name + " machine, named in the tab and looked at", (b("docdump:0")[0].startswith("Machine: " + label), b.one("title").startswith("Machine: " + label)), (True, True))
            b.close()
    finally:
        w.end()


def test_a_card_goes_to_its_own_machine(t):
    w, env = setup(t)
    try:
        t.write("here/Makefile", "all:\n")
        b = t.blit(w.path("docker://dev@box"), size="1500x900", env=env)
        b("remotewait;frame;workdir:%s;command:Show Targets;frame;settle;frame" % t.path("here"))
        cards = [l.strip("* ") for l in b("targets") or []]
        t.check("its real kind", [l for l in cards if l.startswith(("box", "docker"))], ["box | ssh · remote machine", "docker:dev@box | Docker container · on box"])
        b("click:%s;frame" % b.one("targets:at:docker:dev@box"))
        b("key:Return;remotewait;findwait;frame")
        t.check("Connect goes to it", b.one("finddump").split("]")[0], "folder [docker://dev@box/~/")
        b.close()
    finally:
        w.end()


def test_wsl_listed_with_the_rest(t):
    w = Box(t)
    no_others(t)
    try:
        b = t.blit("ssh://box/C:/src/app", size="1400x800")
        b("remotewait;frame;" + ALL)
        t.check("a distribution, and the folder in front in it", found(b, "ubuntu"),
                ">Ubuntu-24.04  on box Ubuntu-24.04  /mnt/c/src/app  on box -- WSL distribution, Running, WSL 2, the default | WSL distribution, the folder in front")
        b.close()
        b = t.blit("wsl://Ubuntu-24.04@box" + w.linux + "/code/a.cpp", size="1400x800")
        b("remotewait;frame;command:Show the machine;frame")
        t.check("a tab on one: its machine first", b.one("finddump") + " -- " + b.one("findnotes"), "pick [] 2 : >wsl:Ubuntu-24.04@box %s -- WSL distribution | " % t.machine)
        b("key:Return;frame;machinewait:1;frame")
        t.check("named in the tab", b.one("title").startswith("Machine: wsl:Ubuntu-24.04@box"), True)
        b.close()

        # From this machine, with the Windows one known from before: a row to ask it by.
        b = t.blit(size="1400x800")
        b("frame;" + ALL)
        t.check("a Windows machine blit has been to, not connected to unasked", (found(b, "box"), states(b)), (">box box box/C:/src/app -- ssh | Windows machine: look for its distributions | ssh, a folder opened lately", "no connections"))
        b("key:Escape;command:Open a WSL distribution…;frame")
        drive.wait_for(lambda: "Ubuntu" in b.one("finddump"))
        t.check("the one there is, asked at once by the command for them", b.one("finddump").split(" : ", 1)[1].startswith("WSL distributions on box >Ubuntu-24.04  on box Debian  on box"), True)
        b.close()
    finally:
        w.end()
