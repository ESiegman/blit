// `ui` in the tests of `blit --lua-test` (appheadless.cpp): a plugin's
// picker, panel and snippets tried as they would be used, with no window:
// what the picker offers and shows of the row chosen, a row chosen, what a
// panel's rows are, and a snippet put in and filled in to its end.
#include "luaapi.hpp"

#include <utility>

#include "appplugins.hpp"
#include "appsnippet.hpp"
#include "findbox.hpp"
#include "numplot.hpp"

namespace blit {

namespace {
struct TestLua;
void put_str(lua_State* L, const char* name, const std::string& v) {
    if (v.empty()) return;
    lua_pushlstring(L, v.data(), v.size());
    lua_setfield(L, -2, name);
}
void put_int(lua_State* L, const char* name, i64 v) {
    lua_pushinteger(L, static_cast<lua_Integer>(v));
    lua_setfield(L, -2, name);
}
}  // namespace

template <>
struct ScriptApi::Area<TestLua> : ScriptApi {
    // The picker a script has open, or null.
    static FindBox* open_picker(lua_State* L) {
        App& a = app(L);
        return a.find_open_ && a.find_state().script() && ui(L).pick_fn != LUA_NOREF ? &a.find_state() : nullptr;
    }
    // What a function of the script's said was wrong while blit called it, as this call's own error.
    static bool went_wrong(lua_State* L, u32 errors, const char* what) {
        const ScriptUi& s = ui(L);
        if (s.errors == errors) return false;
        const std::string said = s.messages.empty() ? std::string("a function failed") : s.messages.back();
        fail("%s: %s", what, said.c_str());
        return true;
    }

    // ui.picker() -> { prompt =, rows = {text, ...}, at = the row chosen, preview = { text = | file =, line =, filetype =, note = } }, or nil
    static int picker(lua_State* L) {
        const u32 errors = ui(L).errors;
        if (!open_picker(L)) return lua_pushnil(L), 1;
        app(L).script_preview(true);
        if (went_wrong(L, errors, "the picker's preview")) return -1;
        const FindBox* f = open_picker(L);
        if (!f) return lua_pushnil(L), 1;
        lua_createtable(L, 0, 4);
        put_str(L, "prompt", f->prompt);
        put_int(L, "at", static_cast<i64>(f->sel) + 1);
        lua_createtable(L, static_cast<int>(f->entries.size()), 0);
        for (size_t i = 0; i < f->entries.size(); ++i) {
            lua_pushlstring(L, f->entries[i].name.data(), f->entries[i].name.size());
            lua_rawseti(L, -2, static_cast<lua_Integer>(i) + 1);
        }
        lua_setfield(L, -2, "rows");
        if (const ListPreview* p = f->pv_given.get(); p && (p->given || !p->path.empty() || !p->note.empty())) {
            lua_createtable(L, 0, 4);
            if (p->given) lua_pushlstring(L, p->text.data(), p->text.size()), lua_setfield(L, -2, "text");
            put_str(L, "file", p->path);
            put_str(L, "filetype", p->lang);
            put_str(L, "note", p->note);
            if (p->line >= 0) put_int(L, "line", p->line + 1);
            lua_setfield(L, -2, "preview");
        }
        return 1;
    }

    // ui.command("Name args"): a plugin's own command, as typed after ":" (blit.cmd waits for a window, and gets none here).
    static int command(lua_State* L) {
        if (!is_str(L, 1)) return fail("ui.command: a command line is wanted");
        const std::string line(str_at(L, 1));
        const size_t gap = std::min(line.find(' '), line.size());
        VimRequest q;
        q.kind = VimRequest::kEx;
        q.name = line.substr(0, gap);
        q.arg = line.substr(std::min(gap + 1, line.size()));
        if (q.name.ends_with('!')) q.name.pop_back(), q.force = true;
        const auto c = std::ranges::find(ui(L).commands, q.name, &ScriptUi::Command::name);
        if (c == ui(L).commands.end() || c->fn == LUA_NOREF) return fail("ui.command: no command of a script's \"%s\"", q.name.c_str());
        App& a = app(L);
        const u32 errors = ui(L).errors;
        a.vim_->say({});
        a.script_ex(q);
        if (went_wrong(L, errors, "ui.command")) return -1;
        if (a.vim_->message().starts_with("E4")) return fail("%s", a.vim_->message().c_str());
        return 0;
    }

