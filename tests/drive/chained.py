"""Machines reached through another one: a container on an ssh machine, the
compute node of a batch job through the login node (Slurm's, HTCondor's),
and a container on such a node. A terminal, a language server and saving
on each, and the whole way back again by itself when a machine in the middle
drops (the debugger's part is in debug.py, which has what it needs).
tests/fake-ssh.sh, fake-docker.sh, fake-srun.sh and
fake-condor-ssh.sh stand in for what reaches them: every "machine" is this
one, each with a home and an agent of its own.
"""

import os
import re
import shutil
import signal
import stat
import subprocess
import tempfile
import time

import drive

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\n"
# A terminal there, its prompt come. (Ctrl+` with the text it brings, as a
# real key does: agent.py says why.)
TERM = "remotewait;key:ctrl+`;text:`;frame;termwait:$"
JOB = "48211"


class Way:
    """The machine "box", a container "dev" on it, and the batch jobs whose
    nodes it reaches; proj/, which they all see."""

    def __init__(self, t):
        self.t = t
        self.box = t.path("box")        # box's home, and its jobs' nodes' (a cluster shares it)
        self.inside = t.path("inside")  # the container's
        self.jobs = t.path("jobs")
        self.proj = t.path("proj")
        for d in (self.box, self.inside, self.jobs, self.proj, t.path("state")):
            os.makedirs(d)
        t.write("state/dev", "true\n")
        self.job(JOB)
        t.write("proj/notes.txt", "hello\nworld\n")
        t.init(INIT)
        # (Short: a socket's path may be 100 letters on a Mac.)
        self.short = tempfile.mkdtemp(prefix="r")
        shell = os.environ.get("BLIT_TEST_SH", "/bin/dash" if t.mac and os.path.exists("/bin/dash") else "/bin/sh")
        t.env.update(
            {
                "BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"),
                "BLIT_FAKE_HOME": self.box,
                "BLIT_FAKE_DOWN": t.path("down"),
                "BLIT_DOCKER": os.path.join(t.here, "fake-docker.sh"),
                "BLIT_FAKE_DOCKER_STATE": t.path("state"),
                "BLIT_FAKE_DOCKER_LOG": t.path("dockerlog"),
                "BLIT_FAKE_CONTAINER_HOME": self.inside,
                "BLIT_SRUN": os.path.join(t.here, "fake-srun.sh"),
                "BLIT_CONDOR_SSH": os.path.join(t.here, "fake-condor-ssh.sh"),
                "BLIT_FAKE_JOBS": self.jobs,
                "BLIT_AGENT_RUN": os.path.join(self.short, "r"),
                "BLIT_AGENT_IDLE": "600",
                "BLIT_TERM_SHELL": "exec env PS1='$ ' %s -i" % shell,
            }
        )

    def job(self, name, nodes="n1"):
        self.t.write("jobs/" + name, nodes + "\n")

    def path(self, how, rel="/notes.txt"):
        """HOW ("docker://dev@box") and a file of the project."""
        return how + self.proj + rel

    def pids(self, *has, home=None):
        """The agents of a home whose command line has each of these."""
        r = subprocess.run(["pgrep", "-f", os.path.join(home or self.box, ".cache", "blit", "blit-agent")], stdout=subprocess.PIPE, text=True)
        found = []
        for p in r.stdout.split():
            said = subprocess.run(["ps", "-ww", "-o", "args=", "-p", p], stdout=subprocess.PIPE, text=True).stdout
            if all(h in said for h in has):
                found.append(int(p))
        return found

    def box_agent(self):
        return [p for p in self.pids("--serve") if p not in self.pids("--serve", "-slurm-") + self.pids("--serve", "-condor-")]

    def link(self, b):
        """What ssh runs on box, which blit's own connection to it is."""
        r = subprocess.run(["pgrep", "-P", str(b.proc.pid), "-f", "blit-agent"], stdout=subprocess.PIPE, text=True)
        return [int(p) for p in r.stdout.split()]

    def calls(self):
        """The jobs' programs begun, a line each."""
        try:
            with open(os.path.join(self.jobs, "log")) as f:
                return f.read().splitlines()
        except OSError:
            return []

    def down(self, why="No route to host"):
        self.t.write("down", why + "\n")

    def up(self):
        if os.path.exists(self.t.path("down")):
            os.remove(self.t.path("down"))

    def notes(self):
        with open(self.t.path("proj/notes.txt")) as f:
            return f.read()

    def clean(self, s):
        for a, b in ((self.proj, "@"), (self.box, "BOX"), (self.inside, "INSIDE"), (self.t.dir, "T")):
            s = s.replace(a, b)
        return s

    def end(self):
        for home in (self.box, self.inside):
            for p in self.pids(home=home):
                kill(p)
        shutil.rmtree(self.short, ignore_errors=True)


