#pragma once
// "Estimate power from activity" (apppoweract.cpp): a design's power worked
// out by its vendor's tool, or OpenSTA, with how often its nets changed in a
// simulation: a feature of its own, through the parts of AppCore it takes.
#include <functional>
#include <memory>
#include <stop_token>
#include <string>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "hdlaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class FpgaResultsFeature;

class PowerActivityFeature {
public:
    PowerActivityFeature(FpgaResultsFeature& results, BufferAccess& docs, Status& status, Workspace& workspace, BuildAccess& build, HdlAccess& hdl_tools, TaskRunner& tasks)
        : results_(results), docs_(docs), status_(status), workspace_(workspace), build_(build), hdl_tools_(hdl_tools), tasks_(tasks) {}
    void estimate();
    bool busy() const { return working_; }

private:
    struct Job;
    void found(std::shared_ptr<Job> job);
    void write(std::shared_ptr<Job> job, size_t design);
    void on_worker(std::shared_ptr<Job> job, void (*work)(Job&, std::stop_token), std::function<void(std::shared_ptr<Job>)> then);
    FpgaResultsFeature& results_;
    BufferAccess& docs_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    HdlAccess& hdl_tools_;
    TaskRunner& tasks_;
    bool working_ = false;
};

}  // namespace blit
