"""Every batch job of the user's (src/app/appslurm.cpp), on Slurm and on
HTCondor: each test runs the same on stand-ins for both, which print what
their programs print. A file submitted, watched and done; jobs submitted
elsewhere listed in the Build tab, each with its log, cancel and node; jobs
submitted together in one row; a row that stays chosen as others come; what
is said where there is no batch system, no job, or no answer.
"""

import json
import os

import drive
from chained import Way, states
from machinelist import no_others

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"


class Stand:
    """Programs that answer from files in batch/: what the test last put()."""

    def __init__(self, t, env, where="proj"):
        self.t, self.work = t, t.path(where)
        for d in ("batch", where):
            os.makedirs(t.path(d), exist_ok=True)
        for name, text in self.PROGRAMS.items():
            t.write("bin/" + name, text, 0o755)
        env["PATH"] = t.path("bin") + ":" + (env.get("PATH") or os.environ["PATH"])
        env["BLIT_FAKE_BATCH"] = t.path("batch")
        env["BLIT_SLURM_POLL_MS"] = "50"

    def put(self, *jobs):
        """The jobs there are now (job()), written at once."""
        for name, text in self.files(jobs):
            self.t.write("batch/new", text)
            os.replace(self.t.path("batch/new"), self.t.path("batch/" + name))

    def said(self, name):
        p = self.t.path("batch/" + name)
        return open(p).read().split("\n")[:-1] if os.path.exists(p) else []

    def out(self, job):
        return os.path.join(self.work, "job-%s.out" % job)


def job(n, state="running", name="train", node="n4", task=None):
    return {"n": n, "state": state, "name": name, "node": node if state == "running" else "", "task": task}


class Slurm(Stand):
    command, scheme, title = "Slurm: Submit the file as a job", "slurm", "Slurm"
    lister, domain = "squeue", ""
    file, script = "job.sh", "#!/bin/bash\n#SBATCH --job-name=train\n\npython train.py\n"
    short = {"running": "R", "waiting": "PD", "done": "CD", "failed": "F", "cancelled": "CA"}
    word = {"running": "RUNNING", "waiting": "PENDING", "done": "COMPLETED", "failed": "FAILED", "cancelled": "CANCELLED"}
    several = "%s_%%a"
    PROGRAMS = {
        "sbatch": '#!/bin/sh\n[ "$1" = --parsable ] || exit 2\n[ -f "$BLIT_FAKE_BATCH/refuse" ] && { cat "$BLIT_FAKE_BATCH/refuse" >&2; exit 1; }\necho "$2" >>"$BLIT_FAKE_BATCH/submitted"\necho 701\n',
        "squeue": '#!/bin/sh\n[ "$*" = "--me --json" ] || { echo "squeue: asked $*" >&2; exit 2; }\necho x >>"$BLIT_FAKE_BATCH/asked"\ncat "$BLIT_FAKE_BATCH/queue"\n',
        "scontrol": '#!/bin/sh\n[ "$1 $2" = "show job" ] && cat "$BLIT_FAKE_BATCH/show-$3" 2>/dev/null || { echo "slurm_load_jobs error: Invalid job id specified" >&2; exit 1; }\n',
        "sacct": '#!/bin/sh\necho "Slurm accounting storage is disabled" >&2\nexit 1\n',
        "scancel": '#!/bin/sh\necho "$1" >>"$BLIT_FAKE_BATCH/cancelled"\n',
    }
    refused = "sbatch: error: Batch job submission failed: Invalid partition name specified"
    down = "slurm_load_jobs error: Unable to contact slurm controller (connect failure)"

    def name(self, j):
        return "%s" % j["n"] if j["task"] is None else "%s_%s" % (j["n"], j["task"])

    def files(self, jobs):
        unset = {"set": False, "number": 0}
        yield "queue", json.dumps({"jobs": [{
            "job_id": j["n"] + (j["task"] or 0), "name": j["name"], "job_state": [self.word[j["state"]]], "nodes": j["node"],
            "array_job_id": unset if j["task"] is None else {"set": True, "number": j["n"]}, "array_task_id": unset if j["task"] is None else {"set": True, "number": j["task"]},
            # (As squeue has it: the script's own pattern. scontrol says the path.)
            "standard_output": os.path.join(self.work, "job-%j.out"), "current_working_directory": self.work,
        } for j in jobs if j["state"] in ("running", "waiting")]})
        for j in jobs:
            many = "" if j["task"] is None else " ArrayJobId=%s ArrayTaskId=%s" % (j["n"], j["task"])
            yield "show-" + self.name(j), "JobId=%s%s JobName=%s\n   UserId=me(1000) GroupId=me(1000)\n   JobState=%s Reason=None\n   NodeList=%s\n   WorkDir=%s\n   StdOut=%s\n" % (
                j["n"], many, j["name"], self.word[j["state"]], j["node"] or "(null)", self.work, self.out(self.name(j)))


