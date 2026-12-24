// blit.lsp, blit.diagnostics, blit.quickfix, blit.complete and blit.hover:
// language servers asked, problems read and fed, the quickfix list, and
// completion and hover sources a script adds.
// (Each area's table: luaapi.hpp, BLIT_LUA.)
#include "luaapi.hpp"

#include "applsp.hpp"
#include "builds.hpp"
#include "lsp.hpp"

namespace blit {

namespace {
struct LspLua;
}  // namespace

template <>
struct ScriptApi::Area<LspLua> : ScriptApi {
    // ------------------------------------------------ completion and hover sources
    // blit.complete.add(id, fn or {provide = fn, filetypes = {...}}); blit.hover.add(id, ...)
    static int source_add(lua_State* L, bool hover) {
        const char* what = hover ? "blit.hover.add" : "blit.complete.add";
        if (!is_str(L, 1) || str_at(L, 1).empty()) return fail("%s: an id is wanted", what);
        App::ScriptUi& s = ui(L);
        ScriptUi::Source x;
        x.id = std::string(str_at(L, 1));
        x.owner = owner(L);
        x.hover = hover;
        if (lua_isfunction(L, 2)) {
            lua_pushvalue(L, 2);
            x.fn = luaL_ref(L, LUA_REGISTRYINDEX);
        } else if (lua_istable(L, 2)) {
            take_fn(L, 2, "provide", s, &x.fn);
            if (field(L, 2, "filetypes") == LUA_TTABLE) x.filetypes = strings_at(L, -1);
            else if (is_str(L, -1)) x.filetypes.emplace_back(str_at(L, -1));
            lua_pop(L, 1);
        }
        if (x.fn == LUA_NOREF) return fail("%s: what gives them is a function, or {provide = fn}", what);
        for (ScriptUi::Source& have : s.sources)
            if (have.hover == hover && have.id == x.id) {
                s.unref(have.fn);
                have = std::move(x);
                return 0;
            }
        s.sources.push_back(std::move(x));
        return 0;
    }

    static int source_remove(lua_State* L, bool hover) {
        if (!is_str(L, 1)) return fail("%s: an id is wanted", hover ? "blit.hover.remove" : "blit.complete.remove");
        App::ScriptUi& s = ui(L);
        const size_t had = s.sources.size();
        std::erase_if(s.sources, [&](ScriptUi::Source& x) {
            if (x.hover != hover || x.id != str_at(L, 1)) return false;
            s.unref(x.fn);
            return true;
        });
        lua_pushboolean(L, s.sources.size() != had);
        return 1;
    }

    static int complete_add(lua_State* L) { return source_add(L, false); }

    static int complete_remove(lua_State* L) { return source_remove(L, false); }

    static int hover_add(lua_State* L) { return source_add(L, true); }

    static int hover_remove(lua_State* L) { return source_remove(L, true); }

    // A completion item's kind by the protocol's names for them.
    static u8 item_kind(std::string_view name) {
        static constexpr std::string_view kKinds[] = {"text", "method", "function", "constructor", "field", "variable", "class", "interface", "module", "property", "unit", "value", "enum",
                                                      "keyword", "snippet", "color", "file", "reference", "folder", "enummember", "constant", "struct", "event", "operator", "typeparameter"};
        for (size_t i = 0; i < std::size(kKinds); ++i)
            if (kKinds[i] == name) return static_cast<u8>(i + 1);
        return 1;
    }

