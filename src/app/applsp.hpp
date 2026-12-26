#pragma once
// The language servers' part of the editor (applsp.cpp): a server started for
// each file with text one could have, and what it offers: completion (with the
// open files' words and one's snippets where none completes, a notebook's
// kernel's and the plugins'), the hover, signature help, squiggles and the
// cursor line's problems, inlay hints and the servers' colours, the uses of
// the name at the cursor, go to definition and back, references,
// implementations and the rest, the outline and the project's symbols, call
// and type hierarchies, rename, formatting, code actions, code lenses,
// document links, the servers' own commands, their logs and restarts, and the
// files they watch. A feature of its own, through the parts of AppCore it
// takes. (The client itself, Lsp, stays App's: it lets go of the documents'
// text before they go.)
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_keycode.h>

#include "boardaccess.hpp"
#include "bufferaccess.hpp"
#include "debugaccess.hpp"
#include "docsaccess.hpp"
#include "frameaccess.hpp"
#include "hdlaccess.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "lspaccess.hpp"
#include "notebookaccess.hpp"
#include "panelhost.hpp"
#include "pythonaccess.hpp"
#include "refactoraccess.hpp"
#include "scriptaccess.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "symbolfilter.hpp"
#include "taskrunner.hpp"
#include "termaccess.hpp"
#include "workspace.hpp"

namespace blit {

class Lsp;
enum class LspPlaceKind : u8;
struct LspWorkspaceEdit;
struct CompletionItem;
struct InlayHint;
struct LspLink;
struct LspLocation;
struct LspPlace;
struct LspSymbol;
struct FrameDesc;
struct GridSpec;
struct GridNote;
struct ResultHit;
struct LspAction;
struct SyntaxStructure;

class LspFeature {
public:
    LspFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, DebugAccess& debug, BoardAccess& board,
               HdlAccess& hdl_tools, LspAccess& code, RefactorAccess& refactors, PythonAccess& python, NotebookAccess& notebooks, ScriptAccess& scripts, DocsAccess& pages,
               TermAccess& terms, FrameAccess& frame, LayoutAccess& layout, InputAccess& input, SessionAccess& session);
    ~LspFeature();
    LspFeature(const LspFeature&) = delete;
    LspFeature& operator=(const LspFeature&) = delete;

    // The document the language server is following, if any; a count that
    // goes up whenever lsp_gutter()'s marks may have changed.
    Doc* followed() const { return lsp_doc_; }
    u64 marks_gen() const { return lsp_marks_gen_; }

    enum : u32 { kPopCompletion = 1, kPopHover = 2, kPopSignature = 4, kPopAll = 7 };
    // The popups' kinds as floats are drawn (App's kFx: FrameAccess::float_popup).
    enum : int { kFxCompletion = 0, kFxDoc = 1, kFxHover = 2, kFxSignature = 3 };
    void start_lsp();
    void env_came();  // a project's environment: the servers started without it start again
    void stop_lsp(bool keep_server = false);  // keep_server: the next file may be one for it too
    void sync_lsp();
    void lsp_close(u32 what);
    void hover_quiet();
    void request_completion(char trigger, bool again = false);
    void postfix_ask(u64 start);  // the postfix templates for the expression before the word at `start` (postfix.hpp)
    bool filter_completions();
    void accept_completion();
    bool note_completion(bool ask);  // the names for a [[link]] being typed in a note, listed (false: none is)
    bool completion_is_typed();
    void show_hover(u64 off, bool at_cursor);
    bool array_hover(u64 off, const std::string& expr, const std::function<void()>& none);  // an array of a running Python's asked for, its rows to come, or none() (false: there is no Python to ask)
    int lsp_wait_ms() const;
    void lsp_tick();
    void lsp_mouse(float x, float y);
    void lsp_mouse_away(float x, float y);  // it has left the text, for there (a tab bar, a panel; -1, -1: the window)
    void goto_definition();
    void go_back();
    void lsp_typed(std::string_view text);
    // Completion where no server completes the file: its words and one's
    // own snippets.
    bool own_completion() const;
    bool code_file() const;
    void own_completions(u64 start, u64 cur);
    void complete_path();  // Vim's Ctrl-X Ctrl-F: the path before the cursor completed from its folder