    // ui.type(text): typed in the picker (its rows are those that match) or the input.
    static int type(lua_State* L) {
        FindBox* f = open_picker(L);
        if (!f) return fail("ui.type: no picker is open");
        if (!is_str(L, 1)) return fail("ui.type: text is wanted");
        f->typed = std::string(str_at(L, 1));
        app(L).find_query();
        return picker(L);
    }

    // ui.move(row): that row chosen, as the arrows would; what ui.picker() gives.
    static int move(lua_State* L) {
        FindBox* f = open_picker(L);
        i64 row = 0;
        if (!f) return fail("ui.move: no picker is open");
        if (!int_at(L, 1, &row) || row < 1 || static_cast<size_t>(row) > f->entries.size()) return fail("ui.move: a row from 1 to %zu is wanted", f->entries.size());
        f->sel = static_cast<u32>(row - 1);
        return picker(L);
    }

    // ui.accept(row): Enter on a row (none: on the one chosen); ui.cancel(): Esc.
    static int accept(lua_State* L) {
        FindBox* f = open_picker(L);
        const u32 errors = ui(L).errors;
        i64 row = 0;
        if (!f) return fail("ui.accept: no picker is open");
        if (!lua_isnoneornil(L, 1)) {
            if (!int_at(L, 1, &row) || row < 1 || static_cast<size_t>(row) > f->entries.size()) return fail("ui.accept: a row from 1 to %zu is wanted", f->entries.size());
            f->sel = static_cast<u32>(row - 1);
        }
        app(L).find_accept();
        return went_wrong(L, errors, "the picker's function") ? -1 : 0;
    }
    static int cancel(lua_State* L) {
        const u32 errors = ui(L).errors;
        if (!open_picker(L)) return fail("ui.cancel: no picker is open");
        app(L).find_close(false);
        return went_wrong(L, errors, "the picker's function") ? -1 : 0;
    }

    // ui.panel(id) -> its rows, rendered now: { {text =, detail =, heading =, plot = {series = {name, ...}, x =, points =, height =}}, ... }
    static int panel(lua_State* L) {
        if (!is_str(L, 1) || !ui(L).panel(str_at(L, 1))) return fail("ui.panel: no panel \"%s\"", is_str(L, 1) ? lua_tostring(L, 1) : luaL_typename(L, 1));
        const std::string id(str_at(L, 1));
        const u32 errors = ui(L).errors;
        app(L).plugins().script_panel_render(id, true);
        if (went_wrong(L, errors, "ui.panel")) return -1;
        const ScriptUi::Panel* p = ui(L).panel(id);
        if (!p) return lua_pushnil(L), 1;
        lua_createtable(L, static_cast<int>(p->rows.size()), 0);
        for (size_t i = 0; i < p->rows.size(); ++i) {
            const ScriptUi::PanelRow& r = p->rows[i];
            if (!r.plot_wrong.empty()) return fail("ui.panel: row %zu: %s", i + 1, r.plot_wrong.c_str());
            lua_createtable(L, 0, 4);
            put_str(L, "text", r.text);
            put_str(L, "detail", r.detail);
            if (r.heading) lua_pushboolean(L, 1), lua_setfield(L, -2, "heading");
            if (r.plot) {
                lua_createtable(L, 0, 4);
                lua_createtable(L, static_cast<int>(r.plot->cols.size()), 0);
                size_t n = 0, points = 0;
                for (size_t k = 0; k < r.plot->cols.size(); ++k) {
                    const NumColumn& c = r.plot->cols[k];
                    if (!c.even) points = std::max(points, c.span.size());
                    if (k == 0 && r.plot->x) continue;
                    lua_pushlstring(L, c.name.data(), c.name.size());
                    lua_rawseti(L, -2, static_cast<lua_Integer>(++n));
                }
                lua_setfield(L, -2, "series");
                if (r.plot->x) put_str(L, "x", r.plot->cols.front().name);
                put_int(L, "points", static_cast<i64>(points));
                put_int(L, "height", r.plot_lines);
                lua_setfield(L, -2, "plot");
            }
            lua_rawseti(L, -2, static_cast<lua_Integer>(i) + 1);
        }
        return 1;
    }

