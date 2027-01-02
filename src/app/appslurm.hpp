#pragma once
// Batch jobs: the file in front submitted to Slurm or HTCondor, every job of
// the user's listed in the Build tab with its log, cancel and node, "Dump a
// batch job's GPU waves" (appslurm.cpp):
// a feature of its own, through the parts of AppCore it takes.
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "common.hpp"
#include "perfaccess.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct BuildJobRow;  // a job's row in the Build tab, and what is asked of one (jobrows.hpp)
enum class JobAsk : u8;
struct JobNode;

class SlurmFeature {
public:
    SlurmFeature(BufferAccess& docs, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, PerfAccess& perf, SessionAccess& session)
        : docs_(docs), tasks_(tasks), status_(status), workspace_(workspace), build_(build), perf_(perf), session_(session) {}
    void job_submit(const std::string& scheme);  // ("slurm", "condor")
    void jobs_look();   // ("Show the batch jobs") the queues of the machine in front asked what they have
    void jobs_again();  // and those the Build tab's rows are of
    void jobs_sync();  // (the watcher has news: what it said told, the Build tab drawn again)
    bool jobs_busy();
    std::vector<BuildJobRow> jobs_drawn();  // (the Build tab's, as it draws them)
    void job_ask(const std::string& key, JobAsk what);
    std::string jobs_word();  // (the status bar's word for the jobs running)
    std::string jobs_dump();
    void job_dump_waves();

private:
    struct JobsUi;
    struct Job;
    void jobs_start();
    std::vector<BuildJobRow> jobs_rows();
    static std::vector<JobNode> nodes_of(const Job& j);
    void job_follow(const Job& j);
    void job_log(const Job& j, const std::string& id, const std::string& out);
    void job_cancel(const Job& j);
    void job_node(const Job& j);
    BufferAccess& docs_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    PerfAccess& perf_;
    SessionAccess& session_;
    std::shared_ptr<JobsUi> ui_;
};

}  // namespace blit
