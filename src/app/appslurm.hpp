#pragma once
// Batch jobs: "Slurm: Submit the file as a job", the jobs submitted watched
// and listed in the Build tab, "Dump a batch job's GPU waves" (appslurm.cpp):
// a feature of its own, through the parts of AppCore it takes.
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "perfaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct BuildJobRow;  // a job's row in the Build tab (builds.hpp)

class SlurmFeature {
public:
    SlurmFeature(BufferAccess& docs, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, PerfAccess& perf)
        : docs_(docs), tasks_(tasks), status_(status), workspace_(workspace), build_(build), perf_(perf) {}
    void job_submit();
    void jobs_sync();  // (the watcher has news: what it said told, the Build tab drawn again)
    bool jobs_busy();
    std::vector<BuildJobRow> jobs_rows();
    std::string jobs_word();  // (the status bar's word for the jobs running)
    std::string jobs_dump();
    void job_follow(size_t i);  // (a job's log opened)
    void job_cancel(size_t i);
    void job_dump_waves();

private:
    struct JobsUi;
    void jobs_start();
    void jobs_look();
    BufferAccess& docs_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    PerfAccess& perf_;
    std::shared_ptr<JobsUi> ui_;
};

}  // namespace blit
