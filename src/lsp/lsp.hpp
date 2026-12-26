#pragma once
// Language server client: the Language Server Protocol over child
// processes' stdin and stdout, as many servers at once as the open files
// want.
//
// A connection is one server for one project: it is keyed by the server
// and the project's folder, and keeps open every document of that project
// that has a tab (didOpen and didClose follow the tabs). A connection with
// no documents left is stopped a while later.
//
// Each connection has a thread of its own that does all the talking. It
// starts the server, writes messages to it, reads and parses what comes
// back. The main thread only queues small messages and, in poll(), picks up
// results that are already parsed. Nothing here can stall typing or a
// frame, whatever a server is doing, including not answering at all.
//
// One document is the one in front (follow()): completion, hover and the
// other questions are about it, and its text alone is handed to a worker as
// pieces of the buffer (no copy). The others' whole text, when it has to
// go, is copied first: their buffers may be read again from disk at any
// time.
//
// Positions: the protocol counts columns in UTF-16 code units unless the
// server agrees to UTF-8, which is asked for. Everything this class hands
// out is in byte offsets into the document; the conversion happens inside.
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "config.hpp"
#include "editor.hpp"
#include "lspcells.hpp"

namespace blit {

struct FileChange;  // (filewatch.hpp)

// The servers blit can start without being told how.
const std::vector<LspServer>& builtin_lsp_servers();
// The servers to choose from: those from the settings file first (each
// filled in from the built-in server of the same name, if there is one),
// then the remaining built-in ones.
std::vector<LspServer> lsp_server_list(const std::vector<LspServer>& from_settings);
// A server for everything a file asks (no roles, or "all"), and whether a
// server with these roles is for one thing ("formatting").
bool lsp_full_server(const LspServer& s);
// The language servers are told a file is in, for the language its grammar
// is: HIP's files are C++'s to them (clangd's, and any server set up for
// C++), though CUDA's grammar colours them.
inline std::string lsp_language(const std::string& lang) { return lang == "hip" ? std::string("cpp") : lang; }
bool lsp_has_role(const std::vector<std::string>& roles, std::string_view role);

// How well `pattern` (what has been typed) matches `text` (a completion):
// -1 for not at all, higher for better. `at`, if given, receives the byte
// position in `text` of each matched letter. The score is a class (the
// whole word as typed, a prefix as typed, a prefix in another case, word
// starts, letters scattered: lsp_match_class) and, within it, a finer
// order (shorter, earlier) for lists no server has ordered.
int lsp_match(std::string_view pattern, std::string_view text, std::vector<u32>* at = nullptr);
inline int lsp_match_class(int score) { return score < 0 ? -1 : score / 100000; }

// A place a diagnostic goes on to name (the protocol's relatedInformation:
// clangd's notes, the candidate a call did not match, the template's
// instantiation): its file, line and column (from 0; the column as the
// server counts it), and what it says.
struct DiagRelated {
    std::string path;
    u32 line = 0, col = 0;  // from 0; col as the server counts (utf16)
    std::string message;
    bool utf16 = false;
};

struct Diagnostic {
    u64 start = 0, end = 0;  // byte offsets, kept in step with edits
    u8 severity = 1;         // 1 error, 2 warning, 3 information, 4 hint
    bool fixes = false;      // the server says it has a fix for it
    std::string message;
    std::string source, code;
    std::string raw;  // as the server sent it (JSON): handed back when its fixes are asked for
    std::vector<DiagRelated> related;
    u32 from = 0;  // (the server that said it: a file's servers each send theirs)
    bool asked = false;  // (in its answer when asked for them, not sent by itself)
    // The protocol's tags: the code is not needed (an unused import or
    // variable: drawn faded, not underlined, when it is a hint), or it uses
    // what is deprecated (struck through). And where the rule is explained
    // (codeDescription.href: Ruff's, clang-tidy's pages).
    static constexpr u8 kUnnecessary = 1, kDeprecated = 2;
    u8 tags = 0;
    std::string href;
};

struct CompletionItem {
    std::string label, detail, doc;
    std::string filter;  // what typed characters are matched against
    std::string insert;  // what accepting it puts in
    bool snippet = false;  // `insert` is a snippet ($1, ${2:x} ...: snippet.hpp)
    // The server ordered the list (sortText: by scope, type, use): among
    // matches of one class (lsp_match_class) its order is kept. And the one
    // it would have chosen (preselect), first among those.
    bool sorted = false, preselect = false;
    bool deprecated = false;  // (its tag, or the older flag: struck through in the list)
    u8 kind = 0;         // the protocol's CompletionItemKind
    // Start of the text `insert` replaces (it ends at the cursor); ~0 means
    // the word being typed. And the bytes after the cursor it replaces too
    // (a server's edit whose range goes on past it: the rest of a word, a
    // quoted path's closing quote), 0 for none.
    u64 replace_from = ~0ull;
    u32 replace_tail = 0;
    struct Extra {
        u64 start, end;
        std::string text;
    };
    std::vector<Extra> extra;  // edits elsewhere, such as an import to add
    // The item as the server sent it, to ask it for the rest
    // (completionItem/resolve) when it says little; empty once it has said.
    std::string resolve;
    u64 own = 0;  // a script's snippet (blit.snippet), by its number: its functions fill it in
    // A postfix template (postfix.hpp), and the other names a server has for
    // it, between spaces: what is not listed again.
    bool postfix = false;
    std::string also;
};

// One line of text for a popup.
struct InfoLine {
    enum Kind : u8 { kProse, kCode, kHeading, kRule };
    std::string text;
    Kind kind = kProse;
};

struct SignatureInfo {
    std::string label;                     // "int add(int a, int b)"
    u32 param_start = 0, param_end = 0;    // bytes of the label: the argument being typed
    u32 index = 0, count = 0;              // which overload, out of how many
    std::vector<InfoLine> doc;
    bool empty() const { return label.empty(); }
};

struct LspLocation {
    std::string path;
    u32 line = 0, character = 0;  // as the server counts; see Lsp::offset_at
    bool valid() const { return !path.empty(); }
};

// A document link at a place (textDocument/documentLink): found or not,
// and where it goes, a file (at, a line in it as the server counts) or
// an address of anything else (url). Found with neither: it goes nowhere
// the server would say.
struct LspLink {
    bool found = false;
    std::string url;
    LspLocation at;
    bool line = false;  // (at names a line: else the file, wherever its cursor is)
};

// A place in a file, as found references are: the line (from 0), the
// bytes of the name on it, and the line's text where it could be read.
// (Where it could not, on another machine, the columns are as the server
// counts, UTF-16 units if `utf16`: bytes once the file's text is here.)
struct LspPlace {
    std::string path;
    u32 line = 0, col = 0, end_col = 0;
    std::string text;
    bool utf16 = false;
};

// An item of a call or type hierarchy: what it is, where to go for it
// (its name; for a call coming in, where it calls), and the item as the
// server gave it, to send back for the level under it.
struct LspHierItem {
    std::string name, detail;
    int kind = 0;
    LspLocation at;
    std::string raw;
};

// A use of a name in a document, by bytes, and what the server says it does
// (documentHighlight's kinds: 1 not said, 2 reads it, 3 writes it).
struct LspUse {
    u64 start = 0, end = 0;
    u8 kind = 1;
};

// A symbol of a document (its outline) or of the whole project.
struct LspSymbol {
    std::string name, detail, container;  // its name, what the server adds (a signature, a type), what it is inside
    std::string path;                     // its file (the project's; a document's symbols are the document's)
    u8 kind = 0;                          // LSP's SymbolKind (12 a function, 5 a class, 23 a struct, ...)
    u32 depth = 0;                        // how deep in a document's outline (0: at the top)
    u32 line = 0, character = 0;          // where its name starts, as the server counts
    bool utf16 = false;                   // (character: UTF-16 units; the project's symbols may come from several servers)
    u64 offset = ~0ull;                   // and, for the outline of the document in front, as a byte offset
    u32 first_line = 0, last_line = 0;    // the lines of all of it, in an outline (last_line 0: not said, or line 0 alone)
};
// A SymbolKind in a word ("function", "class"; "" for one LSP does not have).
const char* symbol_kind_name(u8 kind);

// Changes to files, as a rename or a fix sends them. Positions are as the
// server counts (see utf16); they become byte offsets only against the text
// they are applied to (Lsp::offset_in).
struct LspTextEdit {
    u32 l0 = 0, c0 = 0, l1 = 0, c1 = 0;
    std::string text;
};
struct LspFileEdit {
    std::string path;
    std::vector<LspTextEdit> edits;
};
// A file made, renamed (or moved) or deleted by a workspace edit.
struct LspFileOp {
    enum Kind : u8 { kCreate, kRename, kDelete };
    Kind kind = kCreate;
    std::string path, to;  // (to: a rename's)
    bool overwrite = false;   // (what is there already replaced)
    bool ignore = false;      // (create, rename: nothing done if it is there already; delete: if it is not there)
    bool recursive = false;   // (delete: a folder and what is in it)
    size_t at = 0;            // (its place: before files[at], among the files' edits)
};
struct LspWorkspaceEdit {
    std::vector<LspFileEdit> files;
    std::vector<LspFileOp> ops;  // in order, each at its place among `files` (a file's edits all at its first)
    bool utf16 = true;
    std::string unsupported;  // what it asked that is not done
    bool empty() const { return files.empty() && ops.empty(); }
};

// A fix or a refactoring a server offers (a code action).
struct LspAction {
    std::string title, kind;
    bool preferred = false;
    std::string disabled;    // why it cannot be used now, if it cannot
    LspWorkspaceEdit edit;   // what it changes, if it says
    std::string command;     // the command to run (JSON), if any
    std::string resolve;     // the whole action (JSON), when the server fills in the rest on asking
    u32 server = 0;          // (the server that offered it, which resolves and runs it: a file's own or one beside it)
};

// A server's code lens: something to say (and maybe do) about a stretch
// of a document, shown at the end of its line ("Run test", "3 implementations").
struct CodeLens {
    u64 off = 0;           // where what it is about starts, kept in step with edits
    std::string title;     // what it says (empty: the server is still to fill it in)
    std::string name;      // its command's name ("rust-analyzer.runSingle"); empty: none
    std::string command;   // {command, arguments}, as workspace/executeCommand takes it
    std::string resolve;   // the lens as sent, while it is still to be filled in
};

// A note the server would put between characters: a parameter's name
// before an argument, a deduced type after a name.
struct InlayHint {
    u64 off = 0;             // byte offset it goes before, kept in step with edits
    std::string label;
    u8 kind = 0;             // 1 a type, 2 a parameter, 0 other
    bool pad_left = false, pad_right = false;
};

// A stretch of a document the server colours: a token of one of its types
// (an index into the legend, see Lsp::token_types()) with modifier bits.
struct SemanticToken {
    u64 start = 0, end = 0;
    u16 type = 0;
    u32 mods = 0;
};

// What the servers report about one file, open or not.
struct ProblemFile {
    std::string path;
    u64 key = 0;  // the document's, if it is open (0: a file with no tab)
    struct Item {
        u32 line = 0, col = 0;  // from 0; col in bytes, or as the server counts (utf16)
        u8 severity = 1;
        u64 off = ~0ull;        // in the open document (~0: not open)
        std::string message;
        std::vector<DiagRelated> related;
        std::string source;     // who said it: the diagnostic's own source ("clang-tidy"), else its server's name
        bool utf16 = false;     // (col: UTF-16 units, a file that is not open)
        std::string code{};     // the rule's name or the error's number ("" if none)
    };
    std::vector<Item> items;
};

// What Lsp::places() asks for. (kDefinitions: as definition() asks, but
// every place, as a list.) Outside the class so that app.hpp can name it
// without this header.
enum class LspPlaceKind : u8 { kImplementation, kTypeDefinition, kDeclaration, kDefinitions };

// Where a document's cells are found (Lsp::open_cells).
struct LspCellSource {
    std::string folder;  // what their servers are started for, where no marker file says otherwise (the notes folder)
    std::function<std::vector<LspCell>(std::string_view text)> read;  // the cells of a text; the languages as LspServer has them
    std::function<std::string(const std::string& language)> ending;   // a language's file name ending ("py")
};

class Lsp final : public EditListener {
public:
    // What poll() reports as new.
    enum : u32 {
        kState = 1,        // a server became ready, failed or stopped
        kDiagnostics = 2,  // some document's diagnostics changed (problems() too)
        kCompletion = 4,
        kHover = 8,
        kSignature = 16,
        kDefinition = 32,
        kReferences = 64,
        kRenameRange = 128,   // the answer to prepare_rename()
        kRename = 256,        // the answer to rename()
        kFormat = 512,
        kActions = 1024,      // code actions, or one of them resolved
        kHints = 2048,        // some document's inlay hints
        kTokens = 4096,       // some document's semantic tokens
        kApplyEdit = 8192,    // a server asks for an edit to be made (see take_apply())
        kPlaces = 16384,      // implementations, type definitions, declarations or definitions (see places())
        kHighlights = 32768,  // the uses of the symbol at a place, in the document in front
        kOutline = 65536,     // the document in front's symbols
        kSymbols = 131072,    // the project's symbols that match what was asked
        kSwitch = 262144,     // the header for a source file, or the source for a header
        kHierarchy = 524288,  // a call or type hierarchy's items (see hierarchy_list())
        kCounts = 1048576,    // how many references places have (see take_counts())
        kProgress = 2097152,  // what a server says it is busy with changed (see progress_of())
        kLenses = 8388608,    // some document's code lenses
        kWatchers = 4194304,  // a server asked to hear of files changing, or stopped asking (see watches_files())
        kLink = 16777216,     // the answer to link(): link_target()
        kCommand = 33554432,  // the answer to run_command(): command_result()
        kShow = 67108864,     // a server asks for a file to be shown (window/showDocument): show_document()
        kInspect = 134217728,  // an answer to inspect(): inspected()
        kRaw = 268435456,     // the answer to a script's request_raw(): take_raw()
        kMoving = 536870912,  // an answer to files_moving(): take_moving()
    };
    // The levels of a hierarchy asked for under an item.
    enum HierKind : u8 { kCallsIn, kCallsOut, kSupertypes, kSubtypes };
    // What places() asks for (LspPlaceKind: Lsp::kImplementation and the rest).
    using PlaceKind = LspPlaceKind;
    using enum LspPlaceKind;

