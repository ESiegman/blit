#pragma once
// Two files compared byte by byte (or as notebooks, PDFs, lines) in a tab of
// their own (apphexdiff.cpp): "Compare the bytes with another file…", blit
// --diff, a binary file's diff in the Git tab: a feature of its own, through
// the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "gitaccess.hpp"
#include "layoutaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"

namespace blit {

// A side of a hex diff: a file, or bytes given (have).
struct HexDiffText;

struct HexSide {
    std::string path, name, bytes;
    bool have = false;  // (bytes given: not read from path)
};

class HexDiffFeature {
public:
    HexDiffFeature(BufferAccess& docs, PanelHost& panels, Status& status, GitAccess& repo, LayoutAccess& layout, TaskRunner& tasks)
        : docs_(docs), panels_(panels), status_(status), repo_(repo), layout_(layout), tasks_(tasks) {}
    void pick(bool bytes);
    u64 files(const std::string& a, const std::string& b, std::string name_a = {}, std::string name_b = {});
    Doc& tab_for(const std::string& title);  // (the one open of that title, made again)
    void run(Doc& d, HexSide a, HexSide b, u8 kind);
    bool busy() const { return working_; }
    bool key(const SDL_KeyboardEvent& k);
    std::string dump();
    // A binary file's diff in the Git tab, as a hex diff (false: the file is
    // text, or it is not a file's diff); whether a tab waits for git show's
    // answer, and that answer.
    bool git_view(const std::vector<std::string>& args, const std::string& title, u8 kind, const std::string& rel, const std::string& root);
    bool git_waiting(u64 doc) const;
    void git_text(u64 doc, bool ok, std::string text);

private:
    void compared(u64 doc, HexDiffText& t, const std::string& why);
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    GitAccess& repo_;
    LayoutAccess& layout_;
    TaskRunner& tasks_;
    u32 working_ = 0;
    struct Wait {
        HexSide a, b;
        int waiting = 0, got = 0;
        u8 kind = 0;  // (how they are compared: hexdiff.hpp's kDiff…)
    };
    std::map<u64, Wait> waits_;  // (a binary file's diff tab, by its document: what git show is still to give it)
};

}  // namespace blit