    const std::vector<CompletionItem>& comp_items() const;
    void comp_kernel(u64 anchor, std::vector<CompletionItem> items);  // a notebook's kernel's completions, shown with the rest
    // A plugin's completions (blit.complete) for the word at `anchor` in
    // buffer `doc`, shown with the rest; and its words in the hover box.
    void comp_script(u64 doc, u64 anchor, const std::string& source, std::vector<CompletionItem> items);
    struct HoverLine {
        std::string text;
        u32 ink = 0, style = 0;
        bool rule = false;
    };
    void hover_script(u64 doc, u64 off, std::vector<HoverLine> lines);
    u64 comp_items_serial() const;
    bool lsp_key(const SDL_KeyboardEvent& k);
    bool lsp_completing() const;  // a completion list is open
    void lsp_after_key(SDL_Keycode key);
    bool lsp_overload_key(const SDL_KeyboardEvent& k);  // Option+Up/Down: the signature's overloads
    bool lsp_click(float x, float y, bool cmd);
    // gx and Cmd+click: the server's document link at offset, else (gx) the
    // address or file name written there, (a click) the definition.
    void lsp_link(u64 offset, std::string word, bool click);
    void link_follow(const LspLink& l);
    void link_unlinked(u64 offset, std::string word, bool click);

    void lsp_decorate(const GridSpec& g);
    void lsp_layout(int w, int h, FrameDesc& fd);
    void lsp_forgive();  // servers that failed may be tried again
    u32 lsp_popups_open() const;  // how many popups the last layout drew
    // Every tab with text a server could have is open on one (didOpen and
    // didClose follow the tabs); and a document about to go is let go of.
    void lsp_reconcile();
    void cells_reconcile(Doc& d, bool wanted, bool one_folder, const std::function<const std::vector<LspServer>&(const std::string& folder)>& list_of);
    void none_installed(const std::string& lang, const std::vector<LspServer>& mine, const std::string& folder);
    void cell_look(u64 off);
    void cell_free();
    std::string why_none(const Doc& d);  // (why it has no server, in words)
    void lsp_forget(const Doc& d);
    void lsp_saved_new(const Doc& d);  // (a file saved: its server tried again, if none took it before)
    // Shift+F12 (Vim's gr): the references to the name at the cursor, in a
    // list; F4 / Shift+F4 step through them while it is the last list made.
    void lsp_references();
    bool lsp_step(int by);
    // Finding one's way: implementations, type definitions and
    // declarations (one gone to, several listed as references are); the
    // header for a source file or the source for a header; the file's
    // outline; the project's symbols, asked for as they are typed.
    void lsp_places(LspPlaceKind kind);
    void lsp_show_places(std::vector<LspPlace> list, const std::string& word);
    bool lsp_go_place(const std::string& path, u32 line, u32 character, bool utf16);  // a server's place (from 0; its column as it counts); false: its file could not be opened
    void lsp_switch_header();
    void other_half_ask(const std::string& path, std::function<void(const std::string& other)> then);  // the other half of the file in front, "" for none: at once, or once a worker has looked
    void other_half_open(const std::string& path);
    void lsp_outline();
    // The file's outline in the box, `pick` (a symbol's offset; ~0: the one
    // the cursor is in) chosen to start with.
    void outline_show(std::vector<LspSymbol> list, u64 pick);
    static std::vector<LspSymbol> tree_symbols(const Doc& d, const SyntaxStructure& s);
    void lsp_find_symbols();
    void say_none(const std::string& why);
    void lsp_go_symbol(size_t i);  // (one of the project's symbols last found)
    // Search everywhere's symbols: the server asked for those with `typed`
    // in them, and what it last found, as a name and what it is and where.
    void lsp_everywhere_ask(const std::string& typed);
    const std::vector<std::pair<std::string, std::string>>& lsp_symbol_rows();  // (made once for the symbols there are)
    bool lsp_uses_shown() const;
    std::string lsp_uses_dump();  // (the tests: the uses marked in the split in front, as line:column ranges)
    void lsp_rename();   // F2
    void lsp_rename_checked(const std::vector<LspPlace>& found, bool defined);  // (where the name is declared or defined, while the server knows the open files only)
    // Option+Shift+F: the selection's lines, or the whole file (Vim's gq: lines l0 to l1).
    void lsp_format();
    void lsp_format_lines(u64 l0, u64 l1);
    void lsp_format_on_save();
    bool format_pending() const;  // (a format asked of the server, not come yet)  // before the file in front is written, with lsp.format_on_save on
    void lsp_actions();  // Option+Enter: the fixes and refactorings at the cursor, in a menu
    bool lsp_apply(const LspWorkspaceEdit& e, std::string* said, const EditHow& how = {});  // a workspace edit made, as Replace in files does
    Doc* lsp_edit_doc(const std::string& path);  // the tab a file a workspace edit changes is open in, if any
    u32 lsp_gutter(const Doc& d, u64 line);  // a mark beside a problem the server has a fix for

