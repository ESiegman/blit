#pragma once
// The Markdown preview (appmarkdown.cpp, markdown.cpp, diagram.cpp): a tab
// beside a Markdown file that shows it drawn, Mermaid diagrams and all, drawn
// on a thread of its own so that typing never waits for it; a notebook's view
// (nbview.cpp), which is one of these beside the script of its cells;
// presenting a Markdown file slide by slide. Its pictures are the pictures'
// (appimage.hpp). A feature of its own, through the parts of AppCore it takes.
#include <map>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <SDL3/SDL_events.h>

#include "bufferaccess.hpp"
#include "frameaccess.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "notebookaccess.hpp"
#include "panelhost.hpp"
#include "perfaccess.hpp"
#include "status.hpp"
#include "syntax.hpp"
#include "taskrunner.hpp"
#include "viewaccess.hpp"
#include "workspace.hpp"

namespace blit {

class CiteFeature;
class NoteLinksFeature;
class NoteResultsFeature;
struct FrameDesc;
struct MathHover;  // (lspaccess.hpp)
struct MdPic;
struct MdRow;
struct MdView;

// A code block's colours for the preview's inks, by the grammar its word
// names (an MdCodeFn's work; a worker's call).
bool markdown_code_colours(std::string_view word, std::string_view code, std::span<const GrammarSource> grammars, const SyntaxOptions& opt, std::vector<u8>* inks);
// A notebook's picture (an output's bytes, "png") kept in blit's cache, named
// by what is in it: its file ("": it cannot be; a worker's call).
std::string markdown_keep_picture(std::string_view bytes, std::string_view kind);
// A page of Markdown another feature writes and gives keys of its own (the
// cards' review), drawn as a preview is.
struct MdPage {
    std::string text;
    std::string path;  // the file its links and pictures are found from, as if it were in it ("" none)
    std::function<bool(const SDL_KeyboardEvent&)> key;  // asked before the preview's own keys
    std::function<void()> frame;                        // before each frame it is on show
    bool beside = false;  // a new one: in the split beside, the keyboard staying where it is
    bool stay = false;    // where it was scrolled to kept when its text is another
};

class MarkdownFeature {
public:
    MarkdownFeature(CiteFeature& cites, NoteLinksFeature& notes, NoteResultsFeature& results, BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace,
                    NotebookAccess& notebooks, PerfAccess& perf, FrameAccess& frame, LayoutAccess& layout, InputAccess& input, ViewAccess& views);
    ~MarkdownFeature();
    MarkdownFeature(const MarkdownFeature&) = delete;
    MarkdownFeature& operator=(const MarkdownFeature&) = delete;

    // The file in front shown drawn, in a tab in a split to its right (or
    // that tab brought to the front, if there is one); from the preview,
    // back to its file. Presentation mode on a Markdown file: its preview
    // in its own split, in front (the file's id, whose tab comes back
    // after: 0, none presented); presenting a preview: to the next (1) or
    // the one before (-1) of its slides (--- between them, else its
    // headings).
    void open();
    u64 present();
    bool slide(Doc& view, int by);

    // A page put in its tab: `tab`'s, else a new one after the one in front,
    // with the keyboard. Which tab it is.
    u64 page(u64 tab, const std::string& title, MdPage page);

    // The previews on show drawn (their text handed to the worker when it
    // changed); the keys, the wheel and a click, for the one they are for.
    void layout(FrameDesc& fd);
    bool key(const SDL_KeyboardEvent& k);
    bool wheel(const SDL_MouseWheelEvent& w);
    bool mouse_down(const SDL_MouseButtonEvent& b);

    // Rows the worker has drawn taken into their previews (Wake::kMarkdown);
    // the diagrams' pictures no preview names let go of; whether the worker
    // has work not yet taken in; until every preview's text has been drawn
    // as it is now (the tests).
    void sync();
    void unmade();
    bool busy() const;
    void wait();

    // The math at a byte of the Markdown file in front, for the hover over
    // it (LspAccess::math_at).
    bool math_at(u64 at, u32 cols, u32 rows, MathHover* out);
    u32 math_image(const std::string& picture);

