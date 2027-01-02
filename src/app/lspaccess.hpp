#pragma once
// LspAccess: the language servers as a feature sees them: told of a file,
// their problems, edits and commands, their popups and completions, the
// outline, formatting and Peek, the servers restarted and their arguments,
// and what they ask of the rest of blit (snippets, captures, a compilation
// database, a value decoded, a word's spelling).
// One of the interfaces AppCore is made of (appcore.hpp): a feature that
// needs no more than these takes them, not the whole of AppCore. App lends
// it (App::Lent, appcore.cpp); calls are from the main thread.
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

struct Diagnostic;
struct LineEdit;  // (git.hpp)
struct LspWorkspaceEdit;
struct Doc;
struct LspSymbol;
struct LspLocation;
struct CompletionItem;  // (lsp.hpp)
struct SignatureInfo;   // (lsp.hpp)
struct LspServer;  // (lsp.hpp)
class Lsp;

// How a workspace edit is made: what "Undo the last change to files" calls
// it; whether the open files it changes are saved after (but for those with
// changes of their own), and it is kept as a change to files though it
// changed one open file alone; and the move it belongs to, if one (from,
// to): undone with it, as one.
struct EditHow {
    std::string what = "the language server's edit";
    bool save = false, keep = false;
    std::string moved_from, moved_to;
};

// A formula drawn for the hover over it (appmarkdown.cpp): its bytes in the
// file (the dollars with it), the picture (its size and its place in pixels
// from the first of the cells it takes); or why there is none ("" no: `why`).
// `said`: it as text.
struct MathHover {
    u64 from = 0, to = 0;
    std::string picture, said, why;
    u32 cols = 0, rows = 0;
    int dx = 0, dy = 0, w = 0, h = 0;
};

// What a number, a Base64 text or a JWT in the file is, for the hover over it
// (appnumber.cpp): its bytes there, and its rows: each what it says and what
// a click on it changes (value_edit's `form`; -2: nothing).
struct ValueHover {
    struct Row {
        std::string text;
        int form = -2;
        bool muted = false;
    };
    u64 from = 0, to = 0;
    std::vector<Row> rows;  // (none: nothing to say)
};

class LspAccess {
public:
    virtual ~LspAccess() = default;

    // Every language server stopped and started again for the open files
    // (a configuration they read has changed).
    virtual void restart_servers() = 0;

    // A document's language set ("-": plain text), as the status bar sets it.
    virtual void set_language(Doc& d, const std::string& lang) = 0;

    // A file's outline (gO) shown: its symbols, `pick` the one picked (~0:
    // none); whether the docked Outline is what asks for it.
    virtual void outline_show(std::vector<LspSymbol> list, u64 pick) = 0;
    virtual bool outline_docked() = 0;

    // A notification sent to a language server by its name ("clangd"), its
    // params JSON; the problems it gives for a tab (false: it is not the tab
    // the servers follow); a workspace edit made, as Replace in files makes one
    // (*said: what was changed), kept and saved as `how` says.
    virtual void lsp_notify(const std::string& server, const std::string& method, const std::string& params) = 0;
    virtual bool lsp_diagnostics(u64 doc, std::vector<Diagnostic>* out) = 0;
    virtual bool lsp_apply(const LspWorkspaceEdit& e, std::string* said, const EditHow& how = {}) = 0;

    // Files or folders were moved (from, to): the language servers told, and
    // what they answered when asked of it before (RefactorAccess's
    // files_moving), edits about the files where they were.
    virtual std::vector<LspWorkspaceEdit> lsp_files_moved(const std::vector<std::pair<std::string, std::string>>& moves) = 0;

    // Whether the language server of the file in front offers a command; it
    // asked to run one (`then` given its result; false: no server asked).
    virtual bool lsp_has_command(const std::string& name) = 0;
    virtual bool lsp_ask_command(const std::string& name, const std::string& args, std::function<void(const std::string& result, bool failed)> then) = 0;

