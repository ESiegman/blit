"""Batch jobs (src/editor/slurm.cpp, src/app/appslurm.cpp), against stand-ins for
Slurm's programs that print what each version of Slurm prints: a file
submitted with sbatch; the queue asked (squeue --me --json, the 23.x form
and the older one) while a job is in it, and not after; scontrol for where
a job writes and how it ended; the Jobs section of the Build tab and the
status bar's word; Enter opening the log, Delete cancelling; an array's
tasks folded into one row; #SBATCH after the first command said; what
Slurm's programs print read by the parsers.
"""

import json
import os
import re
import time

import drive

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"

SBATCH = """#!/bin/sh
# sbatch --parsable FILE
[ "$1" = --parsable ] || { echo "sbatch: not --parsable" >&2; exit 1; }
[ -f "$2" ] || { echo "sbatch: error: Unable to open file $2" >&2; exit 1; }
echo "$2" > "$BLIT_FAKE_SLURM/submitted"
n=$(cat "$BLIT_FAKE_SLURM/next" 2>/dev/null || echo 48211)
echo $((n + 1)) > "$BLIT_FAKE_SLURM/next"
echo "$n;cluster"
"""
SQUEUE = """#!/bin/sh
[ "$1 $2" = "--me --json" ] || { echo "squeue: asked $*" >&2; exit 1; }
echo x >> "$BLIT_FAKE_SLURM/asked"
cat "$BLIT_FAKE_SLURM/queue.json" 2>/dev/null || echo '{"jobs": []}'
"""
SQUEUE_HELD = """#!/bin/sh
# As it is when it is asked, said once there is no hold.
q=$(cat "$BLIT_FAKE_SLURM/queue.json")
if [ -f "$BLIT_FAKE_SLURM/hold" ]; then
    touch "$BLIT_FAKE_SLURM/holding"
    while [ -f "$BLIT_FAKE_SLURM/hold" ]; do sleep 0.05; done
fi
printf '%s\\n' "$q"
"""
SCONTROL = """#!/bin/sh
cat "$BLIT_FAKE_SLURM/show-$3.txt" 2>/dev/null || { echo "slurm_load_jobs error: Invalid job id specified" >&2; exit 1; }
"""
SACCT = """#!/bin/sh
# sacct -n -P -X -o JobID,State -j ID
[ "$1 $2 $3 $4 $5 $6" = "-n -P -X -o JobID,State -j" ] || { echo "sacct: asked $*" >&2; exit 1; }
cat "$BLIT_FAKE_SLURM/sacct-$7.txt" 2>/dev/null || { echo "Slurm accounting storage is disabled" >&2; exit 1; }
"""
SCANCEL = """#!/bin/sh
# (--signal=QUIT: rocr-debug-agent's waves to the job's log, from dump.txt and dump-to.)
case "$1" in --signal=*) echo "$1 $2" >> "$BLIT_FAKE_SLURM/signalled"; [ -f "$BLIT_FAKE_SLURM/dump-to" ] && cat "$BLIT_FAKE_SLURM/dump.txt" >> "$(cat "$BLIT_FAKE_SLURM/dump-to")"; exit 0;; esac
echo "$1" >> "$BLIT_FAKE_SLURM/cancelled"
echo '{"jobs": []}' > "$BLIT_FAKE_SLURM/queue.json"
f="$BLIT_FAKE_SLURM/show-$1.txt"
[ -f "$f" ] && sed 's/JobState=[A-Z_]*/JobState=CANCELLED/' "$f" > "$f.new" && mv "$f.new" "$f"
exit 0
"""

SCRIPT = "#!/bin/bash\n#SBATCH --job-name=train\n#SBATCH --time=01:00:00\n\npython train.py\n"


def show(job, state, out, array=None, task=None):
    """What scontrol show job prints for one."""
    a = " ArrayJobId=%s ArrayTaskId=%s" % (array, task) if array else ""
    return (
        "JobId=%s%s JobName=train\n   UserId=me(1000) GroupId=me(1000) MCS_label=N/A\n   JobState=%s Reason=None Dependency=(null)\n"
        "   WorkDir=/home/me\n   StdErr=%s\n   StdIn=/dev/null\n   StdOut=%s\n" % (job, a, state, out, out)
    )


def setup(t):
    t.init(INIT)
    t.env["HOME"] = t.path("home")
    t.env["SHELL"] = "/bin/sh"
    os.makedirs(t.path("home"), exist_ok=True)
    os.makedirs(t.path("slurm"), exist_ok=True)
    for name, text in (("sbatch", SBATCH), ("squeue", SQUEUE), ("scontrol", SCONTROL), ("scancel", SCANCEL), ("sacct", SACCT)):
        t.write("bin/" + name, text, 0o755)
    t.env["PATH"] = t.path("bin") + ":" + t.env["PATH"]
    t.env["BLIT_FAKE_SLURM"] = t.path("slurm")
    t.env["BLIT_SLURM_POLL_MS"] = "50"
    t.write("proj/job.sh", SCRIPT)


