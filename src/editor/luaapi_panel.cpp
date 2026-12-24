// blit.panel, blit.toolbar, blit.status and blit.menu: what a plugin adds to
// the window (appplugin.cpp draws them).
// (Each area's table: luaapi.hpp, BLIT_LUA.)
#include "luaapi.hpp"

#include "appplugins.hpp"

namespace blit {

namespace {
struct PanelLua;
}  // namespace

template <>
struct ScriptApi::Area<PanelLua> : ScriptApi {
    static ScriptUi::Panel* panel_at(lua_State* L, int i, const char* what) {
        if (!is_str(L, i)) {
            fail("%s: a panel's id is wanted", what);
            return nullptr;
        }
        ScriptUi::Panel* p = ui(L).panel(str_at(L, i));
        if (!p) fail("%s: no panel \"%s\"", what, lua_tostring(L, i));
        return p;
    }

    static void panel_refs_gone(App::ScriptUi& s, ScriptUi::Panel& p) {
        for (int* r : {&p.render, &p.open, &p.select, &p.menu, &p.on_show, &p.on_hide, &p.rows_ref}) s.unref(*r);
        for (ScriptUi::Panel::Key& k : p.keys) s.unref(k.fn);
        for (ScriptUi::Panel::Action& a : p.actions) s.unref(a.fn);
        p.keys.clear();
        p.actions.clear();
    }

