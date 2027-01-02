#pragma once
// The scripting state as the rest of App sees it: the events plugins can
// handle, the floating boxes, toasts, commands and panels they make, and
// ScriptUi that holds them. No Lua here: the scripting itself
// (src/app/applua.cpp and src/editor/luaapi.cpp, and the few app files that read Lua
// values) includes src/app/applua.hpp, which adds <lua.hpp> and the helpers.
#include <SDL3/SDL_events.h>

#include <algorithm>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "build.hpp"
#include "buildmatch.hpp"
#include "commandcheck.hpp"
#include "config.hpp"
#include "engine.hpp"
#include "finder.hpp"
#include "frame.hpp"
#include "job.hpp"
#include "keymap.hpp"
#include "postfix.hpp"
#include "overrides.hpp"
#include "project.hpp"
#include "remote.hpp"
#include "scriptitems.hpp"
#include "scriptsetup.hpp"
#include "tests.hpp"
#include "textbox.hpp"

struct lua_State;

namespace blit {

class ScriptStore;  // (scriptstore.hpp)
class LuaDebugger;  // (luadebug.hpp)
class ScriptTrace;  // (scripttrace.hpp)
struct NumPlot;     // (numplot.hpp)

// Where plugins are: plugins/ in blit's data folder, or BLIT_PLUGIN_DIR.
std::string plugins_dir(const std::string& data_dir);

// How much memory a Lua state holds, in bytes (applua.cpp: the files that
// need no more of Lua than this do not include its headers).
u64 lua_heap_bytes(lua_State* L);

namespace script {

// No reference (Lua's LUA_NOREF; src/app/applua.hpp checks they agree).
constexpr int kNoRef = -2;


// The events handlers can be for, by Neovim's names for them.
enum Event : u32 {
    kEvBufReadPost, kEvBufNewFile, kEvBufEnter, kEvBufLeave, kEvBufWritePre, kEvBufWritePost, kEvBufDelete, kEvFileType,
    kEvModeChanged, kEvInsertEnter, kEvInsertLeave, kEvTextChanged, kEvTextChangedI, kEvCursorMoved, kEvCursorMovedI,
    kEvVimEnter, kEvVimLeavePre, kEvFocusGained, kEvFocusLost, kEvDirChanged, kEvUser, kEvBuildStart, kEvBuildDone,
    kEvColorScheme, kEvPanelShow, kEvPanelHide, kEvPluginLoad, kEvPluginUnload, kEvSignClick, kEvGitStatus, kEvCount
};
static_assert(kEvCount <= 32, "the events are bits of a u32");
constexpr const char* kEventNames[kEvCount] = {
    "BufReadPost", "BufNewFile", "BufEnter", "BufLeave", "BufWritePre", "BufWritePost", "BufDelete", "FileType",
    "ModeChanged", "InsertEnter", "InsertLeave", "TextChanged", "TextChangedI", "CursorMoved", "CursorMovedI",
    "VimEnter", "VimLeavePre", "FocusGained", "FocusLost", "DirChanged", "User", "BuildStart", "BuildDone",
    "ColorScheme", "PanelShow", "PanelHide", "PluginLoad", "PluginUnload", "SignClick", "GitStatus"};
// The events whose pattern is matched against their `match` (a name), not the file's.
constexpr bool matched_by_name(u32 e) {
    return e == kEvFileType || e == kEvUser || e == kEvModeChanged || e == kEvDirChanged || e == kEvBuildStart || e == kEvBuildDone || e == kEvColorScheme ||
           e == kEvPanelShow || e == kEvPanelHide || e == kEvPluginLoad || e == kEvPluginUnload || e == kEvSignClick || e == kEvGitStatus;
}
constexpr u32 bit(u32 e) { return 1u << e; }
// The ones that are noticed by looking (after each batch of input) rather than told.
constexpr u32 kWatched = bit(kEvBufEnter) | bit(kEvBufLeave) | bit(kEvModeChanged) | bit(kEvInsertEnter) | bit(kEvInsertLeave) |
                         bit(kEvTextChanged) | bit(kEvTextChangedI) | bit(kEvCursorMoved) | bit(kEvCursorMovedI);

inline bool same_word(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (std::tolower(static_cast<u8>(a[i])) != std::tolower(static_cast<u8>(b[i]))) return false;
    return true;
}

inline int event_of(std::string_view name) {
    if (same_word(name, "BufRead")) return kEvBufReadPost;
    if (same_word(name, "BufWrite")) return kEvBufWritePre;
    if (same_word(name, "BufNew")) return kEvBufNewFile;
    for (u32 e = 0; e < kEvCount; ++e)
        if (same_word(name, kEventNames[e])) return static_cast<int>(e);
    return -1;
}

// Where floating boxes go, and what shuts them.
enum : int { kAtCursor, kAtCenter, kAtEditor, kAtTopRight, kAtBottomRight };
enum : int { kCloseEsc, kCloseMove, kCloseNever };
enum : int { kInfo, kWarn, kError };

inline std::string base_name(std::string_view path) {
    const size_t slash = path.rfind('/');
    return std::string(slash == std::string_view::npos ? path : path.substr(slash + 1));
}

// A pattern of an event's: globs, separated by commas; one without a slash
// is matched against the file's name, one with a slash against its path
// (which a buffer with no file has none of).
inline bool pattern_matches(std::string_view pattern, std::string_view text) {
    if (pattern.empty() || pattern == "*") return true;
    for (size_t at = 0; at <= pattern.size();) {
        const size_t comma = std::min(pattern.find(',', at), pattern.size());
        const std::string_view one = pattern.substr(at, comma - at);
        if (!one.empty()) {
            const bool whole = one.find('/') != std::string_view::npos;
            const std::string name = whole ? std::string(text) : base_name(text);
            if (!(whole && text.empty()) &&
                (Finder::glob(one.starts_with("**/") || !whole || one.starts_with("/") ? one : std::string_view(), name) ||
                 (whole && Finder::glob(one, text)) || Finder::glob(std::string("**/") + std::string(one), text)))
                return true;
        }
        at = comma + 1;
    }
    return false;
}

inline std::vector<std::string> split_lines(std::string_view s) {
    std::vector<std::string> out;
    for (size_t at = 0;;) {
        const size_t nl = s.find('\n', at);
        out.emplace_back(s.substr(at, nl == std::string_view::npos ? std::string_view::npos : nl - at));
        if (nl == std::string_view::npos) break;
        at = nl + 1;
    }
    return out;
}

inline u32 ink_named(std::string_view name) {
    if (name == "muted") return kInkMuted;
    if (name == "accent") return kInkAccent;
    if (name == "error") return kInkDiagnostic;
    if (name == "warning" || name == "warn") return kInkDiagnostic + 1;
    if (name == "info") return kInkDiagnostic + 2;
    if (name == "hint") return kInkDiagnostic + 3;
    if (name == "added") return kInkAdded;
    if (name == "changed") return kInkChanged;
    return 0;
}

// An ink and a face by name, for a panel's rows and the status bar's items:
// an ink of ink_named's, or heading, strong, removed, accent-strong.
inline std::pair<u32, u32> ink_style_named(std::string_view name) {
    if (name == "heading") return {kInkMuted, Font::kBold};
    if (name == "strong" || name == "bold") return {0, Font::kBold};
    if (name == "removed") return {kInkDiagnostic, 0};
    if (name == "accent-strong") return {kInkAccent, Font::kBold};
    return {ink_named(name), 0};
}

}  // namespace script
using namespace script;

// ---------------------------------------------------------------- state

// Something of a script's that goes on beside it and has news from time to
// time: a file or a folder watched, a TCP connection (luaapi_async.cpp).
// Each has a thread of its own, which wakes the main loop (Wake::kScript).
struct ScriptLive {
    virtual ~ScriptLive() = default;
    virtual bool news() = 0;  // something new since this last said so (said once)
};

// What came of something a script's function was asked for (App::script_ask):
// what it gave back (values at `at` and on, of L's stack), why it failed, or
// that it was called off (its plugin went: L is null).
struct ScriptAnswer {
    enum How : u8 { kDone, kFailed, kCancelled } how = kCancelled;
    u64 id = 0;  // the ask's number
    lua_State* L = nullptr;
    int at = 0, n = 0;
    std::string why, trace;
};

// A key held back while it may be the start of a mapping.
struct ScriptKey {
    MapKey key;
    bool down = false;       // a key press (else typed text)
    SDL_KeyboardEvent ev{};  // down: the press
    std::string text;        // the text: typed, or what the press typed too (Option and a letter)
};

// The press a mapping's key stands for (applua.cpp).
SDL_KeyboardEvent press_of(const MapKey& m);
// A press as a mapping's key (applua.cpp); false for a character typed without Ctrl, Option or Cmd (it comes as text).
bool map_key_of(const SDL_KeyboardEvent& k, MapKey* out);

struct ScriptUi {
    lua_State* L = nullptr;
    int api = kNoRef;   // the table `blit`, in the registry
    int depth = 0;         // calls into Lua under way, one inside another
    u64 deadline = 0;      // when the outermost of them is stopped (0: none is running)
    const char* limit = "script.timeout_ms";  // the setting that deadline comes from (script.input_timeout_ms for a call on the way of typing)
    // Memory (applua.cpp's allocator): what the Lua state holds now, the
    // most it has held, the most it may (script.memory_mb); the allocator
    // it counts for (Lua's own), and how deep blit's own API functions
    // were when the running call began (none deeper may be refused memory:
    // Lua's error would jump over their C++). refused: an allocation was.
    size_t mem_used = 0, mem_peak = 0, mem_limit = 0;
    void* (*mem_base)(void*, void*, size_t, size_t) = nullptr;  // (a lua_Alloc: this header has no Lua)
    void* mem_base_ud = nullptr;
    int api_floor = 0;
    bool mem_refused = false;
    // Actions a script queued before the window was up, being done now (a
    // script's, for App::hardware_armed).
    bool replaying = false;
    bool init_failed = false;  // init.lua stopped at an error: what it would have said after it is not known
    bool starting = false; // init.lua is running before the window is there: settings go straight in
    bool reload = false;   // a fresh start is wanted, once nothing is running
    bool announce = false; // and it is for init.lua saved: the bottom line says how it went
    u32 errors = 0;        // errors shown so far (one while init.lua ran again: it said which line)
    // The scripts debugged and their events traced (appscriptdebug.cpp;
    // null: not). held: one is stopped by the debugger and the window runs
    // from inside its call (App::script_hold); held_at is where,
    // going that it has been let go and its call is about to go on.
    LuaDebugger* debug = nullptr;
    ScriptTrace* trace = nullptr;
    bool held = false, going = false;
    std::string held_at;
    std::unordered_map<std::string, std::string> chunk_files;  // the file each chunk is from, by its name in Lua ("@init.lua")
    std::string config_dir, data_dir, init_path;
    i64 init_stamp = 0;