    // done(items): {"word", {label =, detail =, doc =, insert =, kind =, snippet =}, ...}
    static int complete_done_impl(lua_State* L) {
        if (!lua_istable(L, 1)) return 0;
        std::vector<CompletionItem> items;
        const lua_Integer n = static_cast<lua_Integer>(lua_rawlen(L, 1));
        for (lua_Integer i = 1; i <= n && items.size() < 5000; ++i) {
            lua_rawgeti(L, 1, i);
            CompletionItem it;
            if (is_str(L, -1)) {
                it.label = std::string(str_at(L, -1));
            } else if (lua_istable(L, -1)) {
                const int t = lua_gettop(L);
                it.label = field_str(L, t, "label");
                it.detail = field_str(L, t, "detail");
                it.doc = field_str(L, t, "doc");
                it.insert = field_str(L, t, "insert");
                it.filter = field_str(L, t, "filter");
                it.kind = item_kind(field_str(L, t, "kind", "text"));
                if (field(L, t, "snippet") != LUA_TNIL) it.snippet = lua_toboolean(L, -1);
                lua_pop(L, 1);
            }
            lua_pop(L, 1);
            if (it.label.empty()) continue;
            if (it.insert.empty()) it.insert = it.label;
            if (it.filter.empty()) it.filter = it.label;
            items.push_back(std::move(it));
        }
        const u64 doc = static_cast<u64>(lua_tointeger(L, lua_upvalueindex(1))), at = static_cast<u64>(lua_tointeger(L, lua_upvalueindex(2)));
        app(L).lsp().comp_script(doc, at, lua_tostring(L, lua_upvalueindex(3)), std::move(items));
        return 0;
    }

    // done(lines): a string (its lines), or {"line", {text =, ink =}, ...}
    static int hover_done_impl(lua_State* L) {
        std::vector<LspFeature::HoverLine> lines;
        auto add = [&](std::string_view text, std::string_view ink) {
            for (const std::string& l : split_lines(text)) {
                LspFeature::HoverLine h;
                h.rule = l == "---";
                if (!h.rule) h.text = l;
                std::tie(h.ink, h.style) = ink_style_named(ink);
                lines.push_back(std::move(h));
            }
        };
        if (is_str(L, 1)) {
            add(str_at(L, 1), "");
        } else if (lua_istable(L, 1)) {
            const lua_Integer n = static_cast<lua_Integer>(lua_rawlen(L, 1));
            for (lua_Integer i = 1; i <= n && lines.size() < 500; ++i) {
                lua_rawgeti(L, 1, i);
                if (is_str(L, -1)) add(str_at(L, -1), "");
                else if (lua_istable(L, -1)) add(field_str(L, lua_gettop(L), "text"), field_str(L, lua_gettop(L), "ink"));
                lua_pop(L, 1);
            }
        }
        while (!lines.empty() && lines.back().text.empty() && !lines.back().rule) lines.pop_back();
        const u64 doc = static_cast<u64>(lua_tointeger(L, lua_upvalueindex(1))), at = static_cast<u64>(lua_tointeger(L, lua_upvalueindex(2)));
        app(L).lsp().hover_script(doc, at, std::move(lines));
        return 0;
    }

    // blit.lsp.request(buf, method, params, fn): a request to the buffer's language server (0 or nil: the one in
    // front); params a table (textDocument = {uri =} put in for a textDocument/ method that has none); fn(result, err)
    // with the answer as Lua's (err: why it failed). False: no server is running for it.
    static int lsp_request(lua_State* L) {
        Doc* d = doc_at(L, 1);
        if (!d) return fail("blit.lsp.request: no such buffer");
        if (!is_str(L, 2)) return fail("blit.lsp.request: buffer, method, params, function");
        if (!lua_isnoneornil(L, 3) && !lua_istable(L, 3)) return fail("blit.lsp.request: the params are a table");
        if (!lua_isfunction(L, 4)) return fail("blit.lsp.request: the last argument is the function the answer goes to");
        App& a = app(L);
        const std::string method(str_at(L, 2));
        std::string params;
        if (lua_istable(L, 3) && !json_of(L, 3, params)) return fail("blit.lsp.request: the params hold what JSON cannot (a function, or keys that are not strings)");
        if (method.starts_with("textDocument/") && (params.empty() || params.find("\"textDocument\"") == std::string::npos)) {
            const std::string uri = a.lsp_->uri_of(d->id);
            if (uri.empty()) return lua_pushboolean(L, false), 1;
            std::string td = R"({"textDocument":{"uri":)";
            json::quote(td, uri);
            td += "}";
            params = params.size() > 2 ? td + "," + params.substr(1) : td + "}";
        }
        App::ScriptUi& s = ui(L);
        const u64 tag = s.next_lsp_ask++;
        if (!a.lsp_->request_raw(d->id, method, params, tag)) return lua_pushboolean(L, false), 1;
        lua_pushvalue(L, 4);
        s.lsp_asks[tag] = {luaL_ref(L, LUA_REGISTRYINDEX), owner(L)};
        lua_pushboolean(L, true);
        return 1;
    }

