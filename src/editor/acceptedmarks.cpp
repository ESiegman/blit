#include "acceptedmarks.hpp"

#include <algorithm>
#include <cctype>
#include <memory>
#include <set>

#include "fsio.hpp"
#include "misra.hpp"
#include "paths.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr std::string_view kSpaces = " \t\r";
std::string_view trimmed(std::string_view s) { return str_trim(s, kSpaces); }

bool ends_any(std::string_view s, std::initializer_list<std::string_view> ends) {
    return std::ranges::any_of(ends, [&](std::string_view e) { return s.ends_with(e); });
}
bool verilog(std::string_view p) { return ends_any(p, {".v", ".sv", ".vh", ".svh"}); }
bool c_family(std::string_view p) { return ends_any(p, {".c", ".h", ".cc", ".hh", ".cpp", ".hpp", ".cxx", ".hxx", ".inl", ".ino", ".m", ".mm", ".cu", ".cppm"}); }
bool cppcheck_list(std::string_view p) { return path_base(p) == "cppcheck-suppressions.txt" || path_base(p) == ".cppcheck-suppressions"; }

bool number(std::string_view s, u32* n) {
    if (s.empty() || s.size() > 9) return false;
    *n = 0;
    for (const char c : s) {
        if (c < '0' || c > '9') return false;
        *n = *n * 10 + static_cast<u32>(c - '0');
    }
    return true;
}

// ------------------------------------------------ a file of marks: a .vlt, cppcheck's list

// A line's comment taken off it ("": none), not one in quotes, nor a // within a word (a path's).
std::string_view take_comment(std::string_view* line, bool hash) {
    bool in = false;
    for (size_t i = 0; i < line->size(); ++i) {
        const char c = (*line)[i];
        if (c == '"') in = !in;
        if (in || (i > 0 && kSpaces.find((*line)[i - 1]) == std::string_view::npos)) continue;
        const bool slashes = line->substr(i, 2) == "//" || line->substr(i, 2) == "/*";
        if (!slashes && !(hash && c == '#')) continue;
        std::string_view said = trimmed(line->substr(i + (slashes ? 2 : 1)));
        if (said.ends_with("*/")) said = trimmed(said.substr(0, said.size() - 2));
        *line = trimmed(line->substr(0, i));
        return said;
    }
    return {};
}

// lint_off -rule X -file "X" -lines 1-2 -match "X"
bool read_lint_off(std::string_view line, Accepted* a) {
    constexpr std::string_view kWord = "lint_off";
    if (!line.starts_with(kWord) || (line.size() > kWord.size() && kSpaces.find(line[kWord.size()]) == std::string_view::npos)) return false;
    line.remove_prefix(kWord.size());
    const auto word = [&] {
        line = trimmed(line);
        std::string w;
        if (line.starts_with('"')) {
            const size_t e = std::min(line.find('"', 1), line.size());
            w = line.substr(1, e - 1);
            line.remove_prefix(std::min(e + 1, line.size()));
        } else {
            const size_t e = std::min(line.find_first_of(" \t"), line.size());
            w = line.substr(0, e);
            line.remove_prefix(e);
        }
        return w;
    };
    while (!trimmed(line).empty()) {
        const std::string flag = word();
        if (flag == "-rule" || flag == "-msg") {
            a->what = word();
        } else if (flag == "-file") {
            a->where = word();
        } else if (flag == "-match") {
            a->words = word();
        } else if (flag == "-lines") {
            std::string lines = word();
            while (trimmed(line).starts_with('-') && trimmed(line).size() > 1 && (trimmed(line)[1] == ' ' || std::isdigit(static_cast<unsigned char>(trimmed(line)[1])))) lines += word();
            if (lines.ends_with('-')) lines += word();
            const size_t dash = lines.find('-');
            if (!number(lines.substr(0, dash), &a->first)) a->partly = true;
            a->last = a->first;
            if (dash != std::string::npos && !number(lines.substr(dash + 1), &a->last)) a->partly = true;
        } else {  // (-contents, -scope: what blit does not weigh)
            a->partly = true;
            if (!trimmed(line).starts_with('-')) word();
        }
    }
    return true;
}

