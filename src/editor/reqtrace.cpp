// Requirements and what cites them (reqtrace.hpp).
#include "reqtrace.hpp"

#include <algorithm>
#include <cctype>
#include <map>

#include "callorder.hpp"
#include "codetext.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kNone = std::string_view::npos;
constexpr size_t kMostPlaces = 8;  // in one cell of the table

// Languages whose tests are in the file they test: what they start with
// there (to its end, by custom).
struct InlineTests {
    std::string_view lang, start;
};
constexpr InlineTests kInline[] = {{"rust", "#[cfg(test)]"}, {"zig", "\ntest \""}, {"d", "\nunittest"}};

bool digit(char c) { return c >= '0' && c <= '9'; }
bool id_byte(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-'; }

// The id that starts at `at` (whose byte before is no part of a word): its
// length, 0 for none.
size_t id_length(std::string_view s, size_t at) {
    size_t e = at;
    while (e < s.size() && (id_byte(s[e]) || (s[e] == '.' && e > at && digit(s[e - 1]) && e + 1 < s.size() && digit(s[e + 1])))) ++e;
    return note_requirement(s.substr(at, e - at)) ? e - at : 0;
}

// Each id in s told with where it is.
template <class F>
void each_id(std::string_view s, F&& tell) {
    for (size_t i = 0; i < s.size();) {
        if (!id_byte(s[i])) {
            ++i;
            continue;
        }
        size_t next = i;
        while (next < s.size() && id_byte(s[next])) ++next;
        if (const size_t n = id_length(s, i)) tell(i, n), next = i + n;
        i = next;
    }
}

// REQ-9 before REQ-10, FR-2.9 before FR-2.10, by prefix first.
bool id_less(std::string_view a, std::string_view b) {
    size_t i = 0, k = 0;
    while (i < a.size() && k < b.size()) {
        if (digit(a[i]) && digit(b[k])) {
            size_t ie = i, ke = k;
            while (ie < a.size() && digit(a[ie])) ++ie;
            while (ke < b.size() && digit(b[ke])) ++ke;
            std::string_view x = a.substr(i, ie - i), y = b.substr(k, ke - k);
            while (x.size() > 1 && x[0] == '0') x.remove_prefix(1);
            while (y.size() > 1 && y[0] == '0') y.remove_prefix(1);
            if (x.size() != y.size()) return x.size() < y.size();
            if (x != y) return x < y;
            i = ie, k = ke;
            continue;
        }
        if (a[i] != b[k]) return a[i] < b[k];
        ++i, ++k;
    }
    if (a.size() - i != b.size() - k) return a.size() - i < b.size() - k;
    return a < b;  // ("REQ-07" and "REQ-7")
}

// A note's text as words: without the marks of bold, code and links.
std::string plain(std::string_view s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '`' || (s[i] == '*' && i + 1 < s.size() && s[i + 1] == '*') || (i > 0 && s[i] == '*' && s[i - 1] == '*')) continue;
        if (s.compare(i, 2, "[[") == 0) {
            if (const size_t end = s.find("]]", i); end != kNone) {
                std::string_view in = s.substr(i + 2, end - i - 2);
                if (const size_t bar = in.find('|'); bar != kNone) in = in.substr(bar + 1);
                out += in;
                i = end + 1;
                continue;
            }
        }
        out += s[i];
    }
    return out;
}

// Text that says only itself in a table's cell. (Not \( or \[ for a round
// bracket: those start math.)
std::string cell(std::string_view s) {
    std::string out;
    for (const char c : s) {
        if (std::string_view("\\*_[]<>|#$~^=&!").contains(c)) out += '\\';
        out += c;
    }
    return out;
}

// A place as a link's address: nothing in it that means something there.
std::string address(std::string_view path, u32 line) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    for (const char c : path) {
        const u8 u = static_cast<u8>(c);
        if (std::isalnum(u) || u >= 0x80 || std::string_view("/-_.~").contains(c)) out += c;
        else out += '%', out += kHex[u >> 4], out += kHex[u & 15];
    }
    return out + "#L" + std::to_string(line + 1);
}