    Lsp();
    Lsp(const Lsp&) = delete;
    Lsp& operator=(const Lsp&) = delete;
    ~Lsp();

    // Called on a worker thread whenever something is ready for poll().
    void set_notify(std::function<void()> fn);
    // The project's Python, for the servers of Python files (pyright's and
    // basedpyright's python.pythonPath, pylsp's jedi environment; settings
    // of the user's own that name one win): `source` gives a server's
    // project folder's interpreter as that machine names it ("" while it is
    // not known), and set_python tells the servers of that folder, once it is.
    void set_python_source(std::function<std::string(const std::string& root)> source);
    // A folder of Lua definitions (blit's API) for a Lua server at root: its
    // library ("": none, a Lua project of nobody's).
    void set_lua_library(std::function<std::string(const std::string& root)> source);
    // The environment of the project a folder is in (projenv.hpp), for the
    // servers started for its files: false while it is being asked (the
    // file waits, as for a server finding its project), else its variables.
    void set_env_source(std::function<bool(const std::string& dir, std::vector<std::string>* vars)> source);
    // That folder's, come after its servers were started without it (it was
    // slow): those it is another environment for are take_outdated()'s.
    void env_came(const std::string& dir, const std::vector<std::string>& vars);
    // The folder worked in that holds a folder (the file tree's, or one
    // added beside it in the session), where a server whose files nothing
    // else marks a project of is started (MATLAB's: root_for).
    void set_folder_source(std::function<std::string(const std::string& dir)> source);
    void set_python(const std::string& root, const std::string& path);