    // Pieces of a Markdown file drawn by themselves, for where they are shown
    // in the file's own text (appnotelive.cpp), each split's (`split`, its
    // number) its own: on the worker, so one asked for is there a frame or
    // two later. pieces_look: what they are drawn with now, each frame (a
    // file's width, height or colours others than they were: all are drawn
    // again, the old ones kept until then); pieces_gen: another number once
    // any has come. A piece's rows; null: not there yet. A formula in a line
    // in an ink; false: not there yet, or not to be drawn. Either says in
    // *later whether another is to come. pieces_ask, after them, hands the
    // worker what is missing, the last asked for first. (`indent`: how many
    // columns in it is, of `width`.)
    void pieces_look(u64 split, Doc& src, u32 width, u32 tall);
    u64 pieces_gen(u64 split) const;
    u64 pieces_key(u64 split) const;  // (and another once what they are drawn with is)
    const std::vector<MdRow>* piece(u64 split, const std::string& text, u32 indent, bool* later);
    bool formula(u64 split, std::string_view tex, u8 ink, MdPic* out, bool* later);
    void pieces_ask(u64 split);
    void pieces_drop(u64 split);
    u8 pieces_glyphs(u64 split);  // (the raised and lowered characters the font has)
    // A link in one drawn that does something in the note (a live result's
    // Freeze), done; `line`: the one the piece starts at. False: it is no such link.
    bool piece_follow(u64 split, const std::string& link, u32 line);
    // A picture of theirs put where its room is: its corner, cut to `clip`.
    void piece_picture(FrameDesc& fd, u64 split, const MdPic& pic, int left, int top, const int (&clip)[4]);

    // A notebook's view: whether a tab is one; the notebook a tab is of
    // (itself, or the one its view shows; null: neither); Escape in its
    // script: the keyboard to its view, in command mode there; Cmd+Shift+V
    // in a notebook: its view shown beside it, else closed; its views
    // closed; the columns its outputs have.
    u64 source_of(const Doc& view) const;  // (the file a preview shows: its tab; 0 for a notebook's view)
    static bool notebook(const Doc& d);
    Doc* nb_of(Doc& d);
    bool nb_command_mode();
    void nb_view_toggle();
    void nb_view_close(u64 source);
    void start_at(Doc& view, u64 line);              // a preview in place of its file: that line at its top
    bool read_to(const Doc& view, u64* line) const;  // and the one there now, if it has been scrolled
    u32 nb_view_room(const Doc& src);

    // For the tests: the preview in front's rows as text (1: with each
    // run's colour; 2: and its style, tone and link); where a link is on
    // screen; its first row; a notebook view's rows, a place on one; where
    // the diagrams' parts are; the date diagrams are drawn for.
    std::string dump(int how = 0);
    bool link_point(std::string_view link, float* x, float* y);
    std::string top_dump();
    std::string nb_view_dump();
    bool nb_view_point(u32 row, float* x, float* y);
    std::string diagram_dump();
    void set_today(i64 day);

private:
    struct Worker;
    Worker& worker();
    struct Pieces;
    u64 look_now(MdView& v);  // (the theme's colours in it; how its diagrams look, in a number)
    void picture_put(FrameDesc& fd, const MdView& v, const MdPic& pic, int left, int top, const int (&clip)[4]);
    // The preview under a point: its split, its tab, the row and column of
    // its cells there, and its split's bottom.
    Doc* hit(int px, int py, Pane** split, u32* row, u32* col, int* bottom);

    CiteFeature& cites_;
    NoteLinksFeature& notes_;
    NoteResultsFeature& results_;
    BufferAccess& docs_;

    PanelHost& panels_;

    TaskRunner& tasks_;

    Status& status_;

    Workspace& workspace_;

    NotebookAccess& notebooks_;

    PerfAccess& perf_;

    FrameAccess& frame_;

    LayoutAccess& layout_;

    InputAccess& input_;

    ViewAccess& views_;
    std::shared_ptr<Worker> worker_;
    struct Hovered;
    std::shared_ptr<Hovered> hovered_;  // the formula the hover shows
    std::map<u64, std::shared_ptr<Pieces>> pieces_;  // by split
};

}  // namespace blit