    // The fields of a panel's table that are there, put into it (add and set).
    static int panel_fields(lua_State* L, int t, ScriptUi::Panel& p, const char* what) {
        App& a = app(L);
        App::ScriptUi& s = ui(L);
        if (lua_isnoneornil(L, t)) return 0;
        if (!lua_istable(L, t)) return fail("%s: the options are a table", what);
        t = lua_absindex(L, t);
        take_str(L, t, "title", &p.title);
        take_str(L, t, "icon", &p.icon);
        take_str(L, t, "subtitle", &p.subtitle);
        take_str(L, t, "empty", &p.empty);
        take_str(L, t, "badge", &p.badge);
        if (std::string in; take_str(L, t, "badge_ink", &in)) p.badge_ink = in.empty() ? kInkAccent : ink_named(in);
        if (field(L, t, "order") == LUA_TNUMBER) p.order = static_cast<int>(lua_tointeger(L, -1));
        lua_pop(L, 1);
        take_fn(L, t, "render", s, &p.render);
        take_fn(L, t, "open", s, &p.open);
        take_fn(L, t, "select", s, &p.select);
        take_fn(L, t, "menu", s, &p.menu);
        take_fn(L, t, "on_show", s, &p.on_show);
        take_fn(L, t, "on_hide", s, &p.on_hide);
        bool hints_given = false;
        if (field(L, t, "hints") == LUA_TTABLE) {
            hints_given = true;
            p.hints.clear();
            const int h = lua_gettop(L);
            const lua_Unsigned n = lua_rawlen(L, h);
            for (lua_Unsigned i = 1; i <= n; ++i) {
                if (lua_rawgeti(L, h, static_cast<lua_Integer>(i)) == LUA_TTABLE) {
                    const std::vector<std::string> two = strings_at(L, -1);
                    if (two.size() >= 2) p.hints.emplace_back(two[0], two[1]);
                }
                lua_pop(L, 1);
            }
        }
        lua_pop(L, 1);
        // keys = { d = fn, ["<C-r>"] = fn } or { {"d", fn, "delete"}, ... } (the third, a hint)
        if (field(L, t, "keys") == LUA_TTABLE) {
            const int k = lua_gettop(L);
            for (ScriptUi::Panel::Key& old : p.keys) s.unref(old.fn);
            p.keys.clear();
            std::vector<std::pair<std::string, std::string>> said;
            auto add_key = [&](std::string keys, int fn_at, std::string desc) -> bool {
                std::vector<MapKey> v;
                std::string err;
                if (!parse_keys(keys, a.cfg_.key_leader, &v, &err) || v.size() != 1) {
                    fail("%s: \"%s\" is not one key%s%s", what, keys.c_str(), err.empty() ? "" : ": ", err.c_str());
                    return false;
                }
                lua_pushvalue(L, fn_at);
                ScriptUi::Panel::Key key{std::move(keys), v[0], luaL_ref(L, LUA_REGISTRYINDEX)};
                if (!desc.empty()) said.emplace_back(key.keys, std::move(desc));
                p.keys.push_back(std::move(key));
                return true;
            };
            const lua_Unsigned n = lua_rawlen(L, k);
            if (n > 0) {
                for (lua_Unsigned i = 1; i <= n; ++i) {
                    lua_rawgeti(L, k, static_cast<lua_Integer>(i));
                    const int e = lua_gettop(L);
                    bool ok = true;
                    if (lua_istable(L, e)) {
                        lua_rawgeti(L, e, 1);
                        lua_rawgeti(L, e, 2);
                        lua_rawgeti(L, e, 3);
                        if (is_str(L, e + 1) && lua_isfunction(L, e + 2))
                            ok = add_key(std::string(str_at(L, e + 1)), e + 2, is_str(L, e + 3) ? std::string(str_at(L, e + 3)) : std::string());
                        lua_settop(L, e);
                    }
                    lua_pop(L, 1);
                    if (!ok) return -1;
                }
            } else {
                lua_pushnil(L);
                while (lua_next(L, k)) {
                    if (lua_type(L, -2) == LUA_TSTRING && lua_isfunction(L, -1) && !add_key(std::string(str_at(L, -2)), lua_gettop(L), {})) return -1;
                    lua_pop(L, 1);
                }
            }
            if (!hints_given && !said.empty()) p.hints = std::move(said);
        }
        lua_pop(L, 1);
        // actions = { {icon = "refresh", tip = "Refresh", run = fn}, ... }: buttons in its header
        if (field(L, t, "actions") == LUA_TTABLE) {
            const int ac = lua_gettop(L);
            for (ScriptUi::Panel::Action& old : p.actions) s.unref(old.fn);
            p.actions.clear();
            const lua_Unsigned n = lua_rawlen(L, ac);
            for (lua_Unsigned i = 1; i <= n; ++i) {
                if (lua_rawgeti(L, ac, static_cast<lua_Integer>(i)) == LUA_TTABLE) {
                    ScriptUi::Panel::Action act;
                    act.icon = field_str(L, -1, "icon");
                    act.tip = field_str(L, -1, "tip");
                    take_fn(L, -1, "run", s, &act.fn);
                    if (act.fn != LUA_NOREF) p.actions.push_back(std::move(act));
                }
                lua_pop(L, 1);
            }
        }
        lua_pop(L, 1);
        if (field(L, t, "rows") == LUA_TTABLE) {
            s.unref(p.rows_ref);
            lua_pushvalue(L, -1);
            p.rows_ref = luaL_ref(L, LUA_REGISTRYINDEX);
            script_panel_rows(L, -1, p);
            if (!p.rows.empty() && p.sel >= p.rows.size()) p.sel = static_cast<u32>(p.rows.size() - 1);
        }
        lua_pop(L, 1);
        ++s.panels_gen;
        a.dirty_ = true;
        return 0;
    }

    // blit.panel.add(id, {title =, icon =, side = "left" or "right", render = fn, rows =, open =, ...}) -> id
    static int panel_add(lua_State* L) {
        if (!is_str(L, 1) || str_at(L, 1).empty()) return fail("blit.panel.add: a panel's id is wanted");
        if (!lua_istable(L, 2)) return fail("blit.panel.add: the panel's options are a table");
        App::ScriptUi& s = ui(L);
        const std::string id(str_at(L, 1));
        const std::string side = field_str(L, 2, "side", "left");
        if (side != "left" && side != "right") return fail("blit.panel.add: side is \"left\" (a tab of the side panel) or \"right\" (a tool window)");
        ScriptUi::Panel fresh;
        ScriptUi::Panel* p = s.panel(id);
        if (p) {  // (made again: what it had goes, where it was chosen stays)
            if (p->right != (side == "right") && app(L).plugins().script_panel_shown(id)) app(L).plugins().script_panel_hide(id);
            panel_refs_gone(s, *p);
            fresh.sel = p->sel, fresh.top = p->top, fresh.shown = p->shown;
            *p = std::move(fresh);
        } else {
            s.panels.push_back(std::move(fresh));
            p = &s.panels.back();
        }
        p->id = id;
        p->title = id;
        p->right = side == "right";
        p->owner = owner(L);
        p->empty = "Nothing here";
        if (panel_fields(L, 2, *p, "blit.panel.add") < 0) return -1;
        p = s.panel(id);
        if (p && p->shown) p->rendered = false, app(L).plugins().script_panel_render(id, true);
        lua_pushlstring(L, id.data(), id.size());
        return 1;
    }