    void lsp_extras(FrameDesc& fd);  // inlay hints and the server's colours, for each view
    static std::string hint_text(const InlayHint& h);  // (an inlay hint as it is drawn)
    std::string lsp_dump();  // (tests) the servers, and each tab's place on one
    bool hover_row(int row, float* x, float* y) const;  // the middle of a row of the hover box, in the window
    bool hover_waits() const;  // (tests) an HDL slice's bits, or an array, are still to come
    std::string hover_dump(bool text = false);  // (tests) the hover's rows, and where it is down the window (text: what they say)
    std::string lsp_extras_dump(bool colours = false);  // (tests) the inlay hints and the servers' colours on show (with what each colour is)
    std::string completion_dump();  // (tests) the completion list's rows, as label and detail
    std::string signature_dump(bool rows = false);  // (tests) the signature shown: its label, the argument being typed, which overload of how many; or its rows as drawn
    std::string tags_dump();        // (tests) the stretches on show drawn faded (not needed) or struck through (deprecated)

    void remember_place();  // where the cursor is now is somewhere to come back to

    // Reference counts and the servers' code lenses after their lines.
    void lens_marks(FrameDesc& fd);
    void lens_saved();
    bool lens_click(const SDL_MouseButtonEvent& b);
    void lens_do(u64 doc, size_t k);  // a document's k-th lens carried out (its command run, or its references shown)
    void lens_run(size_t i);  // the notes' i-th piece, as clicked (tests: lensclick:I)
    void action_make(LspAction act);  // a code action chosen: its edit made (shown first, when it is to several files), its command run
    bool edit_shown_first(const LspWorkspaceEdit& e) const;
    void edit_show(const std::string& title, const LspWorkspaceEdit& e, std::function<void(bool made)> then);
    bool client_command(const std::string& command, u32 server);  // slang.quickPick and the like, carried out here
    void lsp_run_command();
    bool hover_to_docs();  // a second K on the hover: it in the Docs tab (appdocs.hpp)
    bool hover_answers();
    void bits_said(u64 off, const std::vector<struct BitsLine>& said);
    bool periph_hover(u64 off, bool ask = true);  // (ask false: only whether there is one there)
    // Files or folders about to be moved: the servers that want to hear of it
    // asked what naming them should change, and `then` called (at once, when
    // none does; else once they have answered, or have had a few seconds).
    // Once they are moved: the servers told, and what they had answered.
    void lsp_files_moving(const std::vector<std::pair<std::string, std::string>>& moves, std::function<void()> then);
    std::vector<LspWorkspaceEdit> lsp_files_moved(const std::vector<std::pair<std::string, std::string>>& moves);
    bool lsp_ask_command(const std::string& name, const std::string& args, std::function<void(const std::string& result, bool failed)> then);
    void command_answer(const std::string& name, const std::string& result, bool failed, bool utf16);  // (utf16: the columns of the places it names)
    std::string lens_dump();
    bool lens_waiting() const;
    bool lsp_asking() const;
    bool lsp_waiting() const;  // a file waits for its server (its project's environment)

    bool lsp_results(int kind, std::vector<ResultHit>* out, std::string* what);  // the references, or the hierarchy on show

    std::vector<std::string> lsp_imports_missing();  // ( imports on the cursor's line not resolved, blit's fix offered for them)
    void own_signature(char typed);    // (a call's signature blit reads itself: MATLAB's)
    bool signature_actions_offer();  // (the signature at the cursor: its other side matched, or written; false: nothing to offer)
    std::vector<std::string> lsp_headers_missing();  // (headers on the cursor's line not found, in a firmware project: a library offered for each)