// id:file:line, id:file, id, :file
bool read_suppression(std::string_view line, Accepted* a) {
    const size_t colon = line.find(':');
    a->what = trimmed(line.substr(0, colon));
    if (a->what.find_first_of(" \t<") != std::string::npos) return false;
    if (colon == std::string_view::npos) return !a->what.empty();
    std::string_view rest = line.substr(colon + 1);
    if (const size_t c = rest.rfind(':'); c != std::string_view::npos && number(rest.substr(c + 1), &a->first)) a->last = a->first, rest = rest.substr(0, c);
    a->where = trimmed(rest);
    return true;
}

std::vector<Accepted> listed(const std::string& path, std::string_view text, bool vlt) {
    std::vector<Accepted> out;
    std::string before;    // what the comment lines right before say
    bool used = false;     // (an entry has taken it: another comment begins anew)
    std::string_view line;
    for (u32 n = 1; !text.empty(); ++n) {
        const size_t e = text.find('\n');
        line = trimmed(text.substr(0, e));
        text = e == std::string_view::npos ? std::string_view() : text.substr(e + 1);
        if (line.empty()) {
            before.clear(), used = false;
            continue;
        }
        std::string_view rest = line;
        const std::string_view said = take_comment(&rest, !vlt);
        if (rest.empty()) {
            if (used) before.clear(), used = false;
            before += (before.empty() ? "" : " ") + std::string(said);
            continue;
        }
        Accepted a;
        a.kind = vlt ? Accepted::kVerilator : Accepted::kCppcheck;
        a.file = path, a.line = n;
        if (!(vlt ? read_lint_off(rest, &a) : read_suppression(rest, &a))) {
            before.clear(), used = false;
            continue;
        }
        a.reason = accepted_comment_read(said.empty() ? std::string_view(before) : said, &a.until);
        used = true;
        out.push_back(std::move(a));
    }
    return out;
}

// ------------------------------------------------ comments in a source

// Where the comment on a line begins (npos: none), by the source's language.
size_t comment_at(std::string_view path, std::string_view line) {
    const bool hash = ends_any(path, {".py", ".rb", ".sh", ".yml", ".yaml", ".tf"}), dash = path.ends_with(".lua");
    char in = 0;
    for (size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (in) {
            if (c == '\\') ++i;
            else if (c == in) in = 0;
            continue;
        }
        // (' is a string's in some languages; Verilog's 4'd3 and C's digits' are not.)
        if (c == '"' || (c == '\'' && !verilog(path) && !c_family(path))) in = c;
        else if (hash ? c == '#' : dash ? line.substr(i, 2) == "--" : line.substr(i, 2) == "//" || line.substr(i, 2) == "/*") return i;
    }
    // (A line inside a comment of several.)
    const std::string_view t = trimmed(line);
    return !hash && !dash && t.starts_with('*') ? line.find('*') : std::string_view::npos;
}

std::string_view comment_words(std::string_view s) {
    s = trimmed(s);
    while (!s.empty() && std::string_view("/*#-!").find(s.front()) != std::string_view::npos) s.remove_prefix(1);
    s = trimmed(s);
    while (s.ends_with("*/")) s = trimmed(s.substr(0, s.size() - 2));
    return s;
}

struct MarkWord {
    const char* word;
    Accepted::Kind kind;
    bool (*in)(std::string_view path);  // (null: any source)
};
constexpr MarkWord kMarks[] = {
    {"verilator lint_off", Accepted::kVerilator, verilog},
    {"cppcheck-suppress", Accepted::kCppcheck, c_family},
    {"NOLINT", Accepted::kTidy, c_family},
    {"nosemgrep", Accepted::kSemgrep, nullptr},
    {"ast-grep-ignore", Accepted::kAstGrep, nullptr},
};

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-'; }