def kill(*pids):
    for p in pids:
        try:
            os.kill(p, signal.SIGKILL)
        except ProcessLookupError:
            pass


def states(b):
    """Each connection and how it is: "box: ready", "docker:dev@box: failed: ..."."""
    return re.sub(r"ready [^;]+", "ready", b.one("remotedump")).strip("; ")


def say(b, command, wait):
    """A command typed in the terminal in front, and the line of its answer (which has `wait`)."""
    b("text:%s;key:Return;termwait:%s" % (command, wait))
    found = []

    def answered():  # (what was typed may have it too, and shows first)
        found[:] = [l for l in b.one("termtext").split("|") if wait in l and command not in l]
        return bool(found)

    drive.wait_for(answered)
    return found[-1] if found else ""


def why_none(t, w, env, has):
    """What the list of machines says once the jobs of box have been asked for."""
    b = t.blit(w.path("ssh://box"), size="2400x900", env=env)
    b("remotewait;frame;command:Open a job's node…;frame")
    drive.wait_for(lambda: has in b.one("findfoot"))
    got = b.one("findfoot")
    b.close()
    return got


def works(t, w, how, variable, value):
    """A terminal, a file and a language server on one machine, two hops away: each there, as a variable only a program there has says."""
    b = t.blit(w.path(how), size="1600x900")
    b(TERM)
    t.check(how + ": a terminal there", say(b, "echo in:$%s:" % variable, "in:" + value), "in:%s:" % value)
    b("key:ctrl+`;text:`;frame")
    b("text:saved there, ;key:cmd+S;remotewait;frame")
    drive.wait_for(lambda: "saved" in w.notes())
    t.check(how + ": a file saved there", w.notes(), "saved there, hello\nworld\n")
    t.write("proj/notes.txt", "hello\nworld\n")
    b.close()

    fake = os.path.join(os.path.dirname(t.binary), "blit_fakelsp")
    if os.access(fake, os.X_OK):
        # (Started by a script that notes where it runs.)
        t.write("proj/server", '#!/bin/sh\necho "$%s" >"%s"\nexec "%s" --utf8\n' % (variable, t.path("served"), fake))
        os.chmod(t.path("proj/server"), 0o755)
        t.write("proj/CMakeLists.txt", "")
        t.write("proj/e.cpp", "int a;\nint b; // an ERROR here\nint c;\n")
        init = t.write("lsp.lua", 'blit.opt.git.enabled = false\nblit.opt.editor.restore = false\nblit.opt.lsp.servers.fake = { command = { "%s" }, languages = { "cpp" }, roots = { "CMakeLists.txt" } }\n' % t.path("proj/server"))
        b = t.blit(w.path(how, "/e.cpp"), env={"BLIT_INIT": init})
        b("remotewait;frame;ready;diagwait;frame;text:];text:d")
        t.check(how + ": a language server there: its diagnostic gone to", b.one("vimdump"), "NORMAL |  | 2:14 | int b; // an ERROR here")
        with open(t.path("served")) as f:
            t.check(how + ": and it ran there", f.read().strip(), value)
        b.close()


def test_a_container_on_an_ssh_machine(t):
    w = Way(t)
    try:
        works(t, w, "docker://dev@box", "HOME", w.inside)
    finally:
        w.end()


