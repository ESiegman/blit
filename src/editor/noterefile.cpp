// A task or a section moved between notes (noterefile.hpp).
#include "noterefile.hpp"

#include <algorithm>
#include <optional>
#include <set>

#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kNone = std::string_view::npos;

// A text by its lines (each without its end).
struct Lines {
    std::string_view text;
    std::vector<u32> starts;
    explicit Lines(std::string_view t) : text(t) {
        for (size_t at = 0; at < t.size();) {
            starts.push_back(static_cast<u32>(at));
            const size_t nl = t.find('\n', at);
            at = nl == kNone ? t.size() : nl + 1;
        }
    }
    u32 count() const { return static_cast<u32>(starts.size()); }
    u32 start(u32 line) const { return line < starts.size() ? starts[line] : static_cast<u32>(text.size()); }
    std::string_view at(u32 line) const {
        std::string_view l = text.substr(start(line), start(line + 1) - start(line));
        while (l.ends_with('\n') || l.ends_with('\r')) l.remove_suffix(1);
        return l;
    }
    bool blank(u32 line) const { return str_trim(at(line)).empty(); }
    u32 of(u32 byte) const { return static_cast<u32>(std::ranges::upper_bound(starts, byte) - starts.begin()) - (starts.empty() ? 0 : 1); }
};

u32 indent_of(std::string_view s) {
    u32 n = 0;
    for (const char c : s) {
        if (c == ' ') ++n;
        else if (c == '\t') n += 4 - n % 4;
        else break;
    }
    return n;
}

// A heading of the note itself (not one in a quote or a list), with its lines.
struct Head {
    std::string text;
    u32 line = 0, end = 0;  // (end: the line after it, and after its underline)
    u32 level = 1;
    bool underlined = false;
};
std::vector<Head> heads_of(const Lines& l, const Note& note) {
    std::vector<Head> out;
    for (const NoteHeading& h : note.headings) {
        const std::string_view s = l.at(h.line);
        const std::string_view t = str_trim(s);
        if (t.empty() || indent_of(s) > 3 || t[0] == '>') continue;
        Head head{h.text, h.line, h.line + 1, h.level, false};
        size_t marks = 0;
        while (marks < t.size() && t[marks] == '#') ++marks;
        if (marks != h.level || (marks < t.size() && t[marks] != ' ' && t[marks] != '\t')) {
            if ((t[0] == '-' || t[0] == '*' || t[0] == '+') && t.size() > 1 && (t[1] == ' ' || t[1] == '\t')) continue;
            // (Underlined: its underline is the first line of nothing else.)
            head.underlined = true;
            while (head.end < l.count()) {
                const std::string_view u = str_trim(l.at(head.end++));
                if (!u.empty() && (u.find_first_not_of('=') == kNone || u.find_first_not_of('-') == kNone)) break;
            }
        }
        out.push_back(std::move(head));
    }
    return out;
}

// The line after a heading's section: the next as large, or the end.
u32 section_end(const std::vector<Head>& heads, size_t i, u32 end) {
    for (size_t k = i + 1; k < heads.size(); ++k)
        if (heads[k].level <= heads[i].level) return heads[k].line;
    return end;
}

// ---------------------------------------------------------------- [ref]: and [^1]:

struct Def {
    std::string label;  // in small letters
    u32 from = 0, to = 0;           // whole lines
    u32 name_from = 0, name_to = 0;  // the label as written
};
struct Use {
    std::string label;
    u32 at = 0, end = 0;  // the label as written
    enum Kind : u8 { kFull, kEmpty, kAlone } kind = kAlone;  // [text][ref], [ref][], [ref]
};

// The stretches of a text that are not prose, in order.
std::vector<std::pair<u32, u32>> no_prose(const Note& note, bool links) {
    std::vector<std::pair<u32, u32>> out = note.verbatim;
    for (const NoteMath& m : note.math) out.emplace_back(m.from, m.to);
    for (const NoteCell& c : note.cells) out.emplace_back(c.from, c.to);
    if (links)
        for (const NoteLink& l : note.links) out.emplace_back(l.from, l.to);
    std::ranges::sort(out);
    return out;
}

bool inside(const std::vector<std::pair<u32, u32>>& spans, u32 at) {
    return std::ranges::any_of(spans, [&](const auto& s) { return at >= s.first && at < s.second; });
}