    void peek_open();

    // Call and type hierarchies: an Lsp::HierKind, or a type's parents and
    // its children in one tree.
    static constexpr u8 kTypesBothWays = 4;
    void hier_show(u8 kind);
    void hier_take();
    void hier_take_both(size_t at, std::vector<LspHierItem> items);
    void hier_open(size_t i);
    bool hier_side(int index, bool right);
    void hier_go(int index);
    std::vector<std::string> hier_texts();
    std::string hier_dump();

    // The next (by 1) or the previous (-1) read or write of the name at the
    // cursor, in its file.
    void use_go(bool write, int by);

    // The outline's filter (symbolfilter.hpp), the same for every file: the
    // box's, the docked Outline's and the minimap's; its list to choose
    // from, row `at` chosen. A document's symbols' visibility.
    const SymbolFilter& outline_filter() const { return filter_; }
    void outline_filter_set(const SymbolFilter& f);
    void outline_filter_choose(size_t at = 0);
    std::vector<u8> visibility_of(const Doc& d, const std::vector<LspSymbol>& syms) const;

    void lsp_actions_only(u8 what);  // the code actions at the cursor of one sort: 1 refactorings, 2 an #include added
    void lsp_rename_preview();       // a rename whose edits are shown first, each to be ticked or not
    void lsp_actions_preview();      // the code actions, the one chosen shown first

    std::vector<std::string> lsp_failed() const;     // the servers that would not start, or died

    void lsp_forget_failed(const std::string& suffix);  // servers that failed there may be tried again

    void lsp_outline_dock();  // the server asked for the Outline's symbols

    void definition_missing();  // the server found none: the syntax tree's in this file, else said
    void lsp_restart();  // every server stopped and started again for the open files

    void lsp_tags(FrameDesc& fd);  // code not needed faded, deprecated code struck through
    void lsp_source_action(const std::string& kind);  // "Organize imports", "Fix all in file": the server's action of that kind for the file, made
    void lsp_actions_on_save();  // lsp.code_actions_on_save's kinds, made before the file in front is written
    void lsp_restart_one();  // the front file's server (or the one it went without) started again
    void lsp_restart_server(const std::string& shown, const std::string& root, bool say = true);  // that one, by name and project
    void lsp_stop_choose();  // each server, to stop or, stopped, to start again
    void lsp_stop_server(const std::string& shown, const std::string& root);  // that one, held back until it is started again
    void lsp_down_choose();  // what to do about the front file's server that stopped (its status mark's click)
    void lsp_log();      // the front file's server's log, opened
    void lsp_log_of(const std::string& name);  // a server's log, by name, opened

    // Files on disk made, changed or taken away, for the servers that watch
    // them (workspace/didChangeWatchedFiles): the folders the watcher heard
    // compared with how they were, on a thread.
    void lsp_files_watch();  // (on Lsp::kWatchers) the servers' folders seen as they are
    void lsp_files_heard(const std::vector<std::string>& dirs, const std::vector<std::string>& trees);
    void lsp_files_done();  // (Wake::kLspFiles)


    struct Assist;
    struct FilesUi;

private:
    bool project_vars(const std::string& dir, std::vector<std::string>* vars);
    void moving_look();
    void uses_ask(u64 at);
    void uses_take();
    void use_step_to();

    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    DebugAccess& debug_;
    BoardAccess& board_;
    HdlAccess& hdl_tools_;
    LspAccess& code_;
    RefactorAccess& refactors_;
    PythonAccess& python_;
    NotebookAccess& notebooks_;
    ScriptAccess& scripts_;
    DocsAccess& pages_;
    TermAccess& terms_;
    FrameAccess& frame_;
    LayoutAccess& layout_;
    InputAccess& input_;
    SessionAccess& session_;
    Lsp* lsp_;  // (App's: code_.lsp_client())
    std::unique_ptr<Assist> assist_;  // popups and squiggles
    Doc* lsp_doc_ = nullptr;
    u64 lsp_marks_gen_ = 0;
    std::shared_ptr<FilesUi> files_;
    std::vector<GridNote> lens_view_notes_;
    u32 popups_drawn_ = 0;
    SymbolFilter filter_;
};

}  // namespace blit