    // Those the project of `folder` is set up for (configured_by: ty where
    // there is a ty.toml or a [tool.ty], pyright where there is a
    // pyrightconfig.json) put first, the rest as they were: what the nearest
    // folder at or above it says.
    static void configured_first(std::vector<LspServer>* servers, std::string_view language, const std::string& folder);

    // The first server in the list that handles the language and whose
    // program can be found. *program gets the program's full path.
    // (`path`: a project's PATH to look on, "" blit's own.)
    static const LspServer* pick(const std::vector<LspServer>& servers, std::string_view language,
                                 std::string* program, const std::string& path = {});
    // Where a program is: the name itself if it is a path, else the first
    // match on PATH (or `path`: a project's) and the usual install folders.
    // Empty if nowhere.
    static std::string find_program(const std::string& name, const std::string& path = {});
    // Where a server's program is, as find_program finds it; "" too for one
    // whose npm package is older than the server needs (LspServer::package).
    static std::string server_program(const LspServer& server, const std::string& path = {});
    // The installed servers with roles for the language, other than the
    // file's own (named `own`), each with its program's full path: a file
    // is open on each of them too.
    static std::vector<std::pair<const LspServer*, std::string>> beside(const std::vector<LspServer>& servers, std::string_view language,
                                                                       std::string_view own, const std::string& path = {});
    // A server's log: what it prints for people and the messages it logs
    // (window/logMessage, showMessage), in blit's cache, a file each server name.
    static std::string log_path(const std::string& server_name);
    static void set_log_dir(const std::string& dir);  // (blit's cache's lsp folder: set by the app; without it, logs go nowhere)
    // What a server sends, read as a connection's worker reads it (fuzz/lsp.cpp):
    // `bytes` framed messages, come `piece` bytes at a time, every request
    // id from 1 to a few past the kinds of answer waiting for one of each
    // kind, about a document whose text is `text`. What they make is dropped.
    static void fuzz_messages(std::string_view text, std::string_view bytes, size_t piece, bool utf16);

