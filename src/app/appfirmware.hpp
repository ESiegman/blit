#pragma once
// ESP-IDF's and PlatformIO's tasks that are blit's own (appfirmware.cpp):
// Flash, on the run configuration's board, and Monitor, its board's serial
// port in a serial tab: a feature of its own, through the parts of AppCore it
// takes.
#include <functional>
#include <memory>

#include "boardaccess.hpp"
#include "buildaccess.hpp"
#include "deviceaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "termaccess.hpp"
#include "workspace.hpp"

namespace blit {

class FirmwareFeature {
public:
    FirmwareFeature(TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, BoardAccess& board, TermAccess& terms, DeviceAccess& devices)
        : tasks_(tasks), status_(status), workspace_(workspace), build_(build), board_(board), terms_(terms), devices_(devices) {}
    bool busy() const;  // the ports being listed
    // The task's firmware on the board of the run configuration that has
    // one, if one does, with what that board does not say from the finder's.
    BuildTask board(const BuildTask& task);
    void monitor(const BuildTask& task);
    void settle();  // (the tests: the ports listed, waited for)
    // A finder's task run on the board by its own tool (PlatformIO's upload):
    // the board borrowed for it, then `go`; its run (its terminal; 0: it did
    // not start); and that run ended, the board given back.
    void borrow(const BuildTask& task, std::function<void(const std::string& port)> go);
    void running(u64 doc);
    void ended(u64 doc, bool well);

private:
    struct FirmwareUi;
    void listed(const BuildTask& of, const std::vector<struct ProbeRow>& ports);
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    BoardAccess& board_;
    TermAccess& terms_;
    DeviceAccess& devices_;
    std::shared_ptr<FirmwareUi> firmwareui_;  // (made the first time)
};

}  // namespace blit
