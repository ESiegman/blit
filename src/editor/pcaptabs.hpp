#pragma once
// The packet capture tabs: a pcap or pcapng file (pcapfile.hpp) as a table
// of its packets, the one chosen under it as a tree of its headers' fields
// and as bytes, the field's own lit. Read on a worker, its packets shown as
// they are found; filtered (pcapfilter.hpp) on another, those that pass
// shown as they are; only the rows on show are ever put into words. This is
// what the tabs show and what they are asked; the app around them
// (apppcap.cpp) has the tabs and the splits, and is the Host.
//
// A tab's view (PcapView) is the app's to keep, with its tab. What a worker
// finds wakes the main loop as Wake::kPcap.
#include <SDL3/SDL_events.h>

#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "look.hpp"

namespace blit {

struct FrameDesc;
struct PcapStream;
struct PcapView;

// A packet's data, and what is known of how it came: its ports, or its
// identifier on a CAN bus.
struct PcapData {
    std::string_view bytes;
    u16 sport = 0, dport = 0;
    bool can = false, extended = false;
    u32 id = 0;
};
// What a project's own descriptions say of it (.blit/packets.json, a CAN
// database): a row of the tree each, under one that names it.
struct PcapOwnField {
    std::string text;      // "temp: 21.5"
    u32 at = 0, len = 0;   // from the data's start
};
struct PcapOwn {
    std::string name;      // "" none knows it
    std::string from;      // the file that describes it
    std::vector<PcapOwnField> fields;
};

class PcapTabs {
public:
    struct Host {
        virtual ~Host() = default;
        virtual TabLooks looks() = 0;
        virtual float scroll_lines() = 0;  // lines a notch of the mouse wheel
        virtual void redraw() = 0;
        virtual void copy(const std::string& text) = 0;  // into the system's clipboard
        // Something typed for tab `doc` (its view given to the answer, if the tab is still there).
        // (wrong: why what was typed there before will not do, said under the line.)
        virtual void ask_text(u64 doc, const std::string& title, const std::string& typed, std::function<void(PcapView&, const std::string&)> answer, const std::string& wrong = {}) = 0;
        virtual PcapOwn own_packet(const PcapData& data) = 0;  // what the project's descriptions make of a packet's data
        // A conversation followed, to be read in a tab of its own; `start`
        // the capture's first time. (hex: as bytes; else as fits it.)
        virtual void stream(u64 doc, std::shared_ptr<const PcapStream> s, i64 start, bool hex) = 0;
    };

    explicit PcapTabs(Host& host);
    ~PcapTabs();
    PcapTabs(const PcapTabs&) = delete;
    PcapTabs& operator=(const PcapTabs&) = delete;

    static bool is_pcap_path(std::string_view path);  // .pcap, .pcapng, .cap by its name

    // A view of the capture at `full` for tab `doc`, read from now (another
    // machine's fetched first).
    std::shared_ptr<PcapView> open(const std::string& full, u64 doc);
    void again(PcapView& v);  // the file read again, the packet chosen kept
    // What the workers have done.
    void sync(std::span<PcapView* const> all);
    struct Placed {
        PcapView* view;
        int x, y, w, h;
    };
    void layout(std::span<const Placed> on_show, FrameDesc& fd);
    static bool hit(const PcapView& v, int px, int py);  // (in pixels: as last laid out)

    bool key(PcapView& v, const SDL_KeyboardEvent& k);  // whether it was the tab's
    void wheel(PcapView& v, const SDL_MouseWheelEvent& e, float px, float py);
    void mouse_down(PcapView& v, const SDL_MouseButtonEvent& b, float px, float py);

    // The commands, which the keys do too.
    void filter_ask(PcapView& v);                       // (in the tree, the field chosen offered)
    void filter(PcapView& v, const std::string& typed); // ("": every packet)
    void follow(PcapView& v, bool hex);
    void times(PcapView& v);                            // the next way of saying when
    void go(PcapView& v, u64 packet);                   // to a packet, from 0 (one the filter hides: the filter taken off)

    // The shared time cursor (timebus.hpp): the chosen packet's time, Unix
    // ns; false while there is none. And the last packet by a time chosen.
    static bool time(const PcapView& v, i64* ns);
    static bool wall_clock(const PcapView& v);  // its times are a wall clock's (not a device's from when it started)
    void go_time(PcapView& v, i64 ns);

    bool busy(std::span<PcapView* const> all) const;
    // (The tests: the tab as they see it; "rows", "tree" and "bytes", those
    // on show; "clip", what was copied.)
    std::string dump(const PcapView& v, std::string_view what) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace blit
