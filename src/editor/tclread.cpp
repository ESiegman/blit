#include "tclread.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <optional>
#include <utility>

namespace blit {

size_t tcl_command_end(std::string_view s, size_t at) {
    std::string in;  // (what closes each {, [ and " it is in)
    for (size_t i = at; i < s.size(); ++i) {
        const char c = s[i];
        if (c == '\\') {
            if (i + 2 < s.size() && s[i + 1] == '\r' && s[i + 2] == '\n') ++i;
            ++i;
        } else if (!in.empty() && c == in.back()) {
            in.pop_back();
        } else if (c == '{' && (in.empty() || in.back() != '"')) {
            in += '}';
        } else if (c == '[' && (in.empty() || in.back() != '}')) {
            in += ']';
        } else if (c == '"' && (in.empty() || in.back() == ']')) {
            in += '"';
        } else if (in.empty() && (c == '\n' || c == ';' || c == '}' || c == ']')) {
            return i;
        }
    }
    return s.size();
}

std::vector<TclCmd> tcl_commands(std::string_view s) {
    std::vector<TclCmd> out;
    TclCmd cmd;
    u32 line = 1;
    size_t i = 0;
    bool spread = false;
    auto end_cmd = [&] {
        if (!cmd.words.empty()) out.push_back(std::move(cmd));
        cmd = TclCmd{};
        spread = false;
    };
    while (i < s.size()) {
        const char c = s[i];
        if (c == '\n' || c == ';') {
            if (c == '\n') ++line;
            ++i;
            end_cmd();
            continue;
        }
        if (c == ' ' || c == '\t' || c == '\r') {
            ++i;
            continue;
        }
        if (c == '\\' && i + 1 < s.size() && (s[i + 1] == '\n' || (s[i + 1] == '\r' && i + 2 < s.size() && s[i + 2] == '\n'))) {  // (a line continued)
            i += s[i + 1] == '\n' ? 2 : 3;
            ++line;
            continue;
        }
        if (c == '#' && cmd.words.empty()) {
            while (i < s.size() && s[i] != '\n') ++i;
            continue;
        }
        if (s.substr(i, 3) == "{*}" && i + 3 < s.size() && !std::isspace(static_cast<unsigned char>(s[i + 3])) && s[i + 3] != ';') {
            spread = true;
            i += 3;
            continue;
        }
        if (cmd.words.empty()) cmd.line = line;
        cmd.lines.push_back(line);
        cmd.braced.push_back(c == '{');
        cmd.spread.push_back(std::exchange(spread, false));
        std::string w;
        if (c == '{') {
            int depth = 0;
            size_t j = i;
            for (; j < s.size(); ++j) {
                if (s[j] == '\n') ++line;
                if (s[j] == '\\') {
                    if (++j < s.size() && s[j] == '\n') ++line;
                    continue;
                }
                if (s[j] == '{') ++depth;
                else if (s[j] == '}' && --depth == 0) break;
            }
            w = std::string(s.substr(i + 1, std::min(j, s.size()) - i - 1));
            i = std::min(j + 1, s.size());
        } else if (c == '"') {
            size_t j = i + 1;
            for (; j < s.size() && s[j] != '"'; ++j) {
                if (s[j] == '\n') ++line;
                if (s[j] == '\\' && ++j < s.size() && s[j] == '\n') ++line;
            }
            w = std::string(s.substr(i + 1, std::min(j, s.size()) - i - 1));
            i = std::min(j + 1, s.size());
        } else {
            int depth = 0;  // (brackets, kept whole)
            size_t j = i;
            for (; j < s.size(); ++j) {
                const char d = s[j];
                if (d == '\\' && j + 1 < s.size()) {
                    if (depth == 0 && (s[j + 1] == '\n' || s.substr(j + 1, 2) == "\r\n")) break;
                    if (s[++j] == '\n') ++line;
                    continue;
                }
                if (d == '[') ++depth;
                else if (d == ']' && depth > 0) --depth;
                else if (depth == 0 && (d == ' ' || d == '\t' || d == '\n' || d == ';' || d == '\r')) break;
                else if (d == '\n') ++line;
            }
            w = std::string(s.substr(i, std::min(j, s.size()) - i));
            i = std::min(j, s.size());
        }
        cmd.words.push_back(std::move(w));
    }
    end_cmd();
    return out;
}

std::vector<std::string> tcl_words(std::string_view s) {
    std::vector<std::string> out;
    for (TclCmd& c : tcl_commands(s))
        for (std::string& w : c.words) out.push_back(std::move(w));
    return out;
}

std::string tcl_element(std::string_view s) {
    if (s.empty()) return "{}";
    if (s.front() == '[' && s.back() == ']') return std::string(s);  // (objects: get_ports' and the like)
    return s.find_first_of(" \t\n\r;\"[]$#\\") == std::string_view::npos ? std::string(s) : "{" + std::string(s) + "}";
}

std::string tcl_unescaped(std::string_view s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size()) ++i;
        out += s[i];
    }
    return out;
}