    // Keys: the mappings, the keys typed so far that may be the start of
    // one, and the mapping they already are (when they could also be the
    // start of a longer one).
    Keymaps maps;
    using Pending = ScriptKey;
    std::vector<Pending> pending;
    Keymaps::Map exact;
    bool has_exact = false;
    size_t exact_len = 0;
    u64 pending_until = 0;
    std::string pending_context;  // where the keys waiting were typed ("": the text; key_context())
    int unmapped = 0;        // keys being put through as they are, not looked at again
    int feeding = 0;         // how deep mappings that type mappings have gone
    int expanding = 0;       // how deep commands that run commands have gone
    u32 count = 0;           // the count typed before the mapping being run

    // Commands, events, timers, programs.
    struct Command {
        std::string name, ex, desc, nargs = "*";
        int fn = kNoRef;
        bool bang = false, range = false;
        std::function<void(const std::string& args)> native;  // blit's own (:PlugInstall ...)
        std::string title{};  // its name in the command search (none: ":Name  desc")
        std::string owner{};  // the plugin or the setup that made it ("": init.lua, the user's own files)
        bool same(const Command& o) const { return name == o.name; }
        template <class F> void refs(F f) { f(fn); }
    };
    Layered<Command> commands;
    // Snippets of one's own (blit.snippet): the word that puts one in with
    // Tab, its body, what it is, and the languages it is for (none: all).
    struct OwnSnippet {
        std::string trigger, body, desc;
        std::vector<std::string> langs;
        std::string owner;
        // Worked out by Lua: a function that gives the body (kNoRef: `body`
        // is it), and those that fill in a stop as the cursor comes to it.
        u64 id = 0;  // (its own, never used again: a snippet under way asks for its functions by it)
        int body_fn = kNoRef;
        std::vector<std::pair<u32, int>> fills;  // (the stop's number, the function)
        bool same(const OwnSnippet& o) const { return trigger == o.trigger && langs == o.langs; }
        template <class F> void refs(F f) {
            f(body_fn);
            for (auto& [stop, fn] : fills) f(fn);
        }
    };
    Layered<OwnSnippet> snippets;
    u64 snippet_ids = 0;
    // Postfix templates of one's own (blit.postfix; postfix.hpp says what
    // each has).
    struct OwnPostfix {
        PostfixTemplate what;
        std::string owner;
        bool same(const OwnPostfix& o) const { return what.name == o.what.name && what.langs == o.what.langs; }
        template <class F> void refs(F) {}
    };
    Layered<OwnPostfix> postfixes;
    struct Handler {
        u64 id = 0;
        u32 events = 0;
        std::string pattern, group;
        int fn = kNoRef;
        bool once = false;
        std::string owner;
        u32 fails = 0;  // failures in a row (script_strike: three, and it is turned off)
        bool same(const Handler& o) const { return id == o.id; }
        template <class F> void refs(F f) { f(fn); }
    };
    Layered<Handler> handlers;
    u64 next_handler = 1;
    u32 mask = 0;  // the events some handler is for
    struct Queued {
        u32 event = 0;
        u64 doc = 0;
        std::string file, match;
        // What its handlers are given as `data` (BuildStart's and
        // BuildDone's): each a string, a whole number, a number or true or
        // false (kind 's', 'n', 'f', 'b'). None: no data.
        struct Field {
            std::string key, text;
            double num = 0;
            char kind = 's';
        };
        std::vector<Field> data;
    };
    std::vector<Queued> queue;
    bool seen = false;  // what follows was looked at (it is noticed when it changes)
    u64 seen_doc = 0, seen_rev = 0, seen_rev_i = 0, seen_cursor = 0;
    char seen_mode = 'n';
    struct Timer {
        u64 id = 0, due = 0, every = 0;
        int fn = kNoRef;
        std::string owner;
        u32 fails = 0;  // (a repeating one that keeps failing is stopped)
    };
    std::vector<Timer> timers;
    u64 next_timer = 1;
    std::unique_ptr<Jobs> jobs;
    struct JobCalls {
        int out = kNoRef, err = kNoRef, exit = kNoRef;
        std::string owner;
        std::string program;  // (its argv[0], and show: its output kept for :messages, a failure a toast)
        bool show = false;
        bool asked = false;  // started by something the user did: what it says answers that (App::user_asked_)
        u64 until = 0;       // its timeout: stopped then (App::script_expire), 0 for none
        // What its exit function is given, in place of {code, stdout, stderr}:
        // pushed on the stack, how many (blit.http's answer). Such a run is
        // not told of as a program (script_system_done).
        std::function<int(lua_State*, const JobEvent&)> give{};
        std::shared_ptr<void> keep{};  // let go of once it has ended (a request's body, in a file)
    };
    std::unordered_map<u64, JobCalls> job_calls;
    // What goes on beside the scripts and has news: fn is called at each,
    // on the main loop (App::script_lives), and asks what it is.
    struct Live {
        u64 id = 0;
        std::unique_ptr<ScriptLive> it;
        int fn = kNoRef;
        std::string owner;
        const char* what = "";  // ("blit.fs.watch": where an error of fn's was)
        u32 fails = 0;
        bool asked = false;
        bool stopped = false;  // (stopped by a script: let go of at the next tick)
    };
    std::vector<Live> lives;
    u64 next_live = 1;
    // What each script keeps between runs (blit.store, blit.db): its
    // database, by the file it is in below the scripts' folder
    // ("plugins/demo.db"), opened when first asked for.
    std::map<std::string, std::shared_ptr<ScriptStore>> stores;
    // Pipes (blit.pipe, luaapi_pipe.cpp): the steps added to each by name,
    // those of the lowest order first; and the pipes offered in "Pipe the
    // selection to…", each with what is done with what comes out ("replace",
    // "tab", "plot").
    struct PipeStep {
        u64 id = 0;
        std::string pipe, name, owner;
        double order = 0;
        int step = kNoRef;  // a function, or a program's argv
        u32 fails = 0;
        bool same(const PipeStep& o) const { return id == o.id; }
        template <class F> void refs(F f) { f(step); }
    };
    Layered<PipeStep> pipe_steps;
    u64 next_pipe_step = 1;
    u64 pipe_at = 0;  // the step running now, or that ran last (one that failed: whose it was)
    struct PipeOffer {
        std::string pipe, title, to, owner;
    };
    std::vector<PipeOffer> pipe_offers;
    // Tasks (blit.async, luaapi_async.cpp): each one's coroutine and the
    // plugin it is of; the one running now; and the one whose wait is being
    // set up (what that starts is the task's, whichever file's code asked).
    std::unordered_map<lua_State*, std::string> tasks;
    // (And the project whose .blit/init.lua it is of, for those that are.)
    std::unordered_map<lua_State*, std::string> task_projects;
    // The file the function blit called last is from ("@/a/init.lua"): whose
    // it is, when its own frame has gone (return blit.store.get(...)).
    std::string called;
    lua_State* task = nullptr;
    lua_State* acting = nullptr;
    // What scripts were asked for on blit's own behalf (a provider's marks,
    // its document's text) and has not been answered: App::script_ask.
    std::unordered_map<u64, std::function<void(const ScriptAnswer&)>> asks;
    u64 next_ask = 1;
    // Those tasks, and the ones they start, run a slice at a time: when the
    // slice is used up the count hook has them yield, and they go on at the
    // next turn of the loop, so that a slow one never holds up a frame.
    struct Slice {
        u64 from = 0, until = 0;  // when it was last resumed, when it is to yield
        u64 used = 0;             // how long it has run in all, before that (script.timeout_ms is its most)
    };
    std::unordered_map<lua_State*, Slice> sliced;
    u64 calls = 0;  // calls into Lua so far, the outermost ones
    // The task of the Build tab's that began last, and how many have (blit.async.build).
    std::string build_begun;
    u64 builds_begun = 0;
    // Programs run on another machine (blit.system's host): each's run, and
    // what they have said, put here by their threads (there_mu) for the
    // main loop, as Jobs' events are (ids from kThereFirst, apart from Jobs').
    static constexpr u64 kThereFirst = 1ull << 48;
    std::unordered_map<u64, std::shared_ptr<Engine>> there_runs;
    u64 next_there = kThereFirst;
    std::mutex there_mu;
    std::vector<JobEvent> there_events;
    std::atomic<bool> there_said{false};
    // Programs blit itself started (git, for the plugins): what to do when each ends.
    struct NativeJob {
        std::function<void(int code, const std::string& out, const std::string& err)> done;
        bool plugins = false;  // (the plugins' git: ended as the scripts start again; the rest goes on)
        u64 row = 0;           // its row on the list of running jobs
    };
    std::unordered_map<u64, NativeJob> native_jobs;
    // blit.opt's tables, one for each section, by its name ("" for blit.opt itself).
    int opt_sections = kNoRef;
    // Plugins: those blit.plug() names, and those loaded.
    struct Plugin {
        std::string name, url, rev;
        std::string owner{};
        bool same(const Plugin& o) const { return name == o.name; }
        template <class F> void refs(F) {}
    };
    Layered<Plugin> declared;
    std::vector<std::string> loaded;
    std::vector<JobEvent> backlog;  // what other jobs said while one was being waited for

