#pragma once
// A line typed for a cell that asks for one (Python's input(), getpass()):
// a box under the cell, in a notebook's script, a "# %%" file's kernel and a
// note alike, or along the edge of its view while the cell is out of sight.
// It has the keyboard as it comes, unless something was typed since the cell
// was run. A feature of its own, through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "bufferaccess.hpp"
#include "frame.hpp"
#include "frameaccess.hpp"
#include "inputaccess.hpp"
#include "kernel.hpp"
#include "notebookaccess.hpp"
#include "status.hpp"

namespace blit {

class NotebookFeature;
class NoteRunFeature;

class CellInputFeature {
public:
    CellInputFeature(BufferAccess& docs, FrameAccess& frame, Status& status, InputAccess& input, NotebookAccess& views,
                     NotebookFeature& notebooks, NoteRunFeature& notes)
        : docs_(docs), frame_(frame), status_(status), input_(input), views_(views), notebooks_(notebooks), notes_(notes) {}

    void tick();  // what the cells ask now: a new one is given the keyboard, or said
    void paint(FrameDesc& fd);
    bool key(const SDL_KeyboardEvent& k);
    bool text(const char* typed);
    bool mouse_down(const SDL_MouseButtonEvent& b);
    void open();  // "Answer the cell's input()": to the tab whose cell asks, and its box

    bool any() const { return !asking_.empty(); }  // (the tests)
    std::string dump() const;                      // (the tests: each asked, "LINE PROMPT{typed}", those on show with their places)

private:
    struct Asking {
        u64 doc = 0, line = 0;
        KernelAsk ask;
        std::string typed;
        size_t caret = 0;
        // Where its box was drawn (px; w 0: nowhere), its text's left end, how far that is scrolled.
        int x = 0, y = 0, w = 0, h = 0, text_x = 0, left = 0;
    };
    static bool same(const Asking& a, const Asking& b) { return a.doc == b.doc && a.ask.key == b.ask.key && a.ask.number == b.ask.number; }
    bool in_front(const Asking& a) const;
    Asking* focused();
    void send(Asking& a, bool end);
    void go(u64 doc, u64 key, i64 number);
    static std::string shown(const Asking& a, size_t bytes);

    BufferAccess& docs_;
    FrameAccess& frame_;
    Status& status_;
    InputAccess& input_;
    NotebookAccess& views_;
    NotebookFeature& notebooks_;
    NoteRunFeature& notes_;
    std::vector<Asking> asking_;
    struct Focus {
        u64 doc = 0, key = 0;
        i64 number = 0;
    };
    std::optional<Focus> focus_;
    u64 typed_ns_ = 0;  // when something was last typed elsewhere
};

}  // namespace blit