    // The language servers told a folder's Python (its interpreter, as found).
    virtual void lsp_set_python(const std::string& dir, const std::string& exe) = 0;

    // The clangd command CMake's build would have (its database, its query
    // driver), for a session folder's project ("": the folder open's).
    virtual void cmake_server_args(LspServer* s, const std::string& folder) = 0;

    // A session folder's language servers: a folder added beside the
    // first has init.lua's with its own .blit/init.lua's lsp settings over
    // them; the first's (and "") the settings'. The session folder a file
    // is in ("" outside every one).
    virtual std::vector<LspServer> folder_lsp_servers(const std::string& folder) = 0;
    virtual std::string folder_of(const std::string& path) = 0;

    // A connection come up: the language servers that failed on its machine
    // (their names end in `suffix`) may be tried again, and are, with the
    // files, when the next frame has been drawn (servers_due).
    virtual void servers_forget_failed(const std::string& suffix) = 0;
    virtual void servers_due() = 0;

    // The language servers' client, to read their state from; the servers that
    // would not start, or stopped working.
    virtual const Lsp& language_servers() = 0;
    virtual std::vector<std::string> lsp_failed() = 0;

    // For the language servers' part (applsp.hpp): the client (App's: it
    // lets go of the documents' text before they go).
    virtual Lsp& lsp_client() = 0;

    // A language server to start after the next frame: asked, and whether
    // it is (and no longer).
    virtual void lsp_soon(bool on) = 0;
    virtual bool lsp_soon_due() = 0;

    // The docked Outline handed the symbols it asked for; the Inspector's answer; a peek of a place (and
    // a definition asked for one: asked, and taken).
    virtual void right_outline_take(std::vector<LspSymbol> symbols, bool server) = 0;
    virtual void lab_inspected() = 0;
    virtual void peek_show(LspLocation loc) = 0;
    virtual void peek_wait() = 0;
    virtual bool peek_taken() = 0;

    // The file's language's formatter program (format.programs): waited
    // for, or off the main thread; a format of the changed lines only
    // (asked: set, and taken), and a save being made of one formatted
    // already; the front file's indentation (a level's columns, spaces).
    virtual bool format_with_program() = 0;
    virtual bool format_soon(bool then_save, bool changed_only) = 0;
    virtual bool format_only_changed(Doc& d, const std::string& formatted) = 0;
    virtual void line_edits_make(Doc& d, const std::vector<LineEdit>& edits) = 0;  // (a formatter's, as one step)
    virtual void format_changed_set(bool on) = 0;
    virtual bool format_changed_take() = 0;
    virtual bool format_saving() = 0;
    virtual std::pair<u32, bool> format_indent() = 0;

    // One's snippets for a language as completions; tree-sitter's
    // captures of a snippet of code; a C or C++ file's compile command
    // looked for; Python bindings' definitions (a server's, if it found
    // one); a compiler definition file's (the name at a byte, ~0: at the
    // cursor; false: the file in front is none).
    virtual void snippet_items(const std::string& lang, std::vector<CompletionItem>* out) = 0;
    // The postfix templates (postfix.hpp) that go with the expression before
    // the dot that ends at byte `at` of the file in front, none if there is
    // no dot there. `members`: how many of them, last in the list, have the
    // name of a member the file has.
    virtual void postfix_items(u64 at, std::vector<CompletionItem>* out, size_t* members) = 0;
    virtual std::vector<std::pair<u32, std::string>> code_captures(const std::string& lang, std::string_view code) = 0;
    virtual void cdb_check(const std::string& path) = 0;
    virtual bool bindings_definition(const LspLocation* server) = 0;
    virtual bool compiler_definition(u64 at) = 0;
    // In a compiler's IR (appir.cpp): the name at a byte of the file in
    // front gone to where it is defined, or its uses listed (false: it is no
    // IR; clicked, there is no name there either).
    virtual bool ir_definition(u64 off, bool clicked) = 0;
    virtual bool ir_uses(u64 off) = 0;