    // What scripts show.
    struct Float {
        int id = 0;
        std::vector<std::string> lines;
        std::string title;
        int at = kAtCursor;
        int row = 0, col = 0;       // kAtEditor: cells from the top left of the window
        u32 width = 0, height = 0;  // 0: what the text needs
        int close = kCloseEsc;
        u32 ink = 0;
        u64 doc = 0, cursor = 0;  // where the cursor was when it opened
        u64 timeout_ns = 0, until = 0;
        TextBox box;
        u32 font = ~0u, made_cols = 0, made_rows = 0;
        bool dirty = true;
        std::string owner;
    };
    std::vector<Float> floats;
    int next_float = 1;
    struct Toast {
        std::string text;
        int level = kInfo;
        u64 until = 0;  // set when it is first drawn
        TextBox box;
        u32 font = ~0u;
        u32 times = 1;               // (said again while on show: one toast, the count after it)
        std::string action;          // (its button's word: "Install", on its last line)
        std::function<void()> act;   // what the button does
        int x = 0, y = 0, w = 0, h = 0;  // where it was drawn (pixels)
        int act_box[4] = {};    // its button, x y w h (pixels): only a click there does what it says
        int close_box[4] = {};  // its close button, the same
        bool asked = false;     // it answers something the user did (App::user_asked_)
        bool held = false;      // the pointer is over the messages: its time stands still
        u64 left = 0;           // (held: the time it had left, ns)
        std::vector<std::string> ui_lines;  // (the studio frame's: its words wrapped in the UI typeface)
        int ui_scale = 0;
    };
    std::vector<Toast> toasts;
    // (Notes of what is under way, "Reading the stack usage…", are no boxes:
    // rows of the list of running jobs, runningjobs.hpp.)
    std::vector<std::string> messages;
    u64 messages_said = 0;  // how many ever were: the list keeps the last 200
    std::vector<int> message_levels;  // (each one's: kInfo, kWarn, kError)
    std::vector<i64> message_times;   // (when it was said: milliseconds since 1970)
    // An offer a message made (its button's word, and what it does) that
    // went before it was taken: kept with that message, by the message's
    // text, so the Messages list can still do it.
    struct Offer {
        std::string text, action;
        std::function<void()> act;
    };
    std::vector<Offer> offers;
    struct Mark {
        u32 ns = 0;
        u64 line = 0;
        u32 col0 = 0, col1 = 0;  // bytes in the line, [col0, col1)
        u32 kind = 0;            // a GridDeco kind, 0: none (a note alone)
        std::string note;
        u32 note_ink = kInkMuted;
        std::vector<u32> cells;
        u32 font = ~0u;
        char32_t sign = 0;  // a character in the gutter beside the line (0: none)
        u32 sign_ink = 0;
        std::string put;    // text drawn between the line's characters, before col0
        u32 put_ink = kInkMuted;
        std::vector<u32> put_cells;
        u32 put_font = ~0u;
        // (For linecache.hpp: where it is in its line, and whether it is the line's.)
        bool whole() const { return !kind && put.empty(); }
    };
    // What gives the marks of the lines on show (blit.marks.add; drawn and
    // asked by src/app/appscriptmarks.cpp).
    struct MarkSource {
        std::string id, owner;
        int fn = kNoRef;
        std::vector<std::string> filetypes;  // (none: every one)
        int settle_ms = 0;   // how long typing pauses before a changed line is asked about
        bool whole = false;  // a change anywhere asks about every line on show again
        u64 serial = 0;      // (each one's own, one given again too)
        u32 fails = 0;
        bool same(const MarkSource& o) const { return id == o.id; }
        template <class F> void refs(F f) { f(fn); }
    };
    Layered<MarkSource> mark_sources;
    // What gives the documents of an address, lua://NAME/... (blit.doc.provide;
    // src/app/appscriptdocs.cpp).
    struct DocSource {
        std::string name, owner, filetype;
        int load = kNoRef, save = kNoRef, refresh = kNoRef;
        u64 serial = 0;
        bool same(const DocSource& o) const { return name == o.name; }
        template <class F> void refs(F f) { f(load), f(save), f(refresh); }
    };
    Layered<DocSource> doc_sources;
    u64 next_source = 1;
    u64 puts_gen = 0;  // counts up whenever a text between characters may have come or gone
    std::unordered_map<u64, std::vector<Mark>> marks;  // by line, once drawn (see marks_unsorted)
    u64 marks_gen = 0;                                  // counts up whenever a sign may have come or gone
    std::unordered_set<u64> marks_unsorted;             // documents whose marks were added out of order since
    std::vector<std::string> namespaces;
    std::vector<std::string> ns_owners;  // (each namespace's maker: its marks go with it)
    std::vector<GridDeco> view_decos[kMaxViews];
    std::vector<GridNote> view_notes[kMaxViews], view_inserts[kMaxViews];

