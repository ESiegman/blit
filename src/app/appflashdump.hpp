#pragma once
// The crash dump a board's firmware kept in its flash (appflashdump.cpp):
// read off the board and opened in the debugger where it crashed, and said
// when a connected board holds one that nobody has read yet. What a flash
// holds is read by dumpflash.hpp, a dump by dumpimage.hpp. A feature of its
// own, through the parts of AppCore it takes.
#include <functional>
#include <memory>
#include <string>

#include "boardaccess.hpp"
#include "buildaccess.hpp"
#include "debugaccess.hpp"
#include "deviceaccess.hpp"
#include "dumpflash.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class EspFeature;
struct DumpPlace;

class FlashDumpFeature {
public:
    FlashDumpFeature(EspFeature& esp, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, DebugAccess& debug, DeviceAccess& devices, BoardAccess& board);
    ~FlashDumpFeature();
    FlashDumpFeature(const FlashDumpFeature&) = delete;
    FlashDumpFeature& operator=(const FlashDumpFeature&) = delete;

    void read_board();  // "Read the crash dump from the board"
    // What a board said of one in a terminal, as it crashed or started.
    void said(const FlashDumpSaid& s);
    // The board is looked at (again) for one, once nothing else has it: the
    // window came to the front, a debugging session of it ended.
    void look_again(bool session_ended = false);
    void tick();
    bool busy() const;
    std::string dump() const;  // (the tests: what the last look found, and the last dump kept)

private:
    struct Ui;
    struct Reading;
    void places(const std::shared_ptr<Reading>& r);
    void ask_place(const std::shared_ptr<Reading>& r);
    void start(const std::shared_ptr<Reading>& r, const DumpPlace& p);
    void piece(const std::shared_ptr<Reading>& r, u64 size, std::function<void(std::string bytes)> then);
    void keep(const std::shared_ptr<Reading>& r, std::string bytes);
    void look();
    void offer(const std::string& text);
    EspFeature& esp_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    DebugAccess& debug_;
    DeviceAccess& devices_;
    BoardAccess& board_;
    std::shared_ptr<Ui> ui_;
};

}  // namespace blit
