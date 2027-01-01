// blit.layout, blit.pane, blit.doc, blit.tree, blit.theme, blit.workspace,
// blit.perspective and blit.profile: the window's layout and splits, a
// plugin's documents, the file tree, the theme, workspaces and their
// perspectives (layouts by name), and theme and font profiles.
// (Each area's table: luaapi.hpp, BLIT_LUA.)
#include "luaapi.hpp"

#include "appplugins.hpp"
#include "appscriptdocs.hpp"
#include "overrides.hpp"
#include "paths.hpp"
#include "scriptdoc.hpp"
#include "workspacefile.hpp"

namespace blit {

namespace {
struct LayoutLua;
}  // namespace

template <>
struct ScriptApi::Area<LayoutLua> : ScriptApi {
    // blit.pane.zoom(n) -> n: the split with the keyboard drawn n points
    // larger than the window's text (smaller, below 0; 0: the window's size
    // again); blit.pane.zoom() -> its zoom, unchanged.
    static int pane_zoom(lua_State* L) {
        App& a = app(L);
        if (!a.pane_) return fail("blit.pane.zoom: there is no split");
        if (!lua_isnoneornil(L, 1)) {
            i64 n = 0;
            if (!int_at(L, 1, &n)) return fail("blit.pane.zoom: a whole number of points is wanted (0: the window's size)");
            a.pane_zoom(*a.pane_, static_cast<int>(std::clamp<i64>(n, -1000, 1000)));
        }
        lua_pushinteger(L, a.pane_->zoom);
        return 1;
    }

    // blit.pane.get() -> {zoom = points more than the window's, size = its
    // points, cell = {w =, h =} in pixels, maximized = whether it has the
    // window, locked = false or {width =, height =} in cells (false where
    // that one is not)}: the split with the keyboard.
    static int pane_get(lua_State* L) {
        App& a = app(L);
        if (!a.pane_) return fail("blit.pane.get: there is no split");
        const Font& f = a.pane_font(*a.pane_);
        lua_createtable(L, 0, 5);
        lua_pushinteger(L, a.pane_->zoom);
        lua_setfield(L, -2, "zoom");
        lua_pushnumber(L, a.pane_->font ? a.pane_pt(*a.pane_) : a.pt_);
        lua_setfield(L, -2, "size");
        lua_createtable(L, 0, 2);
        lua_pushinteger(L, f.cell_w());
        lua_setfield(L, -2, "w");
        lua_pushinteger(L, f.cell_h());
        lua_setfield(L, -2, "h");
        lua_setfield(L, -2, "cell");
        lua_pushboolean(L, a.maximized_in(a.pane_->win) == a.pane_);
        lua_setfield(L, -2, "maximized");
        const SplitLock& lock = a.pane_->lock;
        if (lock.any()) {
            lua_createtable(L, 0, 2);
            for (const auto& [name, cells] : {std::pair{"width", lock.cols}, {"height", lock.rows}}) {
                if (cells > 0) lua_pushnumber(L, static_cast<lua_Number>(cells));
                else lua_pushboolean(L, false);
                lua_setfield(L, -2, name);
            }
        } else {
            lua_pushboolean(L, false);
        }
        lua_setfield(L, -2, "locked");
        return 1;
    }

    // blit.pane.maximize(on) -> whether it is: the split with the keyboard
    // over the whole split area, or every split again (nothing: the other).
    static int pane_maximize(lua_State* L) {
        App& a = app(L);
        if (!a.pane_) return fail("blit.pane.maximize: there is no split");
        if (!lua_isnoneornil(L, 1) && !lua_isboolean(L, 1)) return fail("blit.pane.maximize: true, false or nothing is wanted");
        a.split_maximize(lua_isnoneornil(L, 1) ? -1 : lua_toboolean(L, 1));
        lua_pushboolean(L, a.maximized_in(a.pane_->win) == a.pane_);
        return 1;
    }

    // blit.pane.lock(what) -> whether anything is locked: "width", "height"
    // or "both" of the split with the keyboard kept at the size it has;
    // false: let go; nothing: as the command does.
    static int pane_lock(lua_State* L) {
        App& a = app(L);
        if (!a.pane_) return fail("blit.pane.lock: there is no split");
        const int all = App::kLockWidth | App::kLockHeight;
        const std::string_view what = is_str(L, 1) ? str_at(L, 1) : std::string_view();
        if (lua_isnoneornil(L, 1)) a.split_lock_toggle();
        else if (lua_isboolean(L, 1) && !lua_toboolean(L, 1)) a.split_lock(all, 0);
        else if (what == "width") a.split_lock(App::kLockWidth, 1);
        else if (what == "height") a.split_lock(App::kLockHeight, 1);
        else if (what == "both") a.split_lock(all, 1);
        else return fail("blit.pane.lock: \"width\", \"height\", \"both\", false or nothing is wanted");
        lua_pushboolean(L, a.pane_->lock.any());
        return 1;
    }