std::vector<Def> defs_of(const Lines& l, const Note& note) {
    std::vector<Def> out;
    const auto shut = no_prose(note, false);
    for (u32 i = note.front.lines; i < l.count(); ++i) {
        const std::string_view s = l.at(i);
        if (!s.contains("]:") || indent_of(s) > 3) continue;
        const std::string_view t = str_trim(s);
        const size_t close = t.find("]:");
        if (!t.starts_with('[') || t.starts_with("[[") || close < 2 || t.find('[', 1) < close || str_trim(t.substr(close + 2)).empty()) continue;
        Def d;
        d.name_from = l.start(i) + static_cast<u32>(t.data() - s.data()) + 1;
        d.name_to = d.name_from + static_cast<u32>(close) - 1;
        if (inside(shut, d.name_from)) continue;
        d.label = str_lower(t.substr(1, close - 1));
        u32 end = i + 1;
        if (t.starts_with("[^")) {  // (a footnote goes on over the lines further in, and those of its first paragraph)
            bool para = true;
            for (u32 k = end; k < l.count(); ++k) {
                if (l.blank(k)) {
                    para = false;
                    continue;
                }
                const std::string_view more = l.at(k);
                if (indent_of(more) < 2 && (!para || more[0] == '[' || more[0] == '#' || more[0] == '-')) break;
                end = k + 1;
            }
        }
        d.from = l.start(i), d.to = l.start(end);
        out.push_back(std::move(d));
        i = end - 1;
    }
    return out;
}

// Where [from, to) uses one of `labels`.
std::vector<Use> uses_of(std::string_view text, const Note& note, u32 from, u32 to, const std::set<std::string>& labels, const std::vector<Def>& defs) {
    std::vector<Use> out;
    if (labels.empty()) return out;
    const auto shut = no_prose(note, true);
    const auto label = [&](size_t open, size_t* close) {
        *close = text.find_first_of("[]\n", open + 1);
        return *close != kNone && *close < to && text[*close] == ']' ? str_lower(text.substr(open + 1, *close - open - 1)) : std::string();
    };
    for (size_t at = text.find('[', from); at != kNone && at < to; at = text.find('[', at + 1)) {
        const u32 open = static_cast<u32>(at);
        size_t close = 0;
        const std::string name = label(at, &close);
        if (!labels.contains(name) || std::ranges::contains(defs, open + 1, &Def::name_from)) continue;
        if (at > 0 && text[at - 1] == '\\') continue;
        // (A definition is a link of the text too: what it says of a footnote's text is not one.)
        const bool in_def = std::ranges::any_of(defs, [&](const Def& d) { return open >= d.from && open < d.to; });
        if (!in_def && inside(shut, open)) continue;
        const char next = close + 1 < text.size() ? text[close + 1] : '\0';
        if (next == '(') continue;
        Use u{name, open + 1, static_cast<u32>(close), Use::kAlone};
        if (at > from && text[at - 1] == ']') u.kind = Use::kFull;
        else if (next == '[') {
            if (close + 2 >= text.size() || text[close + 2] != ']') continue;  // ([this][ref]: its text)
            u.kind = Use::kEmpty;
        }
        out.push_back(std::move(u));
    }
    return out;
}

}  // namespace

std::string note_edited(std::string_view text, const std::vector<NoteLinkEdit>& edits) {
    std::string out;
    size_t at = 0;
    for (const NoteLinkEdit& e : edits) {
        if (e.from < at || e.to > text.size()) continue;
        out += text.substr(at, e.from - at);
        out += e.text;
        at = e.to;
    }
    return out += text.substr(at);
}

NotePiece note_piece(std::string_view text, u32 line, bool section) {
    const Lines l(text);
    const Note note = note_read(text);
    NotePiece out;
    if (!section)
        for (const NoteTask& t : note.tasks) {
            if (t.line != line) continue;
            const std::string_view s = l.at(line);
            const std::string_view before = str_trim(s.substr(0, t.mark - 1 - l.start(line)));
            if (before.starts_with('>') || before.find_first_of(" \t") != kNone) return out.why = "A task in a quote, or in a list item with text of its own, cannot be moved by itself", out;
            out.name = t.text;
            out.line = line;
            u32 end = line + 1;
            for (u32 k = end; k < l.count(); ++k) {  // (what is further in is its own)
                if (l.blank(k)) continue;
                if (indent_of(l.at(k)) <= t.indent) break;
                end = k + 1;
            }
            out.from = l.start(line), out.to = l.start(end);
            return out;
        }
    out.section = true;
    const std::vector<Head> heads = heads_of(l, note);
    size_t in = heads.size();
    for (size_t i = 0; i < heads.size() && heads[i].line <= line; ++i) in = i;
    if (in == heads.size()) return out.why = "Put the cursor on a task, or in a section under a heading: that is what is moved", out;
    out.name = heads[in].text;
    out.line = heads[in].line;
    out.from = l.start(heads[in].line), out.to = l.start(section_end(heads, in, l.count()));
    bool before = false;  // (text before it)
    for (u32 k = note.front.lines; k < out.line; ++k) before |= !l.blank(k);
    if (!before && out.to == text.size()) out.why = "That section is the whole note: \"Rename or move this note\xE2\x80\xA6\" moves it (to archive/, to put it away)";
    return out;
}