// The names a mark has, from `*at`, which is put after them (false: it is no mark).
bool mark_names(const MarkWord& m, std::string_view s, size_t* at, std::vector<std::string>* names) {
    size_t i = *at;
    const auto take_list = [&](char close) {
        const size_t e = std::min(s.find(close, i), s.size());
        for (std::string_view one : str_split(s.substr(i, e - i), ',')) {
            one = trimmed(one);
            one = one.substr(0, one.find_first_of(" \t"));
            if (!one.empty()) names->push_back(std::string(one));
        }
        i = std::min(e + 1, s.size());
    };
    const auto take_word = [&](const char* more) {
        const size_t from = i;
        while (i < s.size() && (word_char(s[i]) || std::string_view(more).find(s[i]) != std::string_view::npos)) ++i;
        return std::string(s.substr(from, i - from));
    };
    const auto skip = [&] {
        while (i < s.size() && kSpaces.find(s[i]) != std::string_view::npos) ++i;
    };
    switch (m.kind) {
        case Accepted::kVerilator:
            for (;;) {
                skip();
                const size_t from = i;
                const std::string w = take_word("");
                if (w.empty() || !std::ranges::all_of(w, [](char c) { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; })) {
                    i = from;
                    break;
                }
                names->push_back(w);
                if (i < s.size() && s[i] == ',') ++i;
            }
            break;
        case Accepted::kCppcheck: {
            const std::string more = take_word("");
            if (more == "-end" || (!more.empty() && more != "-begin" && more != "-file" && more != "-macro")) return false;
            skip();
            if (i < s.size() && s[i] == '[') ++i, take_list(']');
            else if (std::string w = take_word(".*:"); !w.empty()) names->push_back(std::move(w));
            break;
        }
        case Accepted::kTidy: {
            const std::string more = take_word("");
            if (!more.empty() && more != "NEXTLINE" && more != "BEGIN") return false;
            if (i < s.size() && s[i] == '(') ++i, take_list(')');
            else names->push_back("*");
            break;
        }
        default: {
            if (i < s.size() && word_char(s[i])) return false;
            if (i < s.size() && s[i] == ':') {
                ++i;
                for (;;) {
                    skip();
                    std::string w = take_word(".");
                    if (w.empty()) break;
                    names->push_back(std::move(w));
                    if (i < s.size() && s[i] == ',') ++i;
                    else break;
                }
            }
            if (names->empty()) names->push_back("*");
            break;
        }
    }
    *at = i;
    return !names->empty();
}

std::vector<Accepted> commented(const std::string& path, std::string_view text) {
    std::vector<Accepted> out;
    std::set<size_t> lines;  // where one of them begins that a mark is in
    for (const MarkWord& m : kMarks) {
        if (m.in && !m.in(path)) continue;
        for (size_t at = text.find(m.word); at != std::string_view::npos; at = text.find(m.word, at + 1)) {
            const size_t nl = at == 0 ? std::string_view::npos : text.rfind('\n', at - 1);
            lines.insert(nl == std::string_view::npos ? 0 : nl + 1);
        }
    }
    u32 n = 1;
    size_t counted = 0;
    for (const size_t start : lines) {
        n += static_cast<u32>(std::ranges::count(text.substr(counted, start - counted), '\n'));
        counted = start;
        const std::string_view line = text.substr(start, text.find('\n', start) - start);
        const size_t c = comment_at(path, line);
        if (c == std::string_view::npos) continue;
        const std::string_view said = line.substr(c);
        std::vector<Accepted> here;
        size_t last = 0;  // after the last mark's names
        for (const MarkWord& m : kMarks) {
            if (m.in && !m.in(path)) continue;
            for (size_t at = said.find(m.word); at != std::string_view::npos; at = said.find(m.word, at + 1)) {
                if (at > 0 && word_char(said[at - 1])) continue;
                size_t e = at + std::string_view(m.word).size();
                std::vector<std::string> names;
                if (!mark_names(m, said, &e, &names)) continue;
                last = std::max(last, e);
                for (std::string& name : names) {
                    Accepted a;
                    a.kind = m.kind, a.what = std::move(name), a.where = path, a.file = path, a.line = n, a.first = a.last = n, a.beside = true;
                    here.push_back(std::move(a));
                }
            }
        }
        if (here.empty()) continue;
        std::string_view why = trimmed(said.substr(last));
        while (!why.empty() && std::string_view(";:,-/ ").find(why.front()) != std::string_view::npos) why.remove_prefix(1);
        why = comment_words(why);
        std::string reason, until;
        if (!why.empty()) {
            reason = accepted_comment_read(why, &until);
        } else if (trimmed(line.substr(0, c)).empty()) {
            // The comment on the line before, another mark's line passed over.
            for (size_t s = start; s > 0;) {
                const size_t e = s - 1, b = e == 0 ? 0 : text.rfind('\n', e - 1) + 1;  // (npos + 1: 0)
                const std::string_view above = text.substr(b, e - b);
                s = b;
                const size_t k = comment_at(path, above);
                if (k == std::string_view::npos || !trimmed(above.substr(0, k)).empty()) break;
                if (lines.contains(b)) continue;
                reason = accepted_comment_read(comment_words(above.substr(k)), &until);
                break;
            }
        }
        // (A comment of its own is for the code after it, whose line cppcheck may name.)
        if (trimmed(line.substr(0, c)).empty()) {
            u32 to = n;
            for (size_t s = text.find('\n', start); s != std::string_view::npos; s = text.find('\n', s + 1)) {
                const std::string_view next = text.substr(s + 1, text.find('\n', s + 1) - s - 1);
                ++to;
                const size_t k = comment_at(path, next);
                if (trimmed(next.substr(0, k)).empty()) continue;
                for (Accepted& a : here) a.last = to;
                break;
            }
        }
        for (Accepted& a : here) {
            a.reason = reason, a.until = until;
            out.push_back(std::move(a));
        }
    }
    return out;
}

}  // namespace

