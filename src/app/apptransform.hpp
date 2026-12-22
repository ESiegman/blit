#pragma once
// The names' cases cycled and "Transform the text…" (apptransform.cpp, over
// texttransform.hpp): a feature of its own, through the parts of AppCore it
// takes.
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "frameaccess.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

class Editor;
enum class NameCase : u8;
enum class TransformOn : u8;

class TransformFeature {
public:
    TransformFeature(BufferAccess& docs, PanelHost& panels, Status& status, FrameAccess& frame, LayoutAccess& layout, InputAccess& input, Workspace& workspace)
        : docs_(docs), panels_(panels), status_(status), frame_(frame), layout_(layout), input_(input), workspace_(workspace) {}
    void cycle();  // "Change the name's case (snake, camel, Pascal, kebab, upper)"
    void pick();   // "Transform the text…"

private:
    // A run of the text, and what takes its place.
    struct Span {
        u64 lo = 0, hi = 0;
    };
    struct Edit {
        u64 lo = 0, hi = 0;
        std::string text;
    };
    // What each caret has selected (an empty run: nothing), in the text's order.
    struct Carets {
        std::vector<Span> at;
        size_t primary = 0;
        bool selected = false;  // one of them has something selected
        bool forward = true;    // the primary's cursor is at its selection's end
    };
    // What a transform is of, for the list while it is open.
    struct Picking {
        u64 doc = 0, revision = 0, tab = 0;
        Carets carets;
        std::vector<std::pair<u64, u64>> others;  // (with Vim: the other carets as it has them, cursor and anchor, put back if nothing is chosen)
        bool visual = false;  // (Vim's Visual mode selected it)
        bool preview = false;
    };
    // The names last cycled, for the next time at the same place.
    struct Cycled {
        u64 doc = 0, revision = 0;
        std::vector<Span> carets;
        std::vector<Span> at;
        std::vector<std::string> first;  // as they were before
        NameCase began{}, now{};
    };

    bool editable();
    Carets carets();
    std::vector<Span> places(const Editor& ed, Carets* c, TransformOn on, bool* items) const;
    bool plan(const Editor& ed, size_t which, Carets* c, std::vector<Edit>* edits, std::string* why) const;
    void apply(Editor& ed, const std::vector<Edit>& edits, const Carets& c);
    std::vector<std::string> notes(const Editor& ed) const;
    void show(int which);
    void close_tab();
    void chosen(int which);
    void cancelled();

    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    FrameAccess& frame_;
    LayoutAccess& layout_;
    InputAccess& input_;
    Workspace& workspace_;
    Picking picking_;
    Cycled cycled_;
    size_t last_ = 0;  // the transform last chosen, where the list opens
};

}  // namespace blit
