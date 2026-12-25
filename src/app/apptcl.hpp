#pragma once
// "Open the Tcl console…", "Open the routed checkpoint in the Tcl console",
// "Send the lines to the Tcl console" and "Interrupt the Tcl command" (apptcl.cpp): a feature of its own,
// through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "hdlaccess.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

// A project's routed design as a checkpoint ("": none): build/post_route.dcp,
// as blit's build.tcl keeps it, else a project run's *_routed.dcp. On another
// machine it is asked there: a worker's call.
std::string routed_checkpoint(const std::string& root);

class TclFeature {
public:
    TclFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, HdlAccess& hdl_tools, LayoutAccess& layout,
               InputAccess& input, TaskRunner& tasks)
        : docs_(docs), panels_(panels), status_(status), workspace_(workspace), hdl_tools_(hdl_tools), layout_(layout), input_(input), tasks_(tasks) {}
    void open(const std::string& lines = {});  // (lines: sent to the tool chosen)
    void open_checkpoint();
    void fill(bool to_input);
    // (0: there is no session to send it to; `quiet` is told so, before this returns.)
    u64 send(const std::string& cmd, std::function<void(const TclEvent&)> quiet = {});
    void command(const std::string& cmd);
    void sync();
    bool key(const SDL_KeyboardEvent& k);
    bool text(const char* text);
    void send_lines();
    void interrupt();  // the running command (Ctrl+C), the session kept
    void end();
    bool busy() const;
    int wait_ms() const;  // (till the running command's time on show is a second on)
    std::string dump() const;
    bool warm(const std::string& dir, const std::string& command, std::vector<std::string>* path_before, std::vector<std::string>* env);
    bool vivado();  // Vivado's Tcl session, started if it is not running (another it would end asked about first): false if it could not be
    bool vivado_running() const;  // a Vivado session runs here
    bool vivado_there() const;    // here or on another machine

    bool is_tab(const Doc& d) const;  // its console: what is typed goes to its program

private:
    struct TclUi;
    bool start(size_t which);
    bool may_start(size_t which);  // (the session that would end, where it holds something, asked about)
    void tab();
    void show_line();
    void run_input();
    std::map<std::string, i64> reports(const std::string& dir);
    void reports_taken(const std::string& cmd, const std::string& output);
    void object_go(const std::string& name, const std::string& kind);
    void complete();
    void warm_take();
    void interrupt_told(u64 id, bool takes);
    void session_gone();  // (what waited for it told so)
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    HdlAccess& hdl_tools_;
    LayoutAccess& layout_;
    InputAccess& input_;
    TaskRunner& tasks_;
    std::shared_ptr<TclUi> tclui_;
};

}  // namespace blit
