#pragma once
// The engineering scratchpad: a page of calculations with units beside the
// code, each line's answer after it (appscratchpad.cpp, over calcpage.hpp):
// a feature of its own, through the parts of AppCore it takes.
#include <string>
#include <unordered_map>
#include <vector>

#include "bufferaccess.hpp"
#include "calcpage.hpp"
#include "frameaccess.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "status.hpp"

namespace blit {

struct FrameDesc;
struct GridDeco;
struct GridNote;

class ScratchpadFeature {
public:
    ScratchpadFeature(BufferAccess& docs, FrameAccess& frame, InputAccess& input, LayoutAccess& layout, Status& status);
    ~ScratchpadFeature();
    // "Calculator…": the page shown beside the file in front with the
    // keyboard; `line`: added to it (Vim's :Calc EXPR).
    void open(const std::string& line = {});
    void add();                 // "Add a calculation…": one of the presets, chosen
    void answer();              // "Put the line's answer in the code…"
    std::vector<std::string> hover(u64 off);  // (a page's line there: its answer each way, or all of what is wrong)
    void marks(FrameDesc& fd);  // each page's answers, after its lines
    void save();                // (the page's changes on disk now: before quitting, before its tab closes)
    void tick();                // (and once typing has paused)
    int wait_ms() const;        // until tick or marks has something to do (-1: nothing)
    std::string dump();         // (the tests: the page in front's answers)

private:
    struct Page;
    Page& page_of(const Doc& d);
    bool show(std::string* why);
    void append(const std::string& lines, bool apart);
    BufferAccess& docs_;
    FrameAccess& frame_;
    InputAccess& input_;
    LayoutAccess& layout_;
    Status& status_;
    std::unordered_map<u64, Page> pages_;  // by tab
    std::vector<std::vector<GridNote>> notes_;  // by view, what is drawn now
    std::vector<std::vector<GridDeco>> decos_;
    u64 from_ = 0;  // the file it was opened from, which its answers go into
};

}  // namespace blit
