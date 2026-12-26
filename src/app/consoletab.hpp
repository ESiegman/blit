#pragma once
// The tab of a console whose program blit talks to itself, a line at a time
// (MATLAB's command window, appmatlabui.cpp; the Tcl console, apptcl.cpp):
// what was sent and what came back, then a prompt and the line typed on,
// edited at its end as a shell's is, with the lines sent before.
#include <SDL3/SDL_events.h>

#include <string>
#include <string_view>
#include <vector>

#include "bufferaccess.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"

namespace blit {

class ConsoleTab {
public:
    // What Up and Down go through of the lines sent before.
    enum class Recall : u8 {
        kAll,
        kPrefix,  // only those that start with what was typed before the first Up
    };
    ConsoleTab(BufferAccess& docs, PanelHost& panels, Status& status, LayoutAccess& layout, InputAccess& input, Recall recall)
        : docs_(docs), panels_(panels), status_(status), layout_(layout), input_(input), recall_(recall) {}

    struct Line {
        std::string text;
        u8 style = 0;            // 0 plain, 2 an error, 3 the prompt's, 4 quieter (the program's own)
        std::string link, kind;  // what Enter on it goes to, and what that is ("cells"), where its feature has kinds
    };
    // Its lines are the feature's to add to (fill shows them); one already
    // shown changed, or some taken out: lines_changed.
    u64 doc = 0;
    std::vector<Line> lines;
    void put(std::string text, u8 style, std::string link = {}, std::string kind = {}) { lines.push_back({std::move(text), style, std::move(link), std::move(kind)}); }
    void put_text(std::string_view text, u8 style, const std::string& link = {});  // (a line for each of its lines)
    void lines_changed() { filled_ = 0; }

    bool is(const Doc& d) const;
    // Its tab brought up in the terminals' split (made, or brought back,
    // unless it was moved elsewhere), the keyboard on its line; fill it after.
    void open(const std::string& title);
    // The tab's text made to say the lines, then `prompt` and the line typed
    // on, the cursor there where it was on it (or `to_input`).
    void fill(const std::string& prompt, bool to_input);

    // Keys and text typed in it, when it is in front (else kNotMine, false).
    // The editor's shortcuts and Esc stay the editor's; with Vim's keys
    // (`modal`), Esc leaves the line until i or a comes back.
    enum class Key : u8 {
        kNotMine,
        kDone,
        kEnter,      // the line is to be sent: take()
        kTab,
        kInterrupt,  // Ctrl+C
        kLink,       // Enter on a line with a link: at_link()
    };
    Key key(const SDL_KeyboardEvent& k, bool modal);
    bool text(const char* text, bool modal);
    const Line& at_link() const { return lines[link_]; }

    const std::string& typed() const { return typed_; }
    std::string take();                                   // the line typed, now empty
    std::string_view before_cursor() const { return std::string_view(typed_).substr(0, at_); }
    void replace(size_t from, const std::string& text);  // from there to the cursor (a word completed)
    // A word completed by one of `all` (each starts with what is typed of it,
    // from `from` to the cursor): the one there is, with `after` it; as far as
    // they are alike; else one of them chosen.
    void offer(size_t from, const std::vector<std::string>& all, const std::string& after = {});
    // The lines sent before, the oldest first; sent: the newest now (false: as the last was).
    const std::vector<std::string>& history() const { return history_; }
    void history_is(std::vector<std::string> h) { history_ = std::move(h), recalled_ = history_.size(); }
    bool sent(const std::string& line, size_t most);

private:
    void show_line();  // the line typed on, again, alone
    void insert(const std::string& text);
    void edited();
    bool recall(bool up);

    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    LayoutAccess& layout_;
    InputAccess& input_;
    const Recall recall_;
    size_t filled_ = 0;  // how many of the lines its tab has (0: all of it is to be made again)
    std::string prompt_;
    std::string typed_;
    size_t at_ = 0;  // the cursor, a byte of it
    bool typing_ = true;
    std::vector<std::string> history_;
    size_t recalled_ = 0;  // the line of it on show (its size: none)
    std::string draft_;    // the line as typed before the first Up
    size_t link_ = 0;
};

}  // namespace blit