std::vector<Accepted> accepted_marks(const std::string& path, std::string_view text) {
    if (path.ends_with(".vlt")) return listed(path, text, true);
    if (cppcheck_list(path)) return listed(path, text, false);
    return commented(path, text);
}

std::vector<Accepted> accepted_marks_under(const std::string& root, std::stop_token stop, bool* all) {
    constexpr size_t kMost = 50'000;
    constexpr int kDeep = 16;
    std::vector<Accepted> out;
    size_t seen = 0;
    *all = true;
    const auto walk = [&](const auto& self, const std::string& dir, int left) -> void {
        const std::vector<FsEntry> entries = fs_list(dir);
        std::vector<std::string> names;
        for (const FsEntry& e : entries)
            if (e.dir) names.push_back(e.name);
        const std::vector<std::string> skip = misra_vendor_dirs(names, [](const std::string&, const void*) { return true; }, nullptr);
        for (const FsEntry& e : entries) {
            if (stop.stop_requested()) return;
            const std::string p = dir + "/" + e.name;
            if (e.dir) {
                if (left > 0 && !e.name.starts_with('.') && e.name != "node_modules" && std::ranges::find(skip, e.name) == skip.end()) self(self, p, left - 1);
                continue;
            }
            if (!cppcheck_list(e.name) && !verilog(e.name) && !c_family(e.name) &&
                !ends_any(e.name, {".vlt", ".py", ".js", ".jsx", ".ts", ".tsx", ".go", ".rs", ".java", ".kt", ".rb", ".php", ".cs", ".swift", ".scala", ".lua", ".sh", ".yml", ".yaml", ".tf"}))
                continue;
            if (++seen > kMost) {
                *all = false;
                return;
            }
            std::string text;
            if (!fs_read(p, &text, 4u << 20)) continue;
            for (Accepted& a : accepted_marks(p, text)) out.push_back(std::move(a));
        }
    };
    walk(walk, root, kDeep);
    return out;
}

// ---------------------------------------------------------------- cppcheck

std::vector<CppcheckUnused> cppcheck_unused(std::string_view out) {
    constexpr std::string_view kSaid = "Unmatched suppression: ", kId = " [unmatchedSuppression]";
    std::vector<CppcheckUnused> found;
    for (std::string_view line : str_split(out, '\n')) {
        line = trimmed(line);
        if (!line.ends_with(kId)) continue;
        line.remove_suffix(kId.size());
        const size_t at = line.find(kSaid);
        if (at == std::string_view::npos) continue;
        CppcheckUnused u;
        u.id = trimmed(line.substr(at + kSaid.size()));
        // (file:line:col: information: )
        std::string_view where = trimmed(line.substr(0, at));
        if (const size_t kind = where.rfind(": ", where.size() > 1 ? where.size() - 2 : 0); kind != std::string_view::npos) where = where.substr(0, kind);
        u32 col = 0;
        const size_t c2 = where.rfind(':'), c1 = c2 == std::string_view::npos || c2 == 0 ? std::string_view::npos : where.rfind(':', c2 - 1);
        if (c1 == std::string_view::npos || !number(where.substr(c1 + 1, c2 - c1 - 1), &u.line) || !number(where.substr(c2 + 1), &col)) continue;
        u.path = where.substr(0, c1);
        if (u.path == "nofile" || u.path == "*") u.path.clear();
        if (!u.id.empty()) found.push_back(std::move(u));
    }
    return found;
}

