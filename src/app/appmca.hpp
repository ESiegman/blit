#pragma once
// "Analyze the throughput of the selected instructions (llvm-mca)"
// (appmca.cpp): a feature of its own, through the parts of AppCore it takes.
#include "bufferaccess.hpp"
#include "perfaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"

namespace blit {

class McaFeature {
public:
    McaFeature(BufferAccess& docs, TaskRunner& tasks, Status& status, PerfAccess& perf) : docs_(docs), tasks_(tasks), status_(status), perf_(perf) {}
    void analyze();  // "Analyze the throughput of the selected instructions (llvm-mca)"

private:
    BufferAccess& docs_;
    TaskRunner& tasks_;
    Status& status_;
    PerfAccess& perf_;
    std::string said_;  // (what its last report came to)
};

}  // namespace blit
