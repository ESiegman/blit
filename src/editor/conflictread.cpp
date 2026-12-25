// Conflicts read from a file's own text (conflictread.hpp).
#include "conflictread.hpp"

#include <algorithm>

namespace blit {

namespace {

// How many of `c` a line is a marker of (seven or more, then nothing, or a
// space and a label), or 0.
size_t marker(std::string_view l, char c, std::string_view* label = nullptr) {
    size_t n = 0;
    while (n < l.size() && l[n] == c) ++n;
    if (n < 7) return 0;
    l.remove_prefix(n);
    while (l.ends_with('\n') || l.ends_with('\r')) l.remove_suffix(1);
    if (!l.empty() && l[0] != ' ') return 0;
    if (label) *label = l.empty() ? l : l.substr(1);
    return n;
}

// Where a conflict's parts are: the lines its markers are on (`old`: 0
// where the ancestor is left out).
struct Marks {
    size_t open = 0, old = 0, middle = 0, close = 0;
};
bool conflict_at(const std::vector<std::string_view>& ls, size_t i, Marks* m) {
    const size_t n = marker(ls[i], '<');
    if (!n) return false;
    *m = {i, 0, 0, 0};
    for (size_t j = i + 1; j < ls.size(); ++j) {
        const char c = ls[j].empty() ? '\0' : ls[j][0];
        if (c != '<' && c != '|' && c != '=' && c != '>') continue;
        if (c == '<' && marker(ls[j], '<') == n) return false;  // (another begins: this one never closed)
        if (c == '|' && !m->old && !m->middle && marker(ls[j], '|') == n) m->old = j;
        else if (c == '=' && !m->middle && marker(ls[j], '=') == n) m->middle = j;
        else if (c == '>' && marker(ls[j], '>') == n) return m->middle ? (m->close = j, true) : false;
    }
    return false;
}

// Each conflict's sides taken whole: the text of either.
std::string all_of(const GitMerge& m, GitMerge::Chunk::Take take) {
    std::string out;
    for (GitMerge::Chunk c : m.chunks) {
        c.take = take;
        for (const std::string& l : m.lines_of(c)) out += l;
    }
    return out;
}

}  // namespace

GitMerge read_conflicts(std::string_view text) {
    GitMerge m;
    std::vector<std::string_view> ls;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = text.find('\n', at);
        const size_t end = nl == std::string_view::npos ? text.size() : nl + 1;
        ls.push_back(text.substr(at, end - at));
        at = end;
    }
    using C = GitMerge::Chunk;
    auto count = [](const std::vector<std::string>& v) { return static_cast<u32>(v.size()); };
    auto begin = [&] {
        C c;
        c.b0 = count(m.base), c.y0 = count(m.yours), c.t0 = count(m.theirs);
        return c;
    };
    auto end = [&](C c) {
        c.b1 = count(m.base), c.y1 = count(m.yours), c.t1 = count(m.theirs);
        m.chunks.push_back(std::move(c));
    };
    auto add = [&](std::vector<std::string>& to, size_t a, size_t b) {
        for (size_t i = a; i < b; ++i) to.emplace_back(ls[i]);
    };
    size_t plain = 0;  // the first line not in a chunk yet
    auto alike = [&](size_t upto) {
        if (plain == upto) return;
        C c = begin();
        for (std::vector<std::string>* side : {&m.base, &m.yours, &m.theirs}) add(*side, plain, upto);
        end(std::move(c));
        plain = upto;
    };
    // (A marker that closes nothing is looked for once: no conflict that
    // opens before the last one that closes.)
    size_t last_close = ls.size();
    while (last_close > 0 && !marker(ls[last_close - 1], '>')) --last_close;
    for (size_t i = 0; i < last_close;) {
        Marks at;
        if (!conflict_at(ls, i, &at)) {
            ++i;
            continue;
        }
        alike(i);
        std::string_view yours, old, theirs;
        marker(ls[at.open], '<', &yours);
        marker(ls[at.close], '>', &theirs);
        if (at.old) marker(ls[at.old], '|', &old);
        C c = begin();
        c.kind = C::kConflict;
        c.no_base = !at.old;
        add(m.yours, at.open + 1, at.old ? at.old : at.middle);
        if (at.old) add(m.base, at.old + 1, at.middle);
        add(m.theirs, at.middle + 1, at.close);
        if (std::ranges::none_of(m.chunks, [](const C& x) { return x.kind == C::kConflict; })) m.yours_name = yours, m.theirs_name = theirs;
        if (at.old) {
            if (!m.base_markers) m.base_name = old;
            m.base_markers = true;
        }
        end(std::move(c));
        if (at.old) merge_changes(m, m.chunks.back());
        plain = i = at.close + 1;
    }
    alike(ls.size());
    return m;
}

GitMerge merge_with_file(std::string_view base, std::string_view yours, std::string_view theirs, std::string_view file) {
    using C = GitMerge::Chunk;
    GitMerge m = merge3(base, yours, theirs);
    GitMerge f = read_conflicts(file);
    if (!f.open()) return m;  // (none left in it, or it cannot be read: git's versions merged afresh)
    m.base_markers = f.base_markers;
    // (Either side taken throughout gives the same text: nobody has edited it.)
    // (But for a last line's end, which git writes before a marker.)
    const std::string y = all_of(f, C::kTakeYours), t = all_of(f, C::kTakeTheirs);
    auto alike = [](std::string_view a, std::string_view b) {
        for (std::string_view* s : {&a, &b})
            while (s->ends_with('\n') || s->ends_with('\r')) s->remove_suffix(1);
        return a == b;
    };
    if (alike(y, all_of(m, C::kTakeYours)) && alike(t, all_of(m, C::kTakeTheirs))) return m;
    if (std::ranges::none_of(f.chunks, [](const C& c) { return c.no_base; })) return f;
    GitMerge again = merge3(base, y, t);
    if (again.open() != f.open()) return f;  // (a conflict more or fewer than its markers have: they are what it says)
    again.base_markers = f.base_markers;
    again.yours_name = f.yours_name, again.theirs_name = f.theirs_name;
    return again;
}

bool merge_leaves_out(const GitMerge& m, std::string_view yours, std::string_view theirs, std::string_view file) {
    return !file.empty() && !read_conflicts(file).open() && file != yours && file != theirs && file != m.result();
}

}  // namespace blit
