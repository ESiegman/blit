// blit.buffer and blit.plot: numbers of one type, as their bytes one after
// another (numbuf.hpp), which a script fills and works on and blit reads
// where they are: a plot of a million samples copies none of them.
// (Each area's table: luaapi.hpp, BLIT_LUA.)
#include "luaapi.hpp"

#include "apptable.hpp"
#include "fsio.hpp"
#include "luabuffer.hpp"

namespace blit {

using script::buf_at;
using script::buf_room;
using script::no_room;
using script::push_buf;

namespace {
struct BufferLua;

constexpr i64 kMostSeries = 32;
constexpr const char* kTypes = "\"f64\", \"f32\", \"i8\", \"i16\", \"i32\", \"i64\", \"u8\", \"u16\", \"u32\" or \"u64\"";

void push_num(lua_State* L, const char* bytes, NumType t, size_t i) {
    if (num_whole(t)) lua_pushinteger(L, static_cast<lua_Integer>(num_whole_at(bytes, t, i)));
    else lua_pushnumber(L, num_at(bytes, t, i));
}

// The number at stack index `at`, put in place i: false for what is no number or does not fit the type.
bool put_num(lua_State* L, int at, char* bytes, NumType t, size_t i) {
    if (lua_type(L, at) != LUA_TNUMBER) return false;
    if (lua_isinteger(L, at)) return num_put(bytes, t, i, static_cast<i64>(lua_tointeger(L, at)));
    return num_put(bytes, t, i, static_cast<double>(lua_tonumber(L, at)));
}

// The number at place i of one buffer put in place k of another's bytes.
bool put_num(const char* from, NumType ft, size_t i, char* to, NumType tt, size_t k) {
    if (num_whole(ft) && !(ft == NumType::kU64 && num_whole_at(from, ft, i) < 0 && tt != NumType::kU64)) return num_put(to, tt, k, num_whole_at(from, ft, i));
    return num_put(to, tt, k, num_at(from, ft, i));
}
}  // namespace

template <>
struct ScriptApi::Area<BufferLua> : ScriptApi {
    static int wants(const char* what, NumType t, lua_State* L, int at) {
        if (lua_type(L, at) != LUA_TNUMBER) return fail("%s: numbers are wanted, not a %s", what, luaL_typename(L, at));
        lua_pushvalue(L, at);
        const char* n = lua_tostring(L, -1);
        return fail("%s: %s does not fit in %s", what, n, num_name(t));
    }

    // Its bytes, to be written (copied first if a plot reads them); null once fail() has said why.
    static char* writable(lua_State* L, const char* what, LuaBuf& b) {
        if (b.of->read_now() && !buf_room(L, ui(L), b.of->size() * num_size(b.of->type()))) return no_room(what, ui(L)), nullptr;
        return b.of->write() + b.at * num_size(b.of->type());
    }

    // [from, to] at stack indices i and i + 1, as string.sub takes them.
    static bool range(lua_State* L, int i, size_t size, size_t* from, size_t* n) {
        i64 a = 1, z = -1;
        if (!opt_int(L, i, 1, &a) || !opt_int(L, i + 1, -1, &z)) return false;
        const i64 all = static_cast<i64>(size);
        if (a < 0) a = std::max<i64>(1, all + 1 + a);
        if (z < 0) z = all + 1 + z;
        a = std::max<i64>(a, 1), z = std::min(z, all);
        *from = a > z ? 0 : static_cast<size_t>(a - 1);
        *n = a > z ? 0 : static_cast<size_t>(z - a + 1);
        return true;
    }

