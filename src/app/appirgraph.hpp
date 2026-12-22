#pragma once
// A compiler's IR drawn (appirgraph.cpp): the control flow of the function
// at the cursor, its dominator tree, and which of the file's functions call
// which, each in a diagram tab (appdiagramview.hpp) beside the IR. A feature
// of its own, through the parts of AppCore it takes.
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "inputaccess.hpp"
#include "irgraph.hpp"
#include "layoutaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"

namespace blit {

struct Doc;

class IrGraphFeature {
public:
    IrGraphFeature(BufferAccess& docs, PanelHost& panels, LayoutAccess& layout, InputAccess& input, Status& status)
        : docs_(docs), panels_(panels), layout_(layout), input_(input), status_(status) {}
    // Where the cursor is in the file in front: kept, as the IR's tab may be
    // opened (and the front with it) before a graph is asked for.
    struct From {
        u64 tab = 0;
        u64 at = 0;
        u32 line = 0;             // (from 1)
        u32 first = 0, last = 0;  // the lines of the function it is in, and that one's name (0: none)
        std::string name;
    };
    From here();
    // A graph of the IR in tab `ir` (0: none, which was said), of the
    // function the cursor was in: drawn once the IR is made and read.
    void open(IrGraphKind kind, u64 ir, From from);
    // Each frame: those asked for whose IR is there, and those drawn whose IR changed.
    void sync();
    bool busy() const { return !asked_.empty(); }  // (the tests)

private:
    struct Asked {
        IrGraphKind kind = IrGraphKind::kFlow;
        u64 ir = 0;
        From from;
    };
    struct Shown {
        IrGraphKind kind = IrGraphKind::kFlow;
        u64 tab = 0, ir = 0, rev = 0;
        std::string function;  // as the IR names it
    };
    std::shared_ptr<const IrText> read(Doc& ir, bool* failed);
    IrGraphPlace place(const Doc& ir);
    void draw(const Asked& a, Doc& ir, const IrText& t);
    void show(IrGraphKind kind, u64 ir, u32 function, u64 at);

    BufferAccess& docs_;
    PanelHost& panels_;
    LayoutAccess& layout_;
    InputAccess& input_;
    Status& status_;
    std::vector<Asked> asked_;
    std::vector<Shown> shown_;
};

}  // namespace blit
