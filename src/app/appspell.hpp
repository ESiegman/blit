#pragma once
// Spelling (appspell.cpp, spell.hpp): the words of the text in front checked
// as it is drawn, the wrong ones underlined, Option+Enter on one: a feature of
// its own, through the parts of AppCore it takes.
#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "frameaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

struct FrameDesc;

class SpellFeature {
public:
    SpellFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, FrameAccess& frame)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), frame_(frame) {}
    void marks(FrameDesc& fd);
    void take();
    int wait_ms() const;
    bool fix();
    std::string not_checked();  // why nothing checks spelling here ("": it is checked, or not known yet)
    std::string missing();      // the languages asked for that have no dictionary here ("": none, or not known yet)
    std::string dump();

private:
    void work_now();  // the worker started if not yet, and told the languages if they have changed
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    FrameAccess& frame_;
    std::shared_ptr<struct SpellWork> work_;
    std::shared_ptr<struct SpellUi> spell_;
};

}  // namespace blit