class Condor(Stand):
    command, scheme, title = "HTCondor: Submit the file as a job", "condor", "HTCondor"
    lister, domain = "condor_q", ".example.org"  # (a machine there has its whole name)
    file, script = "job.sub", "executable = train.sh\noutput = job-$(Cluster).$(Process).out\nqueue\n"
    short = {"running": "R", "waiting": "I", "done": "C", "failed": "F", "cancelled": "X"}
    word = {"running": "RUNNING", "waiting": "IDLE", "done": "COMPLETED", "failed": "FAILED", "cancelled": "REMOVED"}
    number = {"running": 2, "waiting": 1, "done": 4, "failed": 4, "cancelled": 3}
    several = "%s.*"
    PROGRAMS = {
        "condor_submit": '#!/bin/sh\n[ "$1" = -terse ] || exit 2\n[ -f "$BLIT_FAKE_BATCH/refuse" ] && { cat "$BLIT_FAKE_BATCH/refuse" >&2; exit 1; }\necho "$2" >>"$BLIT_FAKE_BATCH/submitted"\necho "701.0 - 701.0"\n',
        "condor_q": '#!/bin/sh\n[ "$2 $3" = "-json -attributes" ] || { echo "condor_q: asked $*" >&2; exit 2; }\n'
                    'if [ "$1" = "$(id -un)" ]; then echo x >>"$BLIT_FAKE_BATCH/asked"; cat "$BLIT_FAKE_BATCH/queue"; else cat "$BLIT_FAKE_BATCH/q-$1" 2>/dev/null; fi\n',
        "condor_history": '#!/bin/sh\n[ "$2 $4 $5" = "-scanlimit -json -attributes" ] || { echo "condor_history: asked $*" >&2; exit 2; }\ncat "$BLIT_FAKE_BATCH/history-$1" 2>/dev/null || printf "[\\n]\\n"\n',
        "condor_rm": '#!/bin/sh\necho "$1" >>"$BLIT_FAKE_BATCH/cancelled"\necho "All jobs in cluster $1 have been marked for removal"\n',
    }
    refused = "ERROR: Executable file train.sh does not exist"
    down = "Error: Can't find address of local schedd"

    def name(self, j):
        return "%s.%s" % (j["n"], j["task"] or 0)

    def files(self, jobs):
        def ads(some):
            return "[\n" + "\n,\n".join(json.dumps(self.ad(j), indent=2) for j in some) + "\n]\n" if some else ""

        queued = [j for j in jobs if j["state"] in ("running", "waiting")]
        yield "queue", ads(queued)
        for n in {j["n"] for j in jobs}:
            mine = [j for j in jobs if j["n"] == n]
            for name, some in [(str(n), mine)] + [(self.name(j), [j]) for j in mine]:
                yield "q-" + name, ads([j for j in some if j in queued])
                yield "history-" + name, ads([j for j in some if j not in queued])

    def ad(self, j):
        ad = {"ClusterId": j["n"], "Cmd": "/home/me/train.sh", "Iwd": self.work, "JobBatchName": j["name"], "JobStatus": self.number[j["state"]],
              "Out": "job-%s.out" % self.name(j), "ProcId": j["task"] or 0}
        if j["node"]:
            ad["RemoteHost"] = "slot1_1@" + j["node"] + ("" if j["node"] == "n1" else ".example.org")
        if j["state"] in ("done", "failed"):
            ad.update({"ExitBySignal": False, "ExitCode": 0 if j["state"] == "done" else 3})
        return ad


def start(t, kind):
    t.init(INIT)
    s = kind(t, t.env)
    t.write("proj/" + s.file, s.script)
    s.put()
    return s


def rows(b):
    """The Build tab's jobs as drawn now."""
    return b.one("frame;jobswait;jobsdump").split(" ;; ")[0]


def until(b, want):
    """The Build tab drawn till its jobs are these (or what they are in the end)."""
    drive.wait_for(lambda: rows(b) == want, 30)
    return rows(b)


def heard(b):
    """What blit said last on its bottom line."""
    said = [l for _, answer in b.transcript for l in answer.get("log", []) + answer.get("out", []) if l.startswith("blit: ")]
    return said[-1][len("blit: "):] if said else "nothing"


