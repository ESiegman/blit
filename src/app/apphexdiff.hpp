#pragma once
// Two files compared byte by byte (or as notebooks, PDFs, lines) in a tab of
// their own (apphexdiff.cpp): "Compare the bytes with another file…", blit
// --diff, a binary file's diff in the Git tab: a feature of its own, through
// the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "gitaccess.hpp"
#include "layoutaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "viewaccess.hpp"

namespace blit {

// A side of a hex diff: a file, or bytes given (have).
struct HexDiffText;

struct HexSide {
    std::string path, name, bytes;
    bool have = false;      // (bytes given: not read from path)
    bool may_miss = false;  // (no file at path: none, and not a fault)
};
struct HexDiffTab;

class HexDiffFeature {
public:
    HexDiffFeature(BufferAccess& docs, PanelHost& panels, Status& status, GitAccess& repo, LayoutAccess& layout, TaskRunner& tasks, ViewAccess& views)
        : docs_(docs), panels_(panels), status_(status), repo_(repo), layout_(layout), tasks_(tasks), views_(views) {}
    void pick(bool bytes);
    u64 files(const std::string& a, const std::string& b, std::string name_a = {}, std::string name_b = {});
    Doc& tab_for(const std::string& title);  // (the one open of that title, made again)
    void run(Doc& d, HexSide a, HexSide b, u8 kind);
    bool busy() const { return working_; }
    bool key(const SDL_KeyboardEvent& k);
    std::string dump();
    // A binary file's diff in the Git tab, as a hex diff (false: the file is
    // text, or it is not a file's diff).
    bool git_view(const std::vector<std::string>& args, const std::string& title, u8 kind, const std::string& rel, const std::string& root);

private:
    // Two files compared in a tab of their own, its document: as suits them,
    // or as their bytes; two pictures, in the picture compare.
    u64 compare(const std::string& a, const std::string& b, std::string name_a, std::string name_b, bool bytes);
    u64 pictures(const std::string& a, const std::string& b, const std::string& name_a, const std::string& name_b);
    // The tab, if it still shows the comparison that `of` was made for (null:
    // closed since, or another was asked for in it).
    Doc* showing(u64 doc, const std::weak_ptr<HexDiffTab>& of);
    void compared(u64 doc, const std::weak_ptr<HexDiffTab>& of, HexDiffText& t, const std::string& why);
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    GitAccess& repo_;
    LayoutAccess& layout_;
    TaskRunner& tasks_;
    ViewAccess& views_;
    u32 working_ = 0;
};

}  // namespace blit
