// What blit asks a script for as it is needed: the preview of the row
// chosen in a script's picker (blit.ui.select's preview), a snippet's body
// when a function gives it, and what goes in at a snippet's stop
// (blit.snippet's body and fill). The functions are called on the way of
// typing, so a preview's has the shorter time (script.input_timeout_ms).
#include "applua.hpp"
#include "app.hpp"
#include "findbox.hpp"

namespace blit {

namespace {

constexpr size_t kPreviewMost = 1u << 20;  // a preview's text, bytes

// What a preview's function gave: text, a list of lines, or a table that
// says more ({text =, lines =, file =, line =, filetype =}).
ListPreview preview_at(lua_State* L, int i) {
    ListPreview p;
    const auto lines = [&](int t) {
        for (const std::string& l : strings_at(L, t)) {
            if (p.text.size() > kPreviewMost) break;
            p.text += l + "\n";
        }
        p.given = true;
    };
    if (lua_isnil(L, i)) return p;
    if (is_str(L, i)) {
        p.given = true;
        p.text = std::string(str_at(L, i).substr(0, kPreviewMost));
    } else if (lua_istable(L, i)) {
        p.line = std::max<i64>(field_int(L, i, "line", 0), 0) - 1;
        p.lang = field_str(L, i, "filetype");
        p.path = field_str(L, i, "file");
        if (field(L, i, "text") == LUA_TSTRING) {
            p.given = true;
            p.text = std::string(str_at(L, -1).substr(0, kPreviewMost));
        } else if (field(L, i, "lines") == LUA_TTABLE) {
            lines(lua_gettop(L));
            lua_pop(L, 1);
        } else if (p.path.empty()) {
            lines(i);
            lua_pop(L, 1);
        } else {
            lua_pop(L, 1);
        }
        lua_pop(L, 1);
    } else {
        p.note = std::string("The preview is a ") + luaL_typename(L, i) + ": text, a list of lines or a table is wanted";
    }
    return p;
}

void set_str(lua_State* L, const char* name, const std::string& v) {
    lua_pushlstring(L, v.data(), v.size());
    lua_setfield(L, -2, name);
}
void set_int(lua_State* L, const char* name, u64 v) {
    lua_pushinteger(L, static_cast<lua_Integer>(v));
    lua_setfield(L, -2, name);
}

}  // namespace

// The row chosen in a script's picker, its preview asked for when it is
// another than the last. (Not while a script runs, nor while the frame is
// laid out: the function may open and shut things. from_script: a test's.)
void App::script_preview(bool from_script) {
    ScriptUi& s = *script_;
    if (s.pick_preview == LUA_NOREF || (!from_script && (s.depth > 0 || !cfg_.search_preview))) return;
    const i64 at = find_pick_at();
    if (at == s.pick_previewed) return;
    s.pick_previewed = at;
    const u64 asking = ++s.pick_asking;
    if (at < 0) return find_preview_given({});  // (nothing matches what is typed)
    lua_State* L = s.L;
    lua_rawgeti(L, LUA_REGISTRYINDEX, s.pick_preview);
    lua_rawgeti(L, LUA_REGISTRYINDEX, s.pick_items);
    lua_rawgeti(L, -1, at + 1);
    lua_remove(L, -2);
    lua_pushinteger(L, at + 1);
    lua_pushinteger(L, static_cast<lua_Integer>(asking));
    lua_pushcclosure(L, script::preview_done, 1);
    const bool ok = script_call(3, 1, "blit.ui.select's preview", cfg_.script_input_timeout_ms);
    if (!script_ || script_->L != L) return;
    if (!ok) {  // (not called again for this picker: each row would say the same)
        if (asking != s.pick_asking) return;
        s.unref(s.pick_preview);
        ListPreview p;
        p.note = "The preview's function failed (Messages has why)";
        return find_preview_given(std::move(p));
    }
    if (!lua_isnil(L, -1)) script_preview_done(asking, L, lua_gettop(L));
    else if (s.pick_answered != asking && asking == s.pick_asking) find_preview_given({});  // (nothing, or it answers later)
    lua_pop(L, 1);
}

void App::script_preview_done(u64 asking, lua_State* L, int i) {
    ScriptUi& s = *script_;
    if (asking != s.pick_asking || s.pick_preview == LUA_NOREF) return;
    s.pick_answered = asking;
    if (lua_isnone(L, i)) return find_preview_given({});
    ListPreview p = preview_at(L, i);
    if (!p.given && !p.path.empty()) {  // (as blit.open takes a path)
        if (p.path.starts_with("~/") && SDL_getenv("HOME")) p.path = std::string(SDL_getenv("HOME")) + p.path.substr(1);
        if (p.path[0] != '/' && !is_remote(p.path)) {
            const std::string* root = panel_root();
            p.path = (root ? *root : default_workdir()) + "/" + p.path;
        }
    }
    find_preview_given(std::move(p));
}

bool App::script_snippet(u64 id, i64 stop, const ScriptSnippetAsk& ask, std::string* body) {
    if (!script_ || !script_->L) return false;
    ScriptUi& s = *script_;
    const auto it = std::ranges::find(s.snippets, id, &ScriptUi::OwnSnippet::id);
    if (!id || it == s.snippets.end()) return false;
    int fn = LUA_NOREF;
    if (stop < 0) fn = it->body_fn;
    else
        for (const auto& [n, f] : it->fills)
            if (n == static_cast<u32>(stop)) fn = f;
    if (fn == LUA_NOREF) return false;
    lua_State* L = s.L;
    lua_rawgeti(L, LUA_REGISTRYINDEX, fn);
    lua_createtable(L, 0, 12);
    set_int(L, "buf", ask.doc);
    set_str(L, "file", ask.file);
    set_str(L, "filetype", ask.lang);
    set_int(L, "line", ask.line + 1);
    set_int(L, "col", ask.col + 1);
    set_str(L, "selection", ask.selection);
    set_str(L, "trigger", it->trigger);
    set_str(L, "text", ask.text);
    if (stop >= 0) set_int(L, "stop", static_cast<u64>(stop));
    lua_createtable(L, 0, static_cast<int>(ask.stops.size()));
    for (const auto& [n, text] : ask.stops) {
        lua_pushlstring(L, text.data(), text.size());
        lua_rawseti(L, -2, static_cast<lua_Integer>(n));
    }
    lua_setfield(L, -2, "stops");
    lua_pushcfunction(L, script::snippet_plain);
    lua_setfield(L, -2, "plain");
    const std::string what = "the snippet " + it->trigger;
    if (!script_call(1, 1, what.c_str())) return false;
    if (!script_ || script_->L != L) return false;
    const int type = lua_type(L, -1);
    const bool gave = type == LUA_TSTRING || type == LUA_TNUMBER;
    if (gave) *body = std::string(str_at(L, -1));
    else if (type != LUA_TNIL) notify(what + ": its function gave a " + lua_typename(L, type) + ", and text is wanted", kError);
    lua_pop(L, 1);
    return gave;
}

}  // namespace blit
