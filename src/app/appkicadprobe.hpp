#pragma once
// The board and the sources, probed across (appkicadprobe.cpp): "Follow the
// signal to the board" (an RTL port's or a firmware pin's way to its
// connector, signalchain.hpp, in a diagram tab), "Show the board (KiCad)"
// (its layout and its sheets drawn, boardsketch.hpp, a net or a part lit),
// and "Link with KiCad" (what is chosen in either lit in the other,
// kicadlink.hpp). A feature of its own, over KicadFeature's reading of the
// schematic and the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <functional>
#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "hdlaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "viewaccess.hpp"
#include "workspace.hpp"

namespace blit {

class KicadFeature;
struct BoardPick;
struct Doc;

class KicadProbeFeature {
public:
    KicadProbeFeature(KicadFeature& kicad, BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, HdlAccess& hdl_tools,
                      ViewAccess& views)
        : kicad_(kicad), docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), hdl_tools_(hdl_tools), views_(views) {}
    ~KicadProbeFeature();
    KicadProbeFeature(const KicadProbeFeature&) = delete;
    KicadProbeFeature& operator=(const KicadProbeFeature&) = delete;

    void follow();
    void show();
    void link();                          // (and again: let go)
    void saved(const std::string& path);  // a file its tabs are read from saved
    void sync();                          // each frame: painted again for a new theme or font; KiCad's files saved again
    bool key(const SDL_KeyboardEvent& k);
    bool click(Doc& d, float px, float py);  // (window pixels) on its picture: what is there chosen
    bool busy() const;
    std::string dump() const;  // (the tests: the board tab, what is chosen, the link)
    bool window_at(const std::string& what, float* px, float* py) const;  // (the tests: where a net, a part or its pin, "R1.2", is drawn)

private:
    struct Ui;
    struct Loaded;
    struct Asked;
    Ui& ui();
    void load(std::function<void()> then);
    void read(const std::string& sch, const std::string& pcb, std::shared_ptr<struct KicadDesign> design, std::function<void()> then);
    std::string lone_board() const;
    Asked asked();
    void follow_now(const Asked& a);
    void chain_tab(bool again);
    void open_board();
    void choose(BoardPick p, bool from_kicad);
    void paint();
    void footer();
    void find();
    void source();
    void heard();

    KicadFeature& kicad_;
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    HdlAccess& hdl_tools_;
    ViewAccess& views_;
    std::shared_ptr<Ui> ui_;  // (made the first time)
};

}  // namespace blit
