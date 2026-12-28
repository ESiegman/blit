#pragma once
// A board's RTT channels, semihosting output and SWO trace as tabs
// (apprtt.cpp, rtt.hpp): planned for its preset, served with its debug session
// or by its tool alone ("Open the board's RTT"), OpenOCD's channels found
// through its Tcl port, probe-rs's as DAP events: a feature of its own,
// through the parts of AppCore it takes.
#include <functional>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>

#include "boardaccess.hpp"
#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "debugaccess.hpp"
#include "deviceaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "termaccess.hpp"
#include "workspace.hpp"

namespace blit {

struct BoardDebug;
struct RttElf;
struct RttReady;
struct BoardStreams;
struct StreamPlan;

class RttFeature {
public:
    RttFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, BuildAccess& build, DebugAccess& debug,
               BoardAccess& board, TermAccess& terms, TaskRunner& tasks, DeviceAccess& devices);
    // The streams a board's session (or its tool alone) serves, from its ELF
    // as it was last read (session_ready), or read now if it was not yet.
    BoardStreams streams(const BuildTask& c, const std::string& elf, const std::string& preset, bool standalone, bool read_now = false);
    // The board's session's streams, as it starts: the plan made again, the
    // tabs opened before the debugger starts.
    void session(const BuildTask& c, const std::string& elf, bool attach, BoardDebug* plan);
    // Whether a board's session can begin now (false: its ELF read first,
    // one on another machine fetched, `go` called again then). `ask`: which
    // session.
    bool session_ready(const BuildTask& c, const std::string& elf, const std::string& preset, u64 ask, std::function<void()> go);
    void open();  // "Open the board's RTT"
    void stop();  // "Stop the board's RTT server"
    void swo_show();  // "Show the SWO trace's exceptions and PC samples"
    std::string swo_dump();
    void sync();  // (the drivers' news, the servers ended, probe-rs's events: on the main thread)
    std::string dump();  // (the tests: the link tabs, and the drivers' steps)

private:
    struct RttUi;
    void write_files(const BoardStreams& s);  // (before the tool that reads them starts)
    void serve(const BuildTask& c, const std::string& elf, const BoardStreams& s);
    u64 tab(const BuildTask& c, const std::string& elf, const StreamPlan& p);
    void start(const BuildTask& c, const std::string& elf, const std::string& preset, const BoardStreams& s);
    void make_ready(const BuildTask& c, const std::string& elf, const std::string& preset, bool standalone, std::function<void(RttReady)> then);
    static void far_ready(const std::string& elf, const std::string& preset, bool standalone, const std::string& local_dir, RttReady* f, const std::stop_token& stop);
    bool served_or_held(const BuildTask& c, bool asked);
    RttElf says(const std::string& elf) const;
    std::string readable(const std::string& elf);
    void probe_rs(const BuildTask& c, const std::string& elf);
    // Its server alone, for that configuration's board; a server's probe
    // let go of, `gone` called once it has.
    void begin(const BuildTask& c, bool asked = false);
    void probe_rs_stop(std::function<void(std::string why)> gone);
    void let_go(u64 key, std::function<void(std::string why)> gone);
    void show(u64 doc);
    // A board's tabs, its first in front (with the keyboard, where the person
    // asked for it: what is typed goes to the board, as to the serial
    // monitor's port); false: it has none.
    bool show_board(const std::string& name, bool keys);
    // The tab `doc` of a board whose RTT was just asked for (RttUi::keys_for):
    // its first that takes typing has the keyboard. `front`: the tab in front before it. (Its own id again.)
    u64 asked_for(const std::string& board, const StreamPlan& p, u64 doc, u64 front);
    std::optional<BuildTask> config(const std::string& name);
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    DebugAccess& debug_;
    BoardAccess& board_;
    TermAccess& terms_;
    TaskRunner& tasks_;
    DeviceAccess& devices_;
    std::shared_ptr<RttUi> rttui_;
    u64 swo_doc_ = 0;
};

}  // namespace blit