    // ------------------------------------------------ documents
    // blit.doc._new({name =, lines = or text =, readonly =, where =, filetype =, focus =}) -> buffer
    static int doc_new(lua_State* L) {
        if (!lua_isnoneornil(L, 1) && !lua_istable(L, 1)) return fail("blit.doc.new: {name =, lines =, where =} is wanted");
        App& a = app(L);
        if (!a.font_) return fail("blit.doc.new: not before the window is there (from VimEnter, a command or a key)");
        const std::string where = field_str(L, 1, "where", "tab");
        if (where != "tab" && where != "right" && where != "below" && where != "bottom") return fail("blit.doc.new: where is \"tab\", \"right\", \"below\" or \"bottom\"");
        std::string text = field_str(L, 1, "text");
        if (field(L, 1, "lines") == LUA_TTABLE) {
            for (const std::string& line : strings_at(L, -1)) text += line + "\n";
            if (!text.empty()) text.pop_back();
        }
        lua_pop(L, 1);
        bool read_only = true, focus = true;
        if (field(L, 1, "readonly") != LUA_TNIL) read_only = lua_toboolean(L, -1);
        lua_pop(L, 1);
        if (field(L, 1, "focus") != LUA_TNIL) focus = lua_toboolean(L, -1);
        lua_pop(L, 1);
        const u64 id = a.plugins().script_doc_open(field_str(L, 1, "name", "untitled"), text, read_only, where, field_str(L, 1, "filetype"), focus);
        if (!id) return fail("blit.doc.new: there was no room for it");
        ui(L).docs.emplace_back(id, owner(L));
        lua_pushinteger(L, static_cast<lua_Integer>(id));
        return 1;
    }

    // blit.doc.show(buffer, {focus =}) -> whether it is open
    static int doc_show(lua_State* L) {
        Doc* d = doc_at(L, 1);
        if (!d) return fail("blit.doc.show: no such buffer");
        bool focus = true;
        if (lua_istable(L, 2) && field(L, 2, "focus") != LUA_TNIL) focus = lua_toboolean(L, -1);
        lua_pushboolean(L, app(L).plugins().script_doc_show(d->id, focus));
        return 1;
    }

    // blit.doc.is_open(buffer)
    static int doc_is_open(lua_State* L) {
        i64 id = 0;
        lua_pushboolean(L, int_at(L, 1, &id) && id > 0 && app(L).find_doc(static_cast<u64>(id)) != nullptr);
        return 1;
    }

    // blit.doc.provide(name, {load = fn(c), save = fn(c), refresh = fn(c), filetype =}): the documents of lua://NAME/...
    static int doc_provide(lua_State* L) {
        if (!is_str(L, 1) || !script_address_name(str_at(L, 1))) return fail("blit.doc.provide: a name is wanted: letters, digits, - _ and .");
        App::ScriptUi& s = ui(L);
        ScriptUi::DocSource d;
        d.name = std::string(str_at(L, 1));
        if (lua_isfunction(L, 2)) {
            lua_pushvalue(L, 2);
            d.load = luaL_ref(L, LUA_REGISTRYINDEX);
        } else if (lua_istable(L, 2)) {
            take_fn(L, 2, "load", s, &d.load);
            take_fn(L, 2, "save", s, &d.save);
            take_fn(L, 2, "refresh", s, &d.refresh);
            d.filetype = field_str(L, 2, "filetype");
        }
        if (d.load == LUA_NOREF) {
            s.unref(d.save), s.unref(d.refresh);
            return fail("blit.doc.provide: {load = function(c) ... end} is wanted");
        }
        d.owner = owner(L);
        d.serial = s.next_source++;
        setups::put(s.doc_sources, who(L), std::move(d), true);
        post_wake(Wake::kScript);  // (its documents already open are asked for)
        return 0;
    }

    // blit.doc.unprovide(name) -> whether there was one
    static int doc_unprovide(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.doc.unprovide: a name is wanted");
        const std::string_view name = str_at(L, 1);
        lua_pushboolean(L, setups::take_out(ui(L).doc_sources, who(L), [&](const ScriptUi::DocSource& d) { return d.name == name; }, true));
        return 1;
    }

    // blit.doc.refresh(buffer) -> whether it is one of a provider's, and is asked for again
    static int doc_refresh(lua_State* L) {
        Doc* d = doc_at(L, 1);
        if (!d) return fail("blit.doc.refresh: no such buffer");
        lua_pushboolean(L, app(L).script_docs().refresh(d->id, false));
        return 1;
    }

    // blit.doc.address(buffer) -> "lua://NAME/...", or nil: not one of a provider's
    static int doc_address(lua_State* L) {
        Doc* d = doc_at(L, 1);
        if (!d) return fail("blit.doc.address: no such buffer");
        if (d->given.empty()) lua_pushnil(L);
        else lua_pushlstring(L, d->given.data(), d->given.size());
        return 1;
    }

    // ------------------------------------------------ the layout
    static constexpr const char* kRightTools[] = {"", "outline", "history", "messages"};

    // blit.layout.get() -> {panel = {open =, tab =, width =}, right = tool or false, dock = shown, splits = n}
    static int layout_get(lua_State* L) {
        App& a = app(L);
        lua_createtable(L, 0, 4);
        lua_createtable(L, 0, 3);
        lua_pushboolean(L, a.panel_is_open());
        lua_setfield(L, -2, "open");
        const u32 tab = a.panel_tab();
        if (!a.panel_script_id_.empty()) lua_pushlstring(L, a.panel_script_id_.data(), a.panel_script_id_.size());
        else {  // (a tab's name, as its area's BLIT_PANEL gives it, in lower case)
            std::string name = a.panel_tab_name(tab);
            std::ranges::transform(name, name.begin(), [](char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); });
            lua_pushstring(L, name.empty() ? "files" : name.c_str());
        }
        lua_setfield(L, -2, "tab");
        lua_pushinteger(L, a.cfg_.panel_width);
        lua_setfield(L, -2, "width");
        lua_setfield(L, -2, "panel");
        const int tool = a.right_tool();
        if (tool == App::kRightScript) lua_pushlstring(L, a.right_script_id_.data(), a.right_script_id_.size());
        else if (tool > 0 && tool < static_cast<int>(std::size(kRightTools))) lua_pushstring(L, kRightTools[tool]);
        else lua_pushboolean(L, false);
        lua_setfield(L, -2, "right");
        lua_pushboolean(L, a.dock_pane() != nullptr);
        lua_setfield(L, -2, "dock");
        lua_pushinteger(L, static_cast<lua_Integer>(a.panes_.size() - (a.dock_pane() ? 1 : 0)));
        lua_setfield(L, -2, "splits");
        return 1;
    }