    // blit.panel.set(id, {fields}): what is given changed (rows, title, subtitle, badge, keys, ...)
    static int panel_set(lua_State* L) {
        ScriptUi::Panel* p = panel_at(L, 1, "blit.panel.set");
        if (!p) return -1;
        return panel_fields(L, 2, *p, "blit.panel.set");
    }

    // blit.panel.refresh(id): its render function called again (now, if it is on show)
    static int panel_refresh(lua_State* L) {
        ScriptUi::Panel* p = panel_at(L, 1, "blit.panel.refresh");
        if (!p) return -1;
        App& a = app(L);
        const std::string id = p->id;
        p->rendered = false;
        if (a.plugins().script_panel_shown(id)) a.plugins().script_panel_render(id, true);
        a.dirty_ = true;
        return 0;
    }

    static int panel_show(lua_State* L) {
        ScriptUi::Panel* p = panel_at(L, 1, "blit.panel.show");
        if (!p) return -1;
        const std::string id = p->id;
        lua_pushboolean(L, app(L).plugins().script_panel_show(id, field_bool(L, 2, "focus", false)));
        return 1;
    }

    static int panel_hide(lua_State* L) {
        ScriptUi::Panel* p = panel_at(L, 1, "blit.panel.hide");
        if (!p) return -1;
        const std::string id = p->id;
        lua_pushboolean(L, app(L).plugins().script_panel_hide(id));
        return 1;
    }

    // blit.panel.toggle(id) -> whether it is on show now
    static int panel_toggle(lua_State* L) {
        ScriptUi::Panel* p = panel_at(L, 1, "blit.panel.toggle");
        if (!p) return -1;
        App& a = app(L);
        const std::string id = p->id;
        if (a.plugins().script_panel_shown(id)) a.plugins().script_panel_hide(id);
        else a.plugins().script_panel_show(id, field_bool(L, 2, "focus", false));
        lua_pushboolean(L, a.plugins().script_panel_shown(id));
        return 1;
    }

    static int panel_visible(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.panel.visible: a panel's id is wanted");
        lua_pushboolean(L, app(L).plugins().script_panel_shown(std::string(str_at(L, 1))));
        return 1;
    }

    // blit.panel.select(id, n): row n chosen (from 1)
    static int panel_select(lua_State* L) {
        ScriptUi::Panel* p = panel_at(L, 1, "blit.panel.select");
        if (!p) return -1;
        i64 n = 0;
        if (!int_at(L, 2, &n)) return fail("blit.panel.select: a row's number is wanted");
        if (!p->rows.empty()) p->sel = static_cast<u32>(std::clamp<i64>(n - 1, 0, static_cast<i64>(p->rows.size()) - 1));
        if (p->sel < p->top) p->top = p->sel;
        if (p->body && p->sel >= p->top + p->body) p->top = p->sel + 1 - p->body;
        ++ui(L).panels_gen;
        app(L).dirty_ = true;
        return 0;
    }

    // blit.panel.selected(id) -> the row (as given), its number; nil if none
    static int panel_selected(lua_State* L) {
        ScriptUi::Panel* p = panel_at(L, 1, "blit.panel.selected");
        if (!p) return -1;
        if (p->sel >= p->rows.size()) return 0;
        if (p->rows_ref != LUA_NOREF) {
            lua_rawgeti(L, LUA_REGISTRYINDEX, p->rows_ref);
            lua_rawgeti(L, -1, static_cast<lua_Integer>(p->sel) + 1);
            lua_remove(L, -2);
        } else {
            lua_pushlstring(L, p->rows[p->sel].text.data(), p->rows[p->sel].text.size());
        }
        lua_pushinteger(L, static_cast<lua_Integer>(p->sel) + 1);
        return 2;
    }