def queue(t, jobs):
    t.write("slurm/queue.json", json.dumps({"jobs": jobs}))


def asked(t):
    p = t.path("slurm/asked")
    return len(open(p).read().split()) if os.path.exists(p) else 0


def steps(t, file, parts, size="1200x700"):
    """A blit on `file`, each part run (a script, or a Python step), what it printed."""
    b = t.blit(file, size=size)
    out = list(b.started)
    try:
        for p in parts:
            if isinstance(p, str):
                a = b._send({"script": p})
                if "error" in a:
                    raise drive.Failed(a["error"])
                out += a.get("log", []) + a.get("out", [])
            else:
                p(b)
    finally:
        b.close()
    return [l.replace(t.dir, "@") for l in out]


def test_a_job_submitted_watched_and_done(t):
    setup(t)
    log = t.path("proj/slurm-48211.out")
    t.write("slurm/show-48211.txt", show("48211", "PENDING", log))
    queue(t, [{"job_id": 48211, "name": "train", "job_state": ["PENDING"], "array_job_id": {"set": False, "number": 0}, "array_task_id": {"set": False, "number": 0}}])
    left = {}

    def running(b):
        queue(t, [{"job_id": 48211, "name": "train", "job_state": ["RUNNING"], "array_job_id": {"set": False, "number": 0}, "array_task_id": {"set": False, "number": 0}}])
        t.write("proj/slurm-48211.out", "epoch 1\n")

    def ended(b):
        queue(t, [])
        t.write("slurm/show-48211.txt", show("48211", "COMPLETED", log))

    def quiet(b):
        left["at"] = asked(t)

    got = steps(t, t.path("proj/job.sh"), [
        "command:Slurm: Submit the file as a job;jobswait:PD;jobsdump", running, "jobswait: R;jobsdump;buildpanel;frame;builddump:rows",
        ended, "jobswait:CD;jobsdump", quiet, "frame;frame;frame",
    ])
    t.check("submitted: said, its row and the status bar's word as the queue has it", [l for l in got if "48211" in l or "train" in l][:4],
            ["blit: Submitted batch job 48211", "48211 PD train ;; 48211 PD", "48211 R train ;; 48211 R", "48211 R train"])
    t.check("sbatch given the file", open(t.path("slurm/submitted")).read().strip(), t.path("proj/job.sh"))
    t.check("done: said once, the row says so, no word on the status bar", [l for l in got if "done" in l or "CD" in l], ["blit: Job 48211 (train): done", "48211 CD train ;; no word"])
    t.check("the queue no longer asked once no job is in it", asked(t) - left["at"], 0)


def test_submitted_as_the_queue_is_asked(t):
    # A second job, submitted while the queue is being asked (slow, and not
    # yet with it) and not known of by scontrol yet either: watched on.
    setup(t)
    t.write("bin/squeue", SQUEUE_HELD, 0o755)
    t.write("proj/job2.sh", SCRIPT)
    job = lambda n, state: {"job_id": n, "name": "train", "job_state": [state], "array_job_id": {"set": False, "number": 0}, "array_task_id": {"set": False, "number": 0}}
    queue(t, [job(48211, "RUNNING")])

    def held(b):
        t.write("slurm/hold", "")
        drive.wait_for(lambda: os.path.exists(t.path("slurm/holding")), 20)

    def on(b):
        queue(t, [job(48211, "RUNNING"), job(48212, "RUNNING")])
        os.remove(t.path("slurm/hold"))

    got = steps(t, t.path("proj/job.sh"), ["command:Slurm: Submit the file as a job;jobswait:48211 R", held,
                                           "open:%s;command:Slurm: Submit the file as a job;messagewait:48212" % t.path("proj/job2.sh"), on, "jobswait:48212 R;jobsdump"])
    t.check("both watched", "48211 R train" in got[-1] and "48212 R train" in got[-1] or got, True)
    t.check("neither said to be done", [l for l in got if "done" in l or "ended" in l], [])


def test_quitting_as_the_queue_does_not_answer(t):
    # A squeue that hangs (a scheduler that is down): blit ends all the same,
    # without waiting for it.
    setup(t)
    queue(t, [])
    b = t.blit(t.path("proj/job.sh"), size="1200x700")
    try:
        t.write("bin/squeue", "#!/bin/sh\n: >'%s'\nexec sleep 25\n" % t.path("hung"), 0o755)
        b("command:Slurm: Submit the file as a job;frame")
        drive.wait_for(lambda: os.path.exists(t.path("hung")))
        told = time.time()
    finally:
        b.close()
    took = time.time() - told
    t.check("ended without it", "at once" if took < 10 else "after %.1f s" % took, "at once")