def test_a_slurm_job_through_the_login_node(t):
    w = Way(t)
    try:
        works(t, w, "slurm://%s@box" % JOB, "SLURM_JOB_ID", JOB)
        t.check("srun as it was run: a step beside the job's own, its output as it comes",
                sorted(set(w.calls())), ["srun --jobid=48211 --overlap --unbuffered --nodes=1 --ntasks=1 --cpu-bind=none"])
    finally:
        w.end()


def test_an_htcondor_job_through_the_submit_machine(t):
    w = Way(t)
    w.job("7.0")
    try:
        works(t, w, "condor://7.0@box", "BATCH_SYSTEM", "HTCondor")
    finally:
        w.end()


def test_a_container_on_a_jobs_node(t):
    # Three hops: ssh to box, srun into the job, docker exec there.
    w = Way(t)
    try:
        b = t.blit(w.path("docker://dev@slurm:%s@box" % JOB), size="1600x900")
        b(TERM)
        t.check("a terminal in it", w.clean(say(b, "echo in:$SLURM_JOB_ID:$HOME:", "in:4")), "in:48211:INSIDE:")
        t.check("each machine on the way connected", states(b), "box: ready; docker:dev@slurm:48211@box: ready; slurm:48211@box: ready")
        w.down()
        kill(*w.link(b))
        b("remotelost;frame")
        w.up()
        b("remoteback")
        t.check("the first link lost and back: all three are", states(b), "box: ready; docker:dev@slurm:48211@box: ready; slurm:48211@box: ready")
        t.check("and the terminal is the one it was", say(b, "echo still:$HOME", "still:").startswith("still:"), True)
        b.close()
    finally:
        w.end()


def comes_back(t, w, how, host):
    """A terminal two hops away, the middle dropped in each way it can be."""
    b = t.blit(w.path(how), size="1600x900")
    b(TERM)
    say(b, "kept=yes && echo set:$kept", "set:yes")

    # The link to box lost, box out of reach for a while.
    w.down()
    kill(*w.link(b))
    b("remotelost;frame")
    drive.wait_for(lambda: states(b).count("failed") == 2)
    t.check(how + ": the link to box lost: both are, and why", re.sub(r"failed: [^;]*(No route to host|connection[^;]*lost[^;]*)", "failed: gone", states(b)), "box: failed: gone; %s: failed: gone" % host)
    w.up()
    b("remoteback")
    t.check(how + ": box back: both connected again by themselves", states(b), "box: ready; %s: ready" % host)
    t.check(how + ": the terminal is the same one", say(b, "echo now:$kept", "now:"), "now:yes")

    # The agent on box gone (box restarted, its container or job's node not).
    w.down()
    kill(*w.box_agent())
    b("remotelost;frame")
    w.up()
    b("remoteback")
    t.check(how + ": the agent on box ended: both back", states(b), "box: ready; %s: ready" % host)
    t.check(how + ": and that terminal still runs, as its own machine did", say(b, "echo then:$kept", "then:"), "then:yes")

    # A file saved after all that.
    b("key:ctrl+`;text:`;frame;key:%s;text:more;key:cmd+S;remotewait;frame" % ("cmd+Down" if t.mac else "cmd+End"))
    drive.wait_for(lambda: "more" in w.notes())
    t.check(how + ": a file saved there after it", w.notes().rstrip("\n"), "hello\nworld\nmore")
    t.write("proj/notes.txt", "hello\nworld\n")
    b.close()


def test_a_dropped_middle_comes_back_container(t):
    w = Way(t)
    try:
        comes_back(t, w, "docker://dev@box", "docker:dev@box")
    finally:
        w.end()


def test_a_dropped_middle_comes_back_slurm(t):
    w = Way(t)
    try:
        comes_back(t, w, "slurm://%s@box" % JOB, "slurm:%s@box" % JOB)
    finally:
        w.end()


def test_a_dropped_middle_comes_back_condor(t):
    w = Way(t)
    w.job("7.0")
    try:
        comes_back(t, w, "condor://7.0@box", "condor:7.0@box")
    finally:
        w.end()