    // blit.panel.badge(id, text, ink): on its button ("" or nil: none)
    static int panel_badge(lua_State* L) {
        ScriptUi::Panel* p = panel_at(L, 1, "blit.panel.badge");
        if (!p) return -1;
        p->badge = is_str(L, 2) || lua_type(L, 2) == LUA_TNUMBER ? std::string(str_at(L, 2)) : std::string();
        p->badge_ink = is_str(L, 3) ? ink_named(str_at(L, 3)) : kInkAccent;
        if (p->badge_ink == 0) p->badge_ink = kInkAccent;
        ++ui(L).panels_gen;
        app(L).dirty_ = true;
        return 0;
    }

    static int panel_remove(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.panel.remove: a panel's id is wanted");
        App& a = app(L);
        App::ScriptUi& s = ui(L);
        const std::string id(str_at(L, 1));
        if (!s.panel(id)) {
            lua_pushboolean(L, 0);
            return 1;
        }
        if (a.plugins().script_panel_shown(id)) a.plugins().script_panel_hide(id);
        if (ScriptUi::Panel* p = s.panel(id)) {
            if (a.panel_script_id_ == id) a.panel_close_script(id, false);
            if (a.right_script_id_ == id) a.right_close(), a.right_script_id_.clear();
            panel_refs_gone(s, *p);
            std::erase_if(s.panels, [&](const ScriptUi::Panel& q) { return q.id == id; });
            ++s.panels_gen;
        }
        a.dirty_ = true;
        lua_pushboolean(L, 1);
        return 1;
    }

    // blit.panel.list() -> { {id =, title =, side =, shown =, plugin =}, ... }
    static int panel_list(lua_State* L) {
        App& a = app(L);
        const App::ScriptUi& s = ui(L);
        lua_createtable(L, static_cast<int>(s.panels.size()), 0);
        lua_Integer i = 0;
        for (const ScriptUi::Panel& p : s.panels) {
            lua_createtable(L, 0, 5);
            lua_pushlstring(L, p.id.data(), p.id.size());
            lua_setfield(L, -2, "id");
            lua_pushlstring(L, p.title.data(), p.title.size());
            lua_setfield(L, -2, "title");
            lua_pushstring(L, p.right ? "right" : "left");
            lua_setfield(L, -2, "side");
            lua_pushboolean(L, a.plugins().script_panel_shown(p.id));
            lua_setfield(L, -2, "shown");
            lua_pushlstring(L, p.owner.data(), p.owner.size());
            lua_setfield(L, -2, "plugin");
            lua_rawseti(L, -2, ++i);
        }
        return 1;
    }

    // blit.toolbar.add(id, {icon =, text =, tip =, ink =, run = fn, lit =, enabled =}): a button on the toolbar
    static int toolbar_fields(lua_State* L, int t, ScriptUi::ToolButton& b) {
        App::ScriptUi& s = ui(L);
        take_str(L, t, "icon", &b.icon);
        take_str(L, t, "text", &b.text);
        take_str(L, t, "tip", &b.tip);
        if (std::string in; take_str(L, t, "ink", &in)) b.ink = ink_named(in);
        take_fn(L, t, "run", s, &b.fn);
        b.lit = field_bool(L, t, "lit", b.lit);
        b.enabled = field_bool(L, t, "enabled", b.enabled);
        app(L).dirty_ = true;
        return 0;
    }

    static int toolbar_add(lua_State* L) {
        if (!is_str(L, 1) || !lua_istable(L, 2)) return fail("blit.toolbar.add: an id and the button's options are wanted");
        App::ScriptUi& s = ui(L);
        const std::string id(str_at(L, 1));
        ScriptUi::ToolButton* b = nullptr;
        for (ScriptUi::ToolButton& have : s.toolbar)
            if (have.id == id) b = &have;
        if (!b) {
            s.toolbar.emplace_back();
            b = &s.toolbar.back();
            b->id = id;
        }
        b->owner = owner(L);
        if (field(L, 2, "run") != LUA_TFUNCTION) {
            lua_pop(L, 1);
            return fail("blit.toolbar.add: run, a function, is wanted");
        }
        lua_pop(L, 1);
        return toolbar_fields(L, 2, *b);
    }