std::string link(const std::string& said, std::string_view path, u32 line) { return "[" + said + "](" + address(path, line) + ")"; }

// The places in one cell, a file's lines after its name once.
std::string places(const std::vector<ReqCite>& cites, const std::string& root) {
    std::string out;
    size_t n = 0;
    for (size_t i = 0; i < cites.size(); ++i, ++n) {
        if (n == kMostPlaces && cites.size() > kMostPlaces + 1) return out + " and " + std::to_string(cites.size() - n) + " more";
        const ReqCite& c = cites[i];
        const bool same = i > 0 && cites[i - 1].path == c.path;
        out += i ? ", " : "";
        out += link((same ? "" : cell(c.path) + ":") + std::to_string(c.line + 1), root + "/" + c.path, c.line);
    }
    return out;
}

std::string count(size_t n, const char* one) { return std::to_string(n) + " " + one + (n == 1 ? "" : "s"); }

}  // namespace

std::string req_prefix(std::string_view id) {
    const size_t dash = id.rfind('-');
    return dash == kNone ? std::string() : std::string(id.substr(0, dash + 1));
}

std::string req_at(std::string_view line, size_t at) {
    std::string first, here;
    each_id(line, [&](size_t from, size_t n) {
        if (first.empty()) first = line.substr(from, n);
        if (here.empty() && at >= from && at <= from + n) here = line.substr(from, n);
    });
    return here.empty() ? first : here;
}

std::vector<ReqCite> req_cites(std::string_view path, std::string_view lang, std::string_view text, const std::set<std::string>& prefixes) {
    std::vector<ReqCite> out;
    // (Most files name none: they are not taken apart.)
    if (std::ranges::none_of(prefixes, [&](const std::string& p) { return text.find(p) != kNone; })) return out;
    const CodeStyle& style = code_style(lang);
    if (!*style.line && !*style.open) return out;
    const bool test = co_test_path(path);
    size_t tests = kNone;
    for (const InlineTests& t : kInline)
        if (lang == t.lang) tests = text.find(t.start);
    CodeLexer lex(text, style);
    u32 line = 0;
    size_t start = 0;  // (the line's)
    for (CodeToken t = lex.next(); t.kind != CodeToken::kEnd; t = lex.next()) {
        if (!t.comment() && t.kind != CodeToken::kString) continue;
        each_id(text.substr(t.s, t.e - t.s), [&](size_t from, size_t n) {
            const size_t at = t.s + from;
            const std::string_view id = text.substr(at, n);
            if (!prefixes.contains(req_prefix(id))) return;
            for (size_t nl = text.find('\n', start); nl != kNone && nl < at; nl = text.find('\n', start)) start = nl + 1, ++line;
            for (size_t i = out.size(); i-- > 0 && out[i].line == line;)
                if (out[i].id == id) return;
            out.push_back({std::string(id), std::string(path), line, static_cast<u32>(at - start), test || at >= tests});
        });
    }
    return out;
}

std::vector<Requirement> req_read(const std::string& path, const std::vector<NoteBlock>& blocks) {
    std::vector<Requirement> out;
    for (const NoteBlock& b : blocks)
        if (note_requirement(b.id)) out.push_back({b.id, b.text, path, b.line, {}, {}});
    return out;
}

ReqTrace req_trace(std::vector<Requirement> written, std::vector<ReqCite> cites) {
    ReqTrace t;
    std::set<std::string> notes, prefixes;
    std::map<std::string, size_t, std::less<>> of;
    std::ranges::stable_sort(written, [](const Requirement& a, const Requirement& b) { return id_less(a.id, b.id); });
    for (Requirement& r : written) {
        notes.insert(r.path);
        prefixes.insert(req_prefix(r.id));
        if (!of.emplace(r.id, t.all.size()).second) t.again.push_back(std::move(r));
        else t.all.push_back(std::move(r));
    }
    t.notes = notes.size();
    std::ranges::stable_sort(cites, [](const ReqCite& a, const ReqCite& b) { return a.path != b.path ? a.path < b.path : a.line < b.line; });
    for (ReqCite& c : cites) {
        if (const auto it = of.find(c.id); it != of.end()) {
            Requirement& r = t.all[it->second];
            (c.test ? r.tests : r.code).push_back(std::move(c));
        } else if (prefixes.contains(req_prefix(c.id))) {
            t.unknown.push_back(std::move(c));
        }
    }
    std::ranges::stable_sort(t.unknown, [](const ReqCite& a, const ReqCite& b) { return id_less(a.id, b.id); });
    return t;
}