    // ---- documents: one for each tab

    // Opens a document on the server for its language and project, starting
    // that server if none is running (the document goes to it once it is
    // ready). `key` is the caller's name for it. False if no server handles
    // it; *wait set means one that might is still finding its project's
    // folder on another machine, and asking again later may do.
    bool open(u64 key, Editor& ed, const std::string& path, const std::string& language,
              const std::vector<LspServer>& servers, bool* wait = nullptr);
    // The other languages' code in a document (a note's cells), on their
    // servers: all of one language's cells are a file there (lspcells.hpp),
    // which starts as they do in the file's folder and is on no disk. The
    // document may be open itself too (open(): a note on a Markdown server).
    // Everything below takes and gives the document's own places, whichever
    // server they are for; what is given for a document (its problems,
    // hints, lenses, colours) is every server's. Call it again when
    // cells_wait() says so, which costs nothing else. The languages found
    // now to have no server (their cells are not looked at again until
    // forgive_cells()); *wait as open()'s.
    std::vector<std::string> open_cells(u64 key, Editor& ed, const std::string& path, const LspCellSource& source,
                                        const std::vector<LspServer>& servers, bool* wait = nullptr);
    bool has_cells(u64 key) const;  // (it was given to open_cells())
    // Whether its cells are now of other languages than those opened.
    bool cells_wait(u64 key) const;
    void close_cells(u64 key);
    void forgive_cells();
    // The language of the cell a place of such a document is in ("": of none).
    std::string cell_language(u64 key, u64 at) const;
    // Tells its server it is closed, and forgets what was said about it.
    void close_doc(u64 key);
    bool is_open(u64 key) const;
    // The name it was opened under (as given to open()); null if not open.
    const std::string* opened_as(u64 key) const;
    // The open document a server's path is (0: none).
    u64 key_of(const std::string& path) const;
    // The server a document is open on, as server_name() names it (null:
    // none), and whether it is up. What it says changes only with
    // state_generation().
    const std::string* server_of(u64 key, bool* ready = nullptr) const;
    // The servers beside it that it is open on too, as they are shown.
    std::vector<std::string> beside_of(u64 key) const;
    // What that server says it is busy with ($/progress: "indexing 31/72"),
    // the latest of it; null when nothing. Changes with state_generation().
    const std::string* progress_of(u64 key) const;
    u64 state_generation() const;
    // Its text was replaced without an edit (read again from disk): the
    // server is sent it whole. Cheap when it was not.
    void refresh(u64 key);
    // The document in front, or none (0). The questions about one with cells
    // are for the server of the cell the cursor is in, wherever it goes, or
    // outside them for its own; or, `at` given, of the cell that place is in
    // (the mouse's), until it is followed again.
    void follow(u64 key, u64 at = ~0ull);
    void unfollow();
    u64 front() const;
    // Every server stops (the settings changed), every document goes, and
    // those that stopped or would not start are forgiven.
    void shutdown();
    // Stops the servers that have had no document for longer than
    // idle_stop_ms, and lets a server that stopped be started again once
    // its pause is over: true then (the files that waited for it are to be
    // offered to it again: open()). When the next is due, in ns of now_ns()
    // (0: none).
    bool tick();
    u64 next_tick_ns() const;

