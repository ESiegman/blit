// A patch edited by hand (patchedit.hpp).
#include "patchedit.hpp"

#include <algorithm>
#include <charconv>
#include <functional>
#include <unordered_set>

namespace blit {

namespace {

// Lines, each with its end.
std::vector<std::string_view> lines_in(std::string_view s) {
    std::vector<std::string_view> out;
    for (size_t at = 0; at < s.size();) {
        const size_t nl = s.find('\n', at);
        const size_t end = nl == std::string_view::npos ? s.size() : nl + 1;
        out.push_back(s.substr(at, end - at));
        at = end;
    }
    return out;
}

std::string_view bare(std::string_view l) {
    if (l.ends_with('\n')) l.remove_suffix(1);
    if (l.ends_with('\r')) l.remove_suffix(1);
    return l;
}

// "@@ -12,3 +12,4 @@": its numbers, and where they are in the line.
struct Heading {
    i64 old_start = 0, old_count = 1, new_start = 0, new_count = 1;
    size_t at = 0, end = 0;  // "-12,3 +12,4"
};
bool heading(std::string_view l, Heading* h) {
    if (!l.starts_with("@@ -")) return false;
    const char* const first = l.data();
    const char* const last = first + l.size();
    const char* p = first + 4;
    auto number = [&](i64* to) {
        if (p == last || *p < '0' || *p > '9') return false;
        const auto [q, ec] = std::from_chars(p, last, *to);
        p = q;
        return ec == std::errc() && *to < (i64{1} << 40);
    };
    auto pair = [&](i64* start, i64* count) {
        *count = 1;
        if (!number(start)) return false;
        return p == last || *p != ',' || (++p, number(count));
    };
    h->at = 3;
    if (!pair(&h->old_start, &h->old_count) || last - p < 2 || p[0] != ' ' || p[1] != '+') return false;
    p += 2;
    if (!pair(&h->new_start, &h->new_count)) return false;
    h->end = static_cast<size_t>(p - first);
    return l.substr(h->end).starts_with(" @@");
}

std::string range(i64 start, i64 count) { return std::to_string(start) + (count == 1 ? "" : "," + std::to_string(count)); }

// A run of `count` lines after `before` others: the line it starts on, as a
// heading says it (a run of none by the line before it).
i64 start_of(i64 before, i64 count) { return count ? before + 1 : before; }
i64 before_of(i64 start, i64 count) { return count ? start - 1 : start; }

// What a line of a hunk is: ' ', '+', '-', '\' or 0 (none of a hunk's; an
// empty line is a context line whose space was trimmed).
char sign_of(std::string_view l) {
    if (bare(l).empty()) return ' ';
    return l[0] == ' ' || l[0] == '+' || l[0] == '-' || l[0] == '\\' ? l[0] : '\0';
}

// Whether a file's heading starts here, "--- a" over "+++ b" over a hunk.
bool file_starts(const std::vector<std::string_view>& ls, size_t i) {
    Heading h;
    return i + 2 < ls.size() && ls[i].starts_with("--- ") && ls[i + 1].starts_with("+++ ") && heading(ls[i + 2], &h);
}

// "-- " and git's version under it: the end of a patch git format-patch made.
bool signature(const std::vector<std::string_view>& ls, size_t i) {
    const std::string_view l = bare(ls[i]);
    if (l != "-- " && l != "--") return false;
    return i + 1 < ls.size() && !bare(ls[i + 1]).empty() && !sign_of(ls[i + 1]);
}

// One past the last line of the hunk whose heading is at `i`. `git`: in a
// diff git made, where a file starts with "diff --git" alone.
size_t hunk_end(const std::vector<std::string_view>& ls, size_t i, const Heading& h, bool git) {
    // As its heading says, if that ends where a hunk can: the lines a right
    // heading counts are the hunk's, whatever they look like ("--- x" is
    // the line "-- x" taken away).
    i64 olds = h.old_count, news = h.new_count;
    size_t j = i + 1;
    bool looks_new = false;  // (what may be the next file's heading was counted)
    for (; j < ls.size() && (olds || news); ++j) {
        const char c = sign_of(ls[j]);
        if (!c || ((c == ' ' || c == '-') && !olds) || ((c == ' ' || c == '+') && !news)) break;
        if (!git && file_starts(ls, j)) looks_new = true;
        olds -= c == ' ' || c == '-';
        news -= c == ' ' || c == '+';
    }
    if (!olds && !news) {
        while (j < ls.size() && ls[j].starts_with('\\')) ++j;
        const char c = j < ls.size() ? sign_of(ls[j]) : '\0';
        Heading next;
        const bool ends = !c || bare(ls[j]).empty() || signature(ls, j) || (!git && file_starts(ls, j));
        // (Two lines that look like a file's heading are the hunk's only if the next hunk is further down the same file.)
        const bool same_file = !looks_new || (j < ls.size() && heading(ls[j], &next) && next.old_start >= h.old_start + h.old_count);
        if (ends && same_file) return j;
    }
    // Else as its lines are.
    for (j = i + 1; j < ls.size(); ++j)
        if (!sign_of(ls[j]) || signature(ls, j) || (!git && file_starts(ls, j))) break;
    // Blank lines before the next letter of a mailbox, or at the end of
    // the text, are no lines of the hunk's.
    if (j == ls.size() || !git || ls[j].starts_with("From "))
        while (j > i + 1 && bare(ls[j - 1]).empty()) --j;
    return j;
}

}  // namespace

bool patch_path(std::string_view path) { return path.ends_with(".patch") || path.ends_with(".diff") || path.ends_with(".rej"); }

std::vector<LineEdit> patch_recount(std::string_view text) {
    std::vector<LineEdit> out;
    const std::vector<std::string_view> ls = lines_in(text);
    bool git = false, in_file = false;
    i64 shift = 0;  // what the file's hunks so far add, less what they take away
    for (size_t i = 0; i < ls.size();) {
        const std::string_view l = ls[i];
        if (l.starts_with("diff ")) {
            git = l.starts_with("diff --git ");
            in_file = false;
            shift = 0;
        } else if (l.starts_with("--- ") && i + 1 < ls.size() && ls[i + 1].starts_with("+++ ")) {
            if (in_file) git = false;  // (a second file under no "diff" line of its own)
            in_file = true;
            shift = 0;
            i += 2;
            continue;
        }
        Heading h;
        if (!in_file || !heading(l, &h)) {
            ++i;
            continue;
        }
        const size_t end = hunk_end(ls, i, h, git);
        i64 olds = 0, news = 0;
        for (size_t j = i + 1; j < end; ++j) {
            const char c = sign_of(ls[j]);
            olds += c == ' ' || c == '-';
            news += c == ' ' || c == '+';
        }
        if (olds || news) {  // (a heading alone, its lines not typed yet: left)
            const i64 before = before_of(h.old_start, h.old_count);
            const i64 old_start = olds == h.old_count ? h.old_start : start_of(before, olds);
            const i64 new_start = std::max<i64>(0, start_of(before + shift, news));
            if (olds != h.old_count || news != h.new_count || new_start != h.new_start) {
                const u64 at = static_cast<u64>(l.data() - text.data());
                out.push_back({at + h.at, at + h.end, "-" + range(old_start, olds) + " +" + range(new_start, news)});
            }
            shift += news - olds;
        }
        i = end;
    }
    return out;
}

namespace {

// A line of a hunk: its sign, and its text with its end (none on the last
// line of a file that has none: "\ No newline at end of file").
struct Signed {
    char sign = ' ';
    std::string text;
    bool typed = false;  // no sign before it: typed without one
};
std::vector<Signed> signed_lines(std::string_view body) {
    std::vector<Signed> out;
    for (const std::string_view l : lines_in(body)) {
        const char c = sign_of(l);
        if (c == '\\') {
            if (!out.empty() && out.back().text.ends_with('\n')) out.back().text.pop_back();
            continue;
        }
        Signed s;
        s.sign = c ? c : ' ';
        s.typed = !c;
        s.text = c && !bare(l).empty() ? std::string(l.substr(1)) : std::string(l);
        if (!s.text.ends_with('\n')) s.text += '\n';  // (the text's own last line)
        out.push_back(std::move(s));
    }
    return out;
}

bool in_old(const Signed& s) { return s.sign != '+'; }
bool in_new(const Signed& s) { return s.sign != '-'; }

std::vector<u64> hashes(const std::vector<Signed>& lines) {
    std::vector<u64> out;
    out.reserve(lines.size());
    const std::hash<std::string_view> hash;
    for (const Signed& s : lines) out.push_back(hash(s.text));
    return out;
}

// The new text an edited hunk makes of the old one: the edit's lines beside
// the hunk's as it was (by their text, whatever their signs are now).
std::vector<std::string> new_text(const std::vector<Signed>& was, std::vector<Signed>& now, u32* kept) {
    std::vector<std::string> out;
    // (A line whose sign was taken off rather than made a space.)
    std::unordered_set<std::string> texts;
    for (const Signed& w : was) texts.insert(w.text);
    for (Signed& s : now) {
        // (A line of the old text whose "\ No newline" was taken out from under it.)
        if (s.sign != '+' && s.text.ends_with('\n') && !texts.contains(s.text) && texts.contains(s.text.substr(0, s.text.size() - 1))) s.text.pop_back();
        if (s.sign != ' ' || texts.contains(s.text)) continue;
        if (s.typed) s.sign = '+';
        else if (texts.contains(" " + s.text)) s.text.insert(0, 1, ' ');
    }
    // A line of the hunk's the edit has not got: one of the old text stays.
    auto lost = [&](const Signed& w) {
        if (!in_old(w)) return;
        out.push_back(w.text);
        ++*kept;
    };
    size_t a = 0, b = 0;
    i64 shift = 0;
    auto same = [&](size_t to) {
        for (; b < to; ++a, ++b) {
            // (One added that is a "-" now is not to be added after all.)
            if (now[b].sign != '-') out.push_back(was[a].text);
        }
    };
    for (const GitHunk& h : diff_lines(hashes(was), hashes(now))) {
        same(h.line);
        const size_t a1 = static_cast<size_t>(static_cast<i64>(h.line) - shift) + h.removed, b1 = size_t{h.line} + h.count;
        shift += static_cast<i64>(h.count) - static_cast<i64>(h.removed);
        // Lines typed over: each beside the next of the hunk's with its sign.
        for (; b < b1; ++b) {
            size_t at = a;
            while (at < a1 && was[at].sign != now[b].sign) ++at;
            if (at < a1) {
                for (; a < at; ++a) lost(was[a]);
                if (in_old(was[a])) ++*kept;
                ++a;
            } else if (in_old(now[b])) {
                ++*kept;
            }
            if (in_new(now[b])) out.push_back(now[b].text);
        }
        for (; a < a1; ++a) lost(was[a]);
    }
    same(now.size());
    return out;
}

// The name in a "--- a/NAME" or "+++ b/NAME" line, under another prefix.
std::string named(std::string_view l, const char* mark, char prefix) {
    std::string name(l.substr(4));
    const size_t at = name.starts_with('"') ? 1 : 0;
    if (at < name.size()) name[at] = prefix;
    return mark + name + "\n";
}

}  // namespace

HunkEdit hunk_edited(std::string_view source, const GitDiff& diff, size_t hunk, std::string_view edited, bool staged) {
    HunkEdit out;
    if (hunk >= diff.hunks.size()) return out.why = "the hunk is gone", out;
    const GitDiff::Hunk& h = diff.hunks[hunk];
    auto line = [&](u32 i) {
        std::string_view l = source.substr(diff.line_off[i], diff.line_off[i + 1] - diff.line_off[i]);
        if (l.ends_with('\n')) l.remove_suffix(1);
        return l;
    };
    const std::vector<Signed> was = signed_lines(source.substr(diff.line_off[h.first + 1], diff.line_off[h.last] - diff.line_off[h.first + 1]));
    // (The heading is counted afresh: whatever it says now is not read. A
    // second one would be another hunk.)
    std::string body;
    u32 headings = 0;
    for (const std::string_view l : lines_in(edited)) {
        if (l.starts_with("@@")) ++headings;
        else body += l;
    }
    if (headings > 1) return out.why = "it has more than one @@ heading: a hunk is edited at a time", out;
    std::vector<Signed> now = signed_lines(body);
    std::vector<std::string> to = new_text(was, now, &out.kept);

    // The old text, the new one as it was, and what the index has of them.
    std::vector<std::string> old_lines, new_lines;
    for (const Signed& s : was) {
        if (in_old(s)) old_lines.push_back(s.text);
        if (in_new(s)) new_lines.push_back(s.text);
    }
    // Only the file's last line can be without its end, and only where the
    // hunk reaches it.
    const auto unended = [](const std::vector<std::string>& v) { return !v.empty() && !v.back().ends_with('\n'); };
    const bool at_end = unended(old_lines) || unended(new_lines);
    for (size_t i = 0; i < to.size(); ++i)
        if (!to[i].ends_with('\n') && !(at_end && i + 1 == to.size())) to[i] += '\n';
    // (A file whose lines end in CRLF: those typed do too.)
    if (!was.empty() && std::ranges::all_of(was, [](const Signed& s) { return s.text.ends_with("\r\n") || !s.text.ends_with('\n'); }) && was[0].text.ends_with('\n'))
        for (std::string& t : to)
            if (t.ends_with('\n') && !t.ends_with("\r\n")) t.insert(t.size() - 1, 1, '\r');
    const std::vector<std::string>& from = staged ? new_lines : old_lines;
    if (to == from) return out;

    // The file's own heading where it is made or taken away, else its name alone.
    std::string_view minus, plus;
    std::string head;
    for (u32 i = h.head0; i < h.head1; ++i) {
        const std::string_view l = line(i);
        if (l.starts_with("--- ")) minus = l;
        if (l.starts_with("+++ ")) plus = l;
        head.append(l).push_back('\n');
    }
    if (minus.empty() || plus.empty()) return out.why = "the diff does not name its file", out;
    const bool made = minus == "--- /dev/null", gone = plus == "+++ /dev/null";
    const std::string_view name = gone ? minus : plus;
    if (!staged && (made || (gone && to.empty()))) {
        out.patch = head;
    } else if (staged && gone) {  // (not in the index now: some of it is put back)
        for (u32 i = h.head0; i < h.head1; ++i) {
            const std::string_view l = line(i);
            if (l.starts_with("diff ")) out.patch.append(l).push_back('\n');
            if (l.starts_with("deleted file mode ")) out.patch.append("new file mode ").append(l.substr(18)).push_back('\n');
        }
        out.patch += "--- /dev/null\n" + named(minus, "+++ ", 'b');
    } else {
        // (Unstaged, the index has the name it had; staged, the one it has.)
        const std::string_view in_index = staged ? name : minus;
        out.patch = named(in_index, "--- ", 'a') + named(in_index, "+++ ", 'b');
    }

    std::vector<Signed> a, b;
    for (const std::string& t : from) a.push_back({' ', t});
    for (const std::string& t : to) b.push_back({' ', t});
    const i64 olds = static_cast<i64>(a.size()), news = static_cast<i64>(b.size());
    const i64 before = staged ? before_of(h.new_start, h.new_count) : before_of(h.old_start, h.old_count);
    out.patch += "@@ -" + range(start_of(before, olds), olds) + " +" + range(start_of(before, news), news) + " @@\n";
    auto put = [&](char sign, const std::string& t) {
        out.patch += sign + t;
        if (!t.ends_with('\n')) out.patch += "\n\\ No newline at end of file\n";
    };
    size_t i = 0, j = 0;
    for (const GitHunk& c : diff_lines(hashes(a), hashes(b))) {
        for (; j < c.line; ++i, ++j) put(' ', from[i]);
        for (u32 k = 0; k < c.removed; ++k) put('-', from[i++]);
        for (u32 k = 0; k < c.count; ++k) put('+', to[j++]);
    }
    for (; j < to.size(); ++i, ++j) put(' ', from[i]);
    return out;
}

}  // namespace blit
