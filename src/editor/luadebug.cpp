#include "luadebug.hpp"

#include <lua.hpp>

#include "strutil.hpp"
extern "C" {
#include <ldebug.h>
#include <lobject.h>
}

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>

#include "logpoints.hpp"

namespace blit {

namespace {

constexpr size_t kMostText = 400;       // of a string's value
constexpr size_t kMostFrames = 1000;    // of a stack (one that never ended)
constexpr size_t kMostTasks = 300;
constexpr i64 kMostRows = 2000;         // of a table at once
constexpr int kMainThread = 1;
constexpr const char* kErrorFilter = "error";

std::string num(i64 n) { return std::to_string(n); }

std::string leaf(std::string_view path) { return std::string(path_base(path)); }

// The part of blit's API that is Lua (stripped of its lines: "=?").
bool is_blits(std::string_view source) { return source == "=blit" || source == "=?"; }

std::string canonical(const std::string& path) {
    char* const real = ::realpath(path.c_str(), nullptr);
    std::string out = real ? real : path;
    std::free(real);
    return out;
}

bool word(std::string_view s) {
    if (s.empty() || (s[0] >= '0' && s[0] <= '9')) return false;
    if (!std::ranges::all_of(s, [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; })) return false;
    for (const char* k : {"and", "break", "do", "else", "elseif", "end", "false", "for", "function", "global", "goto", "if", "in", "local", "nil", "not", "or", "repeat", "return", "then", "true", "until", "while"})
        if (s == k) return false;
    return true;
}

// The bytes of a UTF-8 character at s[i] (0: none is there).
size_t character(std::string_view s, size_t i) {
    const auto c = static_cast<unsigned char>(s[i]);
    const size_t n = c < 0x80 ? 1 : c >= 0xC2 && c < 0xE0 ? 2 : c >= 0xE0 && c < 0xF0 ? 3 : c >= 0xF0 && c < 0xF5 ? 4 : 0;
    if (!n || i + n > s.size()) return 0;
    for (size_t k = 1; k < n; ++k)
        if ((static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80) return 0;
    return n;
}

// A string as Lua would write it, cut short at `most` bytes of it.
std::string lua_quoted(std::string_view s, size_t most) {
    std::string out = "\"";
    size_t i = 0;
    while (i < s.size() && i < most) {
        const char c = s[i];
        const size_t n = character(s, i);
        if (c == '"' || c == '\\') out += '\\', out += c, ++i;
        else if (c == '\n') out += "\\n", ++i;
        else if (c == '\t') out += "\\t", ++i;
        else if (c == '\r') out += "\\r", ++i;
        else if (!n || static_cast<unsigned char>(c) < 0x20 || c == 0x7F) {
            char b[8];
            std::snprintf(b, sizeof b, "\\x%02X", static_cast<unsigned>(static_cast<unsigned char>(c)));
            out += b, ++i;
        } else {
            out += s.substr(i, n), i += n;
        }
    }
    out += '"';
    if (i < s.size()) out += "\xE2\x80\xA6 (" + num(static_cast<i64>(s.size())) + " bytes)";
    return out;
}

// What a value is on one line: a table's first fields too, where `inside`.
std::string shown(lua_State* L, int i, bool inside = true) {
    i = lua_absindex(L, i);
    switch (lua_type(L, i)) {
        case LUA_TNIL: return "nil";
        case LUA_TBOOLEAN: return lua_toboolean(L, i) ? "true" : "false";
        case LUA_TNUMBER: {
            lua_pushvalue(L, i);  // (a copy: lua_tolstring makes the value itself a string)
            std::string out = lua_tostring(L, -1);
            lua_pop(L, 1);
            return out;
        }
        case LUA_TSTRING: {
            size_t n = 0;
            const char* s = lua_tolstring(L, i, &n);
            return lua_quoted({s, n}, inside ? kMostText : 24);
        }
        case LUA_TFUNCTION: {
            lua_Debug ar;
            lua_pushvalue(L, i);
            lua_getinfo(L, ">S", &ar);
            if (ar.what[0] == 'C' || ar.source[0] != '@') return ar.what[0] == 'C' ? "function (built in)" : "function";
            return "function (" + leaf(ar.short_src) + ":" + num(ar.linedefined) + ")";
        }
        case LUA_TTHREAD: {
            lua_State* const t = lua_tothread(L, i);
            lua_Debug ar;
            const int st = lua_status(t);
            return st == LUA_YIELD ? "coroutine (suspended)" : st != LUA_OK || (!lua_getstack(t, 0, &ar) && !lua_gettop(t)) ? "coroutine (dead)" : "coroutine";
        }
        case LUA_TUSERDATA:
        case LUA_TLIGHTUSERDATA: {
            std::string name = "userdata";
            if (lua_type(L, i) == LUA_TUSERDATA && lua_getmetatable(L, i)) {
                lua_pushliteral(L, "__name");
                if (lua_rawget(L, -2) == LUA_TSTRING) name = lua_tostring(L, -1);
                lua_pop(L, 2);
            }
            return name;
        }
        case LUA_TTABLE: break;
        default: return luaL_typename(L, i);
    }
    if (!inside) return "{\xE2\x80\xA6}";
    std::string out = "{";
    const auto n = static_cast<lua_Integer>(lua_rawlen(L, i));
    size_t some = 0;
    bool more = false;
    auto add = [&](const std::string& part) {
        if (out.size() + part.size() > 80 && some) return more = true, false;
        out += (some++ ? ", " : "") + part;
        return true;
    };
    for (lua_Integer k = 1; k <= n && !more; ++k) {
        lua_rawgeti(L, i, k);
        add(shown(L, -1, false));
        lua_pop(L, 1);
    }
    // (The fields by name, in order: lua_next has none. No more than some of a big table's.)
    std::map<std::string, std::string> named;
    size_t looked = 0;
    const int top = lua_gettop(L);
    for (lua_pushnil(L); !more && lua_next(L, i); lua_pop(L, 1)) {
        if (++looked > 200) {
            more = true;
            break;
        }
        if (lua_isinteger(L, -2) && lua_tointeger(L, -2) >= 1 && lua_tointeger(L, -2) <= n) continue;
        const std::string key = lua_type(L, -2) == LUA_TSTRING ? std::string(lua_tostring(L, -2)) : std::string();
        named["" + (word(key) ? key : "[" + shown(L, -2, false) + "]")] = shown(L, -1, false);
    }
    lua_settop(L, top);  // (left early, the loop leaves its key)
    const bool cut = more;
    more = false;
    for (const auto& [key, value] : named)
        if (!add(key + " = " + value)) break;
    if (more || cut) out += some ? ", \xE2\x80\xA6" : "\xE2\x80\xA6";
    return out + "}";
}

void lines_of(const Proto* p, std::set<int>* out) {
    // (A function with a "..." begins with an instruction of no line of its code: lua_getinfo's "L" leaves it out too.)
    for (int pc = isvararg(p) ? 1 : 0; pc < p->sizecode; ++pc)
        if (const int line = p->lineinfo ? luaG_getfuncline(p, pc) : 0; line > 0) out->insert(line);
    for (int i = 0; i < p->sizep; ++i) lines_of(p->p[i], out);
}

// "init.lua:3: '=' expected near 'x'" without the place.
std::string without_place(const std::string& said) {
    const size_t a = said.find(':');
    const size_t b = a == std::string::npos ? a : said.find(": ", a + 1);
    if (b == std::string::npos || !std::ranges::all_of(said.substr(a + 1, b - a - 1), [](char c) { return c >= '0' && c <= '9'; })) return said;
    return "line " + said.substr(a + 1);
}

struct Break {
    i64 id = 0;
    int line = 0;  // the one it is on (0: none)
    std::string condition, log, why;
    i64 hits = 0, count = 0;  // stops from that hit on
};

struct File {
    std::string path;  // as the Debug tab has it
    std::vector<Break> breaks;
};

struct Frame {
    lua_State* L = nullptr;
    lua_Debug ar;
};

struct Ref {
    enum class Kind { kLocals, kUpvalues, kGlobals, kValue } kind = Kind::kLocals;
    size_t frame = 0;      // (what is set is worked out there)
    int value = LUA_NOREF; // kValue: a table or a function, in the registry
    std::string name;      // kValue: the expression it is
};

// A row of the variables': its value on the scratch state's stack.
struct Row {
    std::string name, eval;
    int at = 0;  // a local's or an upvalue's number
};

enum class Step { kNone, kIn, kOver, kOut };

}  // namespace

bool script_lines(const std::string& text, const std::string& name, std::vector<int>* lines, std::string* err) {
    lua_State* const L = luaL_newstate();
    if (!L) return *err = "no memory", false;
    std::string code = text;
    if (code.starts_with('#')) code.insert(0, "--");  // (its first line for a shell)
    const bool ok = luaL_loadbufferx(L, code.data(), code.size(), ("@" + name).c_str(), "t") == LUA_OK;
    if (!ok) {
        const char* said = lua_tostring(L, -1);
        *err = said ? said : "it does not compile";
    } else {
        std::set<int> all;
        lines_of(static_cast<const LClosure*>(lua_topointer(L, -1))->p, &all);
        lines->assign(all.begin(), all.end());
    }
    lua_close(L);
    return ok;
}

struct LuaDebugger::State {
    LuaDebugHost& host;
    lua_State* main = nullptr;
    bool on = false, begun = false;   // a session; its breakpoints are all given
    bool errors = false;              // stop at an error nothing catches
    bool held = false, ending = false;
    int busy = 0;                     // blit's own Lua is running (a condition, an expression)
    i64 seq = 1, next_break = 1;
    std::map<std::string, File> files;  // by the file's own path (canonical)
    std::unordered_set<int> lines;      // any breakpoint's, whatever its file: most lines are passed over by this alone
    std::unordered_map<std::string, std::string> chunks;  // a chunk's name: its file's own path ("": none)
    Step step = Step::kNone;
    bool pausing = false;
    lua_State* step_in = nullptr;  // the coroutine the step began in, and how deep
    int step_depth = 0;
    // Who resumed each coroutine, and in which of blit's calls.
    struct Resumed {
        lua_State* by = nullptr;
        u64 call = 0;
    };
    std::unordered_map<lua_State*, Resumed> resumed;
    u64 calls = 1;
    lua_CFunction resume_fn = nullptr, wrap_fn = nullptr;
    // While one is held:
    std::string at, reason, raised;
    std::vector<lua_State*> chain;  // the script that stopped, what resumed it, and so on
    std::vector<Frame> frames;
    std::vector<Ref> refs;
    std::vector<lua_State*> threads;  // by their id, from kMainThread + 1
    std::set<std::string> run_through;  // places passed where no script can wait, said once each

