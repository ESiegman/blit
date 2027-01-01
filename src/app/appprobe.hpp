#pragma once
// The debug probes plugged in, found on a thread, and the one a board is
// debugged with chosen (appprobe.cpp): a feature of its own, through the
// parts of AppCore it takes.
#include <memory>

#include "buildaccess.hpp"
#include "deviceaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct Board;
struct DeviceHost;
struct ProbeRow;
struct ProbesFound;
struct ProbesMatched;

class ProbesFeature {
public:
    ProbesFeature(TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, DeviceAccess& devices)
        : tasks_(tasks), status_(status), workspace_(workspace), build_(build), devices_(devices) {}
    bool busy() const;
    void choose(std::function<void()> after = {});  // (after: once the board is written, as Flash with none asks)
    void use(const ProbeRow& row);  // one chosen elsewhere (the Devices tab) written into the run configuration's board
    // A board that names no probe given the one plugged in that goes with it
    // (probes_for): said, when there is one; asked for, when there are
    // several (kept for the folder until blit ends); as it is when it needs
    // none, or none fits. `go` is called on the main thread, at once where
    // nothing is looked for; with null when none was chosen, or the one it
    // needs is not there (said).
    void match(const Board& board, std::function<void(const Board*)> go);
    void settle();       // (the tests: the listing waited for)
    std::string dump();  // (the tests: the last listing's rows)

private:
    struct ProbeUi;
    void found(const ProbesFound& f);
    void matched(const ProbesMatched& m);
    void say_why_not(const DeviceHost& seen, const std::vector<ProbeRow>& rows);
    void take(const std::string& root, const ProbeRow& row);
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    DeviceAccess& devices_;
    std::shared_ptr<ProbeUi> probeui_;  // (made the first time)
};

}  // namespace blit
