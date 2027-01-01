#pragma once
// The debugger's data views (appdebugdata.cpp): the CPU's vector registers
// as lanes, what the log points say as a tab and a live plot, and the order
// threads take locks in. A feature of its own, through the parts of AppCore
// it takes; what it asks the debugger is DebugFeature's to lend.
#include <SDL3/SDL_events.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "debugaccess.hpp"
#include "layoutaccess.hpp"
#include "lspaccess.hpp"
#include "panelhost.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

class DebugFeature;
class TableFeature;
struct FloatLook;

class DebugDataFeature {
public:
    DebugDataFeature(DebugFeature& debugging, TableFeature& tables, BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace,
                     DebugAccess& debug, SessionAccess& session, LayoutAccess& layout);
    ~DebugDataFeature();
    void vectors_show();  // "Show the vector registers"
    void logs_show();     // "Show what the log points say"
    void logs_plot();     // "Plot the log points' numbers"
    void locks_record();  // "Record the order threads take locks (on or off)"
    void locks_show();    // "Show the order threads take locks"
    void tick();          // (once a turn of the loop: each filled anew as what it shows changes)
    int wait_ms() const;  // (until a tab held back is filled; -1: none is)
    bool key(const SDL_KeyboardEvent& k);
    // The log points' tab, their plot and the locks' page, each in front of its
    // split: still to be read once the program has ended (layout_debug_follow).
    std::vector<u64> on_show() const;
    // The vector register's lane at a place in their tab: what the hover over
    // it says, and its bytes to look at. False: none is there.
    bool lane_hover(u64 off, ValueHover* out) const;
    bool lane_look(u64 off, FloatLook* out) const;
    std::string dump(const std::string& what);  // (the tests: "vectors", "logs", "logplot" or "locks")

private:
    struct Data;
    void vectors_ask();
    void vectors_fill();
    void lanes_choose();
    void bank_choose();
    void logs_fill();
    void plot_fill();
    void from_text(const std::function<void()>& work);
    void locks_fill(bool open);
    DebugFeature& debugging_;
    TableFeature& tables_;
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    DebugAccess& debug_;
    SessionAccess& session_;
    LayoutAccess& layout_;
    std::unique_ptr<Data> d_;
};

}  // namespace blit
