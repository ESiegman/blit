#pragma once
// DeviceAccess: the hardware shared between the features that use it: a
// debug probe, an FPGA cable, a serial port, a meter, one owner at a time
// (devicedesk.hpp). A feature that keeps hold of a device says so with
// devices().holder() in its constructor; one that needs it for a command
// runs that with device_run(); for anything else, devices().borrow() and
// give_back().
// One of the interfaces AppCore is made of (appcore.hpp): a feature that
// needs no more than these takes them, not the whole of AppCore. App lends
// it (App::Lent, appcore.cpp); calls are from the main thread.
#include <functional>
#include <string>
#include <utility>

#include "devicedesk.hpp"
#include "flash.hpp"
#include "probes.hpp"
#include "remote.hpp"
#include "status.hpp"
#include "taskrunner.hpp"

namespace blit {

class DeviceAccess {
public:
    virtual ~DeviceAccess() = default;

    // Who has each device, and the ways to have one.
    virtual DeviceDesk& devices() = 0;
};

// A command run in a terminal tab (TaskRunner::run_command) with the device
// `want` borrowed for it: whoever has it lets go first, and is given it back
// when the command ends, the device left as `after` says when it did what it
// was to (kUnknown when it did not, unless it leaves the program alone:
// kAsWas). `ended`: after that, its exit status. A device that cannot be had
// is said, and nothing is run.
inline void device_run(DeviceAccess& access, TaskRunner& tasks, Status& status, const DeviceClaim& want, const std::string& dir, const std::string& cmd, const std::string& title, DeviceAfter after,
                       std::function<void(int)> ended = {}) {
    DeviceDesk& desk = access.devices();
    desk.borrow(want, [&desk, &tasks, &status, dir, cmd, title, after, ended = std::move(ended)](u64 loan, const std::string& why) {
        if (!loan) return status.notify(title + " was not run: " + why, 1);
        tasks.run_command(dir, cmd, title, [&desk, loan, after, ended](int st) {
            desk.give_back(loan, st == 0 || after == DeviceAfter::kAsWas ? after : DeviceAfter::kUnknown);
            if (ended) ended(st);
        });
    });
}

// A board with its probe where it is plugged in now (probe_locate,
// probes.hpp), then `go`: at once here, where listing the USB devices takes
// no time; on another machine, which the listing waits for, on a worker.
// (One reset into its boot ROM through its port, Board::touch: that port.)
inline void probe_located(TaskRunner& tasks, Board board, const std::string& root, std::function<void(const Board&)> go) {
    if (!is_remote(root) || !probe_moves(board)) {
        probe_locate(&board, root);
        if (board.touch && !is_remote(root)) board.port = board_port_here(board);
        return go(board);
    }
    tasks.job([board = std::move(board), root, go = std::move(go)](std::stop_token) mutable -> std::function<void()> {
        probe_locate(&board, root);
        return [board = std::move(board), go = std::move(go)] { go(board); };
    });
}

}  // namespace blit