    static int toolbar_set(lua_State* L) {
        if (!is_str(L, 1) || !lua_istable(L, 2)) return fail("blit.toolbar.set: an id and fields are wanted");
        for (ScriptUi::ToolButton& b : ui(L).toolbar)
            if (b.id == str_at(L, 1)) return toolbar_fields(L, 2, b);
        return fail("blit.toolbar.set: no button \"%s\"", lua_tostring(L, 1));
    }

    static int toolbar_remove(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.toolbar.remove: an id is wanted");
        App::ScriptUi& s = ui(L);
        const size_t had = s.toolbar.size();
        std::erase_if(s.toolbar, [&](ScriptUi::ToolButton& b) {
            if (b.id != str_at(L, 1)) return false;
            s.unref(b.fn);
            return true;
        });
        app(L).dirty_ = true;
        lua_pushboolean(L, s.toolbar.size() != had);
        return 1;
    }

    // blit.status.add(id, {text =, ink =, side = "right" or "left", priority =, run = fn}) or (id, text)
    static int status_fields(lua_State* L, int t, ScriptUi::StatusItem& it) {
        App::ScriptUi& s = ui(L);
        if (is_str(L, t) || lua_type(L, t) == LUA_TNUMBER) {
            it.text = std::string(str_at(L, t));
        } else if (lua_istable(L, t)) {
            take_str(L, t, "text", &it.text);
            take_str(L, t, "tip", &it.tip);
            if (std::string in; take_str(L, t, "ink", &in)) std::tie(it.ink, it.style) = ink_style_named(in);
            if (std::string side; take_str(L, t, "side", &side)) it.left = side == "left";
            it.priority = static_cast<int>(std::clamp<i64>(field_int(L, t, "priority", it.priority), 0, 9));
            take_fn(L, t, "run", s, &it.fn);
        } else if (!lua_isnoneornil(L, t)) {
            return fail("blit.status: the item is text or a table");
        }
        if (const size_t nl = it.text.find('\n'); nl != std::string::npos) it.text.resize(nl);
        ++s.status_gen;
        app(L).dirty_ = true;
        return 0;
    }

    static int status_add(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.status.add: an id is wanted");
        App::ScriptUi& s = ui(L);
        const std::string id(str_at(L, 1));
        ScriptUi::StatusItem* it = nullptr;
        for (ScriptUi::StatusItem& have : s.status_items)
            if (have.id == id) it = &have;
        if (!it) {
            s.status_items.emplace_back();
            it = &s.status_items.back();
            it->id = id;
        }
        it->owner = owner(L);
        return status_fields(L, 2, *it);
    }

    static int status_set(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.status.set: an id is wanted");
        for (ScriptUi::StatusItem& it : ui(L).status_items)
            if (it.id == str_at(L, 1)) return status_fields(L, 2, it);
        return fail("blit.status.set: no item \"%s\" (blit.status.add makes one)", lua_tostring(L, 1));
    }

    static int status_remove(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.status.remove: an id is wanted");
        App::ScriptUi& s = ui(L);
        const size_t had = s.status_items.size();
        std::erase_if(s.status_items, [&](ScriptUi::StatusItem& it) {
            if (it.id != str_at(L, 1)) return false;
            s.unref(it.fn);
            return true;
        });
        ++s.status_gen;
        app(L).dirty_ = true;
        lua_pushboolean(L, s.status_items.size() != had);
        return 1;
    }

    // A key of the command menu as written: "<space>" or "SPC" for Space.
    static std::string menu_keys_of(std::string_view k) {
        std::string out;
        for (size_t i = 0; i < k.size();) {
            if (k.substr(i).starts_with("<space>") || k.substr(i).starts_with("<Space>")) out += ' ', i += 7;
            else if (k.substr(i).starts_with("SPC")) out += ' ', i += 3;
            else out += k[i++];
        }
        return out;
    }

