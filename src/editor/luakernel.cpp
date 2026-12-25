#include "luakernel.hpp"

#include <cctype>
#include <vector>

#include "compat.hpp"
#include "shell.hpp"

namespace blit {

namespace {

#if BLIT_HAS_EMBED
constexpr char kProgram[] = {
#embed "cells/blit_lua_cells.lua" suffix(, )
    0};
#else
constexpr char kProgram[] = {
#include "embed/blit_lua_cells.lua.inc"
    0};
#endif

struct Word {
    size_t from = 0, to = 0;
    char kind = 0;  // 'a' a name or keyword, '"' a string, '0' a number, else the character
};

// Where a long bracket ([[, [==[) that opens at `at` ends; 0: none does.
size_t long_end(std::string_view s, size_t at) {
    size_t eq = at + 1;
    while (eq < s.size() && s[eq] == '=') ++eq;
    if (eq >= s.size() || s[eq] != '[') return 0;
    const std::string close = "]" + std::string(eq - at - 1, '=') + "]";
    const size_t end = s.find(close, eq);
    return end == std::string_view::npos ? s.size() : end + close.size();
}

std::vector<Word> words_of(std::string_view s) {
    std::vector<Word> out;
    for (size_t at = 0; at < s.size();) {
        const char c = s[at];
        if (std::isspace(static_cast<unsigned char>(c))) {
            ++at;
            continue;
        }
        if (c == '-' && s.substr(at).starts_with("--")) {
            size_t end = at + 2 < s.size() && s[at + 2] == '[' ? long_end(s, at + 2) : 0;
            if (!end) end = std::min(s.find('\n', at), s.size());
            at = end;
            continue;
        }
        Word w{at, at + 1, c};
        if (std::isalpha(static_cast<unsigned char>(c)) || c == '_' || static_cast<unsigned char>(c) >= 0x80 || std::isdigit(static_cast<unsigned char>(c))) {
            while (w.to < s.size() && (std::isalnum(static_cast<unsigned char>(s[w.to])) || s[w.to] == '_' || static_cast<unsigned char>(s[w.to]) >= 0x80)) ++w.to;
            w.kind = std::isdigit(static_cast<unsigned char>(c)) ? '0' : 'a';
        } else if (c == '"' || c == '\'') {
            while (w.to < s.size() && s[w.to] != c) w.to += s[w.to] == '\\' ? 2 : 1;
            w.to = std::min(w.to + 1, s.size()), w.kind = '"';
        } else if (c == '[') {
            if (const size_t end = long_end(s, at)) w.to = end, w.kind = '"';
        }
        at = w.to;
        out.push_back(w);
    }
    return out;
}

}  // namespace

std::string lua_cell_code(std::string_view code) {
    const std::vector<Word> words = words_of(code);
    const auto is = [&](size_t k, std::string_view word) { return k < words.size() && code.substr(words[k].from, words[k].to - words[k].from) == word; };
    std::string out(code);
    size_t more = 0;  // (what has been put in before)
    int depth = 0;
    for (size_t k = 0; k < words.size(); ++k) {
        // (A loop's own "do" is its body's: counted there, not at "for" and "while".)
        if (is(k, "function") || is(k, "do") || is(k, "if") || is(k, "repeat") || is(k, "{") || is(k, "(")) ++depth;
        else if (is(k, "end") || is(k, "until") || is(k, "}") || is(k, ")")) --depth;
        if (depth || !is(k, "local")) continue;
        size_t to = k + 1;
        if (!is(to, "function")) {
            if (to >= words.size() || words[to].kind != 'a') continue;
            while (is(to + 1, ",") && to + 2 < words.size() && words[to + 2].kind == 'a') to += 2;
            if (is(to + 1, "<")) continue;  // (<const>, <close>: only a local can be)
            if (!is(to + 1, "=")) out.insert(words[to].to + more, " = nil");
        }
        out.replace(words[k].from + more, 5, 5, ' ');
        if (!is(k + 1, "function") && !is(to + 1, "=")) more += 6;
    }
    return out;
}

std::string LuaTalk::body(u64 /*cell*/, std::string_view code) { return lua_cell_code(code); }
std::vector<std::pair<std::string, u64>> LuaTalk::bodies(const std::vector<Later>& cells) const {
    std::vector<std::pair<std::string, u64>> out;
    for (const Later& c : cells) out.emplace_back(lua_cell_code(c.code), 0);
    return out;
}

std::string LuaTalk::command(const std::string& blit) const {
    // (What it is asked comes as its input, which a cell must not read, nor
    // a program a cell runs: kept as another file, and nothing in its place.)
    const std::string program = sh_quote("BLIT_TOKEN = '" + token_ + "'\n" + kProgram);
    std::string out = "exec 9<&0 </dev/null; export BLIT_CELL_PID=$$; [ -z \"$LUA\" ] || exec $LUA -e " + program + " 2>&1; ";
    if (!blit.empty()) return out + "exec " + sh_quote(blit) + " --lua-cells " + program + " 2>&1";
    return out + "for l in lua luajit lua5.4 lua5.3 lua5.2 lua5.1; do command -v $l >/dev/null 2>&1 && exec $l -e " + program + " 2>&1; done; exec lua";
}

}  // namespace blit
