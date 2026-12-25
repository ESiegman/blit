#pragma once
// A note shown finished as it is edited (notelive.hpp): its lines drawn in
// place of their Markdown but for the cursor's and the other carets', its
// tables, formulas, diagrams and pictures as the preview draws them, and
// the keys of its lists and tables. The text itself is as it was, so all
// that moves in it, selects or changes it goes on as in any file: this says
// only how many rows each line takes (LineLook, which the split's wrap map
// asks) and what is on them. A feature of its own, through the parts of
// AppCore it takes.
#include <functional>
#include <map>
#include <memory>
#include <span>
#include <string>

#include "bufferaccess.hpp"
#include "frameaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

struct SDL_KeyboardEvent;

namespace blit {

class Editor;
class LineLook;
class MarkdownFeature;
class NotePropsFeature;
class NotesFeature;
class Wrap;
struct FrameDesc;
struct TextView;

class NoteLiveFeature {
public:
    NoteLiveFeature(MarkdownFeature& preview, NotesFeature& notes, NotePropsFeature& props, BufferAccess& docs, FrameAccess& frame, Status& status, Workspace& workspace);
    ~NoteLiveFeature();
    NoteLiveFeature(const NoteLiveFeature&) = delete;
    NoteLiveFeature& operator=(const NoteLiveFeature&) = delete;

    // Whether a file is shown so: a note of the notes folder as notes.live
    // says, any Markdown file as "Live note editing (on or off)" does.
    bool on(const Doc& d) const;
    void toggle();

    // A split's (by its number). look: what its wrap map asks, which knows
    // the text as it is now; drop: it shows no note any more.
    LineLook* look(u64 split, Doc& d);
    void drop(u64 split);
    void only(const std::function<bool(u64 split)>& there);  // the splits there are: any other closed
    // Before the split is laid out, and as the cursor moves: the lines whose
    // look is another now measured again in its map (`cursor`: d's cursor is
    // this split's, so its line is the one shown as it is written). `tall`:
    // the rows on show. True: rows have changed. gen: another number then.
    bool sync(u64 split, Doc& d, Wrap& w, u32 tall, bool cursor);
    u64 gen(u64 split) const;
    // Its rows on show put in the view, and what is painted over them.
    // `left`: the first column's pixel, `top` the first row's; `inks`: the
    // palette's entry for each of markdown.hpp's inks.
    struct At {
        int left = 0, top = 0, x0 = 0, y0 = 0, x1 = 0, y1 = 0, cw = 1, ch = 1;
    };
    void layout(FrameDesc& fd, u64 split, const Wrap& w, TextView& v, u64 top_row, const At& at, const u32* inks);
    // A line's first row as it is drawn, for the lines kept at a split's top (none: as it is written).
    std::span<const u32> head(u64 split, u64 line, Font& font, const u32* inks) const;

    // Where a place of the text is on a line that is drawn: which of its
    // rows, and the column along it. False: the line is as it is written.
    bool place(u64 split, u64 line, u32 col, u32* row, u32* x) const;
    // And back: a row of the split, a cell along it (between: the nearer
    // side of a character is meant). False: likewise.
    bool point(u64 split, const Wrap& w, u64 row, double x, bool between, u64* line, u32* col) const;
    // A click on a task's box ticks it, or takes the tick away; one on a
    // live result's Freeze does that, one on a query's row opens its note;
    // one on a property's name opens it as a field, one on its box turns it.
    bool click(u64 split, const Wrap& w, u64 row, double x);
    // Told of a click on a place an error names, in what a cell gave
    // ("cell:2:3", "trace:PATH:N"), `line` a line of that output.
    std::function<void(u64 doc, const std::string& link, u64 line)> on_place;

    // The keys as text is typed: Tab and Shift+Tab in a list or a table, and
    // Enter in a table; and before the commands' own keys, Option+Up and Option+Down
    // in a list. The commands say when there is nothing for them.
    bool key(const SDL_KeyboardEvent& k);
    bool move_key(const SDL_KeyboardEvent& k);
    // Enter as text is typed in any Markdown file, for Vim's Insert mode
    // and without it: in a list the next item, in a quote its next line, or
    // the end of either from an empty one. `from`: where the text changed
    // first. False: a line break as anywhere else (Shift+Enter's always is).
    bool enter(Editor& ed, u64* from);
    enum Do : u8 { kItemIn, kItemOut, kItemUp, kItemDown, kCellNext, kCellBefore };
    void run(Do what);

    std::string dump(u64 split, const Wrap& w) const;  // (the tests: the rows of the lines drawn, as text)

private:
    struct View;
    struct Drawn;
    const Drawn& drawn(View& v, u64 line, Font& font, const u32* inks) const;
    bool plain_enter_ = false;  // (the Enter on its way is Shift+Enter)
    bool list_do(int what, bool say);
    bool table_do(int what, bool say);

    MarkdownFeature& preview_;
    NotesFeature& notes_;
    NotePropsFeature& props_;
    BufferAccess& docs_;
    FrameAccess& frame_;
    Status& status_;
    Workspace& workspace_;
    std::map<u64, std::unique_ptr<View>> views_;
};

}  // namespace blit