    // Each number of what is at `at` (a number, a list, a buffer) put after those there are.
    static bool append(lua_State* L, const char* what, NumBuf& of, int at) {
        const NumType t = of.type();
        const size_t had = of.size();
        const auto grow = [&](size_t more) -> char* {
            const size_t want = had + more;
            if (want > of.room() || of.read_now()) {
                const u64 room = std::max<u64>(want, want > of.room() ? of.room() * 2 : 0);
                if (more > (~size_t{0} >> 5) || !buf_room(L, ui(L), room * num_size(t))) return no_room(what, ui(L)), nullptr;
                of.reserve(static_cast<size_t>(room));
            }
            of.resize(want);
            return of.write();
        };
        if (const LuaBuf* b = buf_at(L, at)) {
            const LuaBuf from = *b;  // (itself, too)
            const size_t n = from.size();
            char* to = grow(n);
            if (!to) return false;
            const NumType ft = from.of->type();
            if (ft == t) return std::memmove(to + had * num_size(t), from.data(), n * num_size(t)), true;
            for (size_t i = 0; i < n; ++i)
                if (!put_num(from.data(), ft, i, to, t, had + i)) {
                    fail("%s: %s does not fit in %s", what, num_text(from.data(), ft, i).c_str(), num_name(t));
                    return of.resize(had), false;
                }
            return true;
        }
        if (lua_istable(L, at)) {
            const size_t n = static_cast<size_t>(lua_rawlen(L, at));
            char* to = grow(n);
            if (!to) return false;
            for (size_t i = 0; i < n; ++i) {
                lua_rawgeti(L, at, static_cast<lua_Integer>(i + 1));
                if (!put_num(L, -1, to, t, had + i)) return wants(what, t, L, lua_gettop(L)), of.resize(had), false;
                lua_pop(L, 1);
            }
            return true;
        }
        char one[8];
        if (!put_num(L, at, one, t, 0)) return wants(what, t, L, at), false;
        char* to = grow(1);
        return to && (std::memcpy(to + had * num_size(t), one, num_size(t)), true);
    }

    // blit.buffer.new(type, how many | {numbers} | "bytes" | a buffer)
    static int make(lua_State* L) {
        constexpr const char* kWhat = "blit.buffer.new";
        NumType t;
        if (!is_str(L, 1) || !num_type(str_at(L, 1), &t)) return fail("%s: a type is wanted: %s", kWhat, kTypes);
        const u64 size = num_size(t);
        if (is_str(L, 2)) {
            const std::string_view s = str_at(L, 2);
            if (s.size() % size) return fail("%s: %zu bytes are no whole number of %s (%zu bytes each)", kWhat, s.size(), num_name(t), num_size(t));
            if (!buf_room(L, ui(L), s.size())) return no_room(kWhat, ui(L));
            return push_buf(L, t, std::string(s)), 1;
        }
        auto of = std::make_shared<NumBuf>(t);
        if (lua_istable(L, 2) || buf_at(L, 2)) {
            if (!append(L, kWhat, *of, 2)) return -1;
        } else {
            i64 n = 0;
            if (!opt_int(L, 2, 0, &n) || n < 0) return fail("%s: how many numbers, a list of them, their bytes, or another buffer is wanted", kWhat);
            if (static_cast<u64>(n) > (~u64{0} >> 5) || !buf_room(L, ui(L), static_cast<u64>(n) * size)) return no_room(kWhat, ui(L));
            of->resize(static_cast<size_t>(n));
        }
        return push_buf(L, LuaBuf{std::move(of)}), 1;
    }

    // blit.buffer.read(path, type [, {offset =, count =}]) -> a buffer of a
    // file's numbers (offset in bytes), or nil and why. Another machine's too.
    static int read(lua_State* L) {
        constexpr const char* kWhat = "blit.buffer.read";
        NumType t;
        if (!is_str(L, 1)) return fail("%s: a path is wanted", kWhat);
        if (!is_str(L, 2) || !num_type(str_at(L, 2), &t)) return fail("%s: a type is wanted: %s", kWhat, kTypes);
        if (!lua_isnoneornil(L, 3) && !lua_istable(L, 3)) return fail("%s: the options are a table", kWhat);
        const i64 offset = field_int(L, 3, "offset", 0), count = field_int(L, 3, "count", -1);
        if (offset < 0 || count < -1) return fail("%s: offset (bytes) and count (numbers) are whole numbers from 0", kWhat);
        const App::ScriptUi& s = ui(L);
        (void)buf_room(L, s, u64{1} << 40);  // (what nothing uses let go of)
        const u64 held = s.mem_used + NumBuf::held(), most = s.mem_limit > held ? s.mem_limit - held : 1;
        const u64 length = count < 0 || static_cast<u64>(count) > (~u64{0} >> 5) ? ~u64{0} : static_cast<u64>(count) * num_size(t);
        std::string bytes, why;
        if (!fs_read_range(std::string(str_at(L, 1)), static_cast<u64>(offset), length, most, &bytes, &why, {})) {
            lua_pushnil(L);
            lua_pushlstring(L, why.data(), why.size());
            return 2;
        }
        return push_buf(L, t, std::move(bytes)), 1;
    }

