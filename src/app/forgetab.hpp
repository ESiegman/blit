#pragma once
// The tab of something on the server origin is on, a pull request or an
// issue: its Markdown (a title, what it is, its description, its
// conversation) put together, the tabs open of them (which one a command is
// for), and a comment posted on one, asked first.
#include <functional>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <utility>

#include "bufferaccess.hpp"
#include "forgeread.hpp"
#include "lspaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"

namespace blit {

struct Doc;

struct ForgeText {
    std::string text;
    size_t lines = 0;  // put so far (a tab that keeps what each line is goes by it)

    void put(std::string_view line);
    void block(std::string_view body);  // (each line of it, its carriage returns left out)
    void title(i64 n, std::string_view title, std::string_view said, std::string_view url);  // (url: its page, a line of its own; "": none)
    void section(std::string_view name);  // "## NAME", an empty line before it
    void description(std::string_view body);
    void conversation(std::span<const PrView::Said> all);
};

// The tabs of one kind of thing, by the repository it is of and its number.
class ForgeTabs {
public:
    ForgeTabs(BufferAccess& docs, PanelHost& panels, LspAccess& code, const char* kind) : docs_(docs), panels_(panels), code_(code), kind_(kind) {}
    using Key = std::pair<std::string, i64>;  // (the repository's folder, its number)

    // Its tab ("Issue #7"), opened or filled again with this text.
    Doc& open(const std::string& root, i64 n, std::string text, std::string url);
    bool has(const std::string& root, i64 n) const { return tabs_.contains({root, n}); }
    std::string url(const std::string& root, i64 n) const;  // its page's, as its tab was last filled ("": not known)
    // The one whose tab is in front; none: null.
    const Key* front() const;
    // The one a command is for: the one in front, else the last opened that
    // is open still; 0 if none, or it is another repository's.
    i64 here(const std::string& root) const;

private:
    struct Tab {
        u64 id = 0, opened = 0;
        std::string url;
    };
    BufferAccess& docs_;
    PanelHost& panels_;
    LspAccess& code_;
    const char* kind_;
    std::map<Key, Tab> tabs_;
    u64 opened_ = 0;
};

// A comment typed for `what` ("issue #7"), and once it is said that it may be posted on `server`, sent.
void forge_comment(Status& status, const std::string& what, const std::string& server, std::function<void(const std::string& text)> send);

}  // namespace blit
