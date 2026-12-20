#pragma once
// "Configure the project (Kconfig)" (appkconfig.cpp): a feature of its own,
// through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

struct KcValue;

class KconfigFeature {
public:
    KconfigFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, BuildAccess& build)
        : docs_(docs), panels_(panels), status_(status), workspace_(workspace), build_(build) {}
    void open();
    void done();
    bool key(const SDL_KeyboardEvent& k);
    std::string dump();

private:
    struct KcUi;
    void fill(i64 at);
    void set(u32 item, const KcValue& v);
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    std::shared_ptr<KcUi> ui_;
};

}  // namespace blit