    // blit.layout.set({panel = true, false or a tab ("files", "git", a plugin's panel), width = columns,
    //                  right = "outline", "history", "messages", a plugin's panel or false, dock = true or false})
    static int layout_set(lua_State* L) {
        if (!lua_istable(L, 1)) return fail("blit.layout.set: {panel =, right =, dock =} is wanted");
        App& a = app(L);
        App::ScriptUi& s = ui(L);
        Pane* const keys = a.pane_;
        if (field(L, 1, "width") != LUA_TNIL) {
            i64 cols = 0;
            if (!int_at(L, -1, &cols) || cols < 12 || cols > 200) return fail("blit.layout.set: width is a number of columns, 12 to 200");
            a.cfg_.panel_width = static_cast<int>(cols);
            a.dirty_ = true;
        }
        lua_pop(L, 1);
        const int panel = field(L, 1, "panel");
        if (panel == LUA_TBOOLEAN) {
            if (lua_toboolean(L, -1) != a.panel_is_open()) a.panel_toggle();
        } else if (panel == LUA_TSTRING) {
            const std::string_view tab = str_at(L, -1);
            if (const int t = a.panel_tab_numbered(tab, true); t >= 0) a.panel_show_tab(static_cast<u32>(t));
            else if (const ScriptUi::Panel* p = s.panel(std::string(tab)); p && !p->right) a.panel_open_script(p->id, false);
            else return fail("blit.layout.set: no tab \"%s\" in the side panel", std::string(tab).c_str());
        } else if (panel != LUA_TNIL) {
            return fail("blit.layout.set: panel is true, false or a tab's name");
        }
        lua_pop(L, 1);
        const int right = field(L, 1, "right");
        if (right == LUA_TBOOLEAN && !lua_toboolean(L, -1)) {
            a.right_close();
        } else if (right == LUA_TSTRING) {
            const std::string_view tool = str_at(L, -1);
            int t = 1;
            while (t < static_cast<int>(std::size(kRightTools)) && tool != kRightTools[t]) ++t;
            if (t < static_cast<int>(std::size(kRightTools))) {
                if (a.right_tool() != t) a.right_toggle(t);
            } else if (const ScriptUi::Panel* p = s.panel(std::string(tool)); p && p->right) {
                a.right_show_script(p->id);
            } else {
                return fail("blit.layout.set: no tool \"%s\" on the right", std::string(tool).c_str());
            }
        } else if (right != LUA_TNIL) {
            return fail("blit.layout.set: right is false or a tool's name");
        }
        lua_pop(L, 1);
        if (field(L, 1, "dock") == LUA_TBOOLEAN) {
            const bool on = lua_toboolean(L, -1);
            if (!on) a.dock_hide();
            else if (!a.dock_pane()) {
                if (a.dock_hidden()) a.dock_show(keys);
                else a.term_toggle();  // (nothing in it yet: a terminal)
                if (std::ranges::any_of(a.panes_, [&](const std::unique_ptr<Pane>& p) { return p.get() == keys; })) a.focus_pane(keys);
            }
        }
        lua_pop(L, 1);
        a.dirty_ = true;
        return 0;
    }

    static int layout_equalize(lua_State* L) {
        app(L).splits_equal();
        return 0;
    }

    // blit.layout.undo(), blit.layout.redo() -> whether there was a step to go over
    static int layout_undo(lua_State* L) { return layout_step(L, false); }
    static int layout_redo(lua_State* L) { return layout_step(L, true); }
    static int layout_step(lua_State* L, bool redo) {
        App& a = app(L);
        a.layout_tick();  // (what the script changed just now: a step too)
        const auto [undos, redos] = a.layout_steps();
        if (redo ? redos : undos) a.layout_step(redo);
        lua_pushboolean(L, (redo ? redos : undos) > 0);
        return 1;
    }

    static void push_names(lua_State* L, const std::vector<std::string>& names) {
        lua_createtable(L, static_cast<int>(names.size()), 0);
        for (size_t i = 0; i < names.size(); ++i) {
            lua_pushlstring(L, names[i].data(), names[i].size());
            lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
        }
    }

    // A Lua value as a setting's: true, a number, a string, a list of strings.
    static bool value_at(lua_State* L, int i, ConfigValue* v) {
        *v = ConfigValue{};
        switch (lua_type(L, i)) {
            case LUA_TBOOLEAN: v->kind = ConfigValue::kBool, v->flag = lua_toboolean(L, i); return true;
            case LUA_TNUMBER: v->kind = ConfigValue::kNumber, v->number = lua_tonumber(L, i); return true;
            case LUA_TSTRING: v->kind = ConfigValue::kText, v->text = std::string(str_at(L, i)); return true;
            case LUA_TTABLE: {
                v->kind = ConfigValue::kList;
                const lua_Unsigned n = lua_rawlen(L, i);
                for (lua_Unsigned k = 1; k <= n; ++k) {
                    const bool ok = lua_rawgeti(L, i, static_cast<lua_Integer>(k)) == LUA_TSTRING;
                    if (ok) v->list.emplace_back(str_at(L, -1));
                    lua_pop(L, 1);
                    if (!ok) return false;
                }
                return true;
            }
            default: return false;
        }
    }

    // Perspectives, the workspace's layouts by name: kept (the splits, their
    // files, the side panel and the dock), put in place, the names, deleted.
    // (blit.layout.save and the rest are the same, by their names of before.)
    static int layout_save(lua_State* L) {
        lua_pushboolean(L, app(L).perspective_save(std::string(str_at(L, 1))));
        return 1;
    }