    // A server that went: one that stopped by itself once up (crashed) is
    // started again after a pause that doubles (half a second, then 1, 2,
    // 4 s), up to kRestarts times in kRestartWindowNs; after that it is
    // held back, for its project only, until it is restarted by hand. One
    // that would not start (it never came up, or refused to) is not tried
    // again for its project, and another server for the language may be.
    // (This machine's and, for a crash, another's; one there that would not
    // start is take_failed()'s, by name and host.)
    static constexpr int kRestarts = 5;
    static constexpr u64 kRestartWindowNs = 180'000'000'000ull;
    struct Down {
        std::string name, shown, remote, root;
        std::string why;          // what was said of it ("clangd stopped (Segmentation fault)")
        bool crashed = false;     // stopped by itself once up (else: would not start)
        bool held = false;        // (crashed) too often: not started again until restart()
        bool by_hand = false;     // (held) not for its crashes: hold_server()
        u64 retry_ns = 0;         // (crashed) not started again before this
        bool due = false;         // (crashed) retry_ns has passed and tick() has said so
        std::vector<u64> at;      // (crashed) when it stopped, the last kRestartWindowNs' times
        std::vector<u64> keys;    // (crashed) the documents it had
        bool beside = false;      // (crashed) it was a server beside files' own
    };
    const std::vector<Down>& downs() const;
    // The server a document has none for because it went (stopped and held
    // back, or waiting out its pause, or would not start); null if none.
    const Down* down_of(u64 key) const;
    // The server a document is on (or waits for, having gone), stopped if it
    // runs, forgiven, and started again: its documents are to be opened on
    // it again (open()). Its name as shown; empty if the document has none.
    std::string restart(u64 key);
    // The same for a server by its name as shown and its project.
    bool restart_server(const std::string& shown, const std::string& root);
    // A server by its name as shown and its project, stopped (or, if it is in
    // its pause after a crash, left so) and held back, as one that crashed too
    // often is, until it is restarted. False: there is no such one.
    bool hold_server(const std::string& shown, const std::string& root);
    // Servers that stopped by themselves since the last call: each as it
    // now is (held, or to be started again).
    std::vector<Down> take_crashes();
    // Servers to be started again (restart_server: name as shown, project)
    // since the last call: their project's Python is another than they
    // started with, and they ask for their settings only then (ty).
    std::vector<std::pair<std::string, std::string>> take_outdated();
    void set_idle_stop_ms(u64 ms);
    // (Tests.) Each server: its name, its project, how many documents.
    std::string servers_dump() const;
    size_t server_count() const;
    // Each server running, for the servers' list (appdiag.cpp): its name as
    // shown, its project, its program, how it is ("ready", "starting",
    // "indexing", what it says it is busy with), its files and the errors it
    // has said in them.
    struct ServerRow {
        std::string name, shown, root, program, state;
        int docs = 0;
        size_t errors = 0;
    };
    std::vector<ServerRow> server_rows() const;
    // The files a server could not read whole: those it gave a fatal error
    // (a header not found, too many errors, a file it could not compile), each
    // with the error; open files and those it reported while closed.
    std::vector<std::pair<std::string, std::string>> fatal_files(const std::string& shown) const;

    // ---- the one document of tests and benchmarks (attach() and the
    // caller's ed.listen(&lsp)): it is the one in front

    // Opens a document as open() does, closing the one attached before.
    bool attach(const Buffer& buf, const std::string& path, const std::string& language,
                const std::vector<LspServer>& servers);
    // Lets go of the document and shuts its server down, without waiting.
    void detach();
    // Lets go of the document and keeps the server running.
    void release();
    void before_edit(u64 off, u64 remove_len) override;
    void on_edit(const TextEdit& e) override;

    // ---- the document in front

    bool attached() const;  // a server for it (or, after release(), the one it had)
    // Some server on this machine asked to hear of files changing
    // (workspace/didChangeWatchedFiles), and the folders it works in.
    bool watches_files() const;
    std::vector<std::string> watched_roots() const;
    // Files made, changed or taken away on disk: told to each server whose
    // patterns they match.
    void files_changed(const std::vector<FileChange>& changes);
    bool idle() const;      // that server, with no document in front
    bool ready() const;
    bool diagnosed() const;  // its server's diagnostics are in for its text as it is now (the tests' diagwait)
    const std::string& server_name() const;
    const std::string& root() const;
    const std::string& path() const;  // the document's full path
    bool counts_utf16() const;
    bool counts_utf16(u32 server) const;  // that server's (by id; 0: the file's own)
    // Whether its answers cover the open files only: clangd with its
    // background index off, or not built yet. Why, in words ("clangd's
    // index is not built yet").
    bool partial() const;
    std::string partial_why() const;
    void did_save();