    explicit State(LuaDebugHost& h) : host(h) {}

    // ---- messages
    void event(std::string_view name, const std::string& body = "{}") {
        host.tell("{\"seq\":" + num(seq++) + ",\"type\":\"event\",\"event\":\"" + std::string(name) + "\",\"body\":" + body + "}");
    }
    void respond(const json::Value& req, bool ok, const std::string& body = "{}", const std::string& why = {}) {
        host.tell("{\"seq\":" + num(seq++) + ",\"type\":\"response\",\"request_seq\":" + num(req["seq"].integer()) + ",\"success\":" + (ok ? "true" : "false") + ",\"command\":" +
                  json::quoted(req["command"].str()) + (why.empty() ? std::string() : ",\"message\":" + json::quoted(why)) + ",\"body\":" + (body.empty() ? "{}" : body) + "}");
    }
    void output(const std::string& text, const char* category = "console") {
        event("output", "{\"category\":\"" + std::string(category) + "\",\"output\":" + json::quoted(text) + "}");
    }

    // ---- files and breakpoints
    const std::string& file(const char* source) {
        static const std::string none;
        if (!source || source[0] != '@') return none;
        const auto [it, fresh] = chunks.try_emplace(source);
        if (fresh)
            if (const std::string path = host.file_of(source); !path.empty()) it->second = canonical(path);
        return it->second;
    }
    std::string shown_path(const std::string& path) const {
        const auto f = files.find(path);
        return f == files.end() || f->second.path.empty() ? path : f->second.path;
    }
    void set_breaks(const json::Value& req) {
        const json::Value args = req["arguments"];
        const std::string path(args["source"]["path"].str());
        const std::string key = canonical(path);
        const std::vector<Break> had = files.contains(key) ? files[key].breaks : std::vector<Break>();
        File f{path, {}};
        std::string text, why;
        std::vector<int> code;
        if (!path.ends_with(".lua")) why = "not a Lua script";
        else if (!host.read(path, &text)) why = "the file cannot be read";
        else if (std::string err; !script_lines(text, leaf(path), &code, &err)) why = "it does not compile: " + without_place(err);
        std::string body;
        for (const json::Value a : args["breakpoints"]) {
            Break b;
            b.id = next_break++;
            const int asked = static_cast<int>(a["line"].integer());
            b.condition = a["condition"].str(), b.log = a["logMessage"].str(), b.why = why;
            const auto next = std::ranges::lower_bound(code, asked);
            if (b.why.empty() && next == code.end()) b.why = "no code from here to the end of the file";
            const std::string hits(a["hitCondition"].str());
            if (!hits.empty() && (hits.size() > 9 || !std::ranges::all_of(hits, [](char c) { return c >= '0' && c <= '9'; }))) {
                if (b.why.empty()) b.why = "a hit count is a number: it stops from that hit on";
            } else if (!hits.empty()) {
                b.hits = std::atoll(hits.c_str());
            }
            if (b.why.empty()) b.line = *next;
            for (const Break& h : had)  // (its hits so far)
                if (h.line == b.line && h.hits == b.hits && h.condition == b.condition) b.count = h.count;
            body += (body.empty() ? "" : ",") + ("{\"id\":" + num(b.id) + ",\"verified\":" + (b.line ? "true,\"line\":" + num(b.line) : "false,\"message\":" + json::quoted(b.why)) + "}");
            f.breaks.push_back(std::move(b));
        }
        if (f.breaks.empty()) files.erase(key);
        else files[key] = std::move(f);
        lines.clear();
        for (const auto& [k, each] : files)
            for (const Break& b : each.breaks)
                if (b.line) lines.insert(b.line);
        respond(req, true, "{\"breakpoints\":[" + body + "]}");
        host.hooks();
    }