    // In a note (appnotelinks.cpp): the link at a byte of the file in front
    // followed (false: there is none), or the note it names peeked at; the
    // links to the note at a byte, else to the note in front, listed (false:
    // it is no note); while the name in a [[link]] is typed at the cursor,
    // the names that go with it, the best first: where it starts, how much
    // after the cursor is the rest of it (false: none is being typed; `begin`:
    // the list is not open yet). Notes moved, as whole paths (the move
    // kept): every link to them made to follow.
    virtual bool note_follow(u64 at) = 0;
    virtual bool note_peek(u64 at) = 0;
    virtual bool note_uses(u64 at) = 0;
    virtual bool note_names(bool begin, u64* from, u32* tail, std::vector<CompletionItem>* out) = 0;
    // (A citation in Markdown, appcite.cpp, is followed to its entry in the
    // .bib file, and its key completed, as a note's link is; and what its
    // entry says, a line each: none, no citation is there.)
    virtual std::vector<std::string> cite_hover(u64 off) = 0;
    // The same of SQL (appsql.hpp), as it is typed or asked for: the tables, columns and words that go there.
    virtual bool sql_names(bool asked, u64* from, u32* tail, std::vector<CompletionItem>* out) = 0;
    virtual bool sql_cell() = 0;  // (the cursor is in a cell's SQL that runs on a database: no language server's)
    // The same of a MATLAB call's arguments (appmatlabcode.hpp), as its
    // function's arguments block names them; the call at the cursor's
    // signature (false: there is none known); a function's name at a byte
    // described, a line each.
    virtual bool matlab_names(bool asked, u64* from, u32* tail, std::vector<CompletionItem>* out) = 0;
    virtual bool matlab_signature(SignatureInfo* out) = 0;
    virtual std::vector<std::string> matlab_hover(u64 off) = 0;
    // The math at a byte of the file in front, when that is Markdown, drawn
    // at most so many columns and rows large (`out` null: only whether there
    // is any there); and that picture on the GPU (0: gone).
    virtual bool math_at(u64 at, u32 cols, u32 rows, MathHover* out) = 0;
    virtual u32 math_image(const std::string& picture) = 0;
    virtual void notes_moved(const std::vector<std::pair<std::string, std::string>>& moves) = 0;

    // The plugins' completion and hover sources: whether any; asked; their
    // blit.lsp.request answers.
    virtual bool script_sources(bool hover) = 0;
    virtual void script_complete_ask(u64 anchor) = 0;
    virtual void script_hover_ask(u64 off, u64 w0, u64 w1, bool mouse) = 0;
    virtual void script_lsp_answers() = 0;

    // The servers' window; what the value at a place is
    // (`mouse`: rested on, so a secret hidden on screen stays hidden), and it
    // changed in one of its forms (-1: chosen from a list); a word's spelling
    // fixed; clangd's server arguments.
    virtual void servers_show() = 0;
    virtual ValueHover value_hover(u64 off, bool mouse) = 0;
    virtual void value_edit(u64 off, int form) = 0;
    virtual bool spelling_fix() = 0;
    virtual void clangd_overrides(LspServer* s, const std::string& folder) = 0;  // (folder: a session folder's project, "" the build's)

    // What can be done about the C or C++ signature at the cursor whose
    // declaration or definition does not match, or is missing (each its
    // title, and what signature_run is given to do it).
    virtual std::vector<std::pair<std::string, std::string>> signature_actions() = 0;
    virtual void signature_run(std::string_view what) = 0;

    // The language servers' popups shut (LspFeature::kPop*), whether a
    // completion list is open, a key and text typed there told to them.
    virtual void lsp_pop(u32 which) = 0;
    virtual bool lsp_completing() = 0;
    virtual void lsp_after_key(u32 key) = 0;
    virtual void lsp_typed(const std::string& typed) = 0;
};

}  // namespace blit
