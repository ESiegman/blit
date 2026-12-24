#pragma once
// Packet captures (apppcap.cpp; pcaptabs.hpp): a pcap or pcapng file in a
// tab of its own, its packets filtered, a conversation of theirs followed in
// a tab of text beside it, the data of those the project describes (its
// .blit/packets.json, a CAN database) said by its own names: a feature of its
// own, through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "bufferaccess.hpp"
#include "common.hpp"
#include "frameaccess.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

struct FrameDesc;
struct PcapView;

class PcapFeature {
public:
    PcapFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, FrameAccess& frame, LayoutAccess& layout, InputAccess& input)
        : docs_(docs), panels_(panels), status_(status), workspace_(workspace), frame_(frame), layout_(layout), input_(input) {}
    // Whether a file opens as a capture: by its name, and (a .cap, which
    // other tools write too) by its first bytes.
    static bool opens(const std::string& full);
    bool open(const std::string& full);
    void open_ask();
    // The commands, on the capture in front.
    void filter();
    void every_packet();
    void follow(bool hex);
    void go_ask();
    void times();
    void again();

    void sync();  // (Wake::kPcap)
    void layout(FrameDesc& fd);
    bool key(const SDL_KeyboardEvent& k);
    bool wheel(const SDL_MouseWheelEvent& w);
    bool mouse_down(const SDL_MouseButtonEvent& b);
    // The time bus's (timebus.hpp): a capture's chosen packet's time, whether
    // that is the wall clock's, and a time gone to.
    static bool time(const Doc& d, i64* ns);
    static bool wall_clock(const Doc& d);
    void go_time(Doc& d, i64 ns);
    // The tests: nothing read, filtered or followed; and what the tab in front
    // shows (PcapTabs::dump).
    bool busy() const;
    std::string dump(std::string_view what);

private:
    struct Tabs;  // (what the tabs are lent of the app, a conversation's tabs, the project's descriptions)
    Tabs& made();
    PcapView* front();  // the capture in front (null: none, and that is said)
    std::vector<PcapView*> views() const;
    Doc* hit(int px, int py);
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    FrameAccess& frame_;
    LayoutAccess& layout_;
    InputAccess& input_;
    std::shared_ptr<Tabs> tabs_;
};

}  // namespace blit