    // ------------------------------------------------ a buffer's own
    static int gone(const char* what) { return fail("%s: a buffer is wanted (buffer:%s(...), with a colon)", what, what); }

    static int gc(lua_State* L) {
        if (LuaBuf* b = static_cast<LuaBuf*>(luaL_testudata(L, 1, LuaBuf::kName))) b->of.reset();  // (a second time is harmless)
        return 0;
    }
    static int len(lua_State* L) {
        const LuaBuf* b = buf_at(L, 1);
        lua_pushinteger(L, b ? static_cast<lua_Integer>(b->size()) : 0);
        return 1;
    }
    static int text(lua_State* L) {
        const LuaBuf* b = buf_at(L, 1);
        lua_pushfstring(L, "%s %s x %I", LuaBuf::kName, b ? num_name(b->of->type()) : "?", static_cast<LUAI_UACINT>(b ? b->size() : 0));
        return 1;
    }
    // buffer[i] -> the i-th, from 1 (nil past the end); buffer.NAME: what it can do
    static int index(lua_State* L) {
        const LuaBuf* b = buf_at(L, 1);
        i64 i = 0;
        if (lua_type(L, 2) == LUA_TNUMBER) {
            if (b && int_at(L, 2, &i) && i >= 1 && static_cast<u64>(i) <= b->size()) push_num(L, b->data(), b->of->type(), static_cast<size_t>(i - 1));
            else lua_pushnil(L);
            return 1;
        }
        if (!lua_getmetatable(L, 1)) return 0;
        lua_pushvalue(L, 2);
        lua_rawget(L, -2);
        return 1;
    }
    // buffer[i] = number: one there is (push adds more)
    static int newindex(lua_State* L) {
        LuaBuf* b = buf_at(L, 1);
        i64 i = 0;
        if (!b || lua_type(L, 2) != LUA_TNUMBER || !int_at(L, 2, &i)) return fail("a buffer's places are whole numbers from 1");
        if (i < 1 || static_cast<u64>(i) > b->size()) return fail("the buffer has %zu numbers, and no place %lld (buffer:push(...) adds more)", b->size(), static_cast<long long>(i));
        char* to = writable(L, "buffer", *b);
        if (!to) return -1;
        return put_num(L, 3, to, b->of->type(), static_cast<size_t>(i - 1)) ? 0 : wants("buffer", b->of->type(), L, 3);
    }