def test_each_job_has_an_agent_of_its_own(t):
    # Two jobs on one node (and the login node here is that node too, with one
    # home): a program started in one is in it, not in the other's step.
    w = Way(t)
    w.job("48212")
    try:
        b = t.blit(w.path("slurm://%s@box" % JOB), size="1600x900")
        b("remotewait;term:slurm://48212@box%s;remotewait;termwait:$" % w.proj)
        t.check("a terminal in the second", say(b, "echo job:$SLURM_JOB_ID", "job:"), "job:48212")
        b("term:slurm://%s@box%s;remotewait;termwait:$" % (JOB, w.proj))
        t.check("one in the first", say(b, "echo job:$SLURM_JOB_ID", "job:"), "job:48211")
        b("term:ssh://box%s;remotewait;termwait:$" % w.proj)
        t.check("and one on box, in neither", say(b, "echo job:$SLURM_JOB_ID:", "job:"), "job::")
        t.check("an agent each", [len(w.box_agent()), len(w.pids("--serve", "-slurm-48211/")), len(w.pids("--serve", "-slurm-48212/"))], [1, 1, 1])
        b.close()
    finally:
        w.end()


def test_a_node_of_several(t):
    w = Way(t)
    w.job(JOB, "n1 n2")
    try:
        b = t.blit(w.path("slurm://%s+n2@box" % JOB), size="1600x900")
        b(TERM)
        t.check("the node named", say(b, "echo node:$SLURMD_NODENAME", "node:"), "node:n2")
        b.close()
    finally:
        w.end()


def test_a_job_that_is_over(t):
    w = Way(t)
    try:
        b = t.blit(w.path("slurm://%s@box" % JOB), size="1600x900")
        b(TERM)
        os.remove(w.t.path("jobs/" + JOB))
        kill(*w.pids("--serve", "-slurm-"))
        b("remotelost;frame")
        drive.wait_for(lambda: "Unable to confirm" in states(b))
        t.check("said in srun's words, box still there", states(b),
                "box: ready; slurm:48211@box: failed: cannot connect to slurm:48211@box: srun: error: Unable to confirm allocation for job 48211: Invalid job id specified")
        b("termend")
        t.check("its terminal ended with it", re.sub(r"^.*\|", "", re.sub(r" @.*", "", b.one("termdump"))), "[connection to slurm:48211@box lost]")
        n = len(w.calls())
        b("wait:3000;frame")
        t.check("and not asked for again by itself", len(w.calls()) - n, 0)
        b.close()

        b = t.blit(w.path("condor://9.0@box"), size="1600x900")
        b("remotewait;frame")
        t.check("a job HTCondor does not have", states(b), "box: ready; condor:9.0@box: failed: cannot connect to condor:9.0@box: Unable to fetch job ad; is it still in the queue?")
        b.close()
    finally:
        w.end()


def test_quitting_as_the_machine_is_connected_to(t):
    # A container's machine that does not answer: the container's connection,
    # which waits for it, is closed all the same, and blit ends. (zed: closed
    # after its container, whose name comes first.)
    w = Way(t)
    try:
        w.down("hang")
        b = t.blit(w.path("docker://dev@zed"))
        b("frame;wait:500;frame")
        told = time.time()
        b.close()
        took = time.time() - told
        t.check("ended without it", "at once" if took < 10 else "after %.1f s" % took, "at once")
    finally:
        w.up()
        w.end()


def test_what_is_not_there(t):
    w = Way(t)
    try:
        # (Neither stand-in, nor the real one.)
        none = {"BLIT_SRUN": "no-such-srun"}
        b = t.blit(w.path("slurm://%s@box" % JOB), env=none)
        b("remotewait;frame")
        t.check("the program is not on box: named, and box works on", states(b), "box: ready; slurm:48211@box: failed: srun is not installed on box")
        b.do("open", w.path("ssh://box"))
        t.check("a file on box", b.one("remotewait;frame;statusdump")[:4], "box ")
        b.close()

        w.down("Permission denied (publickey).")
        b = t.blit(w.path("docker://dev@box"))
        b("remotewait;frame")
        t.check("box refuses us: said of both", states(b),
                "box: failed: cannot connect to box: ssh: connect to host: Permission denied (publickey).; "
                "docker:dev@box: failed: cannot connect to box: ssh: connect to host: Permission denied (publickey).")
        w.up()
        b("wait:1500;frame")
        t.check("neither tried again by itself", states(b).count("failed"), 2)
        b("command:Reconnect to the servers that dropped;remotewait;frame")
        t.check("asked to by hand: both connected", states(b), "box: ready; docker:dev@box: ready")
        b.close()
    finally:
        w.end()