    // blit.lsp.uri(buf) -> the buffer's URI as its language server knows it (nil: none)
    static int lsp_uri(lua_State* L) {
        Doc* d = doc_at(L, 1);
        const std::string uri = d ? app(L).lsp_->uri_of(d->id) : std::string();
        if (uri.empty()) lua_pushnil(L);
        else lua_pushlstring(L, uri.data(), uri.size());
        return 1;
    }

    // blit.diagnostics.get(buf) -> the language servers' problems in the buffer:
    // {{line =, col =, end_line =, end_col =, severity = 1..4, message =, source =, code =}, ...}
    static int diagnostics_get(lua_State* L) {
        Doc* d = doc_at(L, 1);
        if (!d) return fail("blit.diagnostics.get: no such buffer");
        const std::vector<Diagnostic>* list = app(L).lsp_->diagnostics_of(d->id);
        lua_createtable(L, list ? static_cast<int>(std::min<size_t>(list->size(), 1u << 16)) : 0, 0);
        if (!list) return 1;
        const Buffer& b = d->ed.buf;
        lua_Integer k = 0;
        for (const Diagnostic& x : *list) {
            const u64 s0 = std::min<u64>(x.start, b.size()), s1 = std::min<u64>(x.end, b.size());
            const u64 l0 = b.line_of(s0), l1 = b.line_of(s1);
            lua_createtable(L, 0, 8);
            lua_pushinteger(L, static_cast<lua_Integer>(l0 + 1));
            lua_setfield(L, -2, "line");
            lua_pushinteger(L, static_cast<lua_Integer>(s0 - b.line_start(l0) + 1));
            lua_setfield(L, -2, "col");
            lua_pushinteger(L, static_cast<lua_Integer>(l1 + 1));
            lua_setfield(L, -2, "end_line");
            lua_pushinteger(L, static_cast<lua_Integer>(s1 - b.line_start(l1) + 1));
            lua_setfield(L, -2, "end_col");
            lua_pushinteger(L, x.severity);
            lua_setfield(L, -2, "severity");
            lua_pushlstring(L, x.message.data(), x.message.size());
            lua_setfield(L, -2, "message");
            lua_pushlstring(L, x.source.data(), x.source.size());
            lua_setfield(L, -2, "source");
            lua_pushlstring(L, x.code.data(), x.code.size());
            lua_setfield(L, -2, "code");
            lua_rawseti(L, -2, ++k);
        }
        return 1;
    }