    // Questions. Each answer arrives through poll(); asking again drops the
    // answer still under way.
    bool can_complete() const;
    bool can_hover() const;
    bool can_signature() const;
    bool can_define() const;
    bool can_link() const;
    bool can_references() const;
    bool can_rename() const;
    bool can_format(bool range) const;
    bool can_format_range() const;  // some lines alone (can_format(true) is true of one that formats whole files too: format() then asks for all of it)
    bool can_act() const;
    bool can_place(PlaceKind kind) const;
    bool can_highlight() const;
    bool can_outline() const;
    bool can_find_symbols() const;
    bool can_switch() const;  // (clangd's own question)
    bool completion_trigger(char c) const;
    bool signature_trigger(char c) const;
    // trigger: the character that set it off, or 0; again: asked again for
    // a list the server said was incomplete (triggerKind 3).
    void complete(u64 offset, char trigger, bool again = false);
    void hover(u64 offset);
    // trigger: the character typed that asks (0: none); retrigger: asked
    // again while it shows (typed on, the cursor moved).
    void signature(u64 offset, char trigger = 0, bool retrigger = false);
    // The next (by 1) or the one before (-1) of the overloads shown: false
    // if there is no other.
    bool signature_next(int by);
    void definition(u64 offset);
    void link(u64 offset);                      // the document link at offset: link_target(), as kLink
    void references(u64 offset, bool declaration = true);
    void places(u64 offset, PlaceKind kind);    // the answer, place_list(), comes as kPlaces
    void highlight(u64 offset);                 // highlights(), as kHighlights
    void outline();                             // outline_list(), as kOutline
    bool outline_asked() const;                 // and not answered yet (a server that stops answers nothing)
    void find_symbols(const std::string& query, const std::string& root = {});  // found_symbols(), as kSymbols: every server's for the project at root
    void switch_header();                       // switch_target(), as kSwitch
    // A call (or type) hierarchy: the items at a place, then those under one
    // of them; hierarchy_list(), as kHierarchy.
    bool can_hierarchy(bool types) const;
    void hierarchy_prepare(u64 offset, bool types);
    void hierarchy_expand(const std::string& raw, HierKind kind);
    const std::vector<LspHierItem>& hierarchy_list() const;
    // How many references the name at a place in the document in front has
    // (the declaration left out), as kCounts; several asked at once, each
    // answer with the tag it was asked with.
    struct RefCount {
        u64 tag = 0, offset = 0;
        u32 count = 0;
    };
    void count_references(u64 offset, u64 tag);
    bool can_count(u64 key) const;  // (of a note's cells: any has a server that finds references)
    std::string counted_by(u64 key, u64 offset) const;  // (the server that would be asked there, as shown; "" none)
    bool asking_place() const;  // a hover, a definition or a link asked and not answered
    // The Inspector's questions about the name at a place in the document in
    // front, asked of every server that answers them and kept apart from the
    // editor's own (the mouse's hover, F12): what it is (hover), where it is
    // defined and declared, where its type is, and how many references and
    // implementations it has. Each answer comes as kInspect.
    struct Inspected {
        u64 offset = ~0ull;
        u64 serial = 0;               // counts up with each answer taken in
        u32 waiting = 0;              // how many are still to come
        bool asked_hover = false, asked_def = false, asked_decl = false, asked_type = false, asked_refs = false, asked_impls = false;
        std::vector<InfoLine> hover;  // (empty: nothing said, or not yet)
        std::string markdown;
        LspLocation def, decl, type;
        i64 refs = -1, impls = -1;    // (-1: not asked, or not answered yet)
        std::vector<LspLocation> ref_at;  // (the references themselves, as many as were found)
        // Its calls (a function's: what calls it, what it calls) and its
        // types (a type's: what it derives from, what derives from it), each
        // item where it is; and in this document, the places it is read and
        // written (documentHighlight's kinds; -1: not answered).
        std::vector<LspHierItem> callers, callees, supertypes, subtypes;
        bool calls_known = false, types_known = false;
        i32 reads = -1, writes = -1, mentions = -1;
        std::string expansion;  // (rust-analyzer's: the macro call here, expanded)
    };
    void inspect(u64 offset);
    const Inspected& inspected() const;
    std::vector<RefCount> take_counts();
    size_t counts_asked() const;  // asked and not answered (for the tests)
    // (Tests.) Something asked of the servers not answered yet (a question,
    // a command run, a document's hints, colours or problems, a document
    // still to be opened on one), or an edit a server asked for not yet
    // taken; and whether any server says it is busy ($/progress: an index).
    bool asking() const;
    bool progressing() const;
    bool finding() const;  // references or the project's symbols asked and not answered (for the tests)
    // Asks whether the name at offset can be renamed, and which bytes it is.
    // A server that does not say answers at once: renamable, the word there.
    void prepare_rename(u64 offset);
    void rename(u64 offset, const std::string& name);
    // The whole document, or the lines from lo to hi (bytes). With `key`,
    // that document rather than the one in front.
    // indent: the columns of a level of indentation, and spaces: whether it
    // is spaces (else a tab, `indent` wide), sent as tabSize and
    // insertSpaces; 0: guessed from the text.
    void format(u64 lo, u64 hi, bool whole, u64 key = 0, u32 indent = 0, bool spaces = true);
    // The actions for the bytes lo..hi, with the problems there.
    // only: of these kinds alone ("source.organizeImports"); automatic: blit
    // asks, not the user (before a save: the protocol's triggerKind 2).
    void code_actions(u64 lo, u64 hi, u64 also_lo = ~0ull, u64 also_hi = 0, const std::vector<std::string>& only = {}, bool automatic = false);
    void resolve_action(const LspAction& a);  // its edit filled in: arrives as kActions
    // The rest of completions()[i] (its documentation, its detail), asked of
    // the server once, when it is selected: arrives as kCompletion with the
    // same completions_serial().
    void resolve_completion(size_t i);
    void execute(const LspAction& a);         // its command run (whatever it changes comes as kApplyEdit)
    // A notification sent to each running server of that name (clangd's
    // workspace/didChangeConfiguration with compilationDatabaseChanges):
    // how many were told.
    int notify_named(std::string_view name, const std::string& method, const std::string& params);
    // A command ({"command": NAME, "arguments": [...]}) run for its answer,
    // by a server of the document in front (0: its own): the answer as
    // JSON (or why it failed: the server's word, or that it stopped), as
    // kCommand. False, and no answer to come: that server is not up. The
    // commands its servers run, each with its server, and a server's name
    // as shown.
    [[nodiscard]] bool run_command(const std::string& command, u32 server = 0);
    // A request of a script's (blit.lsp.request): `method`, with `params`
    // (JSON; "" none), sent to the server of document `key` (0: the one in
    // front). Its answer, as JSON (or why it failed), comes as kRaw with
    // the tag it was asked with. False: the document has no server running.
    bool request_raw(u64 key, const std::string& method, const std::string& params, u64 tag);
    struct RawAnswer {
        u64 tag = 0;
        bool failed = false;
        std::string text;
    };
    std::vector<RawAnswer> take_raw();
    // Files or folders about to be moved (from, to: whole paths): each server
    // that said it wants to hear of such ones (workspace/willRenameFiles) is
    // asked what naming them should change; how many were. Each answer, an
    // edit about the files where they were (empty: nothing, or an error),
    // comes as kMoving with the tag it was asked with. And, once they are
    // moved, those that want to know are told (workspace/didRenameFiles).
    using Moves = std::vector<std::pair<std::string, std::string>>;
    size_t files_moving(const Moves& moves, u64 tag);
    std::vector<std::pair<u64, LspWorkspaceEdit>> take_moving();
    void files_moved(const Moves& moves);
    // The document's URI as its server knows it ("": none).
    std::string uri_of(u64 key) const;
    // The servers' calls once up (LspServer::start_commands) as the list has
    // them now: a running server whose are other is told them. `top`: only
    // the servers of projects in that folder (a session folder's list, each
    // folder's its own), "" every one.
    void start_commands(const std::vector<LspServer>& servers, const std::string& top = {});
    const std::string& command_result() const;
    bool command_failed() const;
    std::vector<std::pair<std::string, u32>> commands() const;
    const std::string& server_shown(u32 id) const;
    // The file (or, external, the address) a server last asked to have
    // shown, with the place (at: it named one; its column as that server
    // counts, UTF-16 units if utf16).
    const LspLocation& show_document(bool* at, bool* utf16, bool* external) const;
    // Inlay hints for some lines of a document (they come as kHints), and
    // the semantic tokens of a whole one (kTokens).
    void ask_hints(u64 key, u64 first_line, u64 last_line);
    void ask_tokens(u64 key);

