#include "editorconfig.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>

#include "strutil.hpp"
#include "fsio.hpp"

namespace blit {

namespace {

std::string_view trim(std::string_view s) { return str_trim(s, kIsSpace); }

// The brace that closes the one at `open` (nested ones skipped), else npos.
size_t closing(std::string_view g, size_t open) {
    int depth = 0;
    for (size_t i = open; i < g.size(); ++i) {
        if (g[i] == '\\') {
            ++i;
            continue;
        }
        if (g[i] == '{') ++depth;
        else if (g[i] == '}' && --depth == 0) return i;
    }
    return std::string_view::npos;
}

bool match(std::string_view g, std::string_view s);

// A numeric range {a..b} at the start of g (its text up to the brace): the rest of s, each way it may start with a number in it.
bool number_then(long lo, long hi, std::string_view rest, std::string_view s) {
    for (size_t n = 1; n <= s.size(); ++n) {
        const std::string_view digits = s.substr(0, n);
        if (!(std::isdigit(static_cast<unsigned char>(digits.back())) || (n == 1 && digits[0] == '-'))) break;
        if (digits == "-") continue;
        char* end = nullptr;
        const std::string d(digits);
        const long v = std::strtol(d.c_str(), &end, 10);
        if (v >= lo && v <= hi && match(rest, s.substr(n))) return true;
    }
    return false;
}

bool match(std::string_view g, std::string_view s) {
    while (!g.empty()) {
        const char c = g[0];
        if (c == '*') {
            const bool any = g.size() > 1 && g[1] == '*';
            const std::string_view rest = g.substr(any ? 2 : 1);
            for (size_t n = 0; n <= s.size(); ++n) {
                if (match(rest, s.substr(n))) return true;
                if (n < s.size() && s[n] == '/' && !any) return false;
            }
            return false;
        }
        if (c == '?') {
            if (s.empty() || s[0] == '/') return false;
            g.remove_prefix(1), s.remove_prefix(1);
            continue;
        }
        if (c == '[') {
            const size_t end = g.find(']', 2);
            if (end != std::string_view::npos && g.substr(1, end - 1).find('/') == std::string_view::npos) {
                if (s.empty() || s[0] == '/') return false;
                std::string_view set = g.substr(1, end - 1);
                const bool negated = !set.empty() && (set[0] == '!' || set[0] == '^');
                if (negated) set.remove_prefix(1);
                bool in = false;
                for (size_t i = 0; i < set.size(); ++i) {
                    if (i + 2 < set.size() && set[i + 1] == '-') {
                        in = in || (s[0] >= set[i] && s[0] <= set[i + 2]);
                        i += 2;
                    } else {
                        in = in || s[0] == set[i];
                    }
                }
                if (in == negated) return false;
                g.remove_prefix(end + 1), s.remove_prefix(1);
                continue;
            }
            // (No closing bracket: a [ as it is.)
        }
        if (c == '{') {
            const size_t end = closing(g, 0);
            if (end != std::string_view::npos) {
                const std::string_view in = g.substr(1, end - 1), rest = g.substr(end + 1);
                if (const size_t dots = in.find(".."); dots != std::string_view::npos && in.find(',') == std::string_view::npos) {
                    const std::string a(in.substr(0, dots)), b(in.substr(dots + 2));
                    char *ea = nullptr, *eb = nullptr;
                    const long lo = std::strtol(a.c_str(), &ea, 10), hi = std::strtol(b.c_str(), &eb, 10);
                    if (!a.empty() && !b.empty() && *ea == '\0' && *eb == '\0') return number_then(std::min(lo, hi), std::max(lo, hi), rest, s);
                }
                // Alternatives: each with the rest after it.
                int depth = 0;
                size_t from = 0;
                bool any = false;
                for (size_t i = 0; i <= in.size(); ++i) {
                    if (i < in.size() && in[i] == '\\') {
                        ++i;
                        continue;
                    }
                    if (i < in.size() && in[i] == '{') ++depth;
                    else if (i < in.size() && in[i] == '}') --depth;
                    else if (i == in.size() || (in[i] == ',' && depth == 0)) {
                        any = true;
                        if (match(std::string(in.substr(from, i - from)) + std::string(rest), s)) return true;
                        from = i + 1;
                    }
                }
                if (any) return false;
            }
        }
        if (c == '\\' && g.size() > 1) g.remove_prefix(1);
        if (s.empty() || s[0] != g[0]) return false;
        g.remove_prefix(1), s.remove_prefix(1);
    }
    return s.empty();
}

int as_bool(std::string_view v) { return v == "true" ? 1 : v == "false" ? 0 : -1; }

int as_int(std::string_view v) {
    if (v.empty() || v.size() > 4 || !std::ranges::all_of(v, [](char c) { return std::isdigit(static_cast<unsigned char>(c)); })) return -1;
    return std::atoi(std::string(v).c_str());
}

}  // namespace

bool editorconfig_glob(std::string_view glob, std::string_view name) {
    if (glob.find('/') == std::string_view::npos) {
        const size_t slash = name.rfind('/');
        return match(glob, slash == std::string_view::npos ? name : name.substr(slash + 1));
    }
    if (glob.starts_with('/')) glob.remove_prefix(1);
    return match(glob, name);
}

bool editorconfig_apply(std::string_view text, const std::string& file, std::string_view rel, EditorConfig* ec) {
    if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
    bool root = false, in_section = false, matched = false;
    u32 line_no = 0;
    auto set = [&](const std::string& key, std::string_view value) {
        const std::string v = str_lower(value);
        int* field = nullptr;
        int got = -1;
        if (key == "indent_style") field = &ec->indent_tabs, got = v == "tab" ? 1 : v == "space" ? 0 : -1;
        else if (key == "indent_size") field = &ec->indent_size, got = v == "tab" ? 0 : as_int(v);
        else if (key == "tab_width") field = &ec->tab_width, got = as_int(v);
        else if (key == "end_of_line") field = &ec->crlf, got = v == "crlf" ? 1 : v == "lf" || v == "cr" ? 0 : -1;
        else if (key == "trim_trailing_whitespace") field = &ec->trim_trailing, got = as_bool(v);
        else if (key == "insert_final_newline") field = &ec->final_newline, got = as_bool(v);
        else if (key == "max_line_length") field = &ec->max_line_length, got = v == "off" ? 0 : as_int(v);
        if (!field) return;
        // ("unset" takes away what a section before said.)
        if (v == "unset") got = -1;
        else if (got < 0) return;
        *field = got;
        std::erase_if(ec->from, [&](const auto& f) { return f.first == key; });
        if (got >= 0) ec->from.emplace_back(key, file + ":" + std::to_string(line_no));
    };
    for (size_t at = 0; at <= text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string_view l = trim(text.substr(at, nl - at));
        at = nl + 1;
        ++line_no;
        if (l.empty() || l[0] == ';' || l[0] == '#') continue;
        if (l.front() == '[' && l.back() == ']') {
            in_section = true;
            matched = l.size() > 2 && editorconfig_glob(l.substr(1, l.size() - 2), rel);
            continue;
        }
        const size_t eq = l.find_first_of("=:");
        if (eq == std::string_view::npos) continue;
        const std::string key = str_lower(trim(l.substr(0, eq)));
        const std::string_view value = trim(l.substr(eq + 1));
        if (!in_section) {
            if (key == "root") root = str_lower(value) == "true";
            continue;
        }
        if (matched) set(key, value);
    }
    // (indent_size tab: as wide as tab_width; tab_width not given: indent_size's.)
    return root;
}

std::vector<EditorConfigWin> editorconfig_wins(const EditorConfig& ec, std::string_view path) {
    std::vector<EditorConfigWin> out;
    const auto place = [&](std::string_view property) -> std::string {
        for (const auto& [key, where] : ec.from) {
            if (key != property) continue;
            const size_t name = where.rfind('/');
            if (name == std::string::npos) return where;
            // (Its folder is the file's or one above it: a ".." for each between.)
            std::string up;
            for (size_t i = name + 1; i < path.size(); ++i)
                if (path[i] == '/') up += "../";
            return up + where.substr(name + 1);
        }
        return {};
    };
    const auto add = [&](const char* setting, std::string value, std::string where) {
        if (!where.empty()) out.push_back({setting, std::move(value), std::move(where)});
    };
    const std::string style = place("indent_style"), size = place("indent_size");
    if (ec.indent_tabs == 1) add("editor.indent_width", "tabs", style);
    else if (ec.indent_size > 0 && !size.empty()) add("editor.indent_width", std::to_string(ec.indent_size), size);
    else if (ec.indent_tabs == 0) add("editor.indent_width", ec.tab_width > 0 ? std::to_string(ec.tab_width) : "spaces", style);
    if (ec.tab_width > 0) add("editor.tab_width", std::to_string(ec.tab_width), place("tab_width").empty() ? size : place("tab_width"));
    if (ec.max_line_length >= 0) add("editor.ruler", ec.max_line_length ? std::to_string(ec.max_line_length) : "no ruler", place("max_line_length"));
    if (ec.final_newline >= 0) add("editor.final_newline", ec.final_newline ? "true" : "false", place("insert_final_newline"));
    if (ec.trim_trailing >= 0) add("editor.trim_trailing", ec.trim_trailing ? "true" : "false", place("trim_trailing_whitespace"));
    return out;
}

EditorConfig editorconfig_for(const std::string& file) {
    const std::string path = full_path(file);  // ("blit main.c": the folders above it are looked in too)
    EditorConfig ec;
    // The files from the nearest up, to the first that is root; applied from the farthest down.
    std::vector<std::pair<std::string, std::string>> files;  // (folder, text)
    std::string dir = path.substr(0, path.rfind('/'));
    for (int depth = 0; depth < 64 && !dir.empty(); ++depth) {
        std::string text;
        if (fs_read(dir + "/.editorconfig", &text, 1u << 20)) {
            files.emplace_back(dir, std::move(text));
            EditorConfig probe;
            if (editorconfig_apply(files.back().second, {}, {}, &probe)) break;
        }
        const size_t slash = dir.rfind('/');
        if (slash == std::string::npos || slash == 0) {
            if (dir != "/" && slash == 0) dir = "/";
            else break;
            continue;
        }
        dir.resize(slash);
    }
    for (auto it = files.rbegin(); it != files.rend(); ++it) {
        const std::string& folder = it->first == "/" ? std::string() : it->first;
        editorconfig_apply(it->second, it->first + "/.editorconfig", std::string_view(path).substr(folder.size() + 1), &ec);
    }
    if (ec.indent_size == 0 && ec.tab_width > 0) ec.indent_size = ec.tab_width;
    if (ec.tab_width < 0 && ec.indent_size > 0) ec.tab_width = ec.indent_size;
    return ec;
}

}  // namespace blit