namespace {

constexpr size_t kMostCommands = 200'000;
constexpr int kDeepest = 24;

// A sum of numbers: + - * / and brackets.
struct Sum {
    std::string_view s;
    size_t i = 0;
    int depth = 0;
    bool ok = true;

    void space() {
        while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
    }
    double atom() {
        space();
        if (i >= s.size() || depth > 100) return ok = false, 0;
        if (s[i] == '-' || s[i] == '+') {
            const bool minus = s[i++] == '-';
            ++depth;
            const double v = atom();
            --depth;
            return minus ? -v : v;
        }
        if (s[i] == '(') {
            ++i, ++depth;
            const double v = sum();
            --depth;
            space();
            if (i >= s.size() || s[i] != ')') return ok = false, 0;
            ++i;
            return v;
        }
        size_t e = i;
        while (e < s.size() && (std::isdigit(static_cast<unsigned char>(s[e])) || s[e] == '.' || ((s[e] == 'e' || s[e] == 'E') && e > i) || ((s[e] == '-' || s[e] == '+') && e > i && (s[e - 1] == 'e' || s[e - 1] == 'E')))) ++e;
        if (e == i) return ok = false, 0;
        const double v = std::atof(std::string(s.substr(i, e - i)).c_str());
        i = e;
        return v;
    }
    double product() {
        double v = atom();
        for (space(); ok && i < s.size() && (s[i] == '*' || s[i] == '/'); space()) {
            const bool times = s[i++] == '*';
            const double by = atom();
            if (!times && by == 0) return ok = false, 0;
            v = times ? v * by : v / by;
        }
        return v;
    }
    double sum() {
        double v = product();
        for (space(); ok && i < s.size() && (s[i] == '+' || s[i] == '-'); space()) {
            const bool plus = s[i++] == '+';
            const double by = product();
            v = plus ? v + by : v - by;
        }
        return v;
    }
};

// A path with its "." and ".." worked out ("../x" and "a/../../b" as far as they go).
std::string tidy(std::string_view p) {
    std::vector<std::string_view> parts;
    for (size_t i = 0; i <= p.size();) {
        const size_t e = std::min(p.find('/', i), p.size());
        const std::string_view s = p.substr(i, e - i);
        if (s == ".." && !parts.empty() && parts.back() != "..") parts.pop_back();
        else if (!s.empty() && s != "." && (s != ".." || !p.starts_with('/'))) parts.push_back(s);
        i = e + 1;
    }
    std::string out;
    for (const std::string_view s : parts) out += (out.empty() && !p.starts_with('/') ? "" : "/") + std::string(s);
    return out.empty() ? std::string(p.starts_with('/') ? "/" : ".") : out;
}

std::optional<std::string> worked_out(std::string_view text) {
    Sum x{text};
    const double v = x.sum();
    x.space();
    if (!x.ok || x.i != text.size()) return std::nullopt;
    char b[40];
    std::snprintf(b, sizeof b, "%.9g", v);
    return std::string(b);
}

struct Runner {
    const TclIo& io;
    std::map<std::string, std::string> vars{};
    std::vector<TclRan> out{};