def submitted(t, kind):
    s = start(t, kind)
    first = job(701, "waiting")
    s.put(first)
    b = t.blit(t.path("proj", s.file))
    b("command:%s;messagewait:701;jobswait: %s" % (s.command, s.short["waiting"]))
    only = s.name(first)
    t.check("its program given the file", s.said("submitted"), [t.path("proj", s.file)])
    t.check("waiting: its row, and the status bar's word", b.one("jobsdump"), "%s %s train ;; %s %s" % (only, s.short["waiting"], only, s.short["waiting"]))
    s.put(job(701))
    b("jobswait: R")
    t.check("running: its node too", b.one("jobsdump"), "%s R train n4 ;; %s R" % (only, only))
    s.put(job(701, "done"))
    b("jobswait:no word;frame")
    t.check("done: no word left", b.one("jobsdump"), "%s %s train ;; no word" % (only, s.short["done"]))
    t.check("and said", heard(b), "Job %s (train): done" % only)
    asked = len(s.said("asked"))
    b("wait:400;frame")
    t.check("the queue not asked any more", len(s.said("asked")) - asked, 0)
    # One that fails.
    s.put(job(701, "failed"))
    b("command:%s;messagewait:%s" % (s.command, s.word["failed"]))
    t.check("one that failed", b.one("jobsdump"), "%s F train ;; no word" % only)
    b.close()


def elsewhere(t, kind):
    """Jobs blit did not submit: found as the Build tab is shown."""
    s = start(t, kind)
    a, c = job(640), job(655, "waiting", "sweep")
    s.put(a, c)
    t.write("proj/job-%s.out" % s.name(a), "epoch 1\nepoch 2\n")
    b = t.blit(t.path("proj", s.file))
    b("buildpanel;frame")
    one, two = "%s %s sweep" % (s.name(c), s.short["waiting"]), "%s R train n4" % s.name(a)
    t.check("each a row, the latest first, no word on the status bar", (until(b, one + " | " + two), b.one("jobsdump").split(" ;; ")[1]), (one + " | " + two, "no word"))
    t.check("as drawn: the node has room", b.one("builddump:shown").split(" | ")[-1], two)
    b("key:End;frame;key:Return;jobswait;frame")
    t.check("Enter: its log", b.one("tabsdump"), "%s | job-%s.out" % (s.file, s.name(a)))
    b("buildpanel;frame;key:Home;key:N;frame")
    t.check("one that waits has no node", heard(b), "Job %s runs on no node yet" % s.name(c))
    b("key:End;frame;key:Delete")
    t.check("Delete: asked", b.one("asked"), "Cancel job %s?" % s.name(a))
    drive.wait_for(lambda: s.said("cancelled"))
    t.check("that one cancelled", s.said("cancelled"), ["640"])
    s.put(job(640, "cancelled"), c)
    two = "%s %s train" % (s.name(a), s.short["cancelled"])
    t.check("its row says so", until(b, one + " | " + two), one + " | " + two)
    s.put(job(655, "done", "sweep"))
    one = "%s %s sweep" % (s.name(c), s.short["done"])
    t.check("the other watched while the tab shows", until(b, one + " | " + two), one + " | " + two)
    # What is submitted elsewhere after: at Cmd+R.
    s.put(job(670, name="late"))
    b("buildpanel;key:cmd+r;frame")
    t.check("looked at again by hand", until(b, "%s R late n4 | %s | %s" % (s.name(job(670)), one, two)), "%s R late n4 | %s | %s" % (s.name(job(670)), one, two))
    b.close()


def chosen(t, kind):
    """The row chosen stays its job's as another comes above it."""
    s = start(t, kind)
    a, late = job(640), job(660, name="late")
    s.put(a)
    b = t.blit(t.path("proj", s.file))
    b("buildpanel;frame")
    until(b, "%s R train n4" % s.name(a))
    b("key:End;frame")
    s.put(a, late)
    both = "%s R late n4 | %s R train n4" % (s.name(late), s.name(a))
    t.check("another job comes, above it", until(b, both), both)
    b("frame;key:Delete")
    t.check("the one that was chosen is the one cancelled", b.one("asked"), "Cancel job %s?" % s.name(a))
    # The right button on the second row (the folder's line, the heading, the first job above it).
    b("key:Escape;frame")
    panel = drive.Layout(b("layoutdump")).panel
    menu = ""
    for y in range(int(panel[2]), int(panel[2]) + 400, 6):
        menu = b.one("rclick:%d,%d;frame;finddump" % (panel[0] + 40, y))
        if "Follow its log" in menu and s.name(a) in b.one("findprompt"):
            break
        b("key:Escape;frame")
    t.check("the right button: what there is to do with it", menu.split(" : ", 1)[-1], ">Follow its log Open its node Cancel it")
    b.close()