    // Tab on a ":set" line (set_complete): the line it made, what it chose
    // among, which of them, and what came before the word completed.
    std::string set_made, set_head;
    std::vector<std::string> set_options;
    size_t set_at = 0;

    // The finder box, asked for by blit.ui.select or blit.ui.input.
    int pick_fn = kNoRef, pick_items = kNoRef;
    std::string pick_owner;  // (the plugin that opened it: it shuts with that plugin)
    // Its preview's function, the row it was last asked about (from 0; -1:
    // none yet), and which asking that was: an answer to an earlier one is
    // dropped.
    int pick_preview = kNoRef;
    i64 pick_previewed = -1;
    u64 pick_asking = 0, pick_answered = 0;
    void pick_unref() {
        unref(pick_fn), unref(pick_items), unref(pick_preview);
        pick_previewed = -1;
        ++pick_asking;
    }
    u64 writing = 0;  // the document whose write handlers are running (a save they make fires none)
    // Documents a script call has changed: its changes there are one undo step, closed when it returns.
    std::vector<u64> grouped;
    // What init.lua asked for that needs the window (commands, keys, files to open): done once blit has started.
    std::vector<std::pair<char, std::string>> later;

    // What init.lua adds to the Build tab (blit.build.add) and to the start
    // screen's New project tab (blit.project.add), and the built-in ones it
    // took away.
    struct BuildHook {
        std::string name;
        std::vector<std::string> files;  // found when any of these is in the folder,
        int detect = kNoRef;          // or when detect(root, files) says so
        std::vector<BuildTask> tasks;    // these, or what tasks(root, files) gives
        int tasks_fn = kNoRef;
        bool first = false;              // before the built-in systems
        std::string owner;
        bool same(const BuildHook& o) const { return name == o.name; }
        template <class F> void refs(F f) { f(detect), f(tasks_fn); }
    };
    Layered<BuildHook> build_hooks;
    // A built-in one taken away (or another's), and who did.
    struct Hidden {
        std::string name, owner;
        bool same(const Hidden& o) const { return name == o.name; }
        template <class F> void refs(F) {}
    };
    static bool hides(const std::vector<Hidden>& list, std::string_view name) {
        return std::ranges::any_of(list, [&](const Hidden& h) { return h.name == name; });
    }
    Layered<Hidden> build_hidden;
    // The Tests tab's runners it adds (blit.tests.add) and the built-in ones it took away.
    struct OwnRunner : TestRunner {
        std::string owner;
        bool same(const OwnRunner& o) const { return name == o.name; }
        template <class F> void refs(F) {}
    };
    Layered<OwnRunner> test_runners;
    Layered<Hidden> test_hidden;
    struct OwnMatcher : BuildMatcher {
        std::string owner;
        bool same(const OwnMatcher& o) const { return name == o.name; }
        template <class F> void refs(F) {}
    };
    Layered<OwnMatcher> build_matchers;  // its patterns for a build's output (blit.build.matcher), in the order given
    // Its decoders of a serial port's bytes (blit.serial.decoder): fn(bytes) -> rows, used.
    struct SerialDecoder {
        std::string name;
        int fn = kNoRef;
        std::string owner;
        bool same(const SerialDecoder& o) const { return name == o.name; }
        template <class F> void refs(F f) { f(fn); }
    };
    Layered<SerialDecoder> serial_decoders;
    // What its messages of Vivado's mean, in its words (blit.vivado.explain).
    struct VivadoSaid {
        std::string id, says, why, owner;
        bool same(const VivadoSaid& o) const { return id == o.id; }
        template <class F> void refs(F) {}
    };
    Layered<VivadoSaid> vivado_said;
    void vivado_sync() const;  // the table of messages (vivadomsgs.hpp) told (src/app/appplugin.cpp)
    // Its views of a debugged program's values of a type (blit.debug.view): fn(value) -> a view.
    struct DebugView {
        std::string type;
        int fn = kNoRef;
        std::string owner;
        bool same(const DebugView& o) const { return type == o.type; }
        template <class F> void refs(F f) { f(fn); }
    };
    Layered<DebugView> debug_views;
    // Its translators of a wave tab's signals (blit.waves.translator): fn(value, signal) -> what is shown.
    struct WaveTranslator {
        std::string name;
        int fn = kNoRef;
        bool takes_x = false;  // (asked about values with an x or a z in them too)
        std::string owner;
        u64 id = 0;  // (each one's own, one given again too)
        bool same(const WaveTranslator& o) const { return name == o.name; }
        template <class F> void refs(F f) { f(fn); }
    };
    Layered<WaveTranslator> wave_translators;
    u64 next_wave_translator = 1;
    struct ProjectHook {
        std::string name, description;
        std::vector<ProjectField> fields;
        int create = kNoRef;  // create(dir, values) -> the file to open, a command to run there
        std::string build, test;  // the commands the project builds and tests with, its .blit/tasks.json's "Build" and "Test"
        std::string owner;
        bool same(const ProjectHook& o) const { return name == o.name; }
        template <class F> void refs(F f) { f(create); }
    };
    Layered<ProjectHook> project_hooks;
    Layered<Hidden> project_hidden;