    // blit.diagnostics.set(ns, items[, title]): a linter's problems in the Problems tab, as a build's are (F8 goes to
    // them), each {path = (from the project folder, or whole) or buf =, line =, col =, severity = 1 error, 2 warning,
    // message =, code =}; they replace what the namespace (blit.ns) set before. An empty list takes them away.
    static int diagnostics_set(lua_State* L) {
        i64 ns = 0;
        if (!int_at(L, 1, &ns) || ns <= 0) return fail("blit.diagnostics.set: a namespace (blit.ns) is wanted");
        if (!lua_istable(L, 2)) return fail("blit.diagnostics.set: a list of {path =, line =, col =, severity =, message =} is wanted");
        App& a = app(L);
        App::ScriptUi& s = ui(L);
        const std::string name = static_cast<size_t>(ns) <= s.namespaces.size() ? s.namespaces[static_cast<size_t>(ns) - 1] : std::to_string(ns);
        const std::string title = is_str(L, 3) ? std::string(str_at(L, 3)) : name;
        std::vector<BuildProblem> found;
        const lua_Integer n = static_cast<lua_Integer>(lua_rawlen(L, 2));
        for (lua_Integer i = 1; i <= n; ++i) {
            lua_rawgeti(L, 2, i);
            if (lua_istable(L, -1)) {
                BuildProblem p;
                lua_getfield(L, -1, "path");
                if (lua_type(L, -1) == LUA_TSTRING) {
                    p.path = lua_tostring(L, -1);
                    if (!p.path.empty() && p.path[0] != '/' && !is_remote(p.path)) {
                        const std::string* root = a.panel_root();
                        p.path = (root ? *root : a.default_workdir()) + "/" + p.path;
                    }
                }
                lua_pop(L, 1);
                if (p.path.empty()) {
                    lua_getfield(L, -1, "buf");
                    if (lua_isinteger(L, -1))
                        if (Doc* d = a.find_doc(static_cast<u64>(lua_tointeger(L, -1))); d && !d->ed.path.empty()) p.path = full_path(d->ed.path);
                    lua_pop(L, 1);
                }
                lua_getfield(L, -1, "line");
                p.line = static_cast<u32>(std::max<lua_Integer>(lua_tointeger(L, -1), 1));
                lua_pop(L, 1);
                lua_getfield(L, -1, "col");
                p.col = static_cast<u32>(std::max<lua_Integer>(lua_tointeger(L, -1), 0));
                lua_pop(L, 1);
                lua_getfield(L, -1, "severity");
                p.severity = static_cast<u8>(std::clamp<lua_Integer>(lua_isinteger(L, -1) ? lua_tointeger(L, -1) : 1, 1, 2));
                lua_pop(L, 1);
                lua_getfield(L, -1, "message");
                if (lua_type(L, -1) == LUA_TSTRING) p.message = lua_tostring(L, -1);
                lua_pop(L, 1);
                lua_getfield(L, -1, "code");
                if (lua_type(L, -1) == LUA_TSTRING) p.code = lua_tostring(L, -1);
                lua_pop(L, 1);
                if (!p.path.empty() && !p.message.empty()) found.push_back(std::move(p));
            }
            lua_pop(L, 1);
        }
        const u64 id = ScriptUi::kDiagIds | static_cast<u64>(ns);
        a.build_forget(id);
        if (found.empty()) {
            s.diag_sets.erase(ns);
        } else {
            s.diag_sets[ns] = owner(L);
            a.builds().build_crashes(id, title, std::move(found));
        }
        return 0;
    }

    // blit.diagnostics.clear(ns): what it set taken away
    static int diagnostics_clear(lua_State* L) {
        i64 ns = 0;
        if (!int_at(L, 1, &ns)) return fail("blit.diagnostics.clear: a namespace (blit.ns) is wanted");
        app(L).build_forget(ScriptUi::kDiagIds | static_cast<u64>(ns));
        ui(L).diag_sets.erase(ns);
        return 0;
    }