    static int layout_restore(lua_State* L) {
        lua_pushboolean(L, app(L).perspective_restore(std::string(str_at(L, 1))));
        return 1;
    }

    static int layout_names(lua_State* L) {
        push_names(L, app(L).perspective_names());
        return 1;
    }

    static int layout_delete(lua_State* L) {
        lua_pushboolean(L, app(L).perspective_delete(std::string(str_at(L, 1))));
        return 1;
    }

    // blit.perspective.current() -> the name of the one last put in place or kept, or nil.
    static int perspective_current(lua_State* L) {
        const std::string& p = app(L).perspective_;
        if (p.empty()) lua_pushnil(L);
        else lua_pushlstring(L, p.data(), p.size());
        return 1;
    }

    // ------------------------------------------------ workspaces
    // blit.workspace.current() -> {name = (nil: the folder's own), shown =,
    // root =, folders = {...}, perspective =, settings = {key = value}}.
    static int workspace_current(lua_State* L) {
        App& a = app(L);
        WorkspaceFile w;
        a.workspace_read(&w);
        lua_createtable(L, 0, 6);
        if (!a.workspace_name_.empty()) {
            lua_pushlstring(L, a.workspace_name_.data(), a.workspace_name_.size());
            lua_setfield(L, -2, "name");
        }
        const std::string shown = a.workspace_shown();
        lua_pushlstring(L, shown.data(), shown.size());
        lua_setfield(L, -2, "shown");
        lua_pushlstring(L, a.workspace_root_.data(), a.workspace_root_.size());
        lua_setfield(L, -2, "root");
        std::vector<std::string> folders;
        if (!a.workspace_root_.empty()) folders.push_back(a.workspace_root_);
        for (const std::string& f : a.panel_extras()) folders.push_back(f);
        push_names(L, folders);
        lua_setfield(L, -2, "folders");
        if (!a.perspective_.empty()) {
            lua_pushlstring(L, a.perspective_.data(), a.perspective_.size());
            lua_setfield(L, -2, "perspective");
        }
        lua_createtable(L, 0, static_cast<int>(w.settings.size()));
        for (const WorkspaceFile::Setting& st : w.settings) {
            push_value(L, st.value);
            lua_setfield(L, -2, st.key.c_str());
        }
        lua_setfield(L, -2, "settings");
        return 1;
    }

    static int workspace_list(lua_State* L) {
        push_names(L, app(L).workspace_names());
        return 1;
    }

    static int workspace_save(lua_State* L) {
        lua_pushboolean(L, app(L).workspace_save(std::string(str_at(L, 1))));
        return 1;
    }

    static int workspace_open(lua_State* L) {
        lua_pushboolean(L, app(L).workspace_open(std::string(str_at(L, 1))));
        return 1;
    }

    static int workspace_delete(lua_State* L) {
        lua_pushboolean(L, app(L).workspace_delete(std::string(str_at(L, 1))));
        return 1;
    }

    // blit.workspace.set(key, value): one of the workspace's own settings
    // (nil: taken out), over overrides.conf's.
    static int workspace_set(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.workspace.set: a setting's name is a string");
        ConfigValue v;
        const bool none = lua_isnoneornil(L, 2);
        if (!none && !value_at(L, 2, &v)) return fail("blit.workspace.set: a setting is true or false, a number, a string or a list of strings");
        if (const std::string wrong = app(L).workspace_set(std::string(str_at(L, 1)), none ? nullptr : &v); !wrong.empty()) return fail("blit.workspace.set: %s", wrong.c_str());
        return 0;
    }

    // ------------------------------------------------ profiles
    // blit.profile{ name =, monitor =, from =, to =, days =, set = {...} }
    // (blit.profile.add): a theme and font profile (appprofiles.cpp).
    static int profile_add(lua_State* L) {
        if (!lua_istable(L, 1)) return fail("blit.profile: a table, { name = \"night\", from = \"20:00\", to = \"07:00\", set = { [\"theme.dark\"] = \"...\" } }");
        SettingsProfile p;
        p.name = field_str(L, 1, "name");
        p.monitor = field_str(L, 1, "monitor");
        p.where = where_of(L);
        for (const char* f : {"from", "to"}) {
            const std::string t = field_str(L, 1, f);
            if (t.empty()) continue;
            const int m = clock_parse(t);
            if (m < 0) return fail("blit.profile: %s is a time of day, \"20:00\"", f);
            (std::string_view(f) == "from" ? p.from : p.to) = m;
        }
        lua_getfield(L, 1, "days");
        if (!lua_isnil(L, -1)) {
            std::vector<std::string> words;
            if (is_str(L, -1)) words.emplace_back(str_at(L, -1));
            else if (lua_istable(L, -1)) words = strings_at(L, lua_absindex(L, -1));
            std::string why;
            if (words.empty() || !days_parse(words, &p.days, &why)) {
                lua_pop(L, 1);
                return fail("blit.profile: %s", why.empty() ? "days is { \"mon\", \"fri\" }, \"weekdays\" or \"weekends\"" : why.c_str());
            }
        }
        lua_pop(L, 1);
        // What it sets: { ["font.size"] = 15 } or { font = { size = 15 } }.
        lua_getfield(L, 1, "set");
        const int set = lua_absindex(L, -1);
        if (!lua_istable(L, set)) {
            lua_pop(L, 1);
            return fail("blit.profile: set is a table of settings, { [\"theme.dark\"] = \"...\" }");
        }
        std::vector<std::pair<std::string, int>> todo;
        std::string bad;
        auto walk = [&](auto&& self, const std::string& prefix, int t, int depth) -> void {
            if (depth > 8) return;
            lua_pushnil(L);
            while (lua_next(L, t)) {
                if (lua_type(L, -2) == LUA_TSTRING) {
                    const std::string key = (prefix.empty() ? "" : prefix + ".") + std::string(lua_tostring(L, -2));
                    const bool table = lua_istable(L, -1);
                    const bool list = table && lua_rawgeti(L, -1, 1) != LUA_TNIL;
                    if (table) lua_pop(L, 1);
                    if (table && !list) {
                        self(self, key, lua_absindex(L, -1), depth + 1);
                    } else {
                        std::string text;
                        if (!toml_of(L, -1, &text)) bad = key + ": a setting is true or false, a number, a string or a list of strings";
                        else p.set.push_back({key, text, p.where});
                    }
                }
                lua_pop(L, 1);
            }
        };
        walk(walk, "", set, 0);
        lua_pop(L, 1);
        if (!bad.empty()) return fail("blit.profile: %s", bad.c_str());
        ui(L).setting_by = setting_setup(L);
        if (const std::string wrong = app(L).profile_add(std::move(p)); !wrong.empty()) return fail("blit.profile: %s", wrong.c_str());
        return 0;
    }