    // A word's $variables and [commands] put in. `inside`: in brackets that
    // stay as they are, where a value of several words is one word.
    std::string put_in(std::string_view w, bool inside, bool* known, int depth) {
        std::string r;
        for (size_t i = 0; i < w.size(); ++i) {
            const char c = w[i];
            if (c == '\\' && i + 1 < w.size()) {
                if (inside) r += c;
                r += w[++i];
                continue;
            }
            if (c == '{' && inside) {  // (in braces: as it is)
                size_t j = i;
                for (int n = 0; j < w.size(); ++j) {
                    if (w[j] == '\\') {
                        ++j;
                        continue;
                    }
                    if (w[j] == '{') ++n;
                    else if (w[j] == '}' && --n == 0) break;
                }
                j = std::min(j, w.size() - 1);
                r += w.substr(i, j + 1 - i);
                i = j;
                continue;
            }
            if (c == '$' && i + 1 < w.size()) {
                size_t from = i + 1, end = from;
                bool braces = false;
                if (w[from] == '{') {
                    braces = true;
                    end = w.find('}', ++from);
                    if (end == std::string_view::npos) end = w.size();
                } else {
                    while (end < w.size() && (std::isalnum(static_cast<unsigned char>(w[end])) || w[end] == '_' || w[end] == ':')) ++end;
                    if (end > from && end < w.size() && w[end] == '(') {
                        end = w.find(')', end);
                        end = end == std::string_view::npos ? w.size() : end + 1;
                    }
                }
                if (end == from) {
                    r += c;
                    continue;
                }
                std::string name(w.substr(from, end - from));
                if (name.starts_with("::")) name.erase(0, 2);
                const std::string whole(w.substr(i, end + (braces && end < w.size()) - i));
                i = end - (braces && end < w.size() ? 0 : 1);
                if (name.starts_with("env(") && name.ends_with(')')) {
                    const std::string v = io.env ? io.env(name.substr(4, name.size() - 5)) : std::string();
                    if (v.empty()) *known = false;
                    r += v.empty() ? whole : inside ? tcl_element(v) : v;
                } else if (const auto it = vars.find(name); it != vars.end()) {
                    r += inside ? tcl_element(it->second) : it->second;
                } else {
                    *known = false;
                    r += whole;
                }
                continue;
            }
            if (c == '[') {
                size_t j = i;
                for (int n = 0; j < w.size(); ++j) {
                    if (w[j] == '\\') {
                        ++j;
                        continue;
                    }
                    if (w[j] == '[') ++n;
                    else if (w[j] == ']' && --n == 0) break;
                }
                j = std::min(j, w.size());
                const std::string v = asked(w.substr(i + 1, j - i - 1), known, depth + 1);
                r += inside ? tcl_element(v) : v;
                i = j;
                continue;
            }
            r += c;
        }
        return r;
    }