    // Takes in what has arrived; returns which kinds of thing are new.
    u32 poll();

    const std::vector<Diagnostic>& diagnostics() const;  // the document in front's
    u64 diagnostics_generation() const;  // counts up when any document's change
    const std::vector<Diagnostic>* diagnostics_of(u64 key) const;
    // Every file's problems, open or not, files in the order of their paths.
    const std::vector<ProblemFile>& problems();
    u64 problems_generation() const;
    // Each of them alone, in no order, for a count: its file, its line (from 0) and its severity.
    void each_problem(const std::function<void(const std::string& path, u32 line, u8 severity)>& see) const;
    std::vector<CompletionItem>& completions();
    u64 completions_serial() const;  // changes whenever the list is another
    bool completions_incomplete() const;
    u64 completion_offset() const;  // where the question was asked
    const std::vector<InfoLine>& hover_lines() const;
    const std::string& hover_markdown() const;  // (the same, as the server wrote it: Markdown)
    u64 hover_offset() const;
    const SignatureInfo& signature_info() const;
    const LspLocation& definition_target() const;
    // Every place it named, where it named more than one (empty: one, or none).
    const std::vector<LspPlace>& definition_places() const;
    const LspLink& link_target() const;
    const std::vector<LspPlace>& reference_list() const;
    const std::vector<LspPlace>& place_list() const;
    PlaceKind place_kind() const;
    // Byte ranges in the document in front, and the place they were asked about.
    const std::vector<LspUse>& highlights() const;
    u64 highlight_offset() const;
    const std::vector<LspSymbol>& outline_list() const;
    const std::vector<LspSymbol>& found_symbols() const;
    const std::string& found_query() const;  // what found_symbols() answers
    const std::string& switch_target() const;     // the other file's path (empty: none)
    // prepare_rename's answer: the bytes of the name (lo == hi: it cannot be
    // renamed; rename_error() may say why) and what to start the new name from.
    u64 rename_lo() const;
    u64 rename_hi() const;
    const std::string& rename_placeholder() const;
    const std::string& rename_error() const;
    const LspWorkspaceEdit& rename_edit() const;
    // The formatting asked for: its edits, as byte offsets in the document
    // (empty: nothing to change, or the text changed meanwhile), and which
    // document they are for.
    struct ByteEdit {
        u64 start, end;
        std::string text;
    };
    const std::vector<ByteEdit>& format_edits() const;
    u64 format_key() const;
    bool format_failed() const;
    const std::vector<LspAction>& actions() const;
    // What servers said to the user (window/showMessage: errors and
    // warnings, each distinct text once a server; the rest is only in their
    // logs) and asked (window/showMessageRequest, with actions to choose
    // from: answer it with answer_message(), its serial and the choice).
    struct ServerMessage {
        std::string server;  // its name as shown
        u8 type = 3;         // 1 error, 2 warning, 3 info, 4 log
        std::string text;
        std::vector<std::string> actions;
        u64 serial = 0;      // (a question: what answer_message() takes; 0: none)
    };
    std::vector<ServerMessage> take_server_messages();
    void answer_message(u64 serial, int choice, const std::vector<std::string>& actions);
    // What a server asked to have changed (workspace/applyEdit); answer it
    // with answer_apply() once it is done (or not).
    bool take_apply(LspWorkspaceEdit* edit, std::string* label);
    void answer_apply(bool applied);
    // One taken whose answer waits for the user (a preview of it): its
    // number, to answer it with later (nothing, when its server has gone).
    u64 hold_apply();
    void answer_held(u64 held, bool applied);
    const std::vector<InlayHint>* hints(u64 key) const;
    u64 hints_generation(u64 key) const;
    u64 hints_given(u64 key) const;  // (changes as new ones come, not as an edit moves them: they move as it says)
    bool hints_cover(u64 key, u64 first_line, u64 last_line) const;  // asked for these lines since the text last changed
    bool can_hint(u64 key) const;
    // Code lenses (textDocument/codeLens): asked for the whole document;
    // current until it changes or the server says they have.
    bool can_lens(u64 key) const;
    void ask_lenses(u64 key);
    bool lenses_current(u64 key) const;
    const std::vector<CodeLens>* lenses(u64 key) const;
    u64 lenses_generation(u64 key) const;  // changes whenever they are other, or move
    void resolve_lens(u64 key, size_t i);  // its title and command filled in (codeLens/resolve), once
    // Whether the front document's server runs a command of this name
    // (its executeCommandProvider), rather than the editor.
    bool runs_command(std::string_view name) const;
    const std::vector<SemanticToken>* tokens(u64 key) const;
    u64 tokens_generation(u64 key) const;
    bool tokens_current(u64 key) const;  // for the text as it is now (or asked for it)
    bool can_tokens(u64 key) const;
    const std::vector<std::string>* token_types(u64 key) const;      // the server's legend
    const std::vector<std::string>* token_modifiers(u64 key) const;
    // A problem worth telling the user about ("clangd stopped"), once.
    std::string take_message();
    // The servers that failed or stopped since the last call, by name (as
    // server_name() gives it), so that another one may be tried.
    std::vector<std::string> take_failed();
    // Files on another machine none of whose language's servers is
    // installed there, as found there since the last call: the language,
    // the servers' names and the host.
    struct Missing {
        std::string language, host;
        std::vector<std::string> names;
    };
    std::vector<Missing> take_missing();

