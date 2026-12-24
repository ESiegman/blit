#pragma once
// blit's own Lua scripts (init.lua, the plugins, a project's) debugged in
// the running window: stopped at breakpoints and stepped with the Debug tab
// (luadebug.hpp is their debugger), and the events they are told of listed
// as they happen with the functions that ran for each (scripttrace.hpp). A
// feature of its own, through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "debugaccess.hpp"
#include "layoutaccess.hpp"
#include "panelhost.hpp"
#include "scriptaccess.hpp"
#include "status.hpp"

namespace blit {

class ScriptDebugFeature {
public:
    ScriptDebugFeature(ScriptAccess& scripts, DebugAccess& debug, BufferAccess& docs, LayoutAccess& layout, PanelHost& panels, Status& status);
    ~ScriptDebugFeature();
    void start();        // "Debug init.lua and the plugins"
    bool start_here();   // (F5 with one of them in front and nothing else chosen; false: it is none)
    void events_show();  // "Show the scripts' events as they happen"
    void tick();         // (once a turn of the loop: the tab filled anew, and the record ended with it)
    int wait_ms() const;
    bool key(const SDL_KeyboardEvent& k);
    std::string dump();  // (the tests: the tab's text)

private:
    struct Data;
    class Host;
    bool own(const std::string& path) const;
    void events_fill();
    ScriptAccess& scripts_;
    DebugAccess& debug_;
    BufferAccess& docs_;
    LayoutAccess& layout_;
    PanelHost& panels_;
    Status& status_;
    std::unique_ptr<Data> d_;
};

}  // namespace blit