    // blit.profile.active() -> the names of those that apply now, in order.
    static int profile_active(lua_State* L) {
        app(L).profiles_check();
        push_names(L, app(L).profiles_active_);
        return 1;
    }

    // blit.profile.list() -> {{name =, monitor =, from =, to =, where =, active =}, ...}
    static int profile_list(lua_State* L) {
        App& a = app(L);
        a.profiles_check();
        const std::vector<SettingsProfile> all = a.profiles_all();
        lua_createtable(L, static_cast<int>(all.size()), 0);
        for (size_t i = 0; i < all.size(); ++i) {
            const SettingsProfile& p = all[i];
            lua_createtable(L, 0, 6);
            lua_pushlstring(L, p.name.data(), p.name.size());
            lua_setfield(L, -2, "name");
            if (!p.monitor.empty()) lua_pushlstring(L, p.monitor.data(), p.monitor.size()), lua_setfield(L, -2, "monitor");
            if (p.from >= 0) lua_pushstring(L, clock_format(p.from).c_str()), lua_setfield(L, -2, "from");
            if (p.to >= 0) lua_pushstring(L, clock_format(p.to).c_str()), lua_setfield(L, -2, "to");
            lua_pushlstring(L, p.where.data(), p.where.size());
            lua_setfield(L, -2, "where");
            lua_pushboolean(L, std::ranges::find(a.profiles_active_, p.name) != a.profiles_active_.end());
            lua_setfield(L, -2, "active");
            lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
        }
        return 1;
    }

    // blit.profile.display() -> the name of the display the focused window is on ("" none).
    static int profile_display(lua_State* L) {
        const std::string d = app(L).profile_display();
        lua_pushlstring(L, d.data(), d.size());
        return 1;
    }

    // ------------------------------------------------ the file tree
    // A path as the tree is to find it: whole (its real path, when there is
    // one), or as given if it is from the tree's folder (whichever that is).
    static std::string tree_path(lua_State* L, int i) {
        std::string path(str_at(L, i));
        path = from_tilde(path);
        while (path.starts_with("./")) path.erase(0, 2);
        while (path.size() > 1 && path.back() == '/') path.pop_back();
        if (char buf[PATH_MAX]; !path.empty() && path[0] == '/' && ::realpath(path.c_str(), buf)) path = buf;
        return path;
    }

    // A path's decoration about to go for one of `by`'s, or for none: a lower
    // owner's is kept under a setup's. False: a higher setup's, left there.
    static bool deco_take(App::ScriptUi& s, const std::string& path, const std::string& by) {
        const int mine = s.rank(by);
        std::erase_if(s.tree_under, [&](const ScriptUi::DecoUnder& u) { return u.path == path && u.deco.owner == by; });
        const auto it = s.tree_decos.find(path);
        if (it == s.tree_decos.end() || it->second.owner == by) return true;
        if (s.rank(it->second.owner) > mine) return false;
        if (mine > 0) s.tree_under.push_back({path, by, it->second});
        return true;
    }

    // blit.tree.decorate(path, {text =, ink =, name_ink =}), or (path, nil) to take it away
    static int tree_decorate(lua_State* L) {
        if (!is_str(L, 1) || str_at(L, 1).empty()) return fail("blit.tree.decorate: a path is wanted");
        App::ScriptUi& s = ui(L);
        const std::string path = tree_path(L, 1);
        if (lua_isnoneornil(L, 2)) {
            if (!deco_take(s, path, owner(L))) return 0;
            if (s.tree_decos.erase(path)) ++s.tree_gen, app(L).dirty_ = true;
            return 0;
        }
        if (!lua_istable(L, 2)) return fail("blit.tree.decorate: {text =, ink =, name_ink =} is wanted");
        App::ScriptTreeDeco d;
        d.owner = owner(L);
        d.text = field_str(L, 2, "text");
        const std::string ink = field_str(L, 2, "ink", "muted"), name_ink = field_str(L, 2, "name_ink");
        std::tie(d.ink, d.style) = ink_style_named(ink);
        if (!d.ink && !d.style && ink != "text") return fail("blit.tree.decorate: unknown ink \"%s\"", ink.c_str());
        if (!name_ink.empty()) {
            d.name = true;
            std::tie(d.name_ink, d.name_style) = ink_style_named(name_ink);
            if (!d.name_ink && !d.name_style && name_ink != "text") return fail("blit.tree.decorate: unknown ink \"%s\"", name_ink.c_str());
        }
        if (!deco_take(s, path, d.owner)) {  // (a higher setup's is there: under it)
            const std::string by = s.tree_decos[path].owner;
            s.tree_under.push_back({path, by, std::move(d)});
            return 0;
        }
        s.tree_decos[path] = std::move(d);
        ++s.tree_gen;
        app(L).dirty_ = true;
        return 0;
    }