    // blit.menu.add(keys, label, fn or "Command title"), or (keys, {label =, run = fn or command = or vim =})
    static int menu_add(lua_State* L) {
        if (!is_str(L, 1) || str_at(L, 1).empty()) return fail("blit.menu.add: keys are wanted (after the menu's key: \"x\", \"gx\")");
        App::ScriptUi& s = ui(L);
        ScriptUi::MenuKey m;
        m.keys = menu_keys_of(str_at(L, 1));
        m.owner = owner(L);
        int what = 3;
        if (lua_istable(L, 2)) {
            m.label = field_str(L, 2, "label");
            m.command = field_str(L, 2, "command");
            m.vim = field_str(L, 2, "vim");
            take_fn(L, 2, "run", s, &m.fn);
            what = 0;
        } else if (is_str(L, 2)) {
            m.label = std::string(str_at(L, 2));
        }
        if (what == 3) {
            if (lua_isfunction(L, 3)) {
                lua_pushvalue(L, 3);
                m.fn = luaL_ref(L, LUA_REGISTRYINDEX);
            } else if (is_str(L, 3)) {
                m.command = std::string(str_at(L, 3));
            }
        }
        if (m.fn == LUA_NOREF && m.command.empty() && m.vim.empty()) return fail("blit.menu.add: what the key does is a function, a command's title, or {vim = keys}");
        if (m.label.empty()) m.label = !m.command.empty() ? m.command : m.vim;
        if (!m.command.empty()) s.command_asked({"blit.menu.add", m.command, {}, {}, m.owner, place(L)});
        for (ScriptUi::MenuKey& have : s.menu_keys)
            if (have.keys == m.keys) {
                s.unref(have.fn);
                have = std::move(m);
                ++s.menu_gen;
                return 0;
            }
        s.menu_keys.push_back(std::move(m));
        ++s.menu_gen;
        return 0;
    }

    // blit.menu.group(keys, label): a key that leads to more
    static int menu_group(lua_State* L) {
        if (!is_str(L, 1) || str_at(L, 1).empty() || !is_str(L, 2)) return fail("blit.menu.group: keys and a label are wanted");
        App::ScriptUi& s = ui(L);
        ScriptUi::MenuKey m;
        m.keys = menu_keys_of(str_at(L, 1));
        m.label = std::string(str_at(L, 2));
        m.group = true;
        m.owner = owner(L);
        std::erase_if(s.menu_keys, [&](ScriptUi::MenuKey& have) {
            if (have.keys != m.keys) return false;
            s.unref(have.fn);
            return true;
        });
        s.menu_keys.push_back(std::move(m));
        ++s.menu_gen;
        return 0;
    }

    static int menu_remove(lua_State* L) {
        if (!is_str(L, 1)) return fail("blit.menu.remove: keys are wanted");
        App::ScriptUi& s = ui(L);
        const std::string keys = menu_keys_of(str_at(L, 1));
        const size_t had = s.menu_keys.size();
        std::erase_if(s.menu_keys, [&](ScriptUi::MenuKey& m) {
            if (m.keys != keys) return false;
            s.unref(m.fn);
            return true;
        });
        ++s.menu_gen;
        lua_pushboolean(L, s.menu_keys.size() != had);
        return 1;
    }