    // ---- where a script is
    static int depth_of(lua_State* L) {
        lua_Debug ar;
        int lo = 0, hi = 1;
        while (lua_getstack(L, hi, &ar)) lo = hi, hi *= 2;
        while (lo + 1 < hi) {
            const int mid = (lo + hi) / 2;
            (lua_getstack(L, mid, &ar) ? lo : hi) = mid;
        }
        return lua_getstack(L, 0, &ar) ? hi : 0;
    }
    static bool over(lua_State* L) {  // it ended, or raised an error
        lua_Debug ar;
        const int st = lua_status(L);
        return st != LUA_YIELD && (st != LUA_OK || !lua_getstack(L, 0, &ar));
    }
    bool task(lua_State* L) {
        return std::ranges::any_of(host.tasks(), [&](const auto& t) { return t.first == L; });
    }
    // Whether what resumed `from` (and what resumed that) is L, in the same call of blit's.
    bool resumer(lua_State* from, lua_State* L) const {
        for (int n = 0; n < 100; ++n) {
            const auto r = resumed.find(from);
            if (r == resumed.end() || r->second.call != calls) return false;
            if (r->second.by == L) return true;
            from = r->second.by;
        }
        return false;
    }
    bool stepped(lua_State* L) {
        if (step == Step::kNone) return false;
        if (step == Step::kIn) return true;
        if (L == step_in) {
            const int deep = depth_of(L);
            return step == Step::kOver ? deep <= step_depth : deep < step_depth;
        }
        // Another coroutine: one it was in has ended or given a value to
        // what resumed it, which is where the step goes on. (A task that
        // waits is resumed by blit: its step waits for that.)
        if (!resumer(step_in, L)) return false;
        return over(step_in) || (lua_status(step_in) == LUA_YIELD && !task(step_in));
    }

    // ---- values
    // A state to look at values on, apart from the script's own.
    struct Scratch {
        State& s;
        lua_State* L = nullptr;
        int ref = LUA_NOREF;
        explicit Scratch(State& st) : s(st) {
            lua_checkstack(s.main, 2);
            L = lua_newthread(s.main);
            ref = luaL_ref(s.main, LUA_REGISTRYINDEX);
        }
        ~Scratch() { luaL_unref(s.main, LUA_REGISTRYINDEX, ref); }
        Scratch(const Scratch&) = delete;
        Scratch& operator=(const Scratch&) = delete;
    };

