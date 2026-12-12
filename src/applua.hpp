#pragma once
// What the two halves of the scripting share (src/applua.cpp runs the
// scripts, src/luaapi.cpp is what they can call): small helpers, the
// events, and the state kept for the scripts. Only those two include it.
#include <dirent.h>
#include <sys/stat.h>

#include <lua.hpp>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <unordered_map>
#include <unordered_set>

#include "remote.hpp"
#include "app.hpp"
#include "build.hpp"
#include "engine.hpp"
#include "buildmatch.hpp"
#include "finder.hpp"
#include "job.hpp"
#include "keymap.hpp"
#include "project.hpp"
#include "tests.hpp"
#include "textbox.hpp"
#include "utf8.hpp"

namespace blit {

// Where plugins are: plugins/ in blit's data folder, or BLIT_PLUGIN_DIR.
std::string plugins_dir(const std::string& data_dir);

// (Helpers of these two files alone: in a namespace of their own, so that
// each file may use some of them and not others.)
namespace script {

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

inline i64 stamp_of(const std::string& path) {
    struct stat st;
    if (::stat(path.c_str(), &st) != 0) return 0;
#if defined(__APPLE__)
    return static_cast<i64>(st.st_mtimespec.tv_sec) * 1'000'000'000 + st.st_mtimespec.tv_nsec;
#else
    return static_cast<i64>(st.st_mtim.tv_sec) * 1'000'000'000 + st.st_mtim.tv_nsec;
#endif
}

// "file", "dir", or nothing.
// (A path on another machine is asked of it, when it is connected; scripts run on the main thread, which does not wait for that.)
inline const char* kind_of(const std::string& path) {
    if (is_remote(path)) {
        std::string there;
        RemoteStat rs;
        const std::shared_ptr<Remote> r = remote_for(path, &there);
        if (!r || !r->stat(there, &rs) || rs.kind == 0) return nullptr;
        return rs.kind == 2 ? "dir" : "file";
    }
    struct stat st;
    if (::stat(path.c_str(), &st) != 0) return nullptr;
    return S_ISDIR(st.st_mode) ? "dir" : "file";
}

struct DirEntry {
    std::string name;
    bool dir = false;
};
inline std::vector<DirEntry> list_dir(const std::string& path) {
    std::vector<DirEntry> out;
    if (is_remote(path)) {
        std::string there;
        std::vector<RemoteEntry> list;
        if (const std::shared_ptr<Remote> r = remote_for(path, &there); r && r->list(there, &list))
            for (RemoteEntry& e : list) out.push_back({std::move(e.name), e.dir});
        return out;
    }
    if (DIR* d = ::opendir(path.c_str())) {
        while (const dirent* e = ::readdir(d)) {
            const char* name = e->d_name;
            if (name[0] == '.' && (name[1] == 0 || (name[1] == '.' && name[2] == 0))) continue;
            bool dir = e->d_type == DT_DIR;
            if (e->d_type == DT_UNKNOWN || e->d_type == DT_LNK) dir = kind_of(path + "/" + name) == std::string_view("dir");
            out.push_back({name, dir});
        }
        ::closedir(d);
    }
    std::sort(out.begin(), out.end(), [](const DirEntry& a, const DirEntry& b) { return a.name < b.name; });
    return out;
}

inline std::string base_name(std::string_view path) {
    const size_t slash = path.rfind('/');
    return std::string(slash == std::string_view::npos ? path : path.substr(slash + 1));
}

// A pattern of an event's: globs, separated by commas; one without a slash
// is matched against the file's name, one with a slash against its path.
inline bool pattern_matches(std::string_view pattern, std::string_view text) {
    if (pattern.empty() || pattern == "*") return true;
    for (size_t at = 0; at <= pattern.size();) {
        const size_t comma = std::min(pattern.find(',', at), pattern.size());
        const std::string_view one = pattern.substr(at, comma - at);
        if (!one.empty()) {
            const bool whole = one.find('/') != std::string_view::npos;
            const std::string name = whole ? std::string(text) : base_name(text);
            if (Finder::glob(one.starts_with("**/") || !whole || one.starts_with("/") ? one : std::string_view(), name) ||
                (whole && Finder::glob(one, text)) || Finder::glob(std::string("**/") + std::string(one), text))
                return true;
        }
        at = comma + 1;
    }
    return false;
}

// What went wrong in the function Lua called, for api<>() to raise once
// that function has returned.
inline char g_err[1024];
[[gnu::format(printf, 1, 2)]] inline int fail(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(g_err, sizeof g_err, fmt, ap);
    va_end(ap);
    return -1;
}

inline bool is_str(lua_State* L, int i) { return lua_type(L, i) == LUA_TSTRING; }
inline std::string_view str_at(lua_State* L, int i) {
    size_t n = 0;
    const char* s = lua_tolstring(L, i, &n);
    return s ? std::string_view(s, n) : std::string_view();
}
inline bool int_at(lua_State* L, int i, i64* out) {
    int ok = 0;
    const lua_Integer v = lua_tointegerx(L, i, &ok);
    if (ok) *out = static_cast<i64>(v);
    return ok;
}
inline bool opt_int(lua_State* L, int i, i64 def, i64* out) {
    if (lua_isnoneornil(L, i)) {
        *out = def;
        return true;
    }
    return int_at(L, i, out);
}
// A field of a table, without its metamethods (which could raise errors):
// pushes it and returns its type.
inline int field(lua_State* L, int t, const char* name) {
    t = lua_absindex(L, t);
    if (!lua_istable(L, t)) {
        lua_pushnil(L);
        return LUA_TNIL;
    }
    lua_pushstring(L, name);
    return lua_rawget(L, t);
}
inline std::string field_str(lua_State* L, int t, const char* name, std::string def = {}) {
    if (field(L, t, name) == LUA_TSTRING) def = std::string(str_at(L, -1));
    lua_pop(L, 1);
    return def;
}
inline i64 field_int(lua_State* L, int t, const char* name, i64 def) {
    if (field(L, t, name) == LUA_TNUMBER) int_at(L, -1, &def);
    lua_pop(L, 1);
    return def;
}
inline bool field_bool(lua_State* L, int t, const char* name, bool def) {
    if (field(L, t, name) == LUA_TBOOLEAN) def = lua_toboolean(L, -1);
    lua_pop(L, 1);
    return def;
}
// The strings of an array (other values are turned into strings as tostring would not: they are left out).
inline std::vector<std::string> strings_at(lua_State* L, int t) {
    std::vector<std::string> out;
    if (!lua_istable(L, t)) return out;
    t = lua_absindex(L, t);
    const lua_Unsigned n = lua_rawlen(L, t);
    for (lua_Unsigned i = 1; i <= n; ++i) {
        const int type = lua_rawgeti(L, t, static_cast<lua_Integer>(i));
        if (type == LUA_TSTRING || type == LUA_TNUMBER) out.emplace_back(str_at(L, -1));
        lua_pop(L, 1);
    }
    return out;
}
// Tasks from a list: {name =, cmd =, cwd =, default =, problems =} each, or a command alone.
inline std::vector<BuildTask> tasks_at(lua_State* L, int t, const std::string& system) {
    std::vector<BuildTask> out;
    if (!lua_istable(L, t)) return out;
    t = lua_absindex(L, t);
    const lua_Unsigned n = lua_rawlen(L, t);
    for (lua_Unsigned i = 1; i <= n; ++i) {
        const int type = lua_rawgeti(L, t, static_cast<lua_Integer>(i));
        BuildTask task;
        task.system = system;
        if (type == LUA_TSTRING) {
            task.name = task.cmd = std::string(str_at(L, -1));
        } else if (type == LUA_TTABLE) {
            task.cmd = field_str(L, -1, "cmd");
            task.name = field_str(L, -1, "name", task.cmd);
            task.cwd = field_str(L, -1, "cwd");
            task.def = field_bool(L, -1, "default", false);
            if (field(L, -1, "problems") == LUA_TSTRING) task.problems.emplace_back(str_at(L, -1));  // ("none")
            else task.problems = strings_at(L, -1);
            lua_pop(L, 1);
        }
        lua_pop(L, 1);
        if (!task.cmd.empty()) out.push_back(std::move(task));
    }
    return out;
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

// A Lua value as TOML writes it, for a setting: true, 14, "text", ["a", "b"].
inline bool toml_of(lua_State* L, int i, std::string* out) {
    switch (lua_type(L, i)) {
        case LUA_TBOOLEAN: *out = lua_toboolean(L, i) ? "true" : "false"; return true;
        case LUA_TNUMBER: {
            char buf[64];
            if (lua_isinteger(L, i)) std::snprintf(buf, sizeof buf, "%lld", static_cast<long long>(lua_tointeger(L, i)));
            else std::snprintf(buf, sizeof buf, "%.17g", lua_tonumber(L, i));
            *out = buf;
            return true;
        }
        case LUA_TSTRING: *out = toml_quote(str_at(L, i)); return true;
        case LUA_TTABLE: {
            *out = "[";
            const lua_Unsigned n = lua_rawlen(L, i);
            for (lua_Unsigned k = 1; k <= n; ++k) {
                const int t = lua_rawgeti(L, i, static_cast<lua_Integer>(k));
                const bool ok = t == LUA_TSTRING;
                if (ok) *out += (k > 1 ? ", " : "") + toml_quote(str_at(L, -1));
                lua_pop(L, 1);
                if (!ok) return false;
            }
            *out += "]";
            return true;
        }
        default: return false;
    }
}

inline void push_value(lua_State* L, const ConfigValue& v) {
    switch (v.kind) {
        case ConfigValue::kBool: lua_pushboolean(L, v.flag); break;
        case ConfigValue::kNumber:
            if (v.number == std::floor(v.number) && std::fabs(v.number) < 9e15) lua_pushinteger(L, static_cast<lua_Integer>(v.number));
            else lua_pushnumber(L, v.number);
            break;
        case ConfigValue::kText: lua_pushlstring(L, v.text.data(), v.text.size()); break;
        case ConfigValue::kList:
            lua_createtable(L, static_cast<int>(v.list.size()), 0);
            for (size_t k = 0; k < v.list.size(); ++k) {
                lua_pushlstring(L, v.list[k].data(), v.list[k].size());
                lua_rawseti(L, -2, static_cast<lua_Integer>(k + 1));
            }
            break;
        default: lua_pushnil(L); break;
    }
}

// Vim's short names for a few settings, for :set.
const struct {
    const char* vim;
    const char* key;
} kVimNames[] = {{"ts", "editor.tab_width"},      {"tabstop", "editor.tab_width"},     {"sw", "editor.indent_width"},
                 {"shiftwidth", "editor.indent_width"}, {"so", "editor.scrolloff"}, {"scrolloff", "editor.scrolloff"}, {"nu", "editor.line_numbers"}, {"number", "editor.line_numbers"},
                 {"rnu", "editor.relative_numbers"}, {"relativenumber", "editor.relative_numbers"},
                 {"tm", "keys.timeout_ms"},       {"timeoutlen", "keys.timeout_ms"},   {"guifont", "font.family"},
                 {"mapleader", "keys.leader"},    {"modal", "editor.modal"},
                 {"ic", "editor.ignore_case"}, {"ignorecase", "editor.ignore_case"}, {"scs", "editor.smart_case"}, {"smartcase", "editor.smart_case"},
                 {"list", "editor.whitespace"}, {"cc", "editor.ruler"}, {"colorcolumn", "editor.ruler"},
                 {"wrap", "editor.soft_wrap"}, {"spell", "editor.spell_check"},
                 {"cb", "editor.clipboard"}, {"clipboard", "editor.clipboard"}, {"ul", "editor.undo_levels"}, {"undolevels", "editor.undo_levels"}};


}  // namespace script
using namespace script;

// ---------------------------------------------------------------- state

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

struct App::ScriptUi {
    lua_State* L = nullptr;
    int api = LUA_NOREF;   // the table `blit`, in the registry
    int depth = 0;         // calls into Lua under way, one inside another
    u64 deadline = 0;      // when the outermost of them is stopped (0: none is running)
    const char* limit = "script.timeout_ms";  // the setting that deadline comes from (script.input_timeout_ms for a call on the way of typing)
    bool starting = false; // init.lua is running before the window is there: settings go straight in
    bool reload = false;   // a fresh start is wanted, once nothing is running
    bool announce = false; // and it is for init.lua saved: the bottom line says how it went
    u32 errors = 0;        // errors shown so far (one while init.lua ran again: it said which line)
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
        int fn = LUA_NOREF;
        bool bang = false, range = false;
        std::function<void(const std::string& args)> native;  // blit's own (:PlugInstall ...)
        std::string title{};  // its name in the command search (none: ":Name  desc")
        std::string owner{};  // the plugin that made it ("": init.lua, the user's own files)
    };
    std::vector<Command> commands;
    // Snippets of one's own (blit.snippet): the word that puts one in with
    // Tab, its body, what it is, and the languages it is for (none: all).
    struct OwnSnippet {
        std::string trigger, body, desc;
        std::vector<std::string> langs;
        std::string owner;
    };
    std::vector<OwnSnippet> snippets;
    struct Handler {
        u64 id = 0;
        u32 events = 0;
        std::string pattern, group;
        int fn = LUA_NOREF;
        bool once = false;
        std::string owner;
        u32 fails = 0;  // failures in a row (script_strike: three, and it is turned off)
    };
    std::vector<Handler> handlers;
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
        int fn = LUA_NOREF;
        std::string owner;
        u32 fails = 0;  // (a repeating one that keeps failing is stopped)
    };
    std::vector<Timer> timers;
    u64 next_timer = 1;
    std::unique_ptr<Jobs> jobs;
    struct JobCalls {
        int out = LUA_NOREF, err = LUA_NOREF, exit = LUA_NOREF;
        std::string owner;
        std::string program;  // (its argv[0], and show: its output kept for :messages, a failure a toast)
        bool show = false;
    };
    std::unordered_map<u64, JobCalls> job_calls;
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
    std::unordered_map<u64, std::function<void(int code, const std::string& out, const std::string& err)>> native_jobs;
    // blit.opt's tables, one for each section, by its name ("" for blit.opt itself).
    int opt_sections = LUA_NOREF;
    // Plugins: those blit.plug() names, and those loaded.
    struct Plugin {
        std::string name, url, rev;
    };
    std::vector<Plugin> declared;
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
        bool held = false;      // the pointer is over the messages: its time stands still
        u64 left = 0;           // (held: the time it had left, ns)
        std::vector<std::string> ui_lines;  // (the studio frame's: its words wrapped in the UI typeface)
        int ui_scale = 0;
    };
    std::vector<Toast> toasts;
    std::vector<std::string> messages;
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
    };
    std::unordered_map<u64, std::vector<Mark>> marks;  // by line, once drawn (see marks_unsorted)
    u64 marks_gen = 0;                                  // counts up whenever a sign may have come or gone
    u64 signs_doc = 0, signs_gen = ~0ull;               // (what signs was made from)
    std::vector<std::pair<u64, u32>> signs;             // the signs of that document: line, gutter cell, by line
    std::unordered_set<u64> marks_unsorted;             // documents whose marks were added out of order since
    std::vector<std::string> namespaces;
    std::vector<std::string> ns_owners;  // (each namespace's maker: its marks go with it)
    std::vector<GridDeco> view_decos[kMaxViews];
    std::vector<GridNote> view_notes[kMaxViews];

    // Tab on a ":set" line (set_complete): the line it made, what it chose
    // among, which of them, and what came before the word completed.
    std::string set_made, set_head;
    std::vector<std::string> set_options;
    size_t set_at = 0;

    // The finder box, asked for by blit.ui.select or blit.ui.input.
    int pick_fn = LUA_NOREF, pick_items = LUA_NOREF;
    std::string pick_owner;  // (the plugin that opened it: it shuts with that plugin)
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
        int detect = LUA_NOREF;          // or when detect(root, files) says so
        std::vector<BuildTask> tasks;    // these, or what tasks(root, files) gives
        int tasks_fn = LUA_NOREF;
        bool first = false;              // before the built-in systems
        std::string owner;
    };
    std::vector<BuildHook> build_hooks;
    std::vector<std::string> build_hidden;
    // The Tests tab's runners it adds (blit.tests.add) and the built-in ones it took away.
    std::vector<TestRunner> test_runners;
    std::vector<std::string> test_hidden;
    std::vector<BuildMatcher> build_matchers;  // its patterns for a build's output (blit.build.matcher), in the order given
    // Its decoders of a serial port's bytes (blit.serial.decoder): fn(bytes) -> rows, used.
    struct SerialDecoder {
        std::string name;
        int fn = LUA_NOREF;
        std::string owner;
    };
    std::vector<SerialDecoder> serial_decoders;
    // Its views of a debugged program's values of a type (blit.debug.view): fn(value) -> a view.
    struct DebugView {
        std::string type;
        int fn = LUA_NOREF;
        std::string owner;
    };
    std::vector<DebugView> debug_views;
    struct ProjectHook {
        std::string name, description;
        std::vector<ProjectField> fields;
        int create = LUA_NOREF;  // create(dir, values) -> the file to open, a command to run there
        std::string build, test;  // the commands the project builds and tests with, its .blit/tasks.json's "Build" and "Test"
        std::string owner;
    };
    std::vector<ProjectHook> project_hooks;
    std::vector<std::string> project_hidden;

    // Who made the test runners and output patterns, by their names (the structs are the build's).
    std::unordered_map<std::string, std::string> runner_owners, matcher_owners;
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
        int state = LUA_NOREF;          // blit.plugin.state(): kept across its reloads
        std::vector<int> on_unload;     // blit.plugin.on_unload's functions
        i64 stamp = 0;                  // its newest .lua file when it was run (a change on disk: run again)
    };
    std::vector<PluginInfo> plugins;
    std::vector<std::string> reload_wanted;  // plugins to run again once no script is running ("" none)
    std::map<std::string, u32> plugin_fails;  // each plugin's functions' failures so far (script_strike)
    // blit.lsp.request's asked and not answered: the function each answer
    // goes to, and whose, by the tag it was asked with.
    struct LspAsk {
        int fn = LUA_NOREF;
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
    };
    struct Panel {
        std::string id, title, icon, owner;
        std::string subtitle, empty;  // the line over the rows; what shows when there are none
        std::string badge;            // on its button (a count, a word)
        u32 badge_ink = kInkAccent;
        bool right = false;           // a tool window of the right strip, not a tab of the side panel
        int order = 0;
        int render = LUA_NOREF, open = LUA_NOREF, select = LUA_NOREF, menu = LUA_NOREF, on_show = LUA_NOREF, on_hide = LUA_NOREF;
        struct Key {
            std::string keys;  // as written ("d", "<C-r>", "<S-Del>")
            MapKey key;        // a character without Ctrl, Alt or Cmd is matched as typed text, the rest as presses
            int fn = LUA_NOREF;
        };
        std::vector<Key> keys;
        struct Action {
            std::string icon, tip;
            int fn = LUA_NOREF;
        };
        std::vector<Action> actions;  // buttons in its header
        std::vector<std::pair<std::string, std::string>> hints;  // the hint line at its foot (keys, what they do)
        int rows_ref = LUA_NOREF;  // the rows as Lua has them (what the functions are given)
        std::vector<PanelRow> rows;
        u32 sel = 0, top = 0;
        u32 list_y = 1, body = 0;  // (the side panel's: the row the list starts on, how many it shows)
        int scroll = 0;  // (the right strip's, in pixels)
        bool rendered = false;   // render() has been called since it was shown or asked to be
        bool shown = false;      // on show as it was last drawn (PanelShow and PanelHide are told of changes)
    };
    std::vector<Panel> panels;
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
        int fn = LUA_NOREF;
        bool lit = false, enabled = true;
    };
    std::vector<ToolButton> toolbar;
    struct StatusItem {
        std::string id, text, owner, tip;
        u32 ink = 0, style = 0;
        int fn = LUA_NOREF;
        bool left = false;
        int priority = 4;  // (on the right: the lowest goes first when there is not room)
    };
    std::vector<StatusItem> status_items;
    u64 status_gen = 1;
    struct MenuKey {
        std::string keys, label, command, vim, owner;
        int fn = LUA_NOREF;
        bool group = false;
    };
    std::vector<MenuKey> menu_keys;
    u64 menu_gen = 1;
    // Items of the right-click menus (blit.menu.context): where ("editor",
    // "tree", "tab"), what it says, what it does, and when it is offered.
    struct ContextItem {
        std::string where, id, label, owner, command, keys;
        int fn = LUA_NOREF, when = LUA_NOREF;
    };
    std::vector<ContextItem> context_items;
    // Completion and hover sources (blit.complete, blit.hover): for files
    // of these languages (none: all of them).
    struct Source {
        std::string id, owner;
        std::vector<std::string> filetypes;
        int fn = LUA_NOREF;
        bool hover = false;
        u32 fails = 0;
    };
    std::vector<Source> sources;
    std::vector<std::pair<u64, std::string>> docs;  // the plugins' documents (blit.doc.new) and whose (they go with it)
    bool doc_is_ours(u64 id) const {
        return std::ranges::any_of(docs, [&](const auto& d) { return d.first == id; });
    }
    std::unordered_map<std::string, ScriptTreeDeco> tree_decos;  // by path (blit.tree.decorate)
    u64 tree_gen = 1;

    void unref(int& r) {
        if (L && r != LUA_NOREF && r != LUA_REFNIL) luaL_unref(L, LUA_REGISTRYINDEX, r);
        r = LUA_NOREF;
    }
    ~ScriptUi() {
        jobs.reset();
        if (L) {
            lua_sethook(L, nullptr, 0, 0);
            lua_close(L);
        }
    }
};