    // blit.menu.context(where, id, {label =, run = fn(ctx) or command =, when = fn(ctx), keys =}):
    // an item of the right-click menu of the editor ("editor") or of the file
    // tree ("tree"); the same id again puts it in that one's place.
    static int menu_context(lua_State* L) {
        static constexpr std::string_view kWheres[] = {"editor", "tree"};
        if (!is_str(L, 1) || std::ranges::find(kWheres, str_at(L, 1)) == std::end(kWheres)) return fail("blit.menu.context: which menu: \"editor\" or \"tree\"");
        if (!is_str(L, 2) || str_at(L, 2).empty()) return fail("blit.menu.context: an id is wanted");
        if (!lua_istable(L, 3)) return fail("blit.menu.context: {label =, run =} is wanted");
        App::ScriptUi& s = ui(L);
        ScriptUi::ContextItem c;
        c.where = std::string(str_at(L, 1));
        c.id = std::string(str_at(L, 2));
        c.owner = owner(L);
        c.label = field_str(L, 3, "label");
        c.command = field_str(L, 3, "command");
        c.keys = field_str(L, 3, "keys");
        if (c.label.empty()) c.label = c.command;
        if (c.label.empty()) return fail("blit.menu.context: a label is wanted");
        take_fn(L, 3, "run", s, &c.fn);
        if (c.fn == LUA_NOREF && c.command.empty()) return fail("blit.menu.context: what it does is run = a function, or command = a command's title");
        take_fn(L, 3, "when", s, &c.when);
        if (!c.command.empty()) s.command_asked({"blit.menu.context", c.command, {}, {}, c.owner, place(L)});
        for (ScriptUi::ContextItem& have : s.context_items)
            if (have.where == c.where && have.id == c.id) {
                s.unref(have.fn), s.unref(have.when);
                have = std::move(c);
                return 0;
            }
        s.context_items.push_back(std::move(c));
        return 0;
    }

