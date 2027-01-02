// What the batch systems' programs print, read: Slurm's squeue, scontrol,
// sbatch and sacct (slurm.hpp), HTCondor's condor_q, condor_history and
// condor_submit (condor.hpp); and each scheduler's words for its jobs.
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "condor.hpp"
#include "slurm.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string said(const SchedJob& j) { return j.id + "/" + j.array + "/" + j.task + "/" + j.name + "/" + j.state + "/" + j.out + "/" + j.nodes + "/" + j.dir; }

static std::string said(bool read, const std::vector<SchedJob>& jobs) {
    std::string out = read ? "" : "not read";
    for (const SchedJob& j : jobs) out += "[" + said(j) + "]";
    return out;
}

static std::string squeue(const std::string& text) {
    std::vector<SchedJob> jobs;
    const bool read = slurm_parse_squeue_json(text, &jobs);
    return said(read, jobs);
}

static std::string condor(const std::string& text) {
    std::vector<SchedJob> jobs;
    const bool read = condor_parse_json(text, &jobs);
    return said(read, jobs);
}

static void slurm_reads() {
    check("squeue, the older form", squeue(R"({"jobs": [{"job_id": 7, "name": "train", "job_state": "RUNNING", "array_job_id": 0, "array_task_id": null, "nodes": "n[1-2]", "standard_output": "/w/slurm-7.out", "current_working_directory": "/w"}]})"),
          "[7///train/RUNNING//w/slurm-7.out/n[1-2]//w]");
    check("squeue, the newer, an array; a log not yet a path", squeue("Welcome {to} it\n" R"({"jobs": [{"job_id": 9, "name": "a", "job_state": ["PENDING"], "array_job_id": {"set": true, "number": 9}, "array_task_id": {"set": false, "number": 0}, "array_task_string": "3-10%2", "nodes": "", "standard_output": "/w/slurm-%A_%a.out", "current_working_directory": "/w"}]})"),
          "[9_[3-10%2]/9/[3-10%2]/a/PENDING////w]");
    check("and where Slurm says it whole", squeue(R"({"jobs": [{"job_id": 7, "name": "t", "job_state": ["RUNNING"], "standard_output": "/w/%j.out", "stdout_expanded": "/w/7.out"}]})"), "[7///t/RUNNING//w/7.out//]");
    check("not JSON", squeue("squeue: error"), "not read");
    SchedJob j;
    slurm_parse_scontrol("JobId=7 JobName=my job\n   UserId=me(1) JobState=RUNNING Reason=None\n   NodeList=n4\n   WorkDir=/a b\n   StdErr=/a b/e\n   StdOut=/a b/o\n", &j);
    check("scontrol", said(j), "7///my job/RUNNING//a b/o/n4//a b");
    SchedJob waits;
    slurm_parse_scontrol("JobId=8 JobName=x\n   JobState=PENDING Reason=Priority\n   NodeList=(null)\n", &waits);
    check("scontrol: no node yet", said(waits), "8///x/PENDING///");
    check("sbatch", slurm_parse_sbatch("note\n48211;cluster") + "|" + slurm_parse_sbatch("sbatch: error: no"), "48211|");
    check("sacct", slurm_parse_sacct("7_1|COMPLETED\n7_2|CANCELLED by 1000\n", "7") + "|" + slurm_parse_sacct("8|FAILED\n", "7"), "CANCELLED|");
}

static void condor_reads() {
    check("condor_q", condor(R"(Welcome [to] it
[
{
  "ClusterId": 7,
  "Cmd": "/home/me/fit.sh",
  "Err": "fit.err",
  "Iwd": "/home/me",
  "JobStatus": 2,
  "Out": "fit.0.out",
  "ProcId": 0,
  "RemoteHost": "slot1_1@node7.example.org"
}
,
{
  "ClusterId": 7,
  "Cmd": "/home/me/fit.sh",
  "Iwd": "/home/me",
  "JobBatchName": "my fit",
  "JobStatus": 1,
  "Out": "/scratch/1.out",
  "ProcId": 1
}
]
)"),
          "[7.0/7/0/fit.sh/RUNNING//home/me/fit.0.out/slot1_1@node7.example.org//home/me][7.1/7/1/my fit/IDLE//scratch/1.out///home/me]");
    check("no job: nothing printed, or an empty list", condor("\n") + condor("[\n]\n"), "");
    check("not JSON", condor("-- Failed to fetch ads from: <10.0.0.1:9618>\n"), "not read");
    const auto state = [](const std::string& ad) {
        std::vector<SchedJob> jobs;
        condor_parse_json(R"([{"ClusterId": 1, "ProcId": 0, )" + ad + "}]", &jobs);
        return jobs.empty() ? "none" : jobs[0].state + " " + condor_short_state(jobs[0].state) + (condor_live(jobs[0].state) ? " live" : "");
    };
    std::string all;
    for (int i = 1; i <= 8; ++i) all += state("\"JobStatus\": " + std::to_string(i)) + "; ";
    check("its states", all, "IDLE I live; RUNNING R live; REMOVED X; COMPLETED C; HELD H live; TRANSFERRING_OUTPUT > live; SUSPENDED S live; ? ?; ");
    check("ended with another code than 0, or by a signal", state(R"("JobStatus": 4, "ExitCode": 3)") + "; " + state(R"("JobStatus": 4, "ExitBySignal": true)") + "; " + state(R"("JobStatus": 4, "ExitCode": 0, "ExitBySignal": false)"),
          "FAILED F; FAILED F; COMPLETED C");
    check("condor_submit -terse", condor_parse_submit("7.0 - 7.0") + "|" + condor_parse_submit("WARNING: the line 'x = 1' was unused\n12.0 - 12.9\n") + "|" + condor_parse_submit("ERROR: Failed to parse command file (line 3)."), "7|12|");
    const auto one = [](std::vector<std::string> states) {
        std::vector<SchedJob> jobs;
        for (const std::string& s : states) {
            SchedJob j;
            j.state = s, j.array = "7", j.id = "7." + std::to_string(jobs.size());
            jobs.push_back(j);
        }
        return condor_one(jobs).id + " " + condor_one(jobs).state;
    };
    check("a cluster as one", one({"IDLE", "RUNNING"}) + " " + one({"COMPLETED", "HELD"}) + " " + one({"COMPLETED", "REMOVED"}) + " " + one({"COMPLETED"}), "7 RUNNING 7 HELD 7 REMOVED 7.0 COMPLETED");
}

int main() {
    slurm_reads();
    condor_reads();
    std::string all;
    for (const std::shared_ptr<Scheduler>& s : schedulers())
        all += std::string(s->scheme()) + " " + s->name() + " " + s->submits() + " " + s->folded_id("7") + (s->folds(1) ? " folds one" : "") + (s->signals() ? " signals" : "") + "; ";
    check("the schedulers", all, "slurm Slurm sbatch 7_%a folds one signals; condor HTCondor condor_submit 7.*; ");
    if (!failed) std::printf("batch jobs: all passed\n");
    return failed ? 1 : 0;
}
