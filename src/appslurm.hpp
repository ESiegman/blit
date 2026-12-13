#pragma once
// Batch jobs: "Slurm: Submit the file as a job", the jobs submitted watched
// and listed in the Build tab, "Dump a batch job's GPU waves" (appslurm.cpp):
// a feature of its own, through AppCore.
#include <memory>
#include <string>
#include <vector>

#include "appcore.hpp"

namespace blit {

struct BuildJobRow;  // a job's row in the Build tab (builds.hpp)

class SlurmFeature {
public:
    explicit SlurmFeature(AppCore& core) : core_(core) {}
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
    AppCore& core_;
    std::shared_ptr<JobsUi> ui_;
};

}  // namespace blit