bool req_code_is(std::string_view code, std::string_view root, std::string_view home) {
    while (code.size() > 1 && code.ends_with('/')) code.remove_suffix(1);
    while (root.size() > 1 && root.ends_with('/')) root.remove_suffix(1);
    if (code.empty() || root.empty()) return false;
    if (code.starts_with("~/")) return !home.empty() && root == std::string(home) + std::string(code.substr(1));
    return code.contains('/') ? code == root : code == path_base(root);
}

std::string req_sum(const ReqTrace& t) {
    const size_t untested = static_cast<size_t>(std::ranges::count_if(t.all, [](const Requirement& r) { return r.tests.empty(); }));
    return count(t.all.size(), "requirement") + (untested ? ", " + std::to_string(untested) + " without a test" : t.all.size() == 1 ? ", with a test" : ", each with a test");
}

std::string req_report(const ReqTrace& t, const std::string& name, const std::string& root) {
    size_t tested = 0, coded = 0;
    for (const Requirement& r : t.all) tested += !r.tests.empty(), coded += r.tests.empty() && !r.code.empty();
    const size_t nowhere = t.all.size() - tested - coded;
    std::string md = "# Requirements of " + cell(name) + "\n\n" + count(t.all.size(), "requirement") + " in " + count(t.notes, "note") + ": " + std::to_string(tested) + " with a test, " + std::to_string(coded) +
                     " only in the code, " + std::to_string(nowhere) + " in neither.\n";
    const auto name_of = [&](const Requirement& r) { return link(cell(r.id), r.path, r.line); };
    const auto text_of = [&](const Requirement& r) { return r.text.empty() ? std::string("*(nothing)*") : cell(plain(r.text)); };
    if (tested < t.all.size()) {
        md += "\n## Without a test\n\n| Name | What it asks | Code |\n|---|---|---|\n";
        for (const Requirement& r : t.all)
            if (r.tests.empty()) md += "| " + name_of(r) + " | " + text_of(r) + " | " + (r.code.empty() ? "none" : places(r.code, root)) + " |\n";
    }
    if (tested) {
        md += "\n## With a test\n\n| Name | What it asks | Code | Tests |\n|---|---|---|---|\n";
        for (const Requirement& r : t.all)
            if (!r.tests.empty()) md += "| " + name_of(r) + " | " + text_of(r) + " | " + (r.code.empty() ? "none" : places(r.code, root)) + " | " + places(r.tests, root) + " |\n";
    }
    if (!t.unknown.empty()) {
        md += "\n## Named in the code, in no note\n\n";
        for (size_t i = 0; i < t.unknown.size();) {
            std::vector<ReqCite> same;
            const std::string id = t.unknown[i].id;
            for (; i < t.unknown.size() && t.unknown[i].id == id; ++i) same.push_back(t.unknown[i]);
            md += "- **" + cell(id) + "**: " + places(same, root) + "\n";
        }
    }
    if (!t.again.empty()) {
        md += "\n## Written more than once\n\nThe first is the one that counts.\n\n";
        for (const Requirement& r : t.again) {
            const auto first = std::ranges::find(t.all, r.id, &Requirement::id);
            const auto place = [&](const Requirement& q) { return link(cell(path_base(q.path)) + ":" + std::to_string(q.line + 1), q.path, q.line); };
            md += "- **" + cell(r.id) + "**: " + (first == t.all.end() ? "" : place(*first) + ", then ") + place(r) + "\n";
        }
    }
    return md;
}

}  // namespace blit
