#pragma once
// "Open the Tcl console…", "Open the routed checkpoint in the Tcl console"
// and "Send the lines to the Tcl console" (apptcl.cpp): a feature of its
// own, through AppCore.
#include <SDL3/SDL_events.h>

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "appcore.hpp"

namespace blit {

class TclFeature {
public:
    explicit TclFeature(AppCore& core) : core_(core) {}
    void open();
    void open_checkpoint();
    void fill(bool to_input);
    u64 send(const std::string& cmd, std::function<void(const TclEvent&)> quiet = {});
    void command(const std::string& cmd);
    void sync();
    bool key(const SDL_KeyboardEvent& k);
    bool text(const char* text);
    void send_lines();
    void end();
    bool busy() const;
    int wait_ms() const;  // (till the running command's time on show is a second on)
    std::string dump() const;
    bool warm(const std::string& dir, const std::string& command, std::vector<std::string>* path_before, std::vector<std::string>* env);
    bool vivado();  // Vivado's Tcl session, started if it is not running: false if it could not be
    bool vivado_running() const;  // a Vivado session runs here

private:
    struct TclUi;
    void start(size_t which);
    void tab();
    void show_line();
    void run_input();
    std::map<std::string, i64> reports(const std::string& dir);
    void reports_taken(const std::string& cmd, const std::string& output);
    void object_go(const std::string& name, const std::string& kind);
    void complete();
    bool is_tab(const Doc& d) const;
    void warm_take();
    AppCore& core_;
    std::shared_ptr<TclUi> tclui_;
};

}  // namespace blit