    // blit.tree.clear(): the caller's decorations, all of them
    static int tree_clear(lua_State* L) {
        App::ScriptUi& s = ui(L);
        const std::string me = owner(L);
        if (std::erase_if(s.tree_decos, [&](const auto& kv) { return kv.second.owner == me; })) ++s.tree_gen, app(L).dirty_ = true;
        return 0;
    }

    static int tree_root(lua_State* L) {
        const std::string* root = app(L).panel_root();
        if (root) lua_pushlstring(L, root->data(), root->size());
        else lua_pushnil(L);
        return 1;
    }

    static int tree_selected(lua_State* L) {
        const std::string sel = app(L).panel_selected();
        if (sel.empty()) lua_pushnil(L);
        else lua_pushlstring(L, sel.data(), sel.size());
        return 1;
    }

    static int tree_refresh(lua_State* L) {
        app(L).panel_refresh();
        return 0;
    }

    // ------------------------------------------------ the theme
    // Where a setting was made: the first place on the stack that is Lua's.
    static std::string where_of(lua_State* L) {
        lua_Debug ar;
        for (int level = 1; lua_getstack(L, level, &ar); ++level) {
            lua_getinfo(L, "Sl", &ar);
            if (ar.currentline > 0 && !(ar.source && std::string_view(ar.source) == "=blit"))  // (not blit's own Lua: blit.profile{} is called through it)
                return std::string(ar.short_src) + ":" + std::to_string(ar.currentline);
        }
        return "script";
    }

    static int theme_name(lua_State* L) {
        const App& a = app(L);
        const std::string& n = a.dark() ? a.cfg_.theme_dark : a.cfg_.theme_light;
        lua_pushlstring(L, n.data(), n.size());
        return 1;
    }

    static int theme_dark(lua_State* L) {
        lua_pushboolean(L, app(L).dark());
        return 1;
    }

    static void push_hex(lua_State* L, const Rgb& c) {
        auto b = [](float v) { return static_cast<int>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255)); };
        char buf[8];
        std::snprintf(buf, sizeof buf, "#%02x%02x%02x", b(c.r), b(c.g), b(c.b));
        lua_pushstring(L, buf);
    }

    // blit.theme.colors(name?) -> {background = "#1c1d21", foreground =, accent =, ..., syntax = function(capture)}
    static int theme_colors(lua_State* L) {
        const App& a = app(L);
        const ThemeColors* tc = &a.cfg_.theme(a.dark());
        if (is_str(L, 1)) {
            const auto it = a.cfg_.themes.find(str_at(L, 1));
            if (it == a.cfg_.themes.end()) return fail("blit.theme.colors: no theme \"%s\"", lua_tostring(L, 1));
            tc = &it->second;
        }
        lua_createtable(L, 0, 16);
        const std::pair<const char*, const Rgb*> all[] = {
            {"background", &tc->background}, {"foreground", &tc->foreground}, {"selection", &tc->selection}, {"cursor", &tc->cursor},
            {"scrollbar", &tc->scrollbar},   {"error", &tc->error},           {"warning", &tc->warning},     {"info", &tc->info},
            {"hint", &tc->hint},             {"muted", &tc->muted},           {"accent", &tc->accent},       {"popup", &tc->popup},
            {"popup_border", &tc->popup_border}};
        for (const auto& [name, c] : all) {
            push_hex(L, *c);
            lua_setfield(L, -2, name);
        }
        lua_createtable(L, 0, static_cast<int>(tc->syntax.size()));
        for (const ThemeColors::Entry& e : tc->syntax) {
            if (!e.has_color) continue;
            push_hex(L, e.color);
            lua_setfield(L, -2, e.capture.c_str());
        }
        lua_setfield(L, -2, "syntax");
        return 1;
    }

    static int theme_list(lua_State* L) {
        const App& a = app(L);
        lua_createtable(L, static_cast<int>(a.cfg_.themes.size()), 0);
        lua_Integer i = 0;
        for (const auto& [name, tc] : a.cfg_.themes) {
            lua_pushlstring(L, name.data(), name.size());
            lua_rawseti(L, -2, ++i);
        }
        return 1;
    }

    // blit.theme.add(name, {background =, foreground =, accent =, ..., syntax = {keyword = "#c678dd"}}):
    // a theme (as [themes.NAME] in the settings), the plugin's: gone with it
    static int theme_add(lua_State* L) {
        if (!is_str(L, 1) || str_at(L, 1).empty() || !lua_istable(L, 2)) return fail("blit.theme.add: a name and the theme's colours are wanted");
        const std::string name(str_at(L, 1));
        if (name.find('.') != std::string::npos) return fail("blit.theme.add: a theme's name has no dots");
        if (opt_put(L, "themes." + name, 2, where_of(L)) < 0) return -1;
        app(L).pick_theme();
        return 0;
    }

    // blit.theme.use(name, "dark" or "light" or nil for both)
    static int theme_use(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.theme.use: a theme's name is wanted");
        const std::string mode = is_str(L, 2) ? std::string(str_at(L, 2)) : std::string();
        if (!mode.empty() && mode != "dark" && mode != "light") return fail("blit.theme.use: the mode is \"dark\" or \"light\" (nil: both)");
        if (!app(L).cfg_.themes.contains(str_at(L, 1))) return fail("blit.theme.use: no theme \"%s\"", lua_tostring(L, 1));
        return opt_put(L, mode.empty() ? std::string("theme") : "theme." + mode, 1, where_of(L));
    }
};