    // A command in brackets: what it gives, where that can be told; one that
    // names objects of the design ([get_ports ...]) as it is, in its brackets.
    std::string asked(std::string_view inner, bool* known, int depth) {
        if (depth > kDeepest) return *known = false, "[" + std::string(inner) + "]";
        if (inner.find_first_not_of("0123456789:*-") == std::string_view::npos) return "[" + std::string(inner) + "]";  // (led[0], as Vivado has it with no braces)
        const std::vector<TclCmd> cmds = tcl_commands(inner);
        if (cmds.size() != 1) return *known = false, "[" + std::string(inner) + "]";
        const TclCmd& c = cmds[0];
        bool sure = true;
        std::vector<std::string> w;
        for (size_t k = 0; k < c.words.size(); ++k) {
            std::string x = c.braced[k] ? c.words[k] : put_in(c.words[k], false, &sure, depth);
            if (c.spread[k])
                for (std::string& e : tcl_words(x)) w.push_back(std::move(e));
            else w.push_back(std::move(x));
        }
        auto list = [](const std::vector<std::string>& v, size_t from) {
            std::string s;
            for (size_t k = from; k < v.size(); ++k) s += (s.empty() ? "" : " ") + tcl_element(v[k]);
            return s;
        };
        const std::string sub = w.size() > 1 ? w[1] : std::string();
        if (sure && w[0] == "expr") {
            std::string text;
            bool all = true;
            for (size_t k = 1; k < w.size(); ++k) text += (k > 1 ? " " : "") + (c.braced.size() > k && c.braced[k] ? put_in(w[k], false, &all, depth) : w[k]);
            if (const auto v = worked_out(text); v && all) return *v;
        } else if (sure && w[0] == "file" && w.size() >= 3) {
            const size_t slash = w[2].rfind('/'), dot = w[2].rfind('.');
            const bool has_dot = dot != std::string::npos && (slash == std::string::npos || dot > slash);
            if (sub == "join") {
                std::string p;
                for (size_t k = 2; k < w.size(); ++k) {
                    if (w[k].starts_with('/')) p.clear();
                    p += (p.empty() || p.ends_with('/') ? "" : "/") + w[k];
                }
                return p;
            }
            if (sub == "normalize") return tidy(w[2]);
            if (sub == "dirname") return slash == std::string::npos ? "." : slash == 0 ? "/" : w[2].substr(0, slash);
            if (sub == "tail") return w[2].substr(slash == std::string::npos ? 0 : slash + 1);
            if (sub == "rootname") return has_dot ? w[2].substr(0, dot) : w[2];
            if (sub == "extension") return has_dot ? w[2].substr(dot) : std::string();
        } else if (w[0] == "info" && sub == "script" && !io.script.empty()) {
            return io.script;
        } else if (w[0] == "pwd") {
            return ".";
        } else if (sure && w[0] == "list") {
            return list(w, 1);
        } else if (sure && w[0] == "concat") {
            std::string s;
            for (size_t k = 1; k < w.size(); ++k) s += (s.empty() ? "" : " ") + w[k];
            return s;
        } else if (sure && w[0] == "lindex" && w.size() == 3) {
            const std::vector<std::string> v = tcl_words(w[1]);
            const long k = w[2] == "end" ? static_cast<long>(v.size()) - 1 : std::strtol(w[2].c_str(), nullptr, 10);
            if (k >= 0 && static_cast<size_t>(k) < v.size()) return v[static_cast<size_t>(k)];
        } else if (sure && w[0] == "lsort" && w.size() == 2) {
            std::vector<std::string> v = tcl_words(w[1]);
            std::ranges::sort(v);
            return list(v, 0);
        } else if (sure && w[0] == "glob" && io.glob) {
            std::string dir, all;
            for (size_t k = 1; k < w.size(); ++k) {
                if (w[k] == "-directory" || w[k] == "-dir" || w[k] == "-path") {
                    if (++k < w.size()) dir = w[k] + "/";
                    continue;
                }
                if (w[k] == "-types" || w[k] == "-type") {
                    ++k;
                    continue;
                }
                if (w[k].starts_with('-')) continue;
                for (const std::string& f : io.glob(w[k].starts_with('/') ? w[k] : dir + w[k])) all += (all.empty() ? "" : " ") + tcl_element(f);
            }
            return all;
        }
        static constexpr std::string_view kObjects[] = {"get_", "all_", "filter", "remove_from_collection", "add_to_collection", "current_"};
        if (std::ranges::none_of(kObjects, [&](std::string_view p) { return w[0].starts_with(p); })) *known = false;
        // (Its own words again, with the values put in.)
        std::string text;
        for (size_t k = 0; k < c.words.size(); ++k) text += (k ? " " : "") + (c.braced[k] ? "{" + c.words[k] + "}" : c.words[k].starts_with('[') || c.words[k].find_first_of(" \t\n") == std::string::npos ? put_in(c.words[k], true, known, depth) : "{" + put_in(c.words[k], false, known, depth) + "}");
        return "[" + text + "]";
    }