    // blit.menu.context_remove(where, id) -> whether there was one
    static int menu_context_remove(lua_State* L) {
        if (!is_str(L, 1) || !is_str(L, 2)) return fail("blit.menu.context_remove: which menu and an id are wanted");
        App::ScriptUi& s = ui(L);
        const size_t had = s.context_items.size();
        std::erase_if(s.context_items, [&](ScriptUi::ContextItem& c) {
            if (c.where != str_at(L, 1) || c.id != str_at(L, 2)) return false;
            s.unref(c.fn), s.unref(c.when);
            return true;
        });
        lua_pushboolean(L, s.context_items.size() != had);
        return 1;
    }
};

namespace {
using Api = ScriptApi::Area<PanelLua>;
const luaL_Reg kPanel[] = {{"add", api<Api::panel_add>},         {"set", api<Api::panel_set>},           {"refresh", api<Api::panel_refresh>},
                           {"show", api<Api::panel_show>},       {"hide", api<Api::panel_hide>},         {"toggle", api<Api::panel_toggle>},
                           {"visible", api<Api::panel_visible>}, {"select", api<Api::panel_select>},     {"selected", api<Api::panel_selected>},
                           {"badge", api<Api::panel_badge>},     {"remove", api<Api::panel_remove>},     {"list", api<Api::panel_list>},
                           {nullptr, nullptr}};
const luaL_Reg kToolbar[] = {{"add", api<Api::toolbar_add>}, {"set", api<Api::toolbar_set>}, {"remove", api<Api::toolbar_remove>}, {nullptr, nullptr}};
const luaL_Reg kStatus[] = {{"add", api<Api::status_add>}, {"set", api<Api::status_set>}, {"remove", api<Api::status_remove>}, {nullptr, nullptr}};
const luaL_Reg kMenu[] = {{"add", api<Api::menu_add>},         {"group", api<Api::menu_group>},
                          {"remove", api<Api::menu_remove>},   {"context", api<Api::menu_context>},
                          {"context_remove", api<Api::menu_context_remove>}, {nullptr, nullptr}};

const LuaDocs kPanelDocs{
    "A plugin's own view: a tab of the side panel, or a tool window on the right ([Panels, buttons and the menu](plugins.md#panels-buttons-and-the-menu) has every option, and what a row can have).",
    {
        {"add", R"lua(fun(id: string, spec: { title?: string, icon?: string, side?: "left"|"right", order?: number, subtitle?: string, empty?: string, badge?: string, badge_ink?: string, rows?: (string|table)[], render?: fun(): (string|table)[], open?: fun(row: any, i: integer), select?: fun(row: any, i: integer), menu?: fun(row: any, i: integer): table[], keys?: table, actions?: table[], hints?: table[], on_show?: fun(), on_hide?: fun() }): string)lua",
         "Adds a panel, or makes the one of that id again (the row chosen stays). `render` gives its rows when it is shown and when it is refreshed."},
        {"set", "fun(id: string, fields: table)",
         "Changes what is given of a panel: `rows`, `title`, `subtitle`, `badge`, `keys` and the rest."},
        {"refresh", "fun(id: string)",
         "Has the panel's `render` give its rows again, now if it is on show."},
        {"show", "fun(id: string, opts?: { focus?: boolean }): boolean",
         "Shows a panel, with the keyboard in it when `focus` is true."},
        {"hide", "fun(id: string): boolean",
         "Hides a panel."},
        {"toggle", "fun(id: string): boolean",
         "Shows a panel or hides it, and says whether it is on show now."},
        {"visible", "fun(id: string): boolean",
         "Whether a panel is on show."},
        {"select", "fun(id: string, n: integer)",
         "Chooses row `n`."},
        {"selected", "fun(id: string): any, integer?",
         "The row chosen, as it was given, and its number; nil when there is none."},
        {"badge", "fun(id: string, text?: string, ink?: string)",
         R"lua(Shows a few characters on the panel's button; `""` or nil takes them away.)lua"},
        {"remove", "fun(id: string): boolean",
         "Takes a panel away. False when it was not there."},
        {"list", "fun(): { id: string, title: string, side: string, shown: boolean, plugin: string }[]",
         "Every panel of the plugins'."},
    }};
const LuaDocs kToolbarDocs{
    "Buttons on the toolbar.",
    {
        {"add", "fun(id: string, spec: { icon?: string, text?: string, tip?: string, ink?: string, run: fun(), lit?: boolean, enabled?: boolean })",
         "Adds a button that calls `run`."},
        {"set", "fun(id: string, fields: { icon?: string, text?: string, tip?: string, ink?: string, run?: fun(), lit?: boolean, enabled?: boolean })",
         "Changes what is given of a button."},
        {"remove", "fun(id: string): boolean",
         "Takes a button away. False when it was not there."},
    }};
const LuaDocs kStatusDocs{
    "Items of the status bar.",
    {
        {"add", R"lua(fun(id: string, item: string|{ text: string, ink?: string, side?: "left"|"right", priority?: integer, run?: fun() }))lua",
         "Adds an item. It is on the right unless `side` says otherwise; `priority` is 0 to 9 (on the right the lowest goes first when there is no room), and a click calls `run`."},
        {"set", R"lua(fun(id: string, item: string|{ text?: string, ink?: string, side?: "left"|"right", priority?: integer, run?: fun() }))lua",
         "Changes what is given of an item."},
        {"remove", "fun(id: string): boolean",
         "Takes an item away. False when it was not there."},
    }};
const LuaDocs kMenuDocs{
    "Keys of the command menu, and items of the right-click menus ([Menus, the gutter and the tree](plugins.md#menus-the-gutter-and-the-tree)).",
    {
        {"add", "fun(keys: string, label: string|{ label: string, run?: fun(), command?: string, vim?: string }, what?: string|fun())",
         "Adds a key to the command menu (the keys after the menu's own): it calls a function, or runs a command by its title. A table can give Vim keys instead (`vim`)."},
        {"group", "fun(keys: string, label: string)",
         "Adds a key that leads to more keys."},
        {"remove", "fun(keys: string): boolean",
         "Takes a script's key away. False when it was not there."},
        {"context", R"lua(fun(where: "editor"|"tree", id: string, spec: { label: string, run?: fun(c: table), command?: string, when?: fun(c: table): boolean?, keys?: string }))lua",
         "Adds an item to the right-click menu of the text or of the file tree. It is offered while `when` gives true or nil, and `keys` is shown on its right."},
        {"context_remove", R"lua(fun(where: "editor"|"tree", id: string): boolean)lua",
         "Takes an item of a right-click menu away. False when it was not there."},
    }};
}  // namespace

BLIT_LUA(panel, 600, kPanel, kPanelDocs)
BLIT_LUA(toolbar, 700, kToolbar, kToolbarDocs)
BLIT_LUA(status, 800, kStatus, kStatusDocs)
BLIT_LUA(menu, 900, kMenu, kMenuDocs)

}  // namespace blit