    // blit.quickfix.get() -> {title =, index = the entry gone to last (from 1; 0: none), items = {{path =, line =, col =, text =}, ...}}
    static int quickfix_get(lua_State* L) {
        const App& a = app(L);
        lua_createtable(L, 0, 3);
        lua_pushlstring(L, a.qf_.title.data(), a.qf_.title.size());
        lua_setfield(L, -2, "title");
        lua_pushinteger(L, static_cast<lua_Integer>(a.qf_.at + 1));
        lua_setfield(L, -2, "index");
        lua_createtable(L, static_cast<int>(a.qf_.items.size()), 0);
        lua_Integer i = 0;
        for (const ResultHit& h : a.qf_.items) {
            lua_createtable(L, 0, 4);
            lua_pushlstring(L, h.path.data(), h.path.size());
            lua_setfield(L, -2, "path");
            lua_pushinteger(L, static_cast<lua_Integer>(h.line) + 1);
            lua_setfield(L, -2, "line");
            lua_pushinteger(L, static_cast<lua_Integer>(h.col) + 1);
            lua_setfield(L, -2, "col");
            const std::string& text = h.label.empty() ? h.text : h.label;
            lua_pushlstring(L, text.data(), text.size());
            lua_setfield(L, -2, "text");
            lua_rawseti(L, -2, ++i);
        }
        lua_setfield(L, -2, "items");
        return 1;
    }

    // blit.quickfix.set({{path =, line =, col =, text =}, ...}, title): the list, for ]q [q and :cnext (its line and col from 1)
    static int quickfix_set(lua_State* L) {
        if (!lua_istable(L, 1)) return fail("blit.quickfix.set: a list of {path =, line =, col =, text =} is wanted");
        std::vector<ResultHit> items;
        const lua_Integer n = static_cast<lua_Integer>(lua_rawlen(L, 1));
        for (lua_Integer i = 1; i <= n; ++i) {
            lua_rawgeti(L, 1, i);
            if (lua_istable(L, -1)) {
                ResultHit h;
                lua_getfield(L, -1, "path");
                if (lua_type(L, -1) == LUA_TSTRING) {  // (a path from the project folder, or a full one)
                    std::string path = lua_tostring(L, -1);
                    if (!path.empty() && path[0] != '/' && !is_remote(path)) {
                        const std::string* root = app(L).panel_root();
                        path = (root ? *root : app(L).default_workdir()) + "/" + path;
                    }
                    h.path = path;
                }
                lua_pop(L, 1);
                lua_getfield(L, -1, "line");
                h.line = static_cast<u32>(std::max<lua_Integer>(lua_tointeger(L, -1), 1) - 1);
                lua_pop(L, 1);
                lua_getfield(L, -1, "col");
                h.col = static_cast<u32>(std::max<lua_Integer>(lua_tointeger(L, -1), 1) - 1);
                lua_pop(L, 1);
                lua_getfield(L, -1, "text");
                if (lua_type(L, -1) == LUA_TSTRING) h.label = lua_tostring(L, -1);
                lua_pop(L, 1);
                if (!h.path.empty()) items.push_back(std::move(h));
            }
            lua_pop(L, 1);
        }
        app(L).qf_set(is_str(L, 2) ? std::string(str_at(L, 2)) : std::string("Script"), std::move(items));
        return 0;
    }

