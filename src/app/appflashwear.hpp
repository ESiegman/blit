#pragma once
// Flash wear (appflashwear.cpp): how often each sector of a board's
// filesystem partition was erased (flashwear.hpp), as a map in a tab
// (flashweardraw.hpp): read off the board, or from an image of the
// partition. A feature of its own, through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "deviceaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "viewaccess.hpp"
#include "workspace.hpp"

namespace blit {

class EspFeature;
struct Doc;

class FlashWearFeature {
public:
    FlashWearFeature(EspFeature& esp, BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, DeviceAccess& devices, ViewAccess& views)
        : esp_(esp), docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), devices_(devices), views_(views) {}
    void from_board();  // "Show the flash wear from the board"
    void pick();        // "Show the flash wear of an image…"
    void sync();        // each frame: painted again for a new theme or font
    bool key(const SDL_KeyboardEvent& k);
    void click(Doc& d, float px, float py);  // (window pixels) on its picture: the sector there chosen
    bool busy() const { return busy_ > 0; }
    std::string dump() const;  // the tab as the tests see it

private:
    struct Ui;
    void save(const Board& b, u64 from, u32 n, const std::string& out, const std::string& name);
    void read(const std::string& file, const std::string& name, u64 base, bool board);
    void paint();
    void footer();
    void choose(size_t sector);
    EspFeature& esp_;
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    DeviceAccess& devices_;
    ViewAccess& views_;
    std::shared_ptr<Ui> ui_;
    int busy_ = 0;         // readings and paintings under way
    std::string typed_;    // the address and size last read
};

}  // namespace blit