    // Whether an `if`'s condition holds, where that can be told: a number, or one thing compared with another.
    std::optional<bool> holds(const std::string& cond, int depth) {
        bool known = true;
        const std::string c = put_in(cond, false, &known, depth);
        if (!known) return std::nullopt;
        auto side = [](std::string_view s) {
            while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
            while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
            if (s.size() > 1 && s.front() == '"' && s.back() == '"') s = s.substr(1, s.size() - 2);
            return worked_out(s).value_or(std::string(s));
        };
        if (c.find("&&") != std::string::npos || c.find("||") != std::string::npos) return std::nullopt;
        for (const std::string_view op : {"==", "!=", " eq ", " ne "})
            if (const size_t at = c.find(op); at != std::string::npos) return (side(c.substr(0, at)) == side(c.substr(at + op.size()))) == (op == "==" || op == " eq ");
        if (const auto v = worked_out(c)) return *v != "0";
        return std::nullopt;
    }

    void run(std::string_view text, u32 first, bool maybe, int depth) {
        if (depth > kDeepest) return;
        for (const TclCmd& c : tcl_commands(text)) {
            if (out.size() >= kMostCommands) return;
            TclRan r;
            r.line = c.line + first - 1, r.maybe = maybe;
            const std::string& name = c.words[0];
            const size_t n = c.words.size();
            auto body = [&](size_t k, bool in_if) {
                if (k < n) run(c.words[k], c.lines[k] + first - 1, maybe || in_if, depth + 1);
            };
            auto value = [&](size_t k, bool* known) { return c.braced[k] ? c.words[k] : put_in(c.words[k], false, known, 0); };
            if (name == "proc" || name == "package" || name == "namespace") continue;
            if (name == "if") {
                bool sure = true;  // (each condition before this one is known not to hold)
                for (size_t k = 1; k < n;) {
                    std::optional<bool> is = true;  // (else, or its body alone)
                    if (k == 1 || c.words[k] == "elseif") {
                        k += k > 1;
                        if (k < n) is = holds(c.words[k++], depth);
                    } else if (c.words[k] == "else") {
                        ++k;
                    }
                    if (k < n && !c.braced[k] && c.words[k] == "then") ++k;
                    if (is.value_or(true)) body(k, !sure || !is);
                    ++k;
                    if (sure && is == true) break;
                    sure &= is.has_value();
                }
                continue;
            }
            if (name == "catch" || name == "while" || name == "for") {
                body(name == "catch" ? 1 : name == "while" ? 2 : 4, name != "catch");
                continue;
            }
            if (name == "foreach" && n == 4) {
                bool known = true;
                const std::vector<std::string> names = tcl_words(c.words[1]), of = tcl_words(value(2, &known));
                if (known && !names.empty()) {
                    for (size_t k = 0; k < of.size() && out.size() < kMostCommands; k += names.size()) {
                        for (size_t j = 0; j < names.size(); ++j) vars[names[j]] = k + j < of.size() ? of[k + j] : std::string();
                        body(3, false);
                    }
                } else {
                    for (const std::string& v : names) vars.erase(v);
                    body(3, true);
                }
                continue;
            }
            for (size_t k = 0; k < n; ++k) {
                std::string x = value(k, &r.known);
                if (c.spread[k])
                    for (std::string& e : tcl_words(x)) r.words.push_back(std::move(e));
                else r.words.push_back(std::move(x));
            }
            if (r.words.empty()) continue;
            if (name == "set" && r.words.size() == 3) {
                if (r.known) vars[r.words[1]] = r.words[2];
                else vars.erase(r.words[1]);
                continue;
            }
            if (name == "lappend" && r.words.size() >= 2) {
                std::string& v = vars[r.words[1]];
                for (size_t k = 2; k < r.words.size(); ++k) v += (v.empty() ? "" : " ") + tcl_element(r.words[k]);
                if (!r.known) vars.erase(r.words[1]);
                continue;
            }
            if (name == "unset" && r.words.size() >= 2) {
                vars.erase(r.words.back());
                continue;
            }
            out.push_back(std::move(r));
        }
    }
};

}  // namespace

std::vector<TclRan> tcl_run(std::string_view text, const TclIo& io) {
    Runner r{io};
    r.run(text, 1, false, 0);
    return std::move(r.out);
}

}  // namespace blit