    // ui.open(id, row): Enter on a panel's row (from 1).
    static int open(lua_State* L) {
        i64 row = 0;
        ScriptUi::Panel* p = is_str(L, 1) ? ui(L).panel(str_at(L, 1)) : nullptr;
        if (!p) return fail("ui.open: a panel's id is wanted");
        if (!int_at(L, 2, &row) || row < 1 || static_cast<size_t>(row) > p->rows.size()) return fail("ui.open: a row from 1 to %zu is wanted", p->rows.size());
        const u32 errors = ui(L).errors;
        app(L).plugins().script_panel_pick(std::string(str_at(L, 1)), static_cast<u32>(row - 1), 1);
        return went_wrong(L, errors, "ui.open") ? -1 : 0;
    }

    // ui.snippet(trigger, {text, ...}, {filetype =, file =, before =}) -> the
    // file's text once the snippet has been gone through, the texts typed at
    // the stops in the order Tab comes to them (false: what is there kept).
    static int snippet(lua_State* L) {
        if (!is_str(L, 1)) return fail("ui.snippet: a trigger is wanted");
        App& a = app(L);
        const std::string trigger(str_at(L, 1)), lang = field_str(L, 3, "filetype"), before = field_str(L, 3, "before");
        const ScriptUi::OwnSnippet* s = nullptr;
        for (const ScriptUi::OwnSnippet& x : ui(L).snippets)
            if (x.trigger == trigger && (x.langs.empty() || std::ranges::find(x.langs, lang) != x.langs.end())) s = &x;
        if (!s) return fail("ui.snippet: no snippet \"%s\"%s%s", trigger.c_str(), lang.empty() ? "" : " for ", lang.c_str());
        const u64 id = s->id;
        const std::string body = s->body;
        std::vector<std::pair<bool, std::string>> texts;
        if (lua_istable(L, 2))
            for (lua_Unsigned i = 1, n = lua_rawlen(L, 2); i <= n; ++i) {
                lua_rawgeti(L, 2, static_cast<lua_Integer>(i));
                texts.emplace_back(is_str(L, -1), is_str(L, -1) ? std::string(str_at(L, -1)) : std::string());
                lua_pop(L, 1);
            }
        // (In a tab's document of its own kind for as long as it takes, what was there put back.)
        Doc& d = *a.pane_->doc;
        const u64 doc = d.id;
        const std::string was = d.ed.buf.text(0, d.ed.buf.size()), was_path = d.ed.path, was_lang = d.lang;
        d.ed.open_bytes({}, before + trigger);
        d.ed.path = field_str(L, 3, "file");
        d.lang = lang;
        d.ed.move_to(d.ed.buf.size(), false);
        const u32 errors = ui(L).errors;
        SnippetsFeature& f = a.snippets();
        f.end();
        // (Vim's modes off for it: they are the same stops, and Vim needs a window.)
        const bool was_modal = std::exchange(a.cfg_.modal, false);
        f.expand(body, before.size(), before.size() + trigger.size(), {}, id);
        for (size_t i = 0; i < 1000 && f.live(); ++i) f.step(i < texts.size() && texts[i].first ? &texts[i].second : nullptr);
        a.cfg_.modal = was_modal;
        std::string out;
        if (Doc* now = a.find_doc(doc)) {
            out = now->ed.buf.text(0, now->ed.buf.size());
            f.end();
            now->ed.open_bytes({}, was);
            now->ed.path = was_path;
            now->lang = was_lang;
        }
        if (went_wrong(L, errors, "ui.snippet")) return -1;
        lua_pushlstring(L, out.data(), out.size());
        return 1;
    }
};

void ScriptApi::push_test_ui(lua_State* L) {
    using Api = ScriptApi::Area<TestLua>;
    static const luaL_Reg kUi[] = {{"command", api<Api::command>}, {"picker", api<Api::picker>}, {"type", api<Api::type>},   {"move", api<Api::move>}, {"accept", api<Api::accept>},   {"cancel", api<Api::cancel>},
                                   {"panel", api<Api::panel>},   {"open", api<Api::open>}, {"snippet", api<Api::snippet>}, {nullptr, nullptr}};
    luaL_newlib(L, kUi);
}

}  // namespace blit