def test_following_and_cancelling(t):
    setup(t)
    log = t.path("proj/slurm-48211.out")
    t.write("proj/slurm-48211.out", "epoch 1\nepoch 2\n")
    t.write("slurm/show-48211.txt", show("48211", "RUNNING", log))
    queue(t, [{"job_id": 48211, "name": "train", "job_state": "RUNNING", "array_job_id": 0, "array_task_id": 0}])  # (Slurm 21 and 22's form)
    got = steps(t, t.path("proj/job.sh"), [
        "command:Slurm: Submit the file as a job;jobswait: R;buildpanel;frame;builddump:rows;key:Return;frame;tabsdump;dump",
        "buildpanel;frame;key:Delete;asked;jobswait:CA;jobsdump",
    ])
    t.check("Enter: the log opened", [l for l in got if "slurm-48211.out" in l][:1], ["job.sh | slurm-48211.out"])
    t.check("Delete: asked, then scancel, and the row says how it ended", [l for l in got if "Cancel" in l or " CA" in l],
            ["Cancel job 48211?", "blit: Job 48211 (train): CANCELLED", "48211 CA train ;; no word"])
    t.check("scancel given the job", open(t.path("slurm/cancelled")).read().strip(), "48211")


def test_a_job_slurm_has_forgotten(t):
    # (Away for longer than Slurm keeps a job that is over: scontrol knows it
    # no longer. Its accounts may, and else how it ended is not known.)
    setup(t)
    log = t.path("proj/slurm-48211.out")
    job = [{"job_id": 48211, "name": "train", "job_state": ["RUNNING"], "array_job_id": {"set": False, "number": 0}, "array_task_id": {"set": False, "number": 0}}]

    def forgotten(b):
        os.remove(t.path("slurm/show-48211.txt"))
        queue(t, [])

    def ended(said):
        t.write("slurm/next", "48211")
        t.write("slurm/show-48211.txt", show("48211", "RUNNING", log))
        queue(t, job)
        got = steps(t, t.path("proj/job.sh"), ["command:Slurm: Submit the file as a job;jobswait: R", forgotten, "jobswait:%s;jobsdump" % said])
        return [l for l in got if "(train)" in l or l.startswith("48211 " + said)]

    t.write("slurm/sacct-48211.txt", "48211|OUT_OF_MEMORY\n")
    t.check("how it ended, from its accounts", ended("OOM"), ["blit: Job 48211 (train): OUT_OF_MEMORY", "48211 OOM train ;; no word"])
    os.remove(t.path("slurm/sacct-48211.txt"))
    t.check("no accounts: not said to be done", ended("ENDED"), ["blit: Job 48211 (train): ended; Slurm no longer says how", "48211 ENDED train ;; no word"])


def test_a_login_shell_that_speaks(t):
    # (A banner of the login shell's files before what each program prints,
    # and a warning of squeue's own: the queue is read all the same.)
    setup(t)
    log = t.path("proj/slurm-48211.out")
    t.write("home/.profile", "echo 'Welcome to {cluster}'\necho\necho '{ be nice }'\n")
    t.write("bin/squeue", SQUEUE.replace("echo x >>", "echo 'squeue: warning: a slow controller' >&2\necho x >>"), 0o755)
    t.write("slurm/show-48211.txt", show("48211", "RUNNING", log))
    queue(t, [{"job_id": 48211, "name": "train", "job_state": ["RUNNING"], "array_job_id": {"set": False, "number": 0}, "array_task_id": {"set": False, "number": 0}}])

    def ended(b):
        t.write("slurm/show-48211.txt", show("48211", "FAILED", log))
        queue(t, [])

    got = steps(t, t.path("proj/job.sh"), ["command:Slurm: Submit the file as a job;jobswait: R;jobsdump", ended, "jobswait: F;jobsdump"])
    t.check("the queue read past the banner and the warning", [l for l in got if ";;" in l or "queue" in l or "(train)" in l],
            ["48211 R train ;; 48211 R", "blit: Job 48211 (train): FAILED", "48211 F train ;; no word"])
    # squeue failing: why, in its own words.
    t.write("bin/squeue", "#!/bin/sh\necho 'slurm_load_jobs error: Unable to contact slurm controller' >&2\nexit 1\n", 0o755)
    t.write("slurm/next", "48211")
    got = steps(t, t.path("proj/job.sh"), ["command:Slurm: Submit the file as a job;jobswait:?"])
    t.check("not to be read: why", [l for l in got if "could not" in l], ["blit: Slurm's queue could not be read: slurm_load_jobs error: Unable to contact slurm controller"])


