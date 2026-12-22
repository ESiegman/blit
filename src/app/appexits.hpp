#pragma once
// The exits of the function at the cursor lit (appexits.cpp): each return,
// throw, raise and co_return, as the syntax tree has them. A feature of its
// own, through the parts of AppCore it takes.
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "frameaccess.hpp"
#include "grid.hpp"
#include "status.hpp"

namespace blit {

struct FrameDesc;
struct SyntaxExits;

class ExitsFeature {
public:
    ExitsFeature(BufferAccess& docs, FrameAccess& frame, Status& status);
    ~ExitsFeature();
    void toggle();
    bool on() const { return on_; }
    void marks(FrameDesc& fd);
    int wait_ms() const;  // until the tree is to be asked again (-1: it is not)
    std::string dump();   // (the tests: the function's lines, and each exit lit, line:column-column)

private:
    bool ask(int wait_ms);

    BufferAccess& docs_;
    FrameAccess& frame_;
    Status& status_;
    bool on_ = false;
    std::unique_ptr<SyntaxExits> found_;
    u64 doc_ = 0, rev_ = ~0ull, at_ = ~0ull;  // what they are of
    u64 seen_rev_ = ~0ull, due_ns_ = 0;       // (typing: asked again once it pauses)
    std::vector<GridDeco> decos_;
};

}  // namespace blit