    static int type(lua_State* L) {
        const LuaBuf* b = buf_at(L, 1);
        if (!b) return gone("type");
        lua_pushstring(L, num_name(b->of->type()));
        return 1;
    }
    // b:push(number | {numbers} | buffer, ...) -> b
    static int push(lua_State* L) {
        const LuaBuf* b = buf_at(L, 1);
        if (!b) return gone("push");
        if (!b->whole) return fail("buffer:push: a slice has the places it has (copy() makes a buffer of its own)");
        const size_t had = b->of->size();
        for (int i = 2, top = lua_gettop(L); i <= top; ++i)
            if (!append(L, "buffer:push", *b->of, i)) return b->of->resize(had), -1;  // (all or none)
        lua_settop(L, 1);
        return 1;
    }
    // b:fill(number [, from [, to]]) -> b
    static int fill(lua_State* L) {
        LuaBuf* b = buf_at(L, 1);
        if (!b) return gone("fill");
        const NumType t = b->of->type();
        size_t from = 0, n = 0;
        char one[8];
        if (!put_num(L, 2, one, t, 0)) return wants("buffer:fill", t, L, 2);
        if (!range(L, 3, b->size(), &from, &n)) return fail("buffer:fill: places are whole numbers");
        char* to = writable(L, "buffer:fill", *b);
        if (!to) return -1;
        for (size_t i = from; i < from + n; ++i) std::memcpy(to + i * num_size(t), one, num_size(t));
        lua_settop(L, 1);
        return 1;
    }
    // b:slice([from [, to]]) -> those, still b's own: what is written to one is in the other
    static int slice(lua_State* L) {
        const LuaBuf* b = buf_at(L, 1);
        size_t from = 0, n = 0;
        if (!b) return gone("slice");
        if (!range(L, 2, b->size(), &from, &n)) return fail("buffer:slice: places are whole numbers");
        return push_buf(L, LuaBuf{b->of, b->at + from, n, false}), 1;
    }
    // b:copy([type]) -> a buffer of its own
    static int copy(lua_State* L) {
        const LuaBuf* b = buf_at(L, 1);
        if (!b) return gone("copy");
        NumType t = b->of->type();
        if (!lua_isnoneornil(L, 2) && (!is_str(L, 2) || !num_type(str_at(L, 2), &t))) return fail("buffer:copy: a type is wanted: %s", kTypes);
        auto of = std::make_shared<NumBuf>(t);
        if (!append(L, "buffer:copy", *of, 1)) return -1;
        return push_buf(L, LuaBuf{std::move(of)}), 1;
    }
    static int bytes(lua_State* L) {
        const LuaBuf* b = buf_at(L, 1);
        if (!b) return gone("bytes");
        lua_pushlstring(L, b->data(), b->bytes());
        return 1;
    }
    // b:table([from [, to]]) -> {numbers}
    static int table(lua_State* L) {
        const LuaBuf* b = buf_at(L, 1);
        size_t from = 0, n = 0;
        if (!b) return gone("table");
        if (!range(L, 2, b->size(), &from, &n)) return fail("buffer:table: places are whole numbers");
        if (!buf_room(L, ui(L), n * sizeof(LUAI_UACNUMBER) * 2)) return no_room("buffer:table", ui(L));
        lua_createtable(L, static_cast<int>(std::min<size_t>(n, 1u << 30)), 0);
        for (size_t i = 0; i < n; ++i) {
            push_num(L, b->data(), b->of->type(), from + i);
            lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
        }
        return 1;
    }
    // b:stats() -> {count =, min =, max =, mean =, sd =, sum =}, those that are not numbers left out
    static int stats(lua_State* L) {
        const LuaBuf* b = buf_at(L, 1);
        if (!b) return gone("stats");
        const NumFigures f = num_figures(b->data(), b->of->type(), 0, b->size());
        lua_createtable(L, 0, 6);
        lua_pushinteger(L, static_cast<lua_Integer>(f.count));
        lua_setfield(L, -2, "count");
        if (f.count == 0) return 1;
        for (const auto& [name, v] : {std::pair{"min", f.min}, {"max", f.max}, {"mean", f.mean}, {"sd", f.sd}, {"sum", f.sum}}) {
            lua_pushnumber(L, v);
            lua_setfield(L, -2, name);
        }
        return 1;
    }
    // b:scale(by [, add]) -> b: each times `by`, and `add` more (to the nearest whole number in a type of those)
    static int scale(lua_State* L) {
        LuaBuf* b = buf_at(L, 1);
        if (!b) return gone("scale");
        if (lua_type(L, 2) != LUA_TNUMBER || (!lua_isnoneornil(L, 3) && lua_type(L, 3) != LUA_TNUMBER)) return fail("buffer:scale: a number to multiply by, and one to add, are wanted");
        const NumType t = b->of->type();
        const double by = lua_tonumber(L, 2), add = lua_tonumber(L, 3);
        const auto of = [&](double v) { return num_whole(t) ? std::round(v * by + add) : v * by + add; };
        // (Its ends are where the least and the most go: if those fit, all do, and none is changed if not.)
        if (const NumFigures f = num_figures(b->data(), t, 0, b->size()); f.count > 0) {
            char one[8];
            for (const double v : {f.min, f.max})
                if (!num_put(one, t, 0, of(v))) return fail("buffer:scale: %g does not fit in %s (copy(\"f64\") makes one it fits in)", of(v), num_name(t));
        }
        char* to = writable(L, "buffer:scale", *b);
        if (!to) return -1;
        for (size_t i = 0, n = b->size(); i < n; ++i) (void)num_put(to, t, i, of(num_at(to, t, i)));
        lua_settop(L, 1);
        return 1;
    }