def together(t, kind):
    """An array of Slurm's, a cluster of HTCondor's: one row, counted by state."""
    s = start(t, kind)
    tasks = [job(700, task=0), job(700, node="n5", task=1), job(700, "waiting", task=2)]
    s.put(*tasks)
    for j in tasks[:2]:
        t.write("proj/job-%s.out" % s.name(j), "task %s\n" % j["task"])
    b = t.blit(t.path("proj", s.file))
    b("buildpanel;frame")
    want = "%s 2 R 1 %s train n4 +1" % (s.several % 700, s.short["waiting"])
    t.check("one row", until(b, want), want)
    t.check("as drawn: how many in each state, in place of a node", b.one("builddump:shown"), "%s R train 2 R 1 %s" % (s.several % 700, s.short["waiting"]))
    b("key:End;frame;key:Return;frame")
    t.check("whose log: each that runs", b.one("finddump").split(" : ", 1)[1], ">%s  train %s  train" % (s.name(tasks[0]), s.name(tasks[1])))
    b("key:Down;key:Return;jobswait;frame")
    t.check("the one chosen's", b.one("tabsdump"), "%s | job-%s.out" % (s.file, s.name(tasks[1])))
    b("buildpanel;frame;key:N;frame")
    t.check("and whose node", b.one("finddump").split(" : ", 1)[1], ">%s  n4%s %s  n5%s" % (s.name(tasks[0]), s.domain, s.name(tasks[1]), s.domain))
    b("key:Escape;buildpanel;frame;key:Delete")
    t.check("cancelled together, and said so", b.one("asked"), "Cancel job %s, all its tasks?" % (s.several % 700))
    drive.wait_for(lambda: s.said("cancelled"))
    t.check("by the number they share", s.said("cancelled"), ["700"])
    b.close()


def node(t, kind):
    """A job's node, from its row, through the machine its queue is on."""
    w = Way(t)
    no_others(t)
    try:
        s = kind(t, t.env)
        a = job(640, node="n1")
        s.put(a)
        w.job(s.name(a), "n1")
        b = t.blit(w.path("ssh://box"), size="1600x900")
        b("remotewait;frame;command:Show the batch jobs;frame")
        t.check("the queue of the machine in front", until(b, "%s R train n1" % s.name(a)), "%s R train n1" % s.name(a))
        b("key:End;frame;key:N;remotewait;frame")
        t.check("its node, through that machine", states(b), "box: ready; %s:%s@box: ready" % (s.scheme, s.name(a)))
        t.check("at the folder it works in", w.clean(b.one("buildpanel;frame;builddump:heading")), "In box: @")
        b.close()
        b = t.blit(w.path("ssh://box"), size="1600x900")
        b("remotewait;frame;workdir:%s;command:Show the batch jobs;frame" % t.path("me"))
        want = "%s R train n1 | on box: %s R train n1" % (s.name(a), s.name(a))  # (the stand-in answers on each)
        t.check("the project's machine's first, then the other's, named", until(b, want), want)
        b.close()
    finally:
        w.end()


def nothing(t, kind):
    s = start(t, kind)

    def look(said):
        b = t.blit(t.path("proj", s.file))
        b("command:Show the batch jobs;jobswait;frame;messagewait:%s" % said)
        got = heard(b)
        b.close()
        return got

    t.check("no job", look("No job"), "No job of yours is in the queue on " + t.machine)
    t.write("bin/" + s.lister, '#!/bin/sh\necho "%s" >&2\nexit 1\n' % s.down, 0o755)
    t.check("no answer: its words", look("could not"), "%s's queue could not be read: %s" % (s.title, s.down))
    os.remove(t.path("bin", s.lister))
    t.check("not there", look("No batch"), "No batch system (Slurm, HTCondor) is on " + t.machine)
    t.write("batch/refuse", s.refused + "\n")
    b = t.blit(t.path("proj", s.file))
    b("command:%s;messagewait:Not submitted;frame" % s.command)
    t.check("a file refused: why", heard(b), "Not submitted: " + s.refused)
    b("text:x;frame;command:%s;frame" % s.command)
    t.check("changes not saved", heard(b).split(": ")[0], s.file + " has changes not saved")
    b.close()


def test_submitted_watched_and_done_slurm(t):
    submitted(t, Slurm)


def test_submitted_watched_and_done_condor(t):
    submitted(t, Condor)


def test_submitted_elsewhere_slurm(t):
    elsewhere(t, Slurm)


def test_submitted_elsewhere_condor(t):
    elsewhere(t, Condor)


def test_the_row_chosen_stays_slurm(t):
    chosen(t, Slurm)


def test_the_row_chosen_stays_condor(t):
    chosen(t, Condor)


def test_several_in_one_row_slurm(t):
    together(t, Slurm)


def test_several_in_one_row_condor(t):
    together(t, Condor)


def test_its_node_slurm(t):
    node(t, Slurm)


def test_its_node_condor(t):
    node(t, Condor)


def test_nothing_to_list_slurm(t):
    nothing(t, Slurm)


def test_nothing_to_list_condor(t):
    nothing(t, Condor)