def stand_ins(w, squeue=None, condor=None):
    """A PATH with squeue and condor_q as these scripts, or without one: what
    this machine has but for its own (links to it)."""
    d = w.t.path("bin")
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d)
    for name, script in (("squeue", squeue), ("condor_q", condor)):
        if script is not None:
            w.t.write("bin/" + name, "#!/bin/sh\n" + script)
            os.chmod(os.path.join(d, name), stat.S_IRWXU)
    rest = w.t.path("rest")
    if not os.path.isdir(rest):
        os.makedirs(rest)
        for there in (w.t.env.get("PATH") or os.environ["PATH"]).split(":"):
            for f in os.listdir(there) if os.path.isdir(there) else []:
                if f not in ("squeue", "condor_q") and not os.path.lexists(os.path.join(rest, f)):
                    os.symlink(os.path.join(there, f), os.path.join(rest, f))
    return {"PATH": d + ":" + rest}


def test_a_jobs_node_chosen(t):
    w = Way(t)
    w.job("48213", "n1 n2")
    try:
        env = stand_ins(w, 'echo "$*" >"%s"\necho "48211|n4|1:04|main|train net"\necho "48213|n[1-2]|2:10:00|gpu|sweep|a"\n' % t.path("asked"),
                        'echo "7.0|slot1@far.example|||fit"\n')
        b = t.blit(w.path("ssh://box"), size="1600x900", env=env)
        b("remotewait;frame;command:Open a job's node…;frame")
        drive.wait_for(lambda: "48213" in b.one("finddump"))
        drive.wait_for(lambda: "Looking" not in b.one("findfoot") and "fit" in b.one("finddump"))
        t.check("each running job's nodes, both batch systems'", b.one("finddump").split(" : ", 1)[1].split(" Jobs' nodes on " + t.machine)[0],
                "Jobs' nodes on box >48211  train net  n4  on box 48213  sweep|a    n1  on box 48213  sweep|a    n2  on box 7.0  fit  far.example  on box")
        t.check("and its queue and time", b.one("findnotes").split(" | ")[1:5], ["Slurm job's node, main 1:04", "Slurm job's node, gpu 2:10:00", "Slurm job's node, gpu 2:10:00", "HTCondor job's node"])
        b("text:48213 n2;frame;key:Return;remotewait;frame")
        t.check("the one chosen opens, at the folder it was asked from", states(b), "box: ready; slurm:48213+n2@box: ready")
        b(TERM)
        t.check("on that node", say(b, "echo node:$SLURM_JOB_ID:$SLURMD_NODENAME", "node:4"), "node:48213:n2")
        with open(t.path("asked")) as f:
            t.check("squeue as it was asked", f.read().strip(), "--me --noheader --states=RUNNING --format=%i|%N|%M|%P|%j")
        b.close()

        t.check("no batch system there: said", why_none(t, w, stand_ins(w), "No batch"), "No batch system (Slurm, HTCondor) is on box and %s" % t.machine)
        t.check("no job running: said", why_none(t, w, stand_ins(w, "exit 0\n"), "No job"), "No job of yours is running on box and %s" % t.machine)
        t.check("squeue failed: its words", why_none(t, w, stand_ins(w, 'echo "slurm_load_jobs error: Unable to contact slurm controller (connect failure)" >&2\nexit 1\n'), "could not"),
                "The jobs on box could not be listed: slurm_load_jobs error: Unable to contact slurm controller (connect failure)")
    finally:
        w.end()