    // ------------------------------------------------ plots

    static int plot_it(lua_State* L) {
        App& a = app(L);
        if (!a.font_) return fail("blit.plot: not before the window is there (from VimEnter, a command or a key)");
        NumPlot p;
        const bool one = buf_at(L, 1) != nullptr;
        if (!num_plot_at(L, 1, one ? 2 : 0, "blit.plot", &p)) return -1;
        const i64 in_doc = field_int(L, one ? 2 : 1, "doc", 0);
        const u64 id = a.tables().plot_numbers(p.title.empty() ? "plot" : p.title, std::make_unique<NumTable>(std::move(p.cols)), p.x ? 0 : -1, p.markers, static_cast<u64>(std::max<i64>(0, in_doc)));
        if (id != static_cast<u64>(in_doc)) ui(L).docs.emplace_back(id, owner(L));
        lua_pushinteger(L, static_cast<lua_Integer>(id));
        return 1;
    }
};

// A plot's series as Lua gives them (luabuffer.hpp).
namespace {
// The buffer on the stack (taken off it), or evenly spaced numbers ({start =, step =}, `even_too`), a column more.
bool plot_column(lua_State* L, const char* what, const std::string& name, bool even_too, std::vector<NumColumn>* cols) {
    NumColumn c;
    c.name = name;
    if (const LuaBuf* b = buf_at(L, -1)) {
        c.span = b->span();
    } else if (even_too && lua_istable(L, -1)) {
        c.even = true;
        c.name = field_str(L, -1, "name", name.c_str());
        for (const auto& [key, to] : {std::pair{"start", &c.start}, {"step", &c.step}}) {
            const int type = field(L, -1, key);
            if (type == LUA_TNUMBER) *to = lua_tonumber(L, -1);
            else if (type != LUA_TNIL) return fail("%s: x's %s is a number", what, key), false;
            lua_pop(L, 1);
        }
    } else {
        return fail("%s: %s is a %s, and a buffer is wanted (blit.buffer.new(\"f64\", {numbers}))", what, name.c_str(), luaL_typename(L, -1)), false;
    }
    lua_pop(L, 1);
    cols->push_back(std::move(c));
    return true;
}
}  // namespace

bool script::num_plot_at(lua_State* L, int i, int opts, const char* what, NumPlot* out) {
    i = lua_absindex(L, i);
    const bool one = buf_at(L, i) != nullptr;
    if (!one && !lua_istable(L, i)) return fail("%s: a buffer, or {{\"name\", buffer}, ..., x =, title =} is wanted", what), false;
    if (one && opts && !lua_isnoneornil(L, opts) && !lua_istable(L, opts)) return fail("%s: the options are a table", what), false;
    if (!one) opts = i;
    if (opts && lua_istable(L, opts)) {
        out->title = field_str(L, opts, "title");
        out->markers = field_bool(L, opts, "markers", false);
        if (field(L, opts, "x") != LUA_TNIL) {
            if (!plot_column(L, what, "x", true, &out->cols)) return false;
            out->x = true;
        } else {
            lua_pop(L, 1);
        }
    }
    if (one) {
        lua_pushvalue(L, i);
        return plot_column(L, what, "value", false, &out->cols);
    }
    const i64 n = static_cast<i64>(lua_rawlen(L, i));
    if (n < 1 || n > kMostSeries) return fail("%s: from 1 to %d series are wanted, and there are %lld", what, static_cast<int>(kMostSeries), static_cast<long long>(n)), false;
    for (i64 k = 1; k <= n; ++k) {
        std::string name = n == 1 ? "value" : "series " + std::to_string(k);
        lua_rawgeti(L, i, k);
        if (lua_istable(L, -1)) {
            lua_rawgeti(L, -1, 1);
            if (is_str(L, -1)) name = std::string(str_at(L, -1));
            lua_pop(L, 1);
            lua_rawgeti(L, -1, 2);
            lua_remove(L, -2);
        }
        if (!plot_column(L, what, name, false, &out->cols)) return false;
    }
    return true;
}

namespace {
using Api = ScriptApi::Area<BufferLua>;
const luaL_Reg kBuffer[] = {{"new", api<Api::make>}, {"read", api<Api::read>}, {nullptr, nullptr}};
const luaL_Reg kMethods[] = {{"__gc", api<Api::gc>},       {"__len", api<Api::len>},   {"__tostring", api<Api::text>}, {"__index", api<Api::index>},
                             {"__newindex", api<Api::newindex>}, {"type", api<Api::type>},   {"push", api<Api::push>},       {"fill", api<Api::fill>},
                             {"slice", api<Api::slice>},   {"copy", api<Api::copy>},   {"bytes", api<Api::bytes>},     {"table", api<Api::table>},
                             {"stats", api<Api::stats>},   {"scale", api<Api::scale>}, {nullptr, nullptr}};

const LuaDocs kBufferDocs{
    "Many numbers in little memory ([Buffers of numbers and plots](plugins.md#buffers-of-numbers-and-plots)).",
    {
        {"new", "fun(type: blit.NumType, of: integer|number[]|string|blit.Buffer): blit.Buffer",
         "Makes a buffer: so many zeros, a list's numbers, a text's bytes, or another buffer's numbers."},
        {"read", "fun(path: string, type: blit.NumType, opts?: { offset?: integer, count?: integer }): blit.Buffer?, string?",
         "Reads a file's numbers, from `offset` bytes in, `count` of them, or gives nil and why."},
    },
    R"lua(---@alias blit.NumType "f64"|"f32"|"i8"|"i16"|"i32"|"i64"|"u8"|"u16"|"u32"|"u64"

---@class blit.Buffer
---@field [integer] number
---@operator len: integer
---@field type fun(self): blit.NumType Gives its numbers' type.
---@field push fun(self, ...: number|number[]|blit.Buffer): blit.Buffer Puts numbers at the end.
---@field fill fun(self, value: number, from?: integer, to?: integer): blit.Buffer Sets every number, or those from one place to another.
---@field slice fun(self, from?: integer, to?: integer): blit.Buffer Gives some of its places, not a copy: what is written to one is in the other.
---@field copy fun(self, type?: blit.NumType): blit.Buffer Gives one of its own, in another type if one is given.
---@field bytes fun(self): string Gives its numbers as bytes.
---@field table fun(self, from?: integer, to?: integer): number[] Gives its numbers as a list.
---@field scale fun(self, by: number, add?: number): blit.Buffer Multiplies every number, and adds to it.
---@field stats fun(self): { count: integer, min: number, max: number, mean: number, sd: number, sum: number } Works out its figures, what is not a number left out.
)lua"};
}  // namespace

// blit.plot(buffer [, {title =, x =, markers =, doc =}]), or
// blit.plot({{"name", buffer}, ..., x = buffer or {start =, step =}, title =, markers =, doc =})
// -> its tab (a buffer's number; given back as doc, drawn there again)
int ScriptApi::plot(lua_State* L) { return Api::plot_it(L); }

void script::open_buffers(lua_State* L) {
    if (luaL_newmetatable(L, LuaBuf::kName)) luaL_setfuncs(L, kMethods, 0);
    lua_pop(L, 1);
}

BLIT_LUA(buffer, 3300, kBuffer, kBufferDocs)

}  // namespace blit
