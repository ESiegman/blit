#include "syntaxdiff.hpp"

#include <algorithm>
#include <cctype>
#include <initializer_list>
#include <map>
#include <utility>

#include "utf8.hpp"

namespace blit {

namespace {

enum class Comments : u8 { kSlash, kHash, kPercent, kDash };

Comments comments_of(std::string_view lang) {
    for (const std::string_view l : {"python", "bash", "sh", "tcl", "cmake", "make", "yaml", "toml", "ruby", "perl", "r", "julia", "nix", "elixir"})
        if (lang == l) return Comments::kHash;
    for (const std::string_view l : {"matlab", "octave"})
        if (lang == l) return Comments::kPercent;
    for (const std::string_view l : {"lua", "sql", "vhdl", "haskell", "ada"})
        if (lang == l) return Comments::kDash;
    return Comments::kSlash;
}

bool single_quotes(std::string_view lang) {
    for (const std::string_view l : {"python", "javascript", "typescript", "tsx", "lua", "bash", "sh", "ruby", "perl", "php"})
        if (lang == l) return true;
    return false;
}

struct Tok {
    std::string s;
    std::string ws;  // the white space before it, as written (its line breaks and indentation)
    u64 at = 0;
    bool comment = false;
};

bool ident(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '$' || static_cast<unsigned char>(c) >= 0x80; }

// Where a character in single quotes at t[i] ends ('"', '\n', '\x41', VHDL's
// '\'), or i if it is none: a lifetime, a transpose, an attribute, a sized
// number's quote. `after`: what is just before the quote, with no space.
size_t char_end(std::string_view t, size_t i, std::string_view after) {
    if (!after.empty() && (ident(after.back()) || after.back() == ')' || after.back() == ']') &&
        std::ranges::none_of(std::initializer_list<std::string_view>{"L", "u", "U", "u8", "b"}, [&](std::string_view p) { return p == after; }))
        return i;
    size_t j = i + 1;
    if (j >= t.size() || t[j] == '\'' || t[j] == '\n') return i;
    if (t[j] == '\\') {
        if (t.compare(j + 1, 1, "'") == 0 && t.compare(j + 2, 1, "'") != 0) return j + 2;  // ('\', whole)
        for (j += 2; j < t.size() && j < i + 12 && t[j] != '\'' && t[j] != '\n';) ++j;
    } else {
        j += decode_utf8(reinterpret_cast<const u8*>(t.data()) + j, t.size() - j).len;
    }
    return j < t.size() && t[j] == '\'' ? j + 1 : i;
}

std::vector<Tok> tokens(std::string_view lang, std::string_view t) {
    const Comments cm = comments_of(lang);
    const bool sq = single_quotes(lang), py = lang == "python";
    std::vector<Tok> out;
    std::string ws;
    bool line_start = true;
    for (size_t i = 0; i < t.size();) {
        const char c = t[i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            if (c == '\n') line_start = true;
            ws += c;
            ++i;
            continue;
        }
        Tok k;
        k.at = i;
        k.ws = std::exchange(ws, {});
        if (py && line_start) {  // (Python's indentation is its syntax: a token of its own)
            const size_t nl = k.ws.rfind('\n');
            const std::string indent = nl == std::string::npos ? k.ws : k.ws.substr(nl + 1);
            if (!out.empty() || !indent.empty()) out.push_back({"\n" + indent, {}, i, false});
        }
        line_start = false;
        size_t j = i + 1;
        auto line_comment = [&] {
            while (j < t.size() && t[j] != '\n') ++j;
            k.comment = true;
        };
        if (cm == Comments::kSlash && t.compare(i, 2, "//") == 0) {
            line_comment();
        } else if ((cm == Comments::kSlash || cm == Comments::kPercent) && t.compare(i, 2, cm == Comments::kSlash ? "/*" : "%{") == 0) {
            const size_t e = t.find(cm == Comments::kSlash ? "*/" : "%}", i + 2);
            j = e == std::string_view::npos ? t.size() : e + 2;
            k.comment = true;
        } else if ((cm == Comments::kHash && c == '#') || (cm == Comments::kPercent && c == '%') || (cm == Comments::kDash && t.compare(i, 2, "--") == 0)) {
            line_comment();
        } else if (c == '"' || (sq && c == '\'')) {
            while (j < t.size() && t[j] != c && t[j] != '\n') j += t[j] == '\\' ? 2 : 1;
            j = std::min(j + 1, t.size());
        } else if (const size_t e = c == '\'' ? char_end(t, i, k.ws.empty() && !out.empty() ? std::string_view(out.back().s) : std::string_view()) : i; e != i) {
            j = e;
        } else if (ident(c)) {
            while (j < t.size() && (ident(t[j]) || (std::isdigit(static_cast<unsigned char>(c)) && (t[j] == '.' || t[j] == '\'')))) ++j;
        }
        k.s = std::string(t.substr(i, j - i));
        if (k.comment) {  // (a comment's words compared, not its spacing)
            std::string w;
            for (const char x : k.s)
                if (!std::isspace(static_cast<unsigned char>(x)) || (!w.empty() && w.back() != ' ')) w += std::isspace(static_cast<unsigned char>(x)) ? ' ' : x;
            k.s = w;
        }
        out.push_back(std::move(k));
        i = j;
    }
    return out;
}

// Tokens that differ between two sequences (their longest common
// subsequence's complement, both sides), the ends that agree passed first.
u32 differ(const std::vector<const Tok*>& a, const std::vector<const Tok*>& b) {
    size_t lo = 0, ha = a.size(), hb = b.size();
    while (lo < ha && lo < hb && a[lo]->s == b[lo]->s) ++lo;
    while (ha > lo && hb > lo && a[ha - 1]->s == b[hb - 1]->s) --ha, --hb;
    const size_t n = ha - lo, m = hb - lo;
    if (!n || !m) return static_cast<u32>(n + m);
    if (n * m > 4'000'000) return static_cast<u32>(n + m);  // (too many to line up: all counted)
    std::vector<u32> prev(m + 1), cur(m + 1);
    for (size_t i = 1; i <= n; ++i) {
        for (size_t j = 1; j <= m; ++j) cur[j] = a[lo + i - 1]->s == b[lo + j - 1]->s ? prev[j - 1] + 1 : std::max(prev[j], cur[j - 1]);
        std::swap(prev, cur);
    }
    return static_cast<u32>(n + m - 2 * prev[m]);
}

struct Def {
    std::string key;  // qualified name (and #k where it repeats)
    std::string parent;
    SynDef d;
    std::vector<const Tok*> own;  // its tokens, not its definitions'
    size_t order = 0;              // among its siblings
};

// Each definition's key and own tokens; [0] the text outside them all.
std::vector<Def> defs_of(const std::vector<SynDef>& in, const std::vector<Tok>& toks) {
    std::vector<SynDef> sorted = in;
    std::ranges::stable_sort(sorted, [](const SynDef& x, const SynDef& y) { return x.start < y.start || (x.start == y.start && x.end > y.end); });
    std::vector<Def> out(1);
    out[0].key = "(outside the definitions)";
    std::vector<size_t> stack;  // (indices into out, enclosing)
    std::map<std::string, int> seen;
    std::map<std::string, size_t> kids;
    for (const SynDef& s : sorted) {
        while (!stack.empty() && out[stack.back()].d.end <= s.start) stack.pop_back();
        Def d;
        d.d = s;
        d.parent = stack.empty() ? std::string() : out[stack.back()].key;
        std::string key = (d.parent.empty() ? std::string() : d.parent + "::") + s.name;
        if (const int n = ++seen[key]; n > 1) key += "#" + std::to_string(n);
        d.key = key;
        d.order = kids[d.parent]++;
        out.push_back(std::move(d));
        stack.push_back(out.size() - 1);
    }
    // Each token to the innermost definition around it.
    std::vector<size_t> open, owner(toks.size()), first(out.size(), ~size_t{0});
    size_t next = 1;
    for (size_t i = 0; i < toks.size(); ++i) {
        const Tok& t = toks[i];
        while (!open.empty() && out[open.back()].d.end <= t.at) open.pop_back();
        while (next < out.size() && out[next].d.start <= t.at) {
            while (!open.empty() && out[open.back()].d.end <= out[next].d.start) open.pop_back();
            open.push_back(next++);
            while (!open.empty() && out[open.back()].d.end <= t.at) open.pop_back();
        }
        owner[i] = open.empty() ? 0 : open.back();
        if (first[owner[i]] == ~size_t{0}) first[owner[i]] = i;
    }
    // A comment just before a definition (no blank line between) is its.
    for (size_t i = toks.size(); i-- > 1;) {
        const size_t c = i - 1, d = owner[i];
        if (!toks[c].comment || owner[c] == d || first[d] != i || std::ranges::count(toks[i].ws, '\n') > 1) continue;
        if (out[d].parent != (owner[c] == 0 ? std::string() : out[owner[c]].key)) continue;
        owner[c] = d;
        first[d] = c;
    }
    for (size_t i = 0; i < toks.size(); ++i) out[owner[i]].own.push_back(&toks[i]);
    return out;
}

u32 line_of(std::string_view t, u64 at) { return static_cast<u32>(std::count(t.begin(), t.begin() + static_cast<std::ptrdiff_t>(std::min<u64>(at, t.size())), '\n')) + 1; }

std::vector<std::string> lines_in(std::string_view t, u64 a, u64 z) {
    std::vector<std::string> out;
    const size_t nl = a == 0 ? std::string_view::npos : t.rfind('\n', a - 1);
    a = nl == std::string_view::npos ? 0 : nl + 1;
    std::string_view s = t.substr(a, std::min<u64>(z, t.size()) - a);
    while (!s.empty()) {
        const size_t end = s.find('\n');
        out.emplace_back(s.substr(0, end));
        if (end == std::string_view::npos) break;
        s.remove_prefix(end + 1);
    }
    return out;
}

std::string squeezed(const std::string& l) {
    std::string o;
    for (const char c : l)
        if (!std::isspace(static_cast<unsigned char>(c))) o += c;
        else if (!o.empty() && o.back() != ' ') o += ' ';
    while (!o.empty() && o.back() == ' ') o.pop_back();
    return o;
}

// The lines that differ (white space aside), with one line around each run.
std::vector<std::string> line_diff(const std::vector<std::string>& a, const std::vector<std::string>& b) {
    const size_t n = a.size(), m = b.size();
    if (n * m > 4'000'000) return {"(too long to show line by line)"};
    std::vector<std::string> sa, sb;
    for (const std::string& l : a) sa.push_back(squeezed(l));
    for (const std::string& l : b) sb.push_back(squeezed(l));
    std::vector<std::vector<u32>> L(n + 1, std::vector<u32>(m + 1));
    for (size_t i = n; i-- > 0;)
        for (size_t j = m; j-- > 0;) L[i][j] = sa[i] == sb[j] ? L[i + 1][j + 1] + 1 : std::max(L[i + 1][j], L[i][j + 1]);
    std::vector<std::string> all;
    size_t i = 0, j = 0;
    while (i < n || j < m) {
        if (i < n && j < m && sa[i] == sb[j]) all.push_back(" " + b[j]), ++i, ++j;
        else if (j < m && (i == n || L[i][j + 1] >= L[i + 1][j])) all.push_back("+" + b[j++]);
        else all.push_back("-" + a[i++]);
    }
    std::vector<std::string> out;
    for (size_t k = 0; k < all.size(); ++k) {
        const bool near = all[k][0] != ' ' || (k > 0 && all[k - 1][0] != ' ') || (k + 1 < all.size() && all[k + 1][0] != ' ');
        if (near) {
            out.push_back(all[k]);
        } else if (!out.empty() && out.back() != "…") {
            out.push_back("…");
        }
        if (out.size() >= 60) {
            out.push_back("…");
            break;
        }
    }
    while (!out.empty() && out.back() == "…") out.pop_back();
    return out;
}

}  // namespace

std::vector<std::string> syntax_tokens(std::string_view lang, std::string_view text) {
    std::vector<std::string> out;
    for (const Tok& t : tokens(lang, text)) out.push_back(t.comment ? "#" + t.s : t.s);
    return out;
}

std::vector<SynChange> syntax_diff(std::string_view lang, std::string_view old_text, const std::vector<SynDef>& old_defs, std::string_view new_text, const std::vector<SynDef>& new_defs) {
    const std::vector<Tok> ot = tokens(lang, old_text), nt = tokens(lang, new_text);
    const std::vector<Def> od = defs_of(old_defs, ot), nd = defs_of(new_defs, nt);
    std::map<std::string, const Def*> old_by;
    for (const Def& d : od) old_by[d.key] = &d;
    std::map<std::string, bool> in_new;
    for (const Def& d : nd) in_new[d.key] = true;
    // Moved: among each parent's children found in both, those off the longest run kept in order.
    std::map<std::string, bool> moved;
    {
        std::map<std::string, std::vector<std::string>> a, b;
        for (const Def& d : od)
            if (!d.d.name.empty() && in_new.count(d.key)) a[d.parent].push_back(d.key);
        for (const Def& d : nd)
            if (!d.d.name.empty() && old_by.count(d.key)) b[d.parent].push_back(d.key);
        for (auto& [parent, x] : a) {
            const std::vector<std::string>& y = b[parent];
            const size_t n = x.size(), m = y.size();
            std::vector<std::vector<u32>> L(n + 1, std::vector<u32>(m + 1));
            for (size_t i = n; i-- > 0;)
                for (size_t j = m; j-- > 0;) L[i][j] = x[i] == y[j] ? L[i + 1][j + 1] + 1 : std::max(L[i + 1][j], L[i][j + 1]);
            std::map<std::string, bool> kept;
            for (size_t i = 0, j = 0; i < n && j < m;) {
                if (x[i] == y[j]) kept[x[i]] = true, ++i, ++j;
                else if (L[i + 1][j] >= L[i][j + 1]) ++i;
                else ++j;
            }
            for (const std::string& k : y)
                if (!kept.count(k)) moved[k] = true;
        }
    }
    std::vector<SynChange> rows;
    for (const Def& n : nd) {
        SynChange c;
        c.name = n.key;
        c.new_line = n.d.name.empty() ? 0 : line_of(new_text, n.d.start);
        const auto it = old_by.find(n.key);
        if (it == old_by.end()) {
            if (!n.parent.empty() && !old_by.count(n.parent)) continue;  // (inside one added: said with it)
            c.kind = SynChange::kAdded;
            rows.push_back(std::move(c));
            continue;
        }
        const Def& o = *it->second;
        c.old_line = o.d.name.empty() ? 0 : line_of(old_text, o.d.start);
        c.moved = moved.count(n.key) > 0;
        std::vector<const Tok*> a, b, ac, bc;
        for (const Tok* t : o.own) (t->comment ? ac : a).push_back(t);
        for (const Tok* t : n.own) (t->comment ? bc : b).push_back(t);
        const u32 code = differ(a, b);
        if (code) {
            c.kind = SynChange::kChanged;
            c.tokens = code;
            c.of = static_cast<u32>(std::max(a.size(), b.size()));
            c.diff = n.d.name.empty() ? std::vector<std::string>{} : line_diff(lines_in(old_text, o.d.start, o.d.end), lines_in(new_text, n.d.start, n.d.end));
        } else if (differ(ac, bc)) {
            c.kind = SynChange::kComments;
        } else {
            bool ws = o.own.size() != n.own.size();
            for (size_t i = 0; !ws && i < o.own.size(); ++i) ws = o.own[i]->ws != n.own[i]->ws && (i > 0 || !o.d.name.empty());
            c.kind = ws ? SynChange::kReformatted : SynChange::kSame;
        }
        if (c.kind != SynChange::kSame || c.moved) rows.push_back(std::move(c));
    }
    for (const Def& o : od) {
        if (in_new.count(o.key) || (!o.parent.empty() && !in_new.count(o.parent))) continue;
        SynChange c;
        c.name = o.key;
        c.kind = SynChange::kRemoved;
        c.old_line = line_of(old_text, o.d.start);
        rows.push_back(std::move(c));
    }
    return rows;
}

std::string syntax_diff_markdown(const std::string& file, const std::string& against, const std::vector<SynChange>& rows) {
    size_t changed = 0, moved = 0, formatted = 0, comments = 0, added = 0, removed = 0;
    for (const SynChange& c : rows) {
        moved += c.moved;
        changed += c.kind == SynChange::kChanged;
        formatted += c.kind == SynChange::kReformatted;
        comments += c.kind == SynChange::kComments;
        added += c.kind == SynChange::kAdded;
        removed += c.kind == SynChange::kRemoved;
    }
    std::string out = "# " + file + ": " + against + " and as it is, by its syntax\n\n";
    if (rows.empty()) return out + "Nothing differs but white space.\n";
    std::vector<std::string> said;
    auto count = [&](size_t n, const char* one, const char* many) {
        if (n) said.push_back(std::to_string(n) + " " + (n == 1 ? one : many));
    };
    count(changed, "changed", "changed");
    count(moved, "moved", "moved");
    count(formatted, "reformatted only", "reformatted only");
    count(comments, "with only its comments changed", "with only their comments changed");
    count(added, "added", "added");
    count(removed, "removed", "removed");
    for (size_t i = 0; i < said.size(); ++i) out += (i == 0 ? "" : i + 1 == said.size() ? " and " : ", ") + said[i];
    out += ".\n\n| Definition | What changed | Line |\n|---|---|---|\n";
    for (const SynChange& c : rows) {
        std::string what = c.kind == SynChange::kChanged ? std::to_string(c.tokens) + " of " + std::to_string(c.of) + " tokens changed"
                           : c.kind == SynChange::kReformatted ? "reformatted only"
                           : c.kind == SynChange::kComments    ? "only its comments"
                           : c.kind == SynChange::kAdded       ? "added"
                           : c.kind == SynChange::kRemoved     ? "removed"
                                                               : "";
        if (c.moved) what = "moved from line " + std::to_string(c.old_line) + (what.empty() ? "" : ", " + what);
        const u32 line = c.kind == SynChange::kRemoved ? c.old_line : c.new_line;
        std::string name = c.name;  // (operator|: no end of the cell)
        for (size_t at = 0; (at = name.find('|', at)) != std::string::npos; at += 2) name.insert(at, 1, '\\');
        out += "| `" + name + "` | " + what + " | " + (line ? std::to_string(line) : "") + " |\n";
    }
    for (const SynChange& c : rows) {
        if (c.diff.empty()) continue;
        out += "\n## " + c.name + "\n\n```diff\n";
        for (const std::string& l : c.diff) out += l + "\n";
        out += "```\n";
    }
    return out;
}

}  // namespace blit