    // A frame's name: a local's number (the innermost of that name), or an
    // upvalue's as a negative one; its value on `to`. 0: it has neither.
    static int find(const Frame& f, const char* name, lua_State* to) {
        lua_Debug ar = f.ar;
        if (!lua_checkstack(f.L, 4) || !lua_checkstack(to, 2)) return 0;
        int found = 0;
        for (int n = 1;; ++n) {
            const char* is = lua_getlocal(f.L, &ar, n);
            if (!is) break;
            if (std::string_view(is) == name) found = n;
            lua_pop(f.L, 1);
        }
        if (found) {
            lua_getlocal(f.L, &ar, found);
            lua_xmove(f.L, to, 1);
            return found;
        }
        lua_getinfo(f.L, "f", &ar);
        for (int n = 1; !found; ++n) {
            const char* is = lua_getupvalue(f.L, -1, n);
            if (!is) break;
            if (*is && std::string_view(is) == name) {
                found = -n;
                lua_xmove(f.L, to, 1);
            } else {
                lua_pop(f.L, 1);
            }
        }
        lua_pop(f.L, 1);
        return found;
    }
    // A name read and set as the frame's code would.
    static int env_get(lua_State* L) {
        const Frame& f = *static_cast<const Frame*>(lua_touserdata(L, lua_upvalueindex(1)));
        if (lua_type(L, 2) == LUA_TSTRING && find(f, lua_tostring(L, 2), L)) return 1;
        if (!find(f, "_ENV", L)) lua_pushglobaltable(L);
        lua_pushvalue(L, 2);
        lua_gettable(L, -2);
        return 1;
    }
    static int env_set(lua_State* L) {
        const Frame& f = *static_cast<const Frame*>(lua_touserdata(L, lua_upvalueindex(1)));
        const int n = lua_type(L, 2) == LUA_TSTRING ? find(f, lua_tostring(L, 2), L) : 0;
        if (n) {
            lua_Debug ar = f.ar;
            lua_pushvalue(L, 3);
            if (n < 0) lua_getinfo(f.L, "f", &ar);
            lua_xmove(L, f.L, 1);
            if (n > 0) {
                lua_setlocal(f.L, &ar, n);
            } else {
                lua_setupvalue(f.L, -2, -n);
                lua_pop(f.L, 1);
            }
            return 0;
        }
        if (!find(f, "_ENV", L)) lua_pushglobaltable(L);
        lua_pushvalue(L, 2);
        lua_pushvalue(L, 3);
        lua_settable(L, -3);
        return 0;
    }
    static void push_env(lua_State* W, const Frame& f) {
        lua_newtable(W);
        lua_createtable(W, 0, 2);
        *static_cast<Frame*>(lua_newuserdatauv(W, sizeof(Frame), 0)) = f;
        lua_pushvalue(W, -1);
        lua_pushcclosure(W, env_get, 1);
        lua_setfield(W, -3, "__index");
        lua_pushcclosure(W, env_set, 1);
        lua_setfield(W, -2, "__newindex");
        lua_setmetatable(W, -2);
    }
    // Lua given by the user, run with a frame's names (none: the globals);
    // its values are left on W's stack, how many. -1: `why`.
    int evaluate(lua_State* W, const std::string& text, const Frame* f, std::string* why, bool statements = true) {
        if (luaL_loadbufferx(W, ("return " + text).c_str(), text.size() + 7, "=expression", "t") != LUA_OK) {
            // (Statements, then; the error is of the expression where neither is one.)
            const bool whole = statements && luaL_loadbufferx(W, text.data(), text.size(), "=expression", "t") == LUA_OK;
            if (!whole) {
                const char* said = lua_tostring(W, -1);
                *why = without_place(said ? said : "it does not compile");
                if (why->starts_with("line 1: ")) why->erase(0, 8);
                lua_settop(W, 0);
                return -1;
            }
            lua_replace(W, -2);
        }
        int given = 0;
        if (f) {
            push_env(W, *f);
            lua_setupvalue(W, -2, 1);
            lua_Debug ar = f->ar;
            for (int n = 1; lua_checkstack(f->L, 2) && lua_checkstack(W, 4) && lua_getlocal(f->L, &ar, -n); ++n) lua_xmove(f->L, W, 1), ++given;  // (its "...")
        }
        ++busy;
        const int st = host.call(W, given, LUA_MULTRET);
        --busy;
        if (st == LUA_OK) return lua_gettop(W);
        const char* said = lua_type(W, -1) == LUA_TSTRING ? lua_tostring(W, -1) : nullptr;
        *why = said ? without_place(said) : "error: " + shown(W, -1);
        if (why->starts_with("line 1: ")) why->erase(0, 8);
        lua_settop(W, 0);
        return -1;
    }

