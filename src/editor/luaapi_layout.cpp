// blit.layout, blit.pane, blit.doc, blit.tree and blit.theme: the window's
// layout and splits, a plugin's documents, the file tree and the theme.
// (Each area's table: luaapi.hpp, BLIT_LUA.)
#include "luaapi.hpp"

#include "appplugins.hpp"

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
    // points, cell = {w =, h =} in pixels}: the split with the keyboard.
    static int pane_get(lua_State* L) {
        App& a = app(L);
        if (!a.pane_) return fail("blit.pane.get: there is no split");
        const Font& f = a.pane_font(*a.pane_);
        lua_createtable(L, 0, 3);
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

    // Layouts by name, the folder's: kept (the splits, their files, the side
    // panel and the dock), put back, the names, forgotten.
    static int layout_save(lua_State* L) {
        lua_pushboolean(L, app(L).layout_save(std::string(str_at(L, 1))));
        return 1;
    }

    static int layout_restore(lua_State* L) {
        lua_pushboolean(L, app(L).layout_restore(std::string(str_at(L, 1))));
        return 1;
    }

    static int layout_names(lua_State* L) {
        const std::vector<std::string> names = app(L).layout_names();
        lua_createtable(L, static_cast<int>(names.size()), 0);
        for (size_t i = 0; i < names.size(); ++i) {
            lua_pushlstring(L, names[i].data(), names[i].size());
            lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
        }
        return 1;
    }

    static int layout_delete(lua_State* L) {
        lua_pushboolean(L, app(L).layout_delete(std::string(str_at(L, 1))));
        return 1;
    }

    // ------------------------------------------------ the file tree
    // A path as the tree is to find it: whole (its real path, when there is
    // one), or as given if it is from the tree's folder (whichever that is).
    static std::string tree_path(lua_State* L, int i) {
        std::string path(str_at(L, i));
        if (path.starts_with("~/") && SDL_getenv("HOME")) path = std::string(SDL_getenv("HOME")) + path.substr(1);
        while (path.starts_with("./")) path.erase(0, 2);
        while (path.size() > 1 && path.back() == '/') path.pop_back();
        if (char buf[PATH_MAX]; !path.empty() && path[0] == '/' && ::realpath(path.c_str(), buf)) path = buf;
        return path;
    }

    // blit.tree.decorate(path, {text =, ink =, name_ink =}), or (path, nil) to take it away
    static int tree_decorate(lua_State* L) {
        if (!is_str(L, 1) || str_at(L, 1).empty()) return fail("blit.tree.decorate: a path is wanted");
        App::ScriptUi& s = ui(L);
        const std::string path = tree_path(L, 1);
        if (lua_isnoneornil(L, 2)) {
            if (s.tree_decos.erase(path)) ++s.tree_gen, app(L).dirty_ = true;
            return 0;
        }
        if (!lua_istable(L, 2)) return fail("blit.tree.decorate: {text =, ink =, name_ink =} is wanted");
        App::ScriptTreeDeco d;
        d.owner = owner(L);
        d.text = field_str(L, 2, "text");
        const std::string ink = field_str(L, 2, "ink", "muted"), name_ink = field_str(L, 2, "name_ink");
        d.ink = ink_style_named(ink).first;
        if (!d.ink && ink != "text") return fail("blit.tree.decorate: unknown ink \"%s\"", ink.c_str());
        if (!name_ink.empty()) {
            d.name = true;
            d.name_ink = ink_style_named(name_ink).first;
            if (!d.name_ink && name_ink != "text") return fail("blit.tree.decorate: unknown ink \"%s\"", name_ink.c_str());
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
            if (ar.currentline > 0) return std::string(ar.short_src) + ":" + std::to_string(ar.currentline);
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
const luaL_Reg kDoc[] = {{"_new", api<Api::doc_new>}, {"show", api<Api::doc_show>}, {"is_open", api<Api::doc_is_open>}, {nullptr, nullptr}};
const luaL_Reg kLayout[] = {{"get", api<Api::layout_get>}, {"set", api<Api::layout_set>}, {"equalize", api<Api::layout_equalize>}, {"save", api<Api::layout_save>}, {"restore", api<Api::layout_restore>}, {"names", api<Api::layout_names>}, {"delete", api<Api::layout_delete>}, {nullptr, nullptr}};
const luaL_Reg kPane[] = {{"zoom", api<Api::pane_zoom>}, {"get", api<Api::pane_get>}, {nullptr, nullptr}};
}  // namespace

BLIT_LUA(theme, 1000, kTheme)
BLIT_LUA(tree, 1200, kTree)
BLIT_LUA(doc, 1300, kDoc)
BLIT_LUA(layout, 1600, kLayout)
BLIT_LUA(pane, 2200, kPane)

}  // namespace blit