AcceptedLook cppcheck_look(const std::string& root, std::vector<CppcheckUnused> unused, bool misra) {
    AcceptedLook l;
    l.root = root;
    l.use = [root, misra, unused = std::move(unused)](const Accepted& a) -> AcceptedUse {
        if (a.kind != Accepted::kCppcheck || a.what.starts_with("misra-") != misra) return {};
        const auto whole = [&](const std::string& p) { return p.empty() || p.starts_with('/') ? p : root + "/" + p; };
        for (const CppcheckUnused& u : unused) {
            if (u.id != a.what) continue;
            // (A comment's is told at its own line or at the line it is for, which comes after it.)
            const bool same = a.beside ? whole(u.path) == a.file && (u.line == a.first || u.line == a.last) : whole(u.path) == whole(a.where) && (!a.first || !u.line || u.line == a.first);
            if (same) return {0, "cppcheck finds no " + a.what + " there now"};
        }
        return {};
    };
    return l;
}

// ---------------------------------------------------------------- Verilator

AcceptedUse verilator_use(const VerilatorLook& l, const Accepted& a) {
    // (What blit's lint does not ask Verilator for, or asks another way: nothing can be said of it.)
    static constexpr std::string_view kNotAsked[] = {"DECLFILENAME", "MULTITOP", "STMTDLY", "IMPERFECTSCH", "UNSUPPORTED"};
    if (a.kind != Accepted::kVerilator || a.beside || a.partly || std::ranges::find(kNotAsked, a.what) != std::end(kNotAsked)) return {};
    // A source by any of the names a build may give it.
    const auto named = [&](const std::string& full) {
        if (a.where.empty() || accepted_name(a.where, full, true)) return true;
        for (const std::string& from : {l.dir, l.root})
            if (full.starts_with(from + "/") && accepted_name(a.where, std::string_view(full).substr(from.size() + 1), true)) return true;
        return accepted_name(a.where, path_base(full), true);
    };
    const std::string rule = a.what.empty() ? "warning" : a.what;
    if (std::ranges::none_of(l.linted, named)) {
        if (a.where.empty() || std::ranges::any_of(l.sources, named)) return {};
        return {0, "the project has no source that is " + a.where};
    }
    i64 n = 0;
    std::set<u32> elsewhere;  // the lines the same warning is at now
    std::string file;
    for (const AcceptedFinding& f : l.found) {
        if (!named(f.where)) continue;
        Accepted any = a;
        any.where.clear(), any.first = any.last = 0;
        if (!accepted_matches(any, f)) continue;
        file = path_base(f.where);
        if (!a.first || (f.line >= a.first && f.line <= a.last)) ++n;
        else elsewhere.insert(f.line);
    }
    if (n) return {n, {}};
    // (Of a file it did not read, nothing is known.)
    if (std::ranges::any_of(l.sources, [&](const std::string& s) { return named(s) && std::ranges::find(l.linted, s) == l.linted.end(); })) return {};
    if (!a.first) return {0, "Verilator has no " + rule + " in " + (a.where.empty() ? "the design" : a.where) + " now"};
    const std::string at = a.first == a.last ? "line " + std::to_string(a.first) : "lines " + std::to_string(a.first) + " to " + std::to_string(a.last);
    std::string why = "Verilator has no " + rule + " at " + at + " of " + a.where + " now";
    if (!elsewhere.empty()) {
        why += elsewhere.size() == 1 ? "; there is one at line " : "; there are some at lines ";
        size_t k = 0;
        for (const u32 line : elsewhere) {
            if (k == 5) {
                why += " and others";
                break;
            }
            why += (k++ ? ", " : "") + std::to_string(line);
        }
    }
    return {0, why};
}

}  // namespace blit
