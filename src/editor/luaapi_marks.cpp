// blit.marks: what gives the marks (signs, notes, inline text, underlines)
// of the lines on show, asked for those lines only. The marks are asked
// for and drawn by ScriptMarksFeature (src/app/appscriptmarks.cpp).
// (Each area's table: luaapi.hpp, BLIT_LUA.)
#include "luaapi.hpp"

#include "appscriptmarks.hpp"

namespace blit {

namespace {
struct MarksLua;
}  // namespace

template <>
struct ScriptApi::Area<MarksLua> : ScriptApi {
    // blit.marks.add(id, fn or {provide = fn, filetypes =, settle = ms, whole =}); one of the same id is replaced
    static int add(lua_State* L) {
        if (!is_str(L, 1) || str_at(L, 1).empty()) return fail("blit.marks.add: an id is wanted");
        App::ScriptUi& s = ui(L);
        ScriptUi::MarkSource m;
        m.id = std::string(str_at(L, 1));
        if (lua_isfunction(L, 2)) {
            lua_pushvalue(L, 2);
            m.fn = luaL_ref(L, LUA_REGISTRYINDEX);
        } else if (lua_istable(L, 2)) {
            take_fn(L, 2, "provide", s, &m.fn);
            if (field(L, 2, "filetypes") == LUA_TTABLE) m.filetypes = strings_at(L, -1);
            else if (is_str(L, -1)) m.filetypes.emplace_back(str_at(L, -1));
            lua_pop(L, 1);
            m.settle_ms = static_cast<int>(std::clamp<i64>(field_int(L, 2, "settle", 0), 0, 60'000));
            m.whole = field_bool(L, 2, "whole", false);
        }
        if (m.fn == LUA_NOREF) return fail("blit.marks.add: what gives them is a function, or {provide = fn}");
        m.owner = owner(L);
        m.serial = s.next_source++;
        gone(s, m.id);
        s.mark_sources.push_back(std::move(m));
        app(L).dirty_ = true;  // (what is on show is known once it is drawn)
        return 0;
    }

    static bool gone(App::ScriptUi& s, std::string_view id) {
        return std::erase_if(s.mark_sources, [&](ScriptUi::MarkSource& m) {
            if (m.id != id) return false;
            s.unref(m.fn);
            return true;
        }) > 0;
    }

    // blit.marks.remove(id) -> whether there was one
    static int remove(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.marks.remove: an id is wanted");
        const bool was = gone(ui(L), str_at(L, 1));
        if (was) app(L).dirty_ = true;
        lua_pushboolean(L, was);
        return 1;
    }

    // blit.marks.refresh(id or nil: every one, buffer or nil: every one): asked again
    static int refresh(lua_State* L) {
        if (!lua_isnoneornil(L, 1) && !is_str(L, 1)) return fail("blit.marks.refresh: an id is wanted, or nil for every one");
        const Doc* d = lua_isnoneornil(L, 2) ? nullptr : doc_at(L, 2);
        if (!d && !lua_isnoneornil(L, 2)) return fail("blit.marks.refresh: no such buffer");
        app(L).script_marks().refresh(std::string(is_str(L, 1) ? str_at(L, 1) : std::string_view()), d ? d->id : 0);
        return 0;
    }
};

namespace {
using Api = ScriptApi::Area<MarksLua>;
const luaL_Reg kMarks[] = {{"add", api<Api::add>}, {"remove", api<Api::remove>}, {"refresh", api<Api::refresh>}, {nullptr, nullptr}};

const LuaDocs kMarksDocs{
    "Marks worked out for the lines on screen ([Marks for the lines on screen](plugins.md#marks-for-the-lines-on-screen)).",
    {
        {"add", "fun(id: string, of: blit.MarkProvider|{ provide: blit.MarkProvider, filetypes?: string|string[], settle?: integer, whole?: boolean })",
         "Has a function mark the lines that are on show, asked again as they change or others come into view."},
        {"remove", "fun(id: string): boolean",
         "Takes a source of marks away. False when it was not there."},
        {"refresh", "fun(id?: string, buf?: integer)",
         "Asks for the marks again: one source's or all, in one document or every one."},
    },
    R"lua(---@class blit.LineMark: blit.MarkOptions
---@field line integer
---@field col? integer
---@field end_col? integer

---@alias blit.MarkProvider fun(c: { buf: integer, file: string, filetype: string, first: integer, last: integer, lines: string[] }): blit.LineMark[]?
)lua"};
}  // namespace

BLIT_LUA(marks, 1350, kMarks, kMarksDocs)

}  // namespace blit