    i64 ref(Ref r) {
        refs.push_back(std::move(r));
        return static_cast<i64>(refs.size());
    }
    // The members of a value for an answer: its text, its type, its rows, how many.
    std::string value(lua_State* W, int i, size_t frame, const std::string& eval) {
        i = lua_absindex(W, i);
        const int type = lua_type(W, i);
        std::string out = "\"type\":\"" + std::string(lua_typename(W, type)) + "\"";
        i64 id = 0;
        bool rows = type == LUA_TTABLE;
        if (rows) {
            lua_pushnil(W);
            rows = lua_next(W, i) != 0;
            if (rows) lua_pop(W, 2);
        }
        if ((type == LUA_TTABLE || type == LUA_TUSERDATA) && !rows) {
            rows = lua_getmetatable(W, i) != 0;
            if (rows) lua_pop(W, 1);
        }
        if (type == LUA_TFUNCTION && lua_getupvalue(W, i, 1)) rows = true, lua_pop(W, 1);
        if (rows) {
            lua_pushvalue(W, i);
            const int held_as = luaL_ref(W, LUA_REGISTRYINDEX);
            id = ref({Ref::Kind::kValue, frame, held_as, eval});
            if (const i64 n = type == LUA_TTABLE ? static_cast<i64>(lua_rawlen(W, i)) : 0; n > 100) out += ",\"indexedVariables\":" + num(n) + ",\"namedVariables\":" + num(static_cast<i64>(keys(W, i).size()));
        }
        return out + ",\"variablesReference\":" + num(id);
    }
    // A table's keys but those of its list, each as text, in order.
    static std::vector<std::pair<std::string, bool>> keys(lua_State* W, int i) {
        i = lua_absindex(W, i);
        const auto n = static_cast<lua_Integer>(lua_rawlen(W, i));
        std::vector<std::pair<std::string, bool>> out;
        lua_checkstack(W, 6);
        for (lua_pushnil(W); lua_next(W, i); lua_pop(W, 1)) {
            if (lua_isinteger(W, -2) && lua_tointeger(W, -2) >= 1 && lua_tointeger(W, -2) <= n) continue;
            const std::string key = lua_type(W, -2) == LUA_TSTRING ? std::string(lua_tostring(W, -2)) : std::string();
            const bool plain = word(key);
            out.emplace_back(plain ? key : "[" + key_text(W, -2) + "]", plain);
        }
        std::ranges::sort(out);
        return out;
    }
    static std::string key_text(lua_State* W, int i) {
        const int type = lua_type(W, i);
        if (type == LUA_TSTRING || type == LUA_TNUMBER || type == LUA_TBOOLEAN) return shown(W, i);
        char b[32];
        std::snprintf(b, sizeof b, " %p", lua_topointer(W, i));
        return shown(W, i, false) + b;  // (two tables as keys are told apart)
    }
    // The key of a table that a row's name stands for, on W. False: it has none.
    static bool push_key(lua_State* W, int t, const std::string& name) {
        t = lua_absindex(W, t);
        for (lua_pushnil(W); lua_next(W, t); lua_pop(W, 1)) {
            const std::string key = lua_type(W, -2) == LUA_TSTRING ? std::string(lua_tostring(W, -2)) : std::string();
            if ((word(key) ? key : "[" + key_text(W, -2) + "]") != name) continue;
            lua_pop(W, 1);
            return true;
        }
        return false;
    }
    static std::string inner(const std::string& outer, const std::string& name) {
        return outer.empty() ? name : name.starts_with('[') ? outer + name : outer + "." + name;
    }
    // Each row of a reference, its value on top of W for `each`.
    template <class F>
    void rows(lua_State* W, const Ref& r, i64 start, i64 count, std::string_view filter, F each) {
        lua_checkstack(W, 8);
        if (r.kind == Ref::Kind::kGlobals || r.kind == Ref::Kind::kValue) {
            if (r.kind == Ref::Kind::kGlobals) lua_pushglobaltable(W);
            else lua_rawgeti(W, LUA_REGISTRYINDEX, r.value);
            const int t = lua_gettop(W);
            if (lua_type(W, t) == LUA_TFUNCTION) {
                for (int n = 1; const char* name = lua_getupvalue(W, t, n); ++n) {
                    each(Row{*name ? name : "(upvalue " + num(n) + ")", {}, n});
                    lua_pop(W, 1);
                }
                return lua_settop(W, t - 1);
            }
            const bool table = lua_type(W, t) == LUA_TTABLE;
            const i64 list = table ? static_cast<i64>(lua_rawlen(W, t)) : 0;
            const i64 room = count > 0 ? std::min(count, kMostRows) : kMostRows;
            i64 said = 0;
            if (filter != "named") {
                for (i64 k = start; k < list && said < room; ++k, ++said) {
                    lua_rawgeti(W, t, k + 1);
                    const std::string name = "[" + num(k + 1) + "]";
                    each(Row{name, inner(r.name, name), 0});
                    lua_pop(W, 1);
                }
            }
            if (table && filter != "indexed") {
                const i64 from = filter == "named" ? start : std::max<i64>(0, start - list);
                const std::vector<std::pair<std::string, bool>> all = keys(W, t);
                for (i64 k = from; k < static_cast<i64>(all.size()) && said < room; ++k, ++said) {
                    const auto& [name, plain] = all[static_cast<size_t>(k)];
                    if (plain) lua_pushlstring(W, name.data(), name.size());
                    else if (!push_key(W, t, name)) continue;
                    lua_rawget(W, t);
                    const bool sayable = plain || name.starts_with("[\"") || name == "[true]" || name == "[false]" || (name.size() > 1 && (name[1] == '-' || (name[1] >= '0' && name[1] <= '9')));
                    each(Row{name, sayable ? inner(r.name, name) : std::string(), 0});
                    lua_pop(W, 1);
                }
            }
            if (filter != "indexed" && said < room && lua_getmetatable(W, t)) {
                each(Row{"(metatable)", r.name.empty() ? std::string() : "getmetatable(" + r.name + ")", 0});
                lua_pop(W, 1);
            }
            return lua_settop(W, t - 1);
        }
        if (r.frame >= frames.size()) return;
        const Frame& f = frames[r.frame];
        lua_Debug ar = f.ar;
        if (!lua_checkstack(f.L, 4)) return;
        if (r.kind == Ref::Kind::kLocals) {
            std::vector<std::pair<std::string, int>> list;
            for (int n = 1; const char* name = lua_getlocal(f.L, &ar, n); ++n) {
                lua_pop(f.L, 1);
                if (name[0] == '(') continue;  // (Lua's own: a loop's counter, a value being worked out)
                std::erase_if(list, [&](const auto& l) { return l.first == name; });  // (the innermost of that name is the one in sight)
                list.emplace_back(name, n);
            }
            for (int n = 1; lua_getlocal(f.L, &ar, -n); ++n) {
                lua_pop(f.L, 1);
                list.emplace_back("... [" + num(n) + "]", -n);
            }
            for (const auto& [name, n] : list) {
                lua_getlocal(f.L, &ar, n);
                lua_xmove(f.L, W, 1);
                each(Row{name, n > 0 ? name : "select(" + num(-n) + ", ...)", n});
                lua_pop(W, 1);
            }
            return;
        }
        lua_getinfo(f.L, "f", &ar);
        for (int n = 1; const char* name = lua_getupvalue(f.L, -1, n); ++n) {
            lua_xmove(f.L, W, 1);
            if (*name && std::string_view(name) != "_ENV") each(Row{name, name, n});
            lua_pop(W, 1);
        }
        lua_pop(f.L, 1);
    }
    std::string variable(lua_State* W, const Row& row, size_t frame) {
        return "{\"name\":" + json::quoted(row.name) + ",\"value\":" + json::quoted(shown(W, -1)) + "," + value(W, -1, frame, row.eval) +
               (row.eval.empty() ? std::string() : ",\"evaluateName\":" + json::quoted(row.eval)) + "}";
    }
    bool set(const Ref& r, const std::string& name, const std::string& text, std::string* body, std::string* why) {
        Scratch w(*this);
        lua_State* const W = w.L;
        const Frame* const f = r.frame < frames.size() ? &frames[r.frame] : nullptr;
        if (evaluate(W, text, f, why, false) < 0) return false;
        lua_settop(W, 1);
        int at_row = 0;
        if (r.kind == Ref::Kind::kLocals || r.kind == Ref::Kind::kUpvalues) {
            rows(W, r, 0, 0, {}, [&](const Row& row) { if (row.name == name) at_row = row.at; });
            if (!at_row || !f) return *why = "there is no " + name + " here", false;
            lua_Debug ar = f->ar;
            lua_checkstack(f->L, 4);
            if (r.kind == Ref::Kind::kUpvalues) lua_getinfo(f->L, "f", &ar);
            lua_pushvalue(W, 1);
            lua_xmove(W, f->L, 1);
            if (r.kind == Ref::Kind::kLocals) {
                lua_setlocal(f->L, &ar, at_row);
            } else {
                lua_setupvalue(f->L, -2, at_row);
                lua_pop(f->L, 1);
            }
        } else {
            if (r.kind == Ref::Kind::kGlobals) lua_pushglobaltable(W);
            else lua_rawgeti(W, LUA_REGISTRYINDEX, r.value);
            const int type = lua_type(W, 2);
            if (name == "(metatable)") return *why = "a metatable is not set here: setmetatable(value, table) in the console does", false;
            if (type == LUA_TFUNCTION) {
                rows(W, r, 0, 0, {}, [&](const Row& row) { if (row.name == name) at_row = row.at; });
                if (!at_row) return *why = "there is no " + name + " here", false;
                lua_pushvalue(W, 1);
                lua_setupvalue(W, 2, at_row);
            } else if (type == LUA_TTABLE && push_key(W, 2, name)) {
                lua_pushvalue(W, 1);
                lua_rawset(W, 2);
            } else {
                return *why = "there is no " + name + " here", false;
            }
        }
        *body = "{\"value\":" + json::quoted(shown(W, 1)) + "," + value(W, 1, r.frame, inner(r.name, name)) + "}";
        return true;
    }