    // Byte offset of a position the server gave, in any document.
    u64 offset_at(const Buffer& b, u32 line, u32 character) const { return offset_at(b, line, character, counts_utf16()); }
    static u64 offset_at(const Buffer& b, u32 line, u32 character, bool utf16);
    // A file: URI's path (its %-escapes undone; a #fragment or ?query left
    // out), empty for any other address.
    static std::string uri_path(std::string_view uri);
    // The same in a text held whole (a file that is not open).
    static u64 offset_in(std::string_view text, u32 line, u32 character, bool utf16);
    // UTF-16 code units in some text (what a column counts, in that encoding).
    static u32 utf16_units(std::string_view s);

    // Tests and benchmarks: blocks until something has arrived for poll(),
    // or the time is up.
    bool wait(int timeout_ms);
    // Numbers for benchmarks: messages sent and received.
    u64 sent() const;

    // "markdown" as language servers write it, to plain lines.
    static void markdown_lines(std::string_view text, bool markdown, std::vector<InfoLine>* out);

    struct Conn;     // shared with a worker thread; defined in lsp.cpp
    struct Inbox;    // what the workers have parsed, for poll()
    struct Server;   // one connection, as the main thread sees it
    struct Document; // one open document
    struct Cells;    // a document's cells, each language's of them a Document

private:
    Server* start_server(const LspServer& s, const std::string& program, const std::string& root, const std::string& remote,
                         std::vector<LspServer> candidates, const std::vector<std::string>& env = {});
    Document* doc_of(u64 key) const;    // (of one with cells, that in front if one of its is, else its own, else its first language's)
    Document* whole_of(u64 key) const;  // the document itself, on its own server
    Document* part_of(u64 key, std::string_view language) const;  // its cells of a language
    Document* part_at(u64 key, u64 at) const;  // what the place is asked of: its cell's, else the document itself
    Cells* cells_of(u64 key) const;
    Document* open_here(u64 key, Editor& ed, const std::string& as_given, const std::string& full, const std::string& dir, const std::string& folder,
                        const std::string& language, const std::vector<LspServer>& servers, bool* wait, Down** gone, Cells* cells);
    void close_scratch();
    template <class F>
    void each_of(u64 key, F&& f) const;
    void ask_hints(Document* d, u64 first_line, u64 last_line);
    void ask_tokens(Document* d);
    Document* formatter(Document* d, bool range) const;  // the file's server beside its own with formatting, else its own (null: none can)
    Server* server_by_id(u32 id) const;
    static std::string moves_for(const Server& s, const Moves& moves, bool will);
    void send_start(Server* s);  // its start_commands run
    Document* asked_doc(bool (*can)(const Server&), Document* of = nullptr) const;  // the document in front (or `of`) on the server to ask (null: none can answer)
    Document* add_document(Server* s, u64 key, Editor* ed, const Buffer* buf, const std::string& as_given, const std::string& full,
                           const std::string& language, Cells* cells = nullptr);
    void drop_document(Document* d, bool tell);
    void flush_opens();
    void send_python(Server* s);
    void stop_server(Server* s, bool kill_now);
    void server_gone(Server* s, const std::string& why, bool none_there = false);
    void materialize(Document* d);
    u32 ask(Document* d, const char* method, u64 offset, u8 kind, std::string_view extra, u32* latest);
    void cancel(Server* s, u32* latest);
    void pull_document(Document* d);
    void pull_workspace(Server* s);
    bool front_ready() const;
    void settle() const;
    void server_crashed(Server* s, const std::string& why);
    Down* down_at(const std::string& name, const std::string& remote, const std::string& root);
    void park_documents(Server* s, Down* d);  // (its documents, for the server that goes)
    void reopen_beside(const std::string& shown, const std::string& root);  // (files it is beside, let go of to be opened on it again)
    std::string root_for(const LspServer& server, const std::string& dir) const;
    void cancel_held(u32* latest);
    u32 ask_with(Server* s, const char* method, const std::string& params, u8 kind, u32* latest);

    // Everything else the client keeps (defined in lsp.cpp, so that what
    // it holds and how can change without rebuilding every file that
    // includes this one).
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace blit
