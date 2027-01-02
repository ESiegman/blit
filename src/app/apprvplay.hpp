#pragma once
// "Step through RISC-V assembly on a model core" (apprvplay.cpp): a feature
// of its own, through the parts of AppCore it takes. None of them reaches a
// board: what it steps is rvcore.hpp's model.
#include <SDL3/SDL_events.h>

#include <functional>
#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "layoutaccess.hpp"
#include "panelhost.hpp"
#include "rvcore.hpp"
#include "rvpage.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

class RvPlayFeature {
public:
    RvPlayFeature(BufferAccess& docs, LayoutAccess& layout, PanelHost& panels, Status& status, TaskRunner& tasks, Workspace& workspace)
        : docs_(docs), layout_(layout), panels_(panels), status_(status), tasks_(tasks), workspace_(workspace) {}
    void open();  // the assembly in front put in the core (an example, where that is none), before its first step
    bool key(const SDL_KeyboardEvent& k);

private:
    void put_in();  // the text assembled as it is now, with the project's instructions, and the core reset
    void fill(bool to_next = false);
    void step(const std::function<void()>& how);
    const RvPage::Spot* chosen();  // what the cursor is on
    void go();
    void set();
    void run_to();
    void memory_at();
    void predictor();
    BufferAccess& docs_;
    LayoutAccess& layout_;
    PanelHost& panels_;
    Status& status_;
    TaskRunner& tasks_;
    Workspace& workspace_;
    u64 tab_ = 0, source_ = 0;  // the page's tab, the assembly's
    u64 revision_ = 0;          // (the assembly as it was put in)
    std::string path_, text_;   // the assembly's file ("": none), and its text
    RvCore core_;
    RvView view_;
    RvPage page_;
    bool good_ = false;  // (it assembled)
};

}  // namespace blit