    // ---- the stack
    std::string stack(i64 thread) {
        std::vector<lua_State*> of;
        if (thread == kMainThread) of = chain;
        else if (thread > kMainThread && static_cast<size_t>(thread - kMainThread) <= threads.size()) of = {threads[static_cast<size_t>(thread - kMainThread) - 1]};
        std::string body, pending;  // (pending: a built-in function's row, for when it is known what called it)
        size_t n = 0;
        bool lua_yet = false;
        for (lua_State* const L : of) {
            Frame f;
            f.L = L;
            for (int level = 0; n < kMostFrames && lua_getstack(L, level, &f.ar); ++level) {
                lua_checkstack(L, 4);
                lua_getinfo(L, "nSl", &f.ar);
                const bool c = f.ar.what[0] == 'C';
                if (c && !lua_yet) continue;  // (what raised the error, what handles it)
                if (!c && is_blits(f.ar.source)) {  // (the part of blit's API that is Lua, and what it calls)
                    if (!std::exchange(pending, {}).empty()) frames.pop_back(), --n;
                    continue;
                }
                lua_yet = true;
                body += std::exchange(pending, {});
                const std::string path = file(f.ar.source);
                std::string name = f.ar.name ? f.ar.name : f.ar.what[0] == 'm' ? leaf(f.ar.short_src) : c ? "(built in)" : "function at line " + num(f.ar.linedefined);
                (c ? pending : body) += (n++ ? "," : "") + ("{\"id\":" + num(static_cast<i64>(frames.size()) + 1) + ",\"name\":" + json::quoted(name) + ",\"line\":" + num(std::max(0, f.ar.currentline)) + ",\"column\":1" +
                                            (path.empty() ? std::string() : ",\"source\":{\"name\":" + json::quoted(leaf(path)) + ",\"path\":" + json::quoted(shown_path(path)) + "}") + "}");
                frames.push_back(f);
            }
        }
        body += pending;
        return "{\"stackFrames\":[" + body + "],\"totalFrames\":" + num(static_cast<i64>(n)) + "}";
    }
    const Frame* frame(i64 id) {
        if (!held) return nullptr;
        if (frames.empty()) stack(kMainThread);
        if (id >= 1 && static_cast<size_t>(id) <= frames.size()) return &frames[static_cast<size_t>(id) - 1];
        return frames.empty() ? nullptr : &frames.front();
    }

