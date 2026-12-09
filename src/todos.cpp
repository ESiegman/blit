#include "todos.hpp"

#include <cctype>
#include <cstdlib>

namespace blit {

std::string todo_command(bool git) {
    const char* re = "(TODO|FIXME|XXX|HACK|BUG)";
    if (git) return std::string("git grep -n -I -E '") + re + "' -- . ':!*.min.js' ':!*.lock' 2>/dev/null";
    return std::string("grep -rnIE '") + re + "' --exclude-dir=.git --exclude-dir=node_modules --exclude-dir=build --exclude-dir='build-*' --exclude-dir=.venv --exclude-dir=venv . 2>/dev/null | sed 's|^\\./||'";
}

namespace {

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

// Where a comment starts on the line, if one does before `at` (a rough
// look: //, #, --, ;, %, /* or a line's leading *, <!--, ').
bool in_comment(std::string_view l, size_t at) {
    bool quote = false;
    char q = 0;
    for (size_t i = 0; i < at; ++i) {
        const char c = l[i];
        if (quote) {
            if (c == '\\') ++i;
            else if (c == q) quote = false;
            continue;
        }
        if (c == '"' || c == '`') {
            quote = true, q = c;
            continue;
        }
        if (c == '#' || c == ';' || c == '%') return true;
        if (c == '/' && i + 1 < l.size() && (l[i + 1] == '/' || l[i + 1] == '*')) return true;
        if (c == '-' && i + 1 < l.size() && l[i + 1] == '-') return true;
        if (c == '<' && l.substr(i).starts_with("<!--")) return true;
        if (c == '*') {  // (a block comment's line: only blanks before it)
            bool lead = true;
            for (size_t k = 0; k < i; ++k) lead = lead && (l[k] == ' ' || l[k] == '\t');
            if (lead) return true;
        }
        if (c == '\'' && i + 1 < l.size() && l[i + 1] == ' ') return true;  // (VB's, MATLAB's % above)
    }
    return false;
}

}  // namespace

std::vector<TodoItem> todo_read(std::string_view out) {
    static constexpr std::string_view kKinds[] = {"TODO", "FIXME", "XXX", "HACK", "BUG"};
    std::vector<TodoItem> items;
    for (size_t at = 0; at < out.size();) {
        size_t nl = out.find('\n', at);
        if (nl == std::string_view::npos) nl = out.size();
        const std::string_view l = out.substr(at, nl - at);
        at = nl + 1;
        const size_t c1 = l.find(':');
        const size_t c2 = c1 == std::string_view::npos ? c1 : l.find(':', c1 + 1);
        if (c2 == std::string_view::npos) continue;
        const u32 line = static_cast<u32>(std::strtoul(std::string(l.substr(c1 + 1, c2 - c1 - 1)).c_str(), nullptr, 10));
        if (!line) continue;
        std::string_view text = l.substr(c2 + 1);
        if (!text.empty() && text.back() == '\r') text.remove_suffix(1);
        for (size_t p = 0; p < text.size(); ++p) {
            std::string_view kind;
            for (const std::string_view k : kKinds)
                if (text.substr(p).starts_with(k)) kind = k;
            if (kind.empty()) continue;
            const size_t end = p + kind.size();
            // (A word of its own, followed by ':', '(', a blank or the end; in a comment.)
            if ((p > 0 && word_char(text[p - 1])) || (end < text.size() && word_char(text[end]))) continue;
            if (end < text.size() && text[end] != ':' && text[end] != '(' && text[end] != ' ' && text[end] != '!') continue;
            if (!in_comment(text, p)) continue;
            TodoItem t;
            t.path = std::string(l.substr(0, c1));
            t.line = line;
            t.col = static_cast<u32>(p);
            t.kind = std::string(kind);
            size_t rest = end;
            if (rest < text.size() && text[rest] == '(') {
                const size_t close = text.find(')', rest);
                if (close != std::string_view::npos) t.who = std::string(text.substr(rest + 1, close - rest - 1)), rest = close + 1;
            }
            while (rest < text.size() && (text[rest] == ':' || text[rest] == ' ' || text[rest] == '!')) ++rest;
            std::string words(text.substr(rest));
            for (const char* tail : {"*/", "-->"})
                if (const size_t e = words.rfind(tail); e != std::string::npos && e + std::string_view(tail).size() >= words.size() - 1) words.erase(e);
            while (!words.empty() && (words.back() == ' ' || words.back() == '\t')) words.pop_back();
            t.text = words;
            items.push_back(std::move(t));
            break;
        }
    }
    return items;
}

}  // namespace blit