    // Who set each setting from Lua (by its name), so that a plugin's go with it.
    std::unordered_map<std::string, std::string> setting_owners;
    std::string status_owner;  // who put blit.ui.status's text there
    std::string theme_seen;    // the theme ColorScheme last said

    // ---------------------------------------------------- plugins, and what is theirs
    //
    // Everything a script registers is kept with its owner: the plugin
    // whose file the registering code is in ("" for init.lua, lua/ and
    // plugin/ beside it, and :lua). A plugin can then be taken out alone
    // (blit.plugin.unload) or run again from its files (blit.plugin.reload,
    // or one of its files saved), and nothing of it is left behind:
    // mappings, commands, handlers, timers, programs, boxes, marks, panels,
    // toolbar buttons, status items, menu keys, build and test hooks, and
    // the settings it made.
    struct PluginInfo {
        std::string name;
        std::string dir;     // its folder, as found (under plugins/, or one loaded by its path)
        std::string real;    // the same, symbolic links followed (a file saved by its real path is still its)
        std::string shown;   // the folder as its chunks are named ("plugins/x", "~/Dev/x")
        bool by_path = false;  // loaded by blit.plugin.load(path), not from plugins/
        bool loaded = false;
        int state = kNoRef;          // blit.plugin.state(): kept across its reloads
        std::vector<int> on_unload;     // blit.plugin.on_unload's functions
        std::string by;                 // the setup that loaded it: it goes with that one ("": none)
        i64 stamp = 0;                  // its newest .lua file when it was run (a change on disk: run again)
    };
    std::vector<PluginInfo> plugins;
    std::vector<std::string> reload_wanted;  // plugins to run again once no script is running ("" none)
    std::map<std::string, u32> plugin_fails;  // each plugin's functions' failures so far (script_strike)
    // blit.lsp.request's asked and not answered: the function each answer
    // goes to, and whose, by the tag it was asked with.
    struct LspAsk {
        int fn = kNoRef;
        std::string owner;
    };
    std::map<u64, LspAsk> lsp_asks;
    u64 next_lsp_ask = 1;
    // The namespaces blit.diagnostics.set has problems in the Problems tab
    // for, and whose (they go with the plugin). Their place there is known
    // by kDiagIds | the namespace, apart from every document's number.
    static constexpr u64 kDiagIds = 1ull << 62;
    std::map<i64, std::string> diag_sets;
    std::vector<std::string> unload_wanted;
    PluginInfo* plugin(std::string_view name) {
        for (PluginInfo& p : plugins)
            if (p.name == name) return &p;
        return nullptr;
    }
    // The plugin a chunk of Lua is from, by its name ("@plugins/x/...", "@/full/path/..."); "" none.
    std::string owner_of_source(std::string_view src) const {
        if (src.starts_with("@")) src.remove_prefix(1);
        for (const PluginInfo& p : plugins)
            for (const std::string* d : {&p.dir, &p.real, &p.shown})
                if (!d->empty() && src.size() > d->size() && src.starts_with(*d) && src[d->size()] == '/') return p.name;
        return {};
    }