    // ---- stopping
    void clear() {
        for (const Ref& r : refs)
            if (r.kind == Ref::Kind::kValue && main) luaL_unref(main, LUA_REGISTRYINDEX, r.value);
        refs.clear(), frames.clear(), threads.clear(), chain.clear();
    }
    static std::string place(const std::string& path, int line) { return leaf(path) + ":" + num(line); }
    void stop(lua_State* L, const std::string& path, int line, const char* why_now, const std::string& text, const std::vector<i64>& ids) {
        std::string why;
        const std::string here = place(path, line);
        if (!host.can_hold(&why)) {
            if (run_through.insert(here).second) output("not stopped at " + here + ": " + why + "\n");
            return;
        }
        step = Step::kNone, pausing = false, step_in = nullptr;
        held = true, at = here, reason = why_now, raised = text;
        chain = {L};
        for (lua_State* on_ = L; chain.size() < 100;) {
            const auto r = resumed.find(on_);
            if (r == resumed.end() || r->second.call != calls) break;
            chain.push_back(on_ = r->second.by);
        }
        std::string hits;
        for (const i64 id : ids) hits += (hits.empty() ? "" : ",") + num(id);
        event("stopped", "{\"reason\":\"" + reason + "\",\"threadId\":" + num(kMainThread) + ",\"allThreadsStopped\":true" + (text.empty() ? std::string() : ",\"text\":" + json::quoted(text) + ",\"description\":" + json::quoted(text)) +
                             (hits.empty() ? std::string() : ",\"hitBreakpointIds\":[" + hits + "]") + "}");
        host.hold();
        held = false;
        clear();
        at.clear();
    }
    void go(Step s) {
        step = s;
        if (s != Step::kNone && !chain.empty()) step_in = chain.front(), step_depth = depth_of(step_in);
        if (reason == "exception") step = Step::kNone;  // (its calls are unwound: there is no next line in them)
        host.hooks();
        // (The coroutines it runs in too: those that are no task of its own are known only here.)
        for (lua_State* co : chain)
            if (co != main) lua_sethook(co, lua_gethook(main), lua_gethookmask(main), lua_gethookcount(main));
        host.let_go();
    }
    // The breakpoints of a line: whether one stops there.
    bool broken(lua_State* L, lua_Debug* ar, const std::string& path, std::vector<i64>* ids) {
        const auto f = files.find(path);
        if (f == files.end()) return false;
        bool stops = false;
        const std::string here = place(path, ar->currentline);
        for (size_t i = 0; i < f->second.breaks.size(); ++i) {
            Break& b = f->second.breaks[i];
            if (b.line != ar->currentline) continue;
            const Frame in{L, *ar};
            if (!b.condition.empty()) {
                Scratch w(*this);
                std::string why;
                const int n = evaluate(w.L, b.condition, &in, &why, false);
                if (n < 0) output("the condition of the breakpoint at " + here + " failed: " + why + "\n", "stderr");
                else if (!n || !lua_toboolean(w.L, 1)) continue;
            }
            if (++b.count < b.hits) continue;
            if (b.log.empty()) {
                stops = true;
                ids->push_back(b.id);
                continue;
            }
            const LogMessage m = log_message(b.log);
            std::string text;
            for (size_t k = 0; k < m.between.size(); ++k) {
                text += m.between[k];
                if (k == m.exprs.size()) break;
                Scratch w(*this);
                std::string why;
                const int n = evaluate(w.L, m.exprs[k], &in, &why, false);
                if (n < 0) text += "<" + why + ">";
                for (int v = 1; v <= n; ++v) text += (v > 1 ? ", " : "") + (lua_type(w.L, v) == LUA_TSTRING ? std::string(lua_tostring(w.L, v)) : shown(w.L, v));
                if (!n) text += "nothing";
            }
            output(text.ends_with('\n') ? text : text + "\n");
        }
        return stops;
    }
    void line(lua_State* L, lua_Debug* ar) {
        const bool maybe = lines.contains(ar->currentline);
        if (!maybe && step == Step::kNone && !pausing) return;
        lua_getinfo(L, "S", ar);
        const std::string path = file(ar->source);
        if (path.empty()) return;
        std::vector<i64> ids;
        const bool hit = maybe && broken(L, ar, path, &ids);
        if (hit) stop(L, path, ar->currentline, "breakpoint", {}, ids);
        else if (pausing) stop(L, path, ar->currentline, "pause", {}, {});
        else if (stepped(L)) stop(L, path, ar->currentline, "step", {}, {});
    }
    // coroutine.resume(co, ...) or a function of coroutine.wrap's: whose
    // coroutine is to be hooked as what resumes it is.
    void call(lua_State* L, lua_Debug* ar) {
        lua_getinfo(L, "Sf", ar);
        lua_State* co = nullptr;
        if (const lua_CFunction fn = ar->what[0] == 'C' ? lua_tocfunction(L, -1) : nullptr; fn && fn == resume_fn) {
            if (lua_getlocal(L, ar, 1)) co = lua_tothread(L, -1), lua_pop(L, 1);
        } else if (fn && fn == wrap_fn) {
            if (lua_getupvalue(L, -1, 1)) co = lua_tothread(L, -1), lua_pop(L, 1);
        }
        lua_pop(L, 1);
        if (!co || co == L) return;
        if (resumed.size() > 10'000) std::erase_if(resumed, [&](const auto& r) { return r.second.call != calls; });
        resumed[co] = {L, calls};
        lua_sethook(co, lua_gethook(L), lua_gethookmask(L), lua_gethookcount(L));
    }

    // ---- requests
    void begin(const json::Value& req) {
        on = true, begun = false, errors = false, ending = false;
        files.clear(), lines.clear(), chunks.clear(), run_through.clear();
        step = Step::kNone, pausing = false;
        respond(req, true);
        event("initialized");
    }
    void end() {
        const bool was = held;
        on = begun = errors = pausing = false;
        step = Step::kNone;
        files.clear(), lines.clear();
        host.hooks();
        if (was) host.let_go();
    }
    void request(const json::Value& req) {
        const std::string cmd(req["command"].str());
        const json::Value args = req["arguments"];
        if (cmd == "initialize") {
            respond(req, true,
                    "{\"supportsConfigurationDoneRequest\":true,\"supportsConditionalBreakpoints\":true,\"supportsHitConditionalBreakpoints\":true,\"supportsLogPoints\":true,"
                    "\"supportsEvaluateForHovers\":true,\"supportsSetVariable\":true,\"supportsExceptionInfoRequest\":true,\"supportsRestartRequest\":true,"
                    "\"exceptionBreakpointFilters\":[{\"filter\":\"" + std::string(kErrorFilter) + "\",\"label\":\"Errors that stop a script\",\"default\":true}]}");
        } else if (cmd == "attach" || cmd == "launch") {
            begin(req);
        } else if (cmd == "setBreakpoints") {
            set_breaks(req);
        } else if (cmd == "setExceptionBreakpoints") {
            errors = false;
            for (const json::Value f : args["filters"]) errors |= f.str() == kErrorFilter;
            respond(req, true);
        } else if (cmd == "setFunctionBreakpoints" || cmd == "setInstructionBreakpoints") {
            respond(req, true, "{\"breakpoints\":[]}");
        } else if (cmd == "configurationDone") {
            begun = true;
            event("process", "{\"name\":\"scripts\",\"startMethod\":\"attach\"}");
            respond(req, true);
            host.hooks();
        } else if (cmd == "threads") {
            std::string body = "{\"id\":" + num(kMainThread) + ",\"name\":\"scripts\"}";
            for (const auto& [L, name] : host.tasks()) {
                if (std::ranges::contains(chain, L) || over(L)) continue;
                auto t = std::ranges::find(threads, L);
                if (t == threads.end()) {
                    if (threads.size() >= kMostTasks) break;
                    t = threads.insert(threads.end(), L);
                }
                body += ",{\"id\":" + num(t - threads.begin() + 1 + kMainThread) + ",\"name\":" + json::quoted(name) + "}";
            }
            if (!held) threads.clear();
            respond(req, true, "{\"threads\":[" + body + "]}");
        } else if (cmd == "stackTrace") {
            respond(req, true, held ? stack(args["threadId"].integer()) : "{\"stackFrames\":[],\"totalFrames\":0}");
        } else if (cmd == "scopes") {
            const i64 id = args["frameId"].integer();
            if (!held || id < 1 || static_cast<size_t>(id) > frames.size()) return respond(req, true, "{\"scopes\":[]}");
            const size_t f = static_cast<size_t>(id) - 1;
            std::string body = "{\"name\":\"Locals\",\"presentationHint\":\"locals\",\"expensive\":false,\"variablesReference\":" + num(ref({Ref::Kind::kLocals, f, LUA_NOREF, {}})) + "}";
            Scratch w(*this);
            bool any = false;
            rows(w.L, {Ref::Kind::kUpvalues, f, LUA_NOREF, {}}, 0, 0, {}, [&](const Row&) { any = true; });
            if (any) body += ",{\"name\":\"Upvalues\",\"expensive\":false,\"variablesReference\":" + num(ref({Ref::Kind::kUpvalues, f, LUA_NOREF, {}})) + "}";
            body += ",{\"name\":\"Globals\",\"expensive\":true,\"variablesReference\":" + num(ref({Ref::Kind::kGlobals, f, LUA_NOREF, {}})) + "}";
            respond(req, true, "{\"scopes\":[" + body + "]}");
        } else if (cmd == "variables") {
            const i64 id = args["variablesReference"].integer();
            if (!held || id < 1 || static_cast<size_t>(id) > refs.size()) return respond(req, true, "{\"variables\":[]}");
            const Ref r = refs[static_cast<size_t>(id) - 1];
            Scratch w(*this);
            std::string body;
            rows(w.L, r, args["start"].integer(), args["count"].integer(), args["filter"].str(), [&](const Row& row) { body += (body.empty() ? "" : ",") + variable(w.L, row, r.frame); });
            respond(req, true, "{\"variables\":[" + body + "]}");
        } else if (cmd == "setVariable") {
            const i64 id = args["variablesReference"].integer();
            if (!held || id < 1 || static_cast<size_t>(id) > refs.size()) return respond(req, false, {}, "no script is stopped");
            std::string body, why;
            const Ref r = refs[static_cast<size_t>(id) - 1];
            const bool ok = set(r, std::string(args["name"].str()), std::string(args["value"].str()), &body, &why);
            respond(req, ok, body, why);
        } else if (cmd == "evaluate") {
            if (!main) return respond(req, false, {}, "there are no scripts");
            // (With no script stopped: the globals, as :lua has them.)
            const Frame* const f = frame(args["frameId"].integer());
            const Frame in = f ? *f : Frame();
            const size_t at_frame = f ? static_cast<size_t>(f - frames.data()) : frames.size();
            const std::string text(args["expression"].str());
            Scratch w(*this);
            std::string why;
            const int n = evaluate(w.L, text, f ? &in : nullptr, &why, args["context"].str() == "repl");
            if (n < 0) return respond(req, false, {}, why);
            std::string said_;
            for (int i = 1; i <= n; ++i) said_ += (i > 1 ? ", " : "") + shown(w.L, i);
            const bool one = n == 1 && held;
            respond(req, true, "{\"result\":" + json::quoted(said_) + "," + (one ? value(w.L, 1, at_frame, text) : std::string("\"variablesReference\":0")) + "}");
        } else if (cmd == "exceptionInfo") {
            if (!held || reason != "exception") return respond(req, false, {}, "no script is stopped at an error");
            respond(req, true, "{\"exceptionId\":\"error\",\"description\":" + json::quoted(raised) + ",\"breakMode\":\"unhandled\"}");
        } else if (cmd == "continue" || cmd == "next" || cmd == "stepIn" || cmd == "stepOut") {
            if (!held) return respond(req, false, {}, "no script is stopped");
            respond(req, true, cmd == "continue" ? "{\"allThreadsContinued\":true}" : "{}");
            go(cmd == "continue" ? Step::kNone : cmd == "next" ? Step::kOver : cmd == "stepIn" ? Step::kIn : Step::kOut);
        } else if (cmd == "pause") {
            if (held) return respond(req, false, {}, "a script is stopped already");
            pausing = true;
            respond(req, true);
            host.hooks();
        } else if (cmd == "restart") {
            respond(req, true);
            host.run_again();
            if (held) go(Step::kNone);
        } else if (cmd == "disconnect" || cmd == "terminate") {
            respond(req, true);
            end();
            if (cmd == "terminate") event("terminated");
        } else {
            respond(req, false, {}, "not supported for blit's scripts: " + cmd);
        }
    }
};

LuaDebugger::LuaDebugger(LuaDebugHost& host) : s_(std::make_unique<State>(host)) {}
LuaDebugger::~LuaDebugger() = default;

void LuaDebugger::attach(lua_State* L) {
    State& s = *s_;
    if (s.main) s.clear();
    s.main = L;
    s.resumed.clear(), s.chunks.clear();
    s.step = Step::kNone, s.step_in = nullptr;
    if (!L || s.resume_fn) return;
    // (The library's own functions, told by their address: a script may have put others in their place.)
    if (lua_State* const fresh = luaL_newstate()) {
        luaopen_coroutine(fresh);
        lua_getfield(fresh, -1, "resume");
        s.resume_fn = lua_tocfunction(fresh, -1);
        lua_getfield(fresh, -2, "wrap");
        lua_pushcfunction(fresh, [](lua_State*) { return 0; });
        lua_call(fresh, 1, 1);
        s.wrap_fn = lua_tocfunction(fresh, -1);
        lua_close(fresh);
    }
}

void LuaDebugger::serve(const json::Value& request) { s_->request(request); }

bool LuaDebugger::on() const { return s_->on; }
bool LuaDebugger::armed() const { return s_->begun && !s_->ending && (!s_->lines.empty() || s_->pausing || s_->step != Step::kNone); }
bool LuaDebugger::held() const { return s_->held; }
std::string LuaDebugger::held_at() const { return s_->at; }

void LuaDebugger::hook(lua_State* L, lua_Debug* ar) {
    State& s = *s_;
    if (!armed() || s.busy || s.held || !s.main) return;
    if (ar->event == LUA_HOOKLINE) s.line(L, ar);
    else if (ar->event == LUA_HOOKCALL || ar->event == LUA_HOOKTAILCALL) s.call(L, ar);
}

void LuaDebugger::error(lua_State* L, const char* message) {
    State& s = *s_;
    if (!s.begun || !s.errors || s.ending || s.busy || s.held || !s.main) return;
    lua_Debug ar;
    for (int level = 0; lua_getstack(L, level, &ar); ++level) {
        lua_getinfo(L, "Sl", &ar);
        if (ar.what[0] == 'C' || is_blits(ar.source)) continue;
        const std::string path = s.file(ar.source);
        if (path.empty()) return;  // (a line typed at :lua: there is nothing of it to show)
        s.stop(L, path, ar.currentline, "exception", message ? message : "an error that is not a string", {});
        return;
    }
}

void LuaDebugger::call_ended() {
    State& s = *s_;
    if (++s.calls && s.step != Step::kNone && s.step_in && !s.held) {
        // (A task that waits goes on later, and its step with it.)
        lua_State* const co = s.step_in;
        if (co == s.main || s.over(co) || !s.task(co)) {
            s.step = Step::kNone, s.step_in = nullptr;
            s.host.hooks();
        }
    }
}

void LuaDebugger::go_on() {
    if (!s_->held) return;
    s_->event("continued", "{\"threadId\":" + num(kMainThread) + ",\"allThreadsContinued\":true}");
    s_->go(Step::kNone);
}

void LuaDebugger::give_up() {
    s_->ending = true;
    if (s_->held) s_->host.let_go();
}

}  // namespace blit