    // blit.quickfix.go(n): to entry n (from 1), as :cc n
    static int quickfix_go(lua_State* L) {
        lua_pushboolean(L, app(L).qf_go(static_cast<i64>(luaL_checkinteger(L, 1)) - 1));
        return 1;
    }
};

namespace {
using Api = ScriptApi::Area<LspLua>;
const luaL_Reg kComplete[] = {{"add", api<Api::complete_add>}, {"remove", api<Api::complete_remove>}, {nullptr, nullptr}};
const luaL_Reg kHover[] = {{"add", api<Api::hover_add>}, {"remove", api<Api::hover_remove>}, {nullptr, nullptr}};
const luaL_Reg kQuickfix[] = {{"get", api<Api::quickfix_get>}, {"set", api<Api::quickfix_set>}, {"go", api<Api::quickfix_go>}, {nullptr, nullptr}};
const luaL_Reg kLsp[] = {{"request", api<Api::lsp_request>}, {"uri", api<Api::lsp_uri>}, {nullptr, nullptr}};
const luaL_Reg kDiagnostics[] = {{"get", api<Api::diagnostics_get>}, {"set", api<Api::diagnostics_set>}, {"clear", api<Api::diagnostics_clear>}, {nullptr, nullptr}};

const LuaDocs kCompleteDocs{
    "Words offered while typing, beside the language server's ([Documents, completion and hover](plugins.md#documents-completion-and-hover)).",
    {
        {"add", "fun(id: string, source: blit.Source|{ filetypes?: string[], provide: blit.Source })",
         "Adds a source of completions: a function that gives items back, or later to `done`. An item is a word or a table (`label`, `detail`, `doc`, `insert`, `snippet`, `filter`, `kind`)."},
        {"remove", "fun(id: string): boolean",
         "Takes a source away. False when it was not there."},
    },
    R"lua(---@alias blit.Source fun(c: table, done: fun(items?: string|(string|table)[])): string|(string|table)[]|nil
)lua"};
const LuaDocs kHoverDocs{
    "Lines for the hover box ([Documents, completion and hover](plugins.md#documents-completion-and-hover)).",
    {
        {"add", "fun(id: string, source: blit.Source|{ filetypes?: string[], provide: blit.Source })",
         "Adds a source of lines for the box: a function given where the cursor or the mouse is, that gives lines back, or later to `done`. A line is text or `{ text =, ink = }`, and `---` is a rule."},
        {"remove", "fun(id: string): boolean",
         "Takes a source away. False when it was not there."},
    }};
const LuaDocs kQuickfixDocs{
    "The quickfix list, which `]q` and `:cnext` go through.",
    {
        {"get", "fun(): { title: string, index: integer, items: { path: string, line: integer, col: integer, text: string }[] }",
         "The list, and the entry gone to last (`index`, 0 for none)."},
        {"set", "fun(items: { path: string, line: integer, col?: integer, text?: string }[], title?: string)",
         "Makes the list from a script's own entries."},
        {"go", "fun(n: integer): boolean",
         "Goes to entry `n`. False when there is none."},
    }};
const LuaDocs kLspDocs{
    "The language servers.",
    {
        {"request", "fun(buf: integer?, method: string, params: table?, fn: fun(result: any, err?: string)): boolean",
         "Asks a document's language server, and calls the function with its answer as Lua tables, or with why it failed. A `textDocument/` method's `textDocument` is put in. False when no server runs for the document."},
        {"uri", "fun(buf?: integer): string?",
         "A document's URI as its language server knows it."},
    }};
const LuaDocs kDiagnosticsDocs{
    "The language servers' problems, and a script's own.",
    {
        {"get", "fun(buf?: integer): { line: integer, col: integer, end_line: integer, end_col: integer, severity: integer, message: string, source: string, code: string }[]",
         "The language servers' problems in a document. `severity` is 1 (an error) to 4 (a hint)."},
        {"set", "fun(ns: integer, items: { path?: string, buf?: integer, line: integer, col?: integer, severity?: integer, message: string, code?: string }[], title?: string)",
         "Puts a script's problems in the Problems tab, where F8 goes to them, in place of what its namespace (`blit.ns`) set before. They go with the plugin."},
        {"clear", "fun(ns: integer)",
         "Takes a namespace's problems away."},
    }};
}  // namespace

namespace script {

// What a completion or hover source's `done` is (applua.hpp).
int complete_done(lua_State* L) { return api<Api::complete_done_impl>(L); }
int hover_done(lua_State* L) { return api<Api::hover_done_impl>(L); }

}  // namespace script

BLIT_LUA(complete, 1400, kComplete, kCompleteDocs)
BLIT_LUA(hover, 1500, kHover, kHoverDocs)
BLIT_LUA(quickfix, 1700, kQuickfix, kQuickfixDocs)
BLIT_LUA(lsp, 2500, kLsp, kLspDocs)
BLIT_LUA(diagnostics, 2600, kDiagnostics, kDiagnosticsDocs)

}  // namespace blit
