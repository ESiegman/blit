#include "todos.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>

#include "strutil.hpp"

namespace blit {

std::string todo_command(bool git) {
    const char* re = "(TODO|FIXME|XXX|HACK|BUG)";
    // (Files not added yet too, but not what .gitignore leaves out; names as they are, not quoted.)
    if (git) return std::string("git -c core.quotepath=off grep --untracked -n -I -E '") + re + "' -- . ':!*.min.js' ':!*.lock'";
    return std::string("grep -rnIE '") + re + "' --exclude-dir=.git --exclude-dir=node_modules --exclude-dir=build --exclude-dir='build-*' --exclude-dir=.venv --exclude-dir=venv .";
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

std::string_view state_word(std::string_view word) {
    constexpr std::string_view kName = "state:";
    if (!word.starts_with(kName)) return {};
    word.remove_prefix(kName.size());
    const bool all = std::ranges::all_of(word, [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '-' || static_cast<unsigned char>(c) >= 0x80; });
    return all ? word : std::string_view();
}

std::optional<TodoItem> todo_on(std::string_view text) {
    static constexpr std::string_view kKinds[] = {"TODO", "FIXME", "XXX", "HACK", "BUG"};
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
        t.col = static_cast<u32>(p);
        t.kind = std::string(kind);
        const std::string_view before = text.substr(0, p);
        const size_t open = before.rfind("<!--");
        t.page = open != std::string_view::npos && before.find("-->", open) == std::string_view::npos && before.find('`') == std::string_view::npos;
        size_t rest = end;
        if (rest < text.size() && text[rest] == '(') {
            const size_t close = text.find(')', rest);
            if (close != std::string_view::npos) t.who = std::string(text.substr(rest + 1, close - rest - 1)), rest = close + 1;
        }
        const size_t head = rest;
        while (rest < text.size() && (text[rest] == ':' || text[rest] == ' ' || text[rest] == '!')) ++rest;
        std::string_view words = text.substr(rest);
        // (Up to the end of the comment it is in, though code may follow it on the line.)
        const size_t star = before.rfind("/*");
        if ((star != std::string_view::npos && before.find("*/", star + 2) == std::string_view::npos) || str_trim(before).starts_with('*')) words = words.substr(0, words.find("*/"));
        else if (t.page) words = words.substr(0, words.find("-->"));
        words = str_trim_right(words);
        const size_t last = words.find_last_of(" \t") + 1;  // (npos + 1: all of it)
        t.state = state_word(words.substr(last));
        size_t stop = rest + words.size();
        t.state_to = static_cast<u32>(stop);
        if (!t.state.empty()) {
            words = str_trim_right(words.substr(0, last));
            stop = rest + words.size();
        }
        // (With no words of its own: right after its name.)
        if (words.empty()) stop = std::max(head, head + str_trim_right(text.substr(head, stop - head)).size());
        t.state_from = static_cast<u32>(stop);
        if (t.state.empty()) t.state_to = t.state_from;
        t.text = words;
        return t;
    }
    return std::nullopt;
}

std::vector<TodoItem> todo_in(const std::string& path, std::string_view text) {
    std::vector<TodoItem> items;
    u32 line = 0;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        ++line;
        if (std::optional<TodoItem> t = todo_on(text.substr(at, nl - at))) {
            t->path = path, t->line = line;
            items.push_back(std::move(*t));
        }
        at = nl + 1;
    }
    return items;
}

std::vector<TodoItem> todo_read(std::string_view out) {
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
        if (std::optional<TodoItem> t = todo_on(l.substr(c2 + 1))) {
            t->path = std::string(l.substr(l.starts_with("./") ? 2 : 0, l.starts_with("./") ? c1 - 2 : c1)), t->line = line;  // (grep -r . has "./" before each)
            items.push_back(std::move(*t));
        }
    }
    return items;
}

}  // namespace blit
