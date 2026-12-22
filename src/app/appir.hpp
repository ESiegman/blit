#pragma once
// The names in a compiler's IR (appir.cpp), whichever it is (ir.hpp): go to
// where one is defined, list its uses, and light them as the cursor is on
// one. A feature of its own, through the parts of AppCore it takes.
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "frameaccess.hpp"
#include "grid.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "status.hpp"

namespace blit {

struct FrameDesc;
struct IrText;

class IrFeature {
public:
    IrFeature(BufferAccess& docs, FrameAccess& frame, LayoutAccess& layout, InputAccess& input, Status& status)
        : docs_(docs), frame_(frame), layout_(layout), input_(input), status_(status) {}
    // The name at a byte of the file in front: gone to where it is defined, or
    // its uses listed (false: it is no IR, and whoever asked goes on; true
    // too where there is nothing to find, said, unless `clicked`).
    bool definition(u64 off, bool clicked = false);
    bool uses(u64 off);
    // F4: the next (or previous) of the uses listed last (false: none are).
    bool step(int by);
    void marks(FrameDesc& fd);
    // (The tests: the name at the cursor, "NAME: defined LINE, used LINE LINE..., N lit".)
    std::string dump();

private:
    std::shared_ptr<const IrText> text(int wait_ms);
    void go(u64 at);

    BufferAccess& docs_;
    FrameAccess& frame_;
    LayoutAccess& layout_;
    InputAccess& input_;
    Status& status_;
    u64 listed_doc_ = 0, listed_rev_ = 0;  // the uses listed: whose, of which text
    std::string listed_name_;
    std::vector<u32> listed_;              // and where each is
    int listed_at_ = -1;
    bool picking_ = false;                 // (the list is open)
    std::vector<GridDeco> decos_;
    u32 lit_ = 0;  // (how many names the last frame lit)
};

}  // namespace blit
