#pragma once
// The terminals kept running (appkept.cpp, over termkeep.hpp): the tab that
// lists them, wherever they were left, with ways to join one and to end
// one; and what is said, as blit starts, of those no folder brings back.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "layoutaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "termaccess.hpp"

namespace blit {

class KeptTermsFeature {
public:
    KeptTermsFeature(BufferAccess& docs, PanelHost& panels, Status& status, TaskRunner& tasks, TermAccess& terms, LayoutAccess& layout)
        : docs_(docs), panels_(panels), status_(status), tasks_(tasks), terms_(terms), layout_(layout) {}
    void open();
    bool key(const SDL_KeyboardEvent& k);
    void started(bool folders_restore);  // (blit has: whether any runs that no folder opened will bring back, said)
    bool settled() const;  // (the tests: the list is as it was last asked for)

private:
    struct Ui;
    void look();  // (asked for on a worker, then filled)
    void fill();
    Ui& ui();
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    TaskRunner& tasks_;
    TermAccess& terms_;
    LayoutAccess& layout_;
    std::shared_ptr<Ui> ui_;  // (made the first time)
};

}  // namespace blit