std::vector<NoteUnder> note_unders(std::string_view text, const NotePiece* own) {
    const std::vector<Head> heads = heads_of(Lines(text), note_read(text));
    std::vector<NoteUnder> out;
    u32 top = 6;
    for (const Head& h : heads) top = std::min(top, h.level);
    for (const Head& h : heads) {
        if (own && own->section && Lines(text).start(h.line) >= own->from && Lines(text).start(h.line) < own->to) continue;
        out.push_back({h.text, h.line, h.level - top});
    }
    return out;
}

NoteRefiled note_refile(const NotePiece& piece, const std::string& from, const std::string& to, i64 under, const std::map<std::string, std::string>& texts, const NoteNames& names,
                        const NoteFiles& disk) {
    NoteRefiled out;
    const NoteFolders& folders = names.folders();
    const NoteNames linked = folders.size() > 1 ? names.all_linked() : names;  // (what is written may name any folder's)
    const auto fail = [&](std::string why) { return out.why = std::move(why), out; };
    const bool same = from == to;
    const std::string &a = texts.at(from), &b = texts.at(to);
    const Lines la(a), lb(b);
    const Note na = note_read(a), nb = note_read(b);
    const std::vector<Head> ha = heads_of(la, na), hb = heads_of(lb, nb);
    const auto moves = [&](u32 at) { return at >= piece.from && at < piece.to; };

    // Where it goes: after the last line with something on it, of what is
    // under the heading (a task: before the next heading of any size).
    size_t head = hb.size();
    for (size_t i = 0; i < hb.size(); ++i)
        if (static_cast<i64>(hb[i].line) == under) head = i;
    if (under >= 0 && head == hb.size()) return fail("The heading it was to go under is not there any more");
    if (under < 0 && !piece.section && !hb.empty() && hb[0].level == 1) {  // (a task: under the title, where there is nothing before that)
        bool before = false;
        for (u32 k = nb.front.lines; k < hb[0].line; ++k) before |= !lb.blank(k);
        if (!before) head = 0;
    }
    u32 first = nb.front.lines, end = lb.count();
    if (head < hb.size()) {
        first = hb[head].end;
        end = piece.section ? section_end(hb, head, lb.count()) : head + 1 < hb.size() ? hb[head + 1].line : lb.count();
    } else if (!piece.section && !hb.empty()) {
        end = hb[0].line;
    }
    u32 last = end;
    while (last > first && lb.blank(last - 1)) --last;
    const u32 at = lb.start(last);
    if (same && at >= piece.from && at <= piece.to) return fail("It is there already");
    if (same && piece.section && head < hb.size() && moves(lb.start(hb[head].line))) return fail("A section cannot go under itself");
    std::string lead, tail;
    if (at > 0 && b[at - 1] != '\n') lead = "\n";
    if (last > 0) {
        const std::string_view s = lb.at(last - 1), t = str_trim(s);
        const bool list = !t.empty() && last > first && (indent_of(s) > 0 || ((t[0] == '-' || t[0] == '*' || t[0] == '+') && t.size() > 1 && t[1] == ' '));
        if (!t.empty() && (piece.section || !list)) lead += "\n";
    }
    if (last < lb.count() && !lb.blank(last)) tail = "\n";

    // How it reads there: a section's headings as far in as it now is, a
    // task's lines as far out as its bullet was in.
    std::vector<NoteLinkEdit> own;  // (bytes of `a`)
    std::vector<Head> moved;
    for (const Head& h : ha)
        if (piece.section && moves(la.start(h.line))) moved.push_back(h);
    if (piece.section) {
        if (moved.empty()) return fail("The section is not there any more");
        const u32 now = moved[0].level;
        const u32 want = head < hb.size() ? std::min(hb[head].level + 1, 6u) : !hb.empty() ? (hb[0].level == 1 ? 2 : hb[0].level) : now;
        if (want != now)
            for (const Head& h : moved) {
                const u32 level = static_cast<u32>(std::clamp<i64>(i64{h.level} + want - now, 1, 6));
                const u32 start = la.start(h.line);
                if (h.underlined) {
                    const u32 stop = la.start(h.end - 1) + static_cast<u32>(la.at(h.end - 1).size());
                    // (Its text's links are changed below: only what is round it is, here.)
                    own.push_back({start, start, std::string(level, '#') + " "});
                    for (u32 k = h.line + 1; k + 1 < h.end; ++k) own.push_back({la.start(k) - 1, la.start(k), " "});
                    own.push_back({la.start(h.end - 1) - 1, stop, ""});
                } else {
                    const u32 mark = static_cast<u32>(a.find('#', start));
                    own.push_back({mark, mark + h.level, std::string(level, '#')});
                }
            }
    } else {
        const u32 in = indent_of(la.at(piece.line));
        for (u32 k = piece.line; in && la.start(k) < piece.to && k < la.count(); ++k) {
            const u32 start = la.start(k);
            u32 col = 0, n = 0;
            while (col < in && start + n < a.size() && (a[start + n] == ' ' || a[start + n] == '\t')) col += a[start + n] == ' ' ? 1 : 4 - col % 4, ++n;
            if (n) own.push_back({start, start + n, std::string(col > in ? col - in : 0, ' ')});
        }
    }

    // What is taken away with it: the empty lines it would leave.
    u32 cut_from = piece.from, cut_to = piece.to;
    {
        u32 start = la.of(piece.from), stop = piece.to >= a.size() ? la.count() : la.of(piece.to);
        const auto gap = [&](u32 k) { return k == na.front.lines || la.blank(k - 1); };
        if (stop == la.count())
            while (start > na.front.lines && la.blank(start - 1)) --start;
        else if (gap(start))
            while (stop < la.count() && la.blank(stop)) ++stop;
        cut_from = la.start(start), cut_to = la.start(stop);
    }
    if (same && at > cut_from && at < cut_to) return fail("It is there already");

    // The text that goes, with some edits of its own made.
    const auto carried = [&](std::vector<NoteLinkEdit> edits) {
        std::ranges::stable_sort(edits, {}, &NoteLinkEdit::from);
        for (NoteLinkEdit& e : edits) e.from -= piece.from, e.to -= piece.from;
        std::string p = note_edited(std::string_view(a).substr(piece.from, piece.to - piece.from), edits);
        while (p.ends_with('\n') || p.ends_with('\r') || p.ends_with(' ') || p.ends_with('\t')) p.pop_back();
        return p + "\n";
    };
    const auto put_in = [&](const std::string& p) { return b.substr(0, at) + lead + p + tail + b.substr(at); };
    // It is what it was, there: not taken into a cell or a comment left open.
    const std::string plain = put_in(carried(own));
    const Note there_now = note_read(plain);
    const u32 now_line = static_cast<u32>(std::ranges::count(b.substr(0, at) + lead, '\n'));
    std::vector<u32> lines;  // (each heading of it, where it is there)
    if (piece.section) {
        const std::vector<Head> all = heads_of(Lines(plain), there_now);
        size_t k = 0;
        while (k < all.size() && all[k].line < now_line) ++k;
        for (size_t i = 0; i < moved.size(); ++i)
            if (k + i < all.size() && all[k + i].text == moved[i].text) lines.push_back(all[k + i].line);
        if (lines.size() != moved.size() || lines[0] != now_line) return fail("It cannot go there: what is before it does not end (a cell or a comment left open?)");
    } else if (!std::ranges::any_of(there_now.tasks, [&](const NoteTask& t) { return t.line == now_line && t.text == piece.name && t.indent == 0; })) {
        return fail("It cannot go there: what is before it does not end (a cell or a comment left open?)");
    }
    out.line = now_line;
    if (same) {
        std::vector<NoteLinkEdit> edits{{cut_from, cut_to, ""}, {at, at, lead + carried(own) + tail}};
        std::ranges::sort(edits, {}, &NoteLinkEdit::from);
        if (at < cut_from) return out.notes.push_back({from, std::move(edits)}), out;
        out.line -= la.of(cut_to >= a.size() ? static_cast<u32>(a.size()) : cut_to) - la.of(cut_from);
        out.notes.push_back({from, std::move(edits)});
        return out;
    }

    // ------------------------------------------------ the links
    // A heading that moved, by the line it was on; and what names it there.
    const auto moved_head = [&](std::string_view heading) -> i64 {
        const i64 line = heading.empty() ? -1 : note_heading_line(na, heading);
        for (size_t i = 0; i < moved.size(); ++i)
            if (line == static_cast<i64>(moved[i].line)) return static_cast<i64>(i);
        return -1;
    };
    // The edit of a link of the note `in` once it is in the note `now`.
    const auto aimed = [&](std::string_view text, const NoteLink& l, const std::string& in, const std::string& now) -> std::optional<NoteLinkEdit> {
        const i32 i = l.outside() ? -1 : names.find(l, in);
        if (i < 0) return std::nullopt;
        const std::string& goes = names.notes()[static_cast<u32>(i)].path;
        const i64 h = goes == from ? moved_head(l.heading) : -1;
        const std::string& want = h >= 0 ? to : goes;
        std::string heading;
        if (h >= 0) {
            const u32 line = lines[static_cast<size_t>(h)];
            if (note_heading_line(there_now, l.heading) != static_cast<i64>(line)) heading = moved[static_cast<size_t>(h)].text;
            if (!heading.empty() && note_heading_line(there_now, heading) != static_cast<i64>(line)) ++out.lost;
        } else if (goes == to && !l.heading.empty()) {
            // (One to a heading there was there already, now after one that came and is called the same.)
            const i64 was = note_heading_line(nb, l.heading), is = note_heading_line(there_now, l.heading);
            if (was >= 0 && is == static_cast<i64>(now_line) && was >= static_cast<i64>(last)) ++out.lost;
        }
        const i32 k = names.find(l, now);
        if (k >= 0 && names.notes()[static_cast<u32>(k)].path == want && (heading.empty() || heading == l.heading)) return std::nullopt;
        const i32 aim = names.at(want);
        if (aim < 0) return std::nullopt;
        if (!folders.sees(folders.of(now), folders.of(want))) {
            ++out.shut;
            if (in == now) return std::nullopt;  // (a note that stays is not told where in another folder it went)
        }
        ++out.links;
        return note_link_aimed(text, l, now, linked, static_cast<u32>(aim), heading);
    };
    // Those of the text that goes to files that are no notes.
    const auto files = [&](const std::function<bool(const NoteLink&)>& which) {
        Note only;
        for (const NoteLink& l : na.links)
            if (which(l) && !l.outside() && names.find(l, from) < 0) only.links.push_back(l);
        const std::string_view dir = path_dir(folders.inner(to));
        const std::string as = folders.key(folders.of(to)) + (dir.empty() ? std::string() : std::string(dir) + "/") + std::string(path_base(folders.inner(from)));
        const NoteMoved how{{{from, as}}, names, linked};
        size_t shut = 0;
        std::vector<NoteLinkEdit> edits = as == from || only.links.empty() ? std::vector<NoteLinkEdit>() : note_move_edits(a, only, as, how, disk, &shut);
        out.shut += static_cast<u32>(shut);
        out.links += static_cast<u32>(edits.size());
        return edits;
    };
    for (const NoteLink& l : na.links)
        if (moves(l.from))
            if (std::optional<NoteLinkEdit> e = aimed(a, l, from, to)) own.push_back(std::move(*e));
    for (NoteLinkEdit& e : files([&](const NoteLink& l) { return moves(l.from); })) own.push_back(std::move(e));

    // The [ref]: and [^1]: lines: those it uses go with it (copied, where the
    // rest of the note may use them too), under another name where the note it
    // goes to has one of that name; those it has that the rest uses stay.
    const std::vector<Def> da = defs_of(la, na), db = defs_of(lb, nb);
    std::string brought, left;
    if (!da.empty()) {
        std::set<std::string> outside, within, have, taken;
        for (const Def& d : da) (moves(d.from) ? within : outside).insert(d.label);
        for (const Def& d : db) have.insert(d.label), taken.insert(d.label);
        for (const Def& d : da) taken.insert(d.label);
        std::map<std::string, std::string> renamed;
        const auto name_for = [&](const Def& d) {
            if (!have.contains(d.label) || renamed.contains(d.label)) return;
            const std::string base = a.substr(d.name_from, d.name_to - d.name_from);
            std::string name;
            for (int n = 2; name.empty() || taken.contains(str_lower(name)); ++n) name = base + "-" + std::to_string(n);
            taken.insert(str_lower(name));
            renamed[d.label] = name;
        };
        const auto text_of = [&](const Def& d, const std::string& now, bool rename) {
            std::vector<NoteLinkEdit> edits;
            const auto in = [&](const NoteLink& l) { return l.from >= d.from && l.from < d.to; };
            for (const NoteLink& l : na.links)
                if (in(l))
                    if (std::optional<NoteLinkEdit> e = aimed(a, l, from, now)) edits.push_back(std::move(*e));
            if (now == to)
                for (NoteLinkEdit& e : files(in)) edits.push_back(std::move(e));
            if (const auto r = renamed.find(d.label); rename && r != renamed.end()) edits.push_back({d.name_from, d.name_to, r->second});
            std::ranges::stable_sort(edits, {}, &NoteLinkEdit::from);
            for (NoteLinkEdit& e : edits) e.from -= d.from, e.to -= d.from;
            std::string s = note_edited(std::string_view(a).substr(d.from, d.to - d.from), edits);
            while (s.ends_with('\n')) s.pop_back();
            return s + "\n";
        };
        // (One brought may use another: a footnote with a link of its own.)
        std::set<std::string> done;
        std::vector<std::pair<u32, u32>> look{{piece.from, piece.to}};
        for (size_t k = 0; k < look.size(); ++k)
            for (const Use& u : uses_of(a, na, look[k].first, look[k].second, outside, da)) {
                if (within.contains(u.label) || !done.insert(u.label).second) continue;
                const Def& d = *std::ranges::find_if(da, [&](const Def& x) { return x.label == u.label && !moves(x.from); });
                look.emplace_back(d.from, d.to);
                name_for(d);
            }
        for (const Def& d : da)
            if (moves(d.from)) name_for(d);
        std::set<std::string> written;
        for (const Def& d : da)
            if (!moves(d.from) && done.contains(d.label) && written.insert(d.label).second) brought += text_of(d, to, true);
        for (const Use& u : uses_of(a, na, piece.from, piece.to, taken, da)) {
            const auto r = renamed.find(u.label);
            if (r == renamed.end()) continue;
            const bool note = u.label.starts_with('^');
            if (note || u.kind == Use::kFull) own.push_back({u.at, u.end, r->second});
            else if (u.kind == Use::kEmpty) own.push_back({u.end + 2, u.end + 2, r->second});
            else own.push_back({u.end + 1, u.end + 1, "[" + r->second + "]"});
        }
        for (const Def& d : da)
            if (const auto r = renamed.find(d.label); moves(d.from) && r != renamed.end()) own.push_back({d.name_from, d.name_to, r->second});
        written.clear();
        for (const auto& [x, y] : {std::pair{0u, piece.from}, std::pair{piece.to, static_cast<u32>(a.size())}})
            for (const Use& u : uses_of(a, na, x, y, within, da)) {
                if (outside.contains(u.label) || !written.insert(u.label).second) continue;
                left += text_of(*std::ranges::find_if(da, [&](const Def& x2) { return x2.label == u.label; }), from, false);
            }
    }

    std::string text = carried(own);
    if (!brought.empty()) text += "\n" + brought;
    const auto rest = [&](const std::string& path, std::string_view of, const Note& note, std::vector<NoteLinkEdit> edits) {
        for (const NoteLink& l : note.links)
            if (path != from || !moves(l.from))
                if (std::optional<NoteLinkEdit> e = aimed(of, l, path, path)) edits.push_back(std::move(*e));
        std::ranges::stable_sort(edits, {}, &NoteLinkEdit::from);
        if (!edits.empty()) out.notes.push_back({path, std::move(edits)});
    };
    std::vector<NoteLinkEdit> cut{{cut_from, cut_to, ""}};
    if (!left.empty()) {
        const bool ends = cut_to >= a.size();
        const std::string gap = a.empty() || a.ends_with('\n') ? "\n" : "\n\n";
        if (ends) cut[0].text = "\n" + left;
        else cut.push_back({static_cast<u32>(a.size()), static_cast<u32>(a.size()), gap + left});
    }
    rest(from, a, na, std::move(cut));
    rest(to, b, nb, {{at, at, lead + text + tail}});
    for (const auto& [path, t] : texts)
        if (path != from && path != to) rest(path, t, note_read(t), {});
    return out;
}

}  // namespace blit
