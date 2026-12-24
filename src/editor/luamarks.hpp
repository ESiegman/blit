#pragma once
// What a mark is, read from a table of a script's: the options of
// blit.mark, and the same with the line and columns in the list a provider
// of marks gives (blit.marks.add).
#include <string>
#include <utility>
#include <vector>

#include "luavalues.hpp"
#include "utf8.hpp"

namespace blit::script {

// The options at `t` (a table, or nothing) put into `m`; `ranged`: it has a
// last column, so that with no kind it is a "match". False: `why`.
inline bool mark_said(lua_State* L, int t, bool ranged, ScriptUi::Mark* m, std::string* why) {
    const auto ink_of = [&](const char* name, const char* usual, u32* ink) {
        const std::string said = field_str(L, t, name, usual);
        *ink = ink_style_named(said).first;
        if (*ink || said == "text" || said == "strong" || said == "bold") return true;
        *why = "unknown ink \"" + said + "\"";
        return false;
    };
    m->put = field_str(L, t, "inline");
    const std::string kind = field_str(L, t, "kind", ranged && m->put.empty() ? "match" : "");
    m->kind = kind == "error" ? 1 : kind == "warning" || kind == "warn" ? 2 : kind == "info" ? 3 : kind == "hint" ? 4 : kind == "match" ? kDecoMatch : kind == "select" ? kDecoSelect : 0;
    m->note = field_str(L, t, "note");
    m->note_ink = ink_named(field_str(L, t, "note_ink", "muted"));
    if (!m->note_ink) m->note_ink = kInkMuted;
    if (!kind.empty() && !m->kind) {
        *why = "unknown kind \"" + kind + "\" (match, select, error, warning, info, hint)";
        return false;
    }
    if (const std::string sign = field_str(L, t, "sign"); !sign.empty()) {
        m->sign = decode_utf8(reinterpret_cast<const u8*>(sign.data()), sign.size()).cp;
        if (!ink_of("sign_ink", "accent", &m->sign_ink)) return false;
    }
    if (m->put.empty()) return true;
    for (char& c : m->put)
        if (static_cast<u8>(c) < 0x20) c = ' ';  // (one line)
    return ink_of("inline_ink", "muted", &m->put_ink);
}

// What a provider gave (the value at `i`: a list of {line =, col =, end_col =,
// ...}, or nil for none), by line, those outside [first, last) left out.
// False: `why`.
inline bool marks_given(lua_State* L, int i, u64 first, u64 last, std::vector<std::pair<u64, ScriptUi::Mark>>* out, std::string* why) {
    constexpr size_t kMost = 20'000;  // (of one answer: it is for a screen of lines)
    if (lua_isnoneornil(L, i)) return true;
    if (!lua_istable(L, i)) {
        *why = "it gave a " + std::string(luaL_typename(L, i)) + ", not a list of marks";
        return false;
    }
    i = lua_absindex(L, i);
    const lua_Integer n = static_cast<lua_Integer>(lua_rawlen(L, i));
    for (lua_Integer k = 1; k <= n && out->size() < kMost; ++k) {
        lua_rawgeti(L, i, k);
        const int t = lua_gettop(L);
        const i64 line = lua_istable(L, t) ? field_int(L, t, "line", 0) : 0;
        if (line < 1) {
            *why = "its mark " + std::to_string(k) + (lua_istable(L, t) ? " has no line" : " is not a table");
            lua_settop(L, t - 1);
            return false;
        }
        if (static_cast<u64>(line - 1) >= first && static_cast<u64>(line - 1) < last) {
            ScriptUi::Mark m;
            const i64 end = field_int(L, t, "end_col", 0);
            m.col0 = static_cast<u32>(std::clamp<i64>(field_int(L, t, "col", 1), 1, 1 << 30) - 1);
            m.col1 = static_cast<u32>(std::clamp<i64>(end, 0, 1 << 30));
            if (!mark_said(L, t, end > 0, &m, why)) {
                lua_settop(L, t - 1);
                return false;
            }
            m.line = static_cast<u64>(line - 1);
            out->emplace_back(m.line, std::move(m));
        }
        lua_settop(L, t - 1);
    }
    return true;
}

}  // namespace blit::script