namespace {
using Api = ScriptApi::Area<LayoutLua>;
const luaL_Reg kTheme[] = {{"name", api<Api::theme_name>}, {"dark", api<Api::theme_dark>}, {"colors", api<Api::theme_colors>},
                           {"list", api<Api::theme_list>}, {"add", api<Api::theme_add>},   {"use", api<Api::theme_use>},
                           {nullptr, nullptr}};
const luaL_Reg kTree[] = {{"decorate", api<Api::tree_decorate>}, {"clear", api<Api::tree_clear>},     {"root", api<Api::tree_root>},
                          {"selected", api<Api::tree_selected>}, {"refresh", api<Api::tree_refresh>}, {nullptr, nullptr}};
const luaL_Reg kDoc[] = {{"_new", api<Api::doc_new>}, {"show", api<Api::doc_show>}, {"is_open", api<Api::doc_is_open>}, {"provide", api<Api::doc_provide>}, {"unprovide", api<Api::doc_unprovide>},
                         {"refresh", api<Api::doc_refresh>}, {"address", api<Api::doc_address>}, {nullptr, nullptr}};
const luaL_Reg kLayout[] = {{"get", api<Api::layout_get>}, {"set", api<Api::layout_set>}, {"equalize", api<Api::layout_equalize>}, {"undo", api<Api::layout_undo>}, {"redo", api<Api::layout_redo>}, {"save", api<Api::layout_save>}, {"restore", api<Api::layout_restore>}, {"names", api<Api::layout_names>}, {"delete", api<Api::layout_delete>}, {nullptr, nullptr}};
const luaL_Reg kPane[] = {{"zoom", api<Api::pane_zoom>}, {"get", api<Api::pane_get>}, {"maximize", api<Api::pane_maximize>}, {"lock", api<Api::pane_lock>}, {nullptr, nullptr}};
const luaL_Reg kPerspective[] = {{"list", api<Api::layout_names>}, {"save", api<Api::layout_save>}, {"switch", api<Api::layout_restore>}, {"delete", api<Api::layout_delete>}, {"current", api<Api::perspective_current>}, {nullptr, nullptr}};
const luaL_Reg kWorkspace[] = {{"current", api<Api::workspace_current>}, {"list", api<Api::workspace_list>}, {"open", api<Api::workspace_open>}, {"save", api<Api::workspace_save>}, {"delete", api<Api::workspace_delete>}, {"set", api<Api::workspace_set>}, {nullptr, nullptr}};
const luaL_Reg kProfile[] = {{"add", api<Api::profile_add>}, {"active", api<Api::profile_active>}, {"list", api<Api::profile_list>}, {"display", api<Api::profile_display>}, {nullptr, nullptr}};

const LuaDocs kThemeDocs{
    "The colours in use, and themes of your own.",
    {
        {"name", "fun(): string",
         "The name of the theme in use."},
        {"dark", "fun(): boolean",
         "Whether the system is in dark mode."},
        {"colors", "fun(name?: string): table",
         "A theme's colours as `#rrggbb` (`background`, `foreground`, `accent`, `muted`, `error` and the rest); `syntax` is a function that gives a capture's."},
        {"list", "fun(): string[]",
         "The names of every theme."},
        {"add", "fun(name: string, colours: table)",
         "Adds a theme, with the fields of `blit.opt.themes.NAME`; what it leaves out is blit-dark's. It goes with the plugin."},
        {"use", R"lua(fun(name: string, mode?: "dark"|"light"))lua",
         "Uses a theme, for one of the system's modes or for both."},
    }};
const LuaDocs kTreeDocs{
    "Words beside the names in the file tree.",
    {
        {"decorate", "fun(path: string, spec?: { text?: string, ink?: string, name_ink?: string })",
         "Puts words beside a file (a path from the project's folder, or whole), or colours its name. nil takes them away."},
        {"clear", "fun()",
         "Takes away everything the caller put in the tree."},
        {"root", "fun(): string?",
         "The tree's top folder."},
        {"selected", "fun(): string?",
         "The path chosen in the tree."},
        {"refresh", "fun()",
         "Reads the tree's folders again."},
    }};
const LuaDocs kDocDocs{
    "Documents a script makes, and those it provides by an address ([Documents a script provides](plugins.md#documents-a-script-provides)).",
    {
        {"new", R"lua(fun(opts?: { name?: string, lines?: string[], text?: string, readonly?: boolean, where?: "tab"|"right"|"below"|"bottom", filetype?: string, focus?: boolean, keys?: table[] }): integer)lua",
         "Makes a document and gives its number: in a tab, a split of its own, or the dock along the bottom. See [Documents, completion and hover](plugins.md#documents-completion-and-hover)."},
        {"show", "fun(buf: integer, opts?: { focus?: boolean }): boolean",
         "Brings a document to the front. False when it is not open."},
        {"is_open", "fun(buf: integer): boolean",
         "Whether a document is still open."},
        {"provide", "fun(name: string, of: { load: fun(c: blit.DocAsk): (string|string[]|blit.DocText)?, string?; save?: fun(c: blit.DocAsk): boolean?, string?; refresh?: fun(c: blit.DocAsk): (string|string[]|blit.DocText)?, string?; filetype?: string })",
         "Provides the documents of `lua://NAME/...`: a function that gives one's text, and others that save it and read it again."},
        {"unprovide", "fun(name: string): boolean",
         "Provides the documents of that name no more. False when nobody did."},
        {"refresh", "fun(buf?: integer): boolean",
         "Asks a document's provider for it again. False when it has none."},
        {"address", "fun(buf?: integer): string?",
         "A document's address, `lua://NAME/...`; nil when it has no provider."},
    },
    R"lua(---@class blit.DocAsk
---@field buf integer
---@field address string
---@field name string
---@field path string
---@field text? string

---@class blit.DocText
---@field text? string
---@field lines? string[]
---@field filetype? string
---@field name? string
---@field readonly? boolean
)lua"};
const LuaDocs kLayoutDocs{
    "What is on show around the text.",
    {
        {"get", "fun(): { panel: { open: boolean, tab: string, width: integer }, right: string|false, dock: boolean, splits: integer }",
         "What is on show: the side panel and its tab, the tool window on the right, the dock along the bottom, and how many splits there are."},
        {"set", "fun(spec: { panel?: boolean|string, width?: integer, right?: string|false, dock?: boolean })",
         "Shows or hides them. `panel` and `right` take a tab by its name: `files`, `git`, `outline`, `history`, `messages`, or a plugin's panel."},
        {"equalize", "fun()",
         "Makes every split the same size."},
        {"undo", "fun(): boolean",
         "Takes back the last change to the arrangement of the splits ([Layout undo](editing.md#layout-undo)). False when there is none."},
        {"redo", "fun(): boolean",
         "Makes a change that was taken back again. False when there is none."},
        {"save", "fun(name: string): boolean",
         "The same as `blit.perspective.save`, by its name of before."},
        {"restore", "fun(name: string): boolean",
         "The same as `blit.perspective.switch`, by its name of before."},
        {"names", "fun(): string[]",
         "The same as `blit.perspective.list`, by its name of before."},
        {"delete", "fun(name: string): boolean",
         "The same as `blit.perspective.delete`, by its name of before."},
    }};
const LuaDocs kPerspectiveDocs{
    "The workspace's layouts, by name ([Workspaces and perspectives](editing.md#workspaces-and-perspectives)).",
    {
        {"save", "fun(name: string): boolean",
         "Keeps the layout as it is now under a name: the splits, their files, the side panel and the dock."},
        {"switch", "fun(name: string): boolean",
         "Puts a layout in place. False when there is none of that name."},
        {"list", "fun(): string[]",
         "The names of the layouts kept."},
        {"delete", "fun(name: string): boolean",
         "Forgets a layout. False when there is none of that name."},
        {"current", "fun(): string?",
         "The layout last put in place or kept."},
    }};
const LuaDocs kWorkspaceDocs{
    "Folders and settings kept together by name ([Workspaces and perspectives](editing.md#workspaces-and-perspectives)).",
    {
        {"current", "fun(): { name?: string, shown: string, root: string, folders: string[], perspective?: string, settings: table<string, any> }",
         "The workspace that is open. `name` is nil for a folder's own."},
        {"list", "fun(): string[]",
         "The names of the workspaces kept."},
        {"open", "fun(name: string): boolean",
         "Opens a workspace. False when there is none of that name."},
        {"save", "fun(name: string): boolean",
         "Keeps the folders, the layout and the settings under a name."},
        {"delete", "fun(name: string): boolean",
         "Forgets a workspace. False when there is none of that name."},
        {"set", "fun(key: string, value?: any): boolean",
         "Sets one of the workspace's own settings, over those of overrides.conf; nil takes it away."},
    }};
const LuaDocs kProfileDocs{
    "Theme and font settings that hold under conditions ([Theme and font profiles](plugins.md#theme-and-font-profiles)).",
    {
        {"", "fun(spec: { name: string, monitor?: string, from?: string, to?: string, days?: string, set: table })",
         "The same as `blit.profile.add`."},
        {"add", "fun(spec: { name: string, monitor?: string, from?: string, to?: string, days?: string, set: table })",
         "Adds a profile: the settings in `set`, made while the display, the time and the days all fit."},
        {"active", "fun(): string[]",
         "The names of the profiles that hold now, in order."},
        {"list", "fun(): { name: string, monitor: string, from: string, to: string, where: string, active: boolean }[]",
         "Every profile, and whether it holds now."},
        {"display", "fun(): string",
         "The name of the display the window with the keyboard is on."},
    }};
const LuaDocs kPaneDocs{
    "The split with the keyboard ([Splits](editing.md#splits)).",
    {
        {"zoom", "fun(points?: integer): integer",
         "Draws the split's text so many points larger than the window's (smaller below 0; 0: the window's size), and gives its zoom."},
        {"get", "fun(): { zoom: integer, size: number, cell: { w: integer, h: integer }, maximized: boolean, locked: false|{ width: integer|false, height: integer|false } }",
         "The split's zoom, its text's size in points, a cell in pixels, whether it is maximized, and the sizes it is locked at."},
        {"maximize", "fun(on?: boolean): boolean",
         "Gives the split the whole split area, or shows every split again; nothing said is the other of the two."},
        {"lock", R"lua(fun(what?: "width"|"height"|"both"|false): boolean)lua",
         "Keeps the split at the size it has, or lets go of it, and says whether anything is locked."},
    }};
}  // namespace

BLIT_LUA(theme, 1000, kTheme, kThemeDocs)
BLIT_LUA(tree, 1200, kTree, kTreeDocs)
BLIT_LUA(doc, 1300, kDoc, kDocDocs)
BLIT_LUA(layout, 1600, kLayout, kLayoutDocs)
BLIT_LUA(perspective, 1610, kPerspective, kPerspectiveDocs)
BLIT_LUA(workspace, 1620, kWorkspace, kWorkspaceDocs)
BLIT_LUA(profile, 1630, kProfile, kProfileDocs)
BLIT_LUA(pane, 2200, kPane, kPaneDocs)

}  // namespace blit
