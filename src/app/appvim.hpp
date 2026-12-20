#pragma once
// Modal editing in the window (appvimfeature.cpp): Vim taking up the file in
// front, keys and typed text on their way to it (with more carets than one),
// the bottom line, the matches, Visual Block's rectangle, :s's preview and
// gs's labels lit in the text, the marks kept by file in a project's state,
// <C-^>, :!CMD, Tab on the command line, the command-line window and the boxes
// of lines over the text. A feature of its own, through the parts of AppCore
// it takes. (Vim itself, the engine, is App's, lent as
// InputAccess::vim_engine; what it asks for after keys is App's too:
// appvim.cpp.)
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
#include "status.hpp"
#include "workspace.hpp"

struct SDL_KeyboardEvent;

namespace blit {

struct FrameDesc;
struct VimKey;
struct VimRequest;

class VimFeature {
public:
    VimFeature(BufferAccess& docs, Status& status, Workspace& workspace, LspAccess& code, ScriptAccess& scripts, FrameAccess& frame,
               LayoutAccess& layout, InputAccess& input);
    ~VimFeature();
    VimFeature(const VimFeature&) = delete;
    VimFeature& operator=(const VimFeature&) = delete;

    // A project's Vim state (registers, macros, history, marks, the jumps),
    // as its state file has it, and taken from one; the marks kept for a
    // file given to its document; a document closed (its marks kept by its
    // file).
    std::string state_text();
    void state_take(std::string_view text);
    void marks_in(Doc& d);
    void doc_closed(const Doc& d);

    // The document in front taken up (the one before left tidily), and what
    // Vim must know of the view; its language's comment markers and
    // indentation; the document Vim last took up (0: none), and let go of
    // (another split takes it up).
    void attach();
    void language();
    u64 attached() const { return doc_; }
    void detach() { doc_ = 0; }

    // Visual mode's selection in the file in front (false: none); whether a
    // Ctrl key is Vim's before the editor's (kCtrlShared), and whose it is
    // ("Vim's in Normal mode", "the terminal program's"; "": the editor's);
    // a key (true: Vim's), one to each caret, typed text; the mouse's
    // cursor or selection taken.
    bool selection(u64* lo, u64* hi);
    bool owns_key(const SDL_KeyboardEvent& k);
    std::string key_taken_by(const SDL_KeyboardEvent& k);
    bool key(const SDL_KeyboardEvent& k);
    u32 feed(const VimKey& v);
    void text(const char* text);
    void mouse();

    // The bottom line's height (0: modes off) and the line itself; the
    // matches, the rectangle, the preview and the labels in the split with
    // the keyboard; the bottom line and where things stand, for the tests.
    int px();
    void layout(int w, int h, FrameDesc& fd);
    void marks(FrameDesc& fd);
    std::string line_dump() const;
    std::string dump();

    // <C-^> (n > 0: the split's tab n); the document a split showed before
    // the one in front (0: none); a box of lines over the text, Esc closes
    // it, and the last one for the tests.
    void alternate(i64 n);
    u64 alternate_of(u64 split) const;
    void float_box(std::string title, std::vector<std::string> lines);
    std::string float_dump();

    // :!CMD and the rest, run off the main thread; whether any is running;
    // those that ended carried out (Wake::kShell). Tab on the command line
    // (by 1 or -1; false: not a ":" line). q:, q/ and q?, and Enter in it.
    void shell(const VimRequest& q);
    bool shell_busy() const;
    void shell_done();
    bool complete(int by);
    void cmdwin_open(char kind, const std::string& typed);
    bool cmdwin_run();

private:
    struct Ui;
    Vim& vim();
    Doc& front();
    BufferAccess& docs_;
    Status& status_;
    Workspace& workspace_;
    LspAccess& code_;
    ScriptAccess& scripts_;
    FrameAccess& frame_;
    LayoutAccess& layout_;
    InputAccess& input_;
    std::unique_ptr<Ui> ui_;
    u64 doc_ = 0;    // which document that was when Vim last looked
    u64 split_ = 0;  // and in which split (a file two splits show: its selection is drawn in that one)
};

}  // namespace blit
