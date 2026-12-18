#pragma once
// Snippets (appsnippet.cpp): a language server's completions that are
// snippets, and one's own from Lua (blit.snippet), put in with their tab
// stops and stepped through with Tab and Shift+Tab; the stops still to come
// marked; one's own offered as completions and to choose from. A feature of
// its own, through AppCore.
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "appcore.hpp"

struct SDL_KeyboardEvent;

namespace blit {

struct CompletionItem;
struct FrameDesc;
struct GridDeco;

class SnippetsFeature {
public:
    explicit SnippetsFeature(AppCore& core);
    ~SnippetsFeature();
    SnippetsFeature(const SnippetsFeature&) = delete;
    SnippetsFeature& operator=(const SnippetsFeature&) = delete;

    // A snippet in place of [from, to) in the file in front (`selected`: what
    // TM_SELECTED_TEXT is), the cursor to its first stop; whether one is
    // being filled in (anywhere), and in the file in front; it ended (Esc).
    void expand(std::string_view body, u64 from, u64 to, const std::string& selected);
    bool active() const { return run_ != nullptr; }
    bool live();
    void end();

    // Tab and Shift+Tab within a snippet, or after one of one's own triggers
    // (false: not the snippet's); one's own for a language as completions;
    // one's own for the file in front to choose from ("Insert a snippet...").
    bool key(const SDL_KeyboardEvent& k);
    void items(const std::string& lang, std::vector<CompletionItem>* out);
    void pick();

    // The stops still to come marked in the split with the keyboard; the
    // snippet under way, for the tests.
    void marks(FrameDesc& fd);
    std::string dump();

private:
    struct Run;
    void pop();
    void go(size_t k);
    Doc& front();
    AppCore& core_;
    std::shared_ptr<Run> run_;
    std::vector<GridDeco> decos_;
};

}  // namespace blit