    // The project a chunk of Lua is from, by its name: the folder whose own
    // .blit/init.lua it is, or a file that one loaded (project_files). "" none.
    std::string project_of_source(std::string_view src) const {
        constexpr std::string_view kOwn = "/.blit/init.lua";
        if (!src.starts_with('@')) return {};
        if (src.ends_with(kOwn)) return std::string(src.substr(1, src.size() - 1 - kOwn.size()));
        const auto it = project_files.find(src.substr(1));
        return it == project_files.end() ? std::string() : it->second;
    }
    // The files a project's .blit/init.lua loaded (dofile, loadfile, require),
    // and those loaded in turn: each path as Lua was given it, and the project.
    std::map<std::string, std::string, std::less<>> project_files;

    // ---------------------------------------------------- panels (blit.panel)
    //
    // A plugin's view: a tab of the side panel (left) or a tool window of
    // the right strip (right), with a button on the studio frame's strip.
    // What it shows is rows, given by its render function or set; Enter, a
    // click, a right click and its keys call its functions with the row.
    struct PanelRow {
        std::string text, detail, icon;
        u32 ink = 0, style = 0, detail_ink = kInkMuted, icon_ink = 0;
        u32 indent = 0;
        bool heading = false;  // a heading: not chosen by the arrows
        std::vector<std::pair<std::string, std::pair<u32, u32>>> spans;  // text in pieces, each its ink and style (in place of text)
        std::shared_ptr<const NumPlot> plot;  // a plot under its text (or alone), so many lines of text high
        std::string plot_wrong;               // (why what it gave is no plot)
        u32 plot_lines = 0;
        // The lines it takes: its text's, and its plot's.
        u32 text_lines() const { return plot_lines && text.empty() && icon.empty() && detail.empty() ? 0 : 1; }
        u32 lines() const { return text_lines() + plot_lines; }
    };
    struct Panel {
        std::string id, title, icon, owner;
        std::string subtitle, empty;  // the line over the rows; what shows when there are none
        std::string badge;            // on its button (a count, a word)
        u32 badge_ink = kInkAccent;
        bool right = false;           // a tool window of the right strip, not a tab of the side panel
        int order = 0;
        int render = kNoRef, open = kNoRef, select = kNoRef, menu = kNoRef, on_show = kNoRef, on_hide = kNoRef;
        struct Key {
            std::string keys;  // as written ("d", "<C-r>", "<S-Del>")
            MapKey key;        // a character without Ctrl, Alt or Cmd is matched as typed text, the rest as presses
            int fn = kNoRef;
        };
        std::vector<Key> keys;
        struct Action {
            std::string icon, tip;
            int fn = kNoRef;
        };
        std::vector<Action> actions;  // buttons in its header
        std::vector<std::pair<std::string, std::string>> hints;  // the hint line at its foot (keys, what they do)
        int rows_ref = kNoRef;  // the rows as Lua has them (what the functions are given)
        std::vector<PanelRow> rows;
        u32 sel = 0, top = 0;
        u32 list_y = 1, body = 0;  // (the side panel's: the line the list starts on, how many lines it has)
        // Where its plots are in the side panel's cells, as last drawn.
        struct PlotAt {
            u32 row = 0;  // (of rows)
            u32 line = 0, col = 0, cols = 0, lines = 0;  // its first line and column there, and how many of each
            u32 shown = 0;                               // how many of the lines are in the panel (the last one's may not all be)
        };
        std::vector<PlotAt> plots;
        int scroll = 0;  // (the right strip's, in pixels)
        bool rendered = false;   // render() has been called since it was shown or asked to be
        bool shown = false;      // on show as it was last drawn (PanelShow and PanelHide are told of changes)
        bool same(const Panel& o) const { return id == o.id; }
        template <class F> void refs(F f) {
            for (int* r : {&render, &open, &select, &menu, &on_show, &on_hide, &rows_ref}) f(*r);
            for (Key& k : keys) f(k.fn);
            for (Action& a : actions) f(a.fn);
        }
    };
    Layered<Panel> panels;
    std::string rendering;  // the panel whose render function is running (a refresh from inside it waits for it)
    u64 panels_gen = 1;  // anything of any panel's changed (its cells are drawn again)
    Panel* panel(std::string_view id) {
        for (Panel& p : panels)
            if (p.id == id) return &p;
        return nullptr;
    }

