#pragma once
// Snippets (appsnippet.cpp): a language server's completions that are
// snippets, and one's own from Lua (blit.snippet), put in with their tab stops
// and stepped through with Tab and Shift+Tab; the stops still to come marked;
// one's own offered as completions and to choose from. A feature of its own,
// through the parts of AppCore it takes.
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "bufferaccess.hpp"
#include "frameaccess.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "lspaccess.hpp"
#include "scriptaccess.hpp"
#include "scriptitems.hpp"
#include "snippet.hpp"
#include "status.hpp"
#include "workspace.hpp"

struct SDL_KeyboardEvent;

namespace blit {

struct CompletionItem;
struct FrameDesc;
struct GridDeco;

class SnippetsFeature {
public:
    SnippetsFeature(BufferAccess& docs, Status& status, Workspace& workspace, LspAccess& code, ScriptAccess& scripts, FrameAccess& frame,
                    LayoutAccess& layout, InputAccess& input);
    ~SnippetsFeature();
    SnippetsFeature(const SnippetsFeature&) = delete;
    SnippetsFeature& operator=(const SnippetsFeature&) = delete;

    // A snippet in place of [from, to) in the file in front (`selected`: what
    // TM_SELECTED_TEXT is), the cursor to its first stop (`own`: a script's,
    // by its number, whose functions give its body and fill in its stops; 0:
    // none); whether one is being filled in (anywhere), and in the file in
    // front; it ended (Esc).
    void expand(std::string_view body, u64 from, u64 to, const std::string& selected, u64 own = 0);
    bool active() const { return run_ != nullptr; }
    bool live();
    void end();

    // Tab and Shift+Tab within a snippet, or after one of one's own triggers
    // (false: not the snippet's); one's own for a language as completions;
    // one's own for the file in front to choose from ("Insert a snippet...").
    bool key(const SDL_KeyboardEvent& k);
    void items(const std::string& lang, std::vector<CompletionItem>* out);
    void pick();

    // Postfix templates (postfix.hpp) for the expression before the dot that
    // ends at byte `at`, as completions that take its place; the last
    // `members` have the name of a member the file has.
    void postfix(u64 at, std::vector<CompletionItem>* out, size_t* members);

    // (Tests.) Text typed at the stop the cursor is at (null: what is there
    // kept), then the next; false when that was the last.
    bool step(const std::string* typed);

    // The stops still to come marked in the split with the keyboard; the
    // snippet under way, for the tests.
    void marks(FrameDesc& fd);
    std::string dump();

private:
    struct Run;
    Snippet read(std::string_view body, u64 from, u64 to, const std::string& selected);
    ScriptSnippetAsk asking(u64 at, const std::string& selected);
    bool fill_in(size_t k);
    void pop();
    void go(size_t k);
    Doc& front();
    BufferAccess& docs_;
    Status& status_;
    Workspace& workspace_;
    LspAccess& code_;
    ScriptAccess& scripts_;
    FrameAccess& frame_;
    LayoutAccess& layout_;
    InputAccess& input_;
    std::shared_ptr<Run> run_;
    std::vector<GridDeco> decos_;
};

}  // namespace blit