def test_an_array(t):
    setup(t)
    t.write("slurm/show-48300.txt", show("48300", "RUNNING", t.path("proj/slurm-48300_1.out"), "48300", "1"))
    t.write("slurm/next", "48300")
    queue(t, [
        {"job_id": 48301, "name": "sweep", "job_state": ["RUNNING"], "array_job_id": {"set": True, "number": 48300}, "array_task_id": {"set": True, "number": 1}},
        {"job_id": 48302, "name": "sweep", "job_state": ["RUNNING"], "array_job_id": {"set": True, "number": 48300}, "array_task_id": {"set": True, "number": 2}},
        {"job_id": 48300, "name": "sweep", "job_state": ["PENDING"], "array_job_id": {"set": True, "number": 48300}, "array_task_id": {"set": False, "number": 0}, "array_task_string": "3-10%2"},
    ])
    got = steps(t, t.path("proj/job.sh"), ["command:Slurm: Submit the file as a job;jobswait:PD;jobsdump"])
    t.check("an array's tasks: one row, counted by state", [l for l in got if "48300" in l and ";;" in l], ["48300_%a 2 R 8 PD sweep ;; 48300 2 R 8 PD"])


def test_late_directives_and_failures(t):
    setup(t)
    t.write("proj/late.sh", "#!/bin/bash\n#SBATCH --time=1:00\necho start\n#SBATCH --mem=4G\n")
    got = steps(t, t.path("proj/late.sh"), ["command:Slurm: Submit the file as a job;jobswait"])
    t.check("#SBATCH after the first command: said", [l for l in got if "SBATCH" in l], ["blit: #SBATCH on line 4 comes after the first command: sbatch takes no notice of it"])
    os.remove(t.path("bin/sbatch"))
    t.write("bin/sbatch", "#!/bin/sh\necho 'sbatch: error: Batch job submission failed: Invalid account or account/partition combination specified' >&2\nexit 1\n", 0o755)
    got = steps(t, t.path("proj/job.sh"), ["command:Slurm: Submit the file as a job;jobswait;jobsdump"])
    t.check("refused: why, and no row", [l for l in got if "sbatch" in l or "jobs" in l],
            ["blit: Not submitted: sbatch: error: Batch job submission failed: Invalid account or account/partition combination specified", "no jobs ;; no word"])
    got = steps(t, t.path("proj/job.sh"), ["vim:Gox<Esc>;command:Slurm: Submit the file as a job"])
    t.check("changes not saved: said", got[-1:], ["blit: job.sh has changes not saved: sbatch reads the file"])


def test_a_hung_jobs_gpu_waves(t):
    # "Dump a batch job's GPU waves": the running job's steps sent SIGQUIT
    # (asked first), and the waves rocr-debug-agent wrote to its log opened.
    setup(t)
    log = t.path("proj/slurm-48211.out")
    t.write("proj/slurm-48211.out", "epoch 1\n")
    t.write("proj/k_fault.hip", "".join("line %d\n" % i for i in range(1, 30)))
    t.write("slurm/dump.txt", open(os.path.join(t.here, "gpu", "rocgdb", "debug-agent-dump.txt")).read().replace("/tmp/blit-m20/", t.path("proj") + "/"))
    t.write("slurm/dump-to", log)
    t.write("slurm/show-48211.txt", show("48211", "RUNNING", log))
    queue(t, [{"job_id": 48211, "name": "train", "job_state": ["RUNNING"], "array_job_id": {"set": False, "number": 0}, "array_task_id": {"set": False, "number": 0}}])
    got = steps(t, t.path("proj/job.sh"), [
        "command:Slurm: Submit the file as a job;jobswait: R;command:Dump a batch job's GPU waves;askeddefault;asked;problemswait:MEMORY_VIOLATION;frame;tabsdump;problemsdump",
    ])
    t.check("asked first", [l for l in got if l.startswith("Send job")], ["Send job 48211's steps SIGQUIT?"])
    t.check("Return is Cancel's", "Cancel" in got, True)
    t.check("scancel --signal=QUIT, the job's steps", open(t.path("slurm/signalled")).read().strip(), "--signal=QUIT 48211")
    t.check("its log opened as a GPU dump, its places problems", got[-1].split(" | ")[-3:], ["GPU dump: slurm-48211.out 1", "file @/proj/k_fault.hip", ">E 11 MEMORY_VIOLATION in bad(float*, int): 2 waves"])