    // Buttons on the studio frame's toolbar (blit.toolbar), items of the
    // status bar (blit.status), and keys of the command menu (blit.menu).
    struct ToolButton {
        std::string id, icon, text, tip, owner;
        u32 ink = 0;
        int fn = kNoRef;
        bool lit = false, enabled = true;
        bool same(const ToolButton& o) const { return id == o.id; }
        template <class F> void refs(F f) { f(fn); }
    };
    Layered<ToolButton> toolbar;
    struct StatusItem {
        std::string id, text, owner, tip;
        u32 ink = 0, style = 0;
        int fn = kNoRef;
        bool left = false;
        int priority = 4;  // (on the right: the lowest goes first when there is not room)
        bool same(const StatusItem& o) const { return id == o.id; }
        template <class F> void refs(F f) { f(fn); }
    };
    Layered<StatusItem> status_items;
    u64 status_gen = 1;
    struct MenuKey {
        std::string keys, label, command, vim, owner, where;  // (where: as a mapping's)
        int fn = kNoRef;
        bool group = false;
        bool same(const MenuKey& o) const { return keys == o.keys; }
        template <class F> void refs(F f) { f(fn); }
    };
    Layered<MenuKey> menu_keys;
    // The commands and chords scripts named (blit.keys, blit.menu, blit.run's
    // that are none), for the conflict report (commandcheck.hpp).
    std::vector<CommandAsk> command_asks;
    void command_asked(CommandAsk a) {
        for (CommandAsk& have : command_asks)
            if (have.how == a.how && have.title == a.title && have.where == a.where) return void(have = std::move(a));
        if (command_asks.size() < 500) command_asks.push_back(std::move(a));
    }
    u64 menu_gen = 1;
    // Items of the right-click menus (blit.menu.context): where ("editor",
    // "tree", "tab"), what it says, what it does, and when it is offered.
    struct ContextItem {
        std::string where, id, label, owner, command, keys;
        int fn = kNoRef, when = kNoRef;
        bool same(const ContextItem& o) const { return where == o.where && id == o.id; }
        template <class F> void refs(F f) { f(fn), f(when); }
    };
    Layered<ContextItem> context_items;
    // Completion and hover sources (blit.complete, blit.hover): for files
    // of these languages (none: all of them).
    struct Source {
        std::string id, owner;
        std::vector<std::string> filetypes;
        int fn = kNoRef;
        bool hover = false;
        u32 fails = 0;
        bool same(const Source& o) const { return hover == o.hover && id == o.id; }
        template <class F> void refs(F f) { f(fn); }
    };
    Layered<Source> sources;
    std::vector<std::pair<u64, std::string>> docs;  // the plugins' documents (blit.doc.new) and whose (they go with it)
    bool doc_is_ours(u64 id) const {
        return std::ranges::any_of(docs, [&](const auto& d) { return d.first == id; });
    }
    std::unordered_map<std::string, ScriptTreeDeco> tree_decos;  // by path (blit.tree.decorate)
    struct DecoUnder {
        std::string path, by;  // (by: the setup whose own is there, or that took it away)
        ScriptTreeDeco deco;
    };
    std::vector<DecoUnder> tree_under;  // those a setup's covers
    u64 tree_gen = 1;

