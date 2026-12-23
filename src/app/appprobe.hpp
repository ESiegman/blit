#pragma once
// The debug probes plugged in, found on a thread, and the one a board is
// debugged with chosen (appprobe.cpp): a feature of its own, through the
// parts of AppCore it takes.
#include <memory>

#include "buildaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct ProbeRow;

class ProbesFeature {
public:
    ProbesFeature(TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build)
        : tasks_(tasks), status_(status), workspace_(workspace), build_(build) {}
    bool busy() const;
    void choose(std::function<void()> after = {});  // (after: once the board is written, as Flash with none asks)
    void use(const ProbeRow& row);  // one chosen elsewhere (the Devices tab) written into the run configuration's board
    void sync();
    void settle();       // (the tests: the listing waited for)
    std::string dump();  // (the tests: the last listing's rows)

private:
    struct ProbeUi;
    void take(const std::string& root, const ProbeRow& row);
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    std::shared_ptr<ProbeUi> probeui_;  // (made the first time)
};

}  // namespace blit