// The functions Lua calls (a friend of App's; src/luaapi.cpp).
struct ScriptApi;

// A list of rows (strings, or tables of a row's fields) as a panel's (appplugin.cpp).
void script_panel_rows(lua_State* L, int t, App::ScriptUi::Panel& p);

namespace script {


inline App* app_of(lua_State* L) { return *static_cast<App**>(lua_getextraspace(L)); }

inline int traceback(lua_State* L) {
    const char* msg = lua_tostring(L, 1);
    if (!msg) msg = lua_type(L, 1) == LUA_TNIL ? "error (nil)" : "error (not a string)";
    luaL_traceback(L, L, msg, 1);
    return 1;
}


// The API, put into a Lua state: the table `blit` (and blit.opt, blit.ui,
// blit.fs, blit.build, blit.project in it) left on the stack, print and
// os.exit made blit's; and the hook that stops a script that runs too long
// (src/luaapi.cpp).
// What a completion or hover source's `done` is (its upvalues: the buffer,
// where, the source's id).
int complete_done(lua_State* L);
int hover_done(lua_State* L);
extern const luaL_Reg kTop[], kUi[], kFs[], kBuild[], kProject[], kTests[], kPanel[], kToolbar[], kStatus[], kMenu[], kTheme[], kPlugin[], kTree[], kDoc[], kComplete[], kHover[], kLayout[], kQuickfix[], kSecret[], kSerial[], kDebug[], kVivado[], kPane[], kShare[], kGit[], kLsp[], kDiagnostics[];
extern const char* const kPrelude;
void open_api(lua_State* L);
void count_hook(lua_State* L, lua_Debug* ar);
// JSON text as a Lua value, on the stack (nil: null, or not JSON). (luaapi.cpp)
void push_json_text(lua_State* L, std::string text);

}  // namespace script

}  // namespace blit