    // ---------------------------------------------------- setups (scriptsetup.hpp)
    //
    // What a file sets up that is in effect for a time: owned as a
    // plugin's is, by the file's name as its chunk is named, and taken out
    // whole (src/app/appsetups.cpp).
    struct Setup {
        enum Kind : u8 { kMachine, kHost, kProject, kPrivate, kSession } kind = kProject;
        std::string name, path;                 // (path: "" for a temporary session)
        std::vector<ConfigSetting> settings;    // what it set of blit.opt: a layer of its own
        std::vector<SettingsProfile> profiles;  // and of blit.profile
        std::vector<int> on_leave;              // blit.setup.on_leave's functions
        int undo = kNoRef;                      // what its file changed of Lua's own tables (blit.setup._before's answer)
        i64 stamp = 0;                          // its file when it was run
        int rank() const { return kind == kMachine ? kRankMachine : kind == kPrivate ? kRankPrivate : kind == kSession ? kRankSession : kRankProject; }
        bool of_folder() const { return kind == kProject || kind == kPrivate; }  // a folder's own, not the user's: not to be trusted with trust
    };
    std::vector<Setup> setups;  // those in effect, the lowest first
    static constexpr const char* kSession = "temporary session";
    Setup* setup(std::string_view name) {
        for (Setup& x : setups)
            if (x.name == name) return &x;
        return nullptr;
    }
    const Setup* setup(std::string_view name) const { return const_cast<ScriptUi*>(this)->setup(name); }
    bool session() const { return !setups.empty() && setups.back().kind == Setup::kSession; }
    std::string setup_now;     // whose function the call into Lua that is running is ("": init.lua's or a plugin's)
    std::string setting_by;    // whose the setting being set is (script_set takes it)
    int setup_fns = kNoRef;    // a weak table: a function a setup gave blit, and the setup's name
    std::set<std::string> strays;        // setups gone whose functions, kept by someone, made something since: to be taken out again
    std::optional<std::string> follow;   // the working folder to follow once no script runs
    std::set<std::string> setups_again;  // setups' files to run again then, by their paths
    bool setups_changed = false;         // settings, profiles or blit.keys of a setup came or went: to be put into effect
    std::string setup_dir;               // the working folder the setups are for
    // The files a setup loaded (dofile, loadfile, require), and the setup.
    std::map<std::string, std::string, std::less<>> setup_files;
    // The text of every file that what was last run whole was made from, by
    // what runs again as one ("": init.lua and the plugins with it, a
    // plugin's name, a setup's): one that fails when it is run again gives
    // way to it. reading: kept as it is read; serving: read from there.
    using Texts = std::map<std::string, std::string>;
    std::map<std::string, Texts> good;
    Texts* reading = nullptr;
    const Texts* serving = nullptr;
    u32 load_fails = 0;  // files that could not be run to their end, so far

    // Where an owner stands (SetupRank): a setup's rank, its plugin's too; a
    // setup that is gone over the user's own, so that nothing of theirs is lost to it.
    int rank(std::string_view owner) const {
        if (owner.empty()) return kRankOwn;
        if (const Setup* x = setup(owner)) return x->rank();
        for (const PluginInfo& p : plugins)
            if (p.name == owner) return p.by.empty() ? kRankOwn : rank(p.by);
        return is_setup(owner) ? kRankMachine : kRankOwn;
    }
    // Whether an owner's name is a setup's, in effect or not (a plugin's has no slash).
    static bool is_setup(std::string_view owner) { return owner == kSession || owner.find('/') != std::string_view::npos; }
    // An owner as it is said to the user: "the plugin x", "~/p/.blit/init.lua", "init.lua".
    static std::string owner_said(const std::string& owner) { return owner.empty() ? "init.lua" : is_setup(owner) ? owner == kSession ? std::string("the temporary session") : owner : "the plugin " + owner; }
    // The setup a chunk of Lua is of, by its name ("" none): a folder's
    // .blit/init.lua or local.lua, machines/NAME.lua, or a file one loaded.
    std::string setup_of_source(std::string_view src) const {
        if (!src.starts_with('@')) return {};
        src.remove_prefix(1);
        if (src.ends_with("/.blit/init.lua") || src.ends_with("/.blit/local.lua") || (src.starts_with("machines/") && src.ends_with(".lua"))) return std::string(src);
        const auto it = setup_files.find(src);
        return it == setup_files.end() ? std::string() : it->second;
    }
    // Who `owner` is, to the lists (scriptsetup.hpp).
    SetupWho who(const std::string& owner, std::string via = {}) {
        // (Typed: on the ":" line, or from it in Lua, not a script's own doing.)
        const bool typed = owner.empty() && (depth == 0 || called == "=(:lua)");
        return {owner, rank(owner), typed, std::move(via), [this](std::string_view o) { return rank(o); }, [this](int& r) { unref(r); }, [this](int& r) { r = again(r); }};
    }
    Keymaps::Who map_who(const std::string& owner, std::string via = {}) {
        SetupWho w = who(owner, std::move(via));
        return {std::move(w.owner), w.rank, w.typed, std::move(w.via), std::move(w.rank_of)};
    }

    // (src/app/applua.cpp: they need Lua.)
    void unref(int& r);
    int again(int r);  // another reference to the same
    std::string chunk_name(const std::string& path) const;   // as errors and owners name a file: "init.lua", "plugins/x/plugin/y.lua", "~/p/.blit/init.lua"
    std::string parse_wrong(const std::string& path) const;  // why a file of Lua would not load ("": it would)
    ~ScriptUi();
};

}  // namespace blit
