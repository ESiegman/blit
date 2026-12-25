// A note's lines drawn where they are edited (notelive.hpp).
#include "notelive.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>

#include "diagramlang.hpp"
#include "noteprops.hpp"
#include "noteoutput.hpp"
#include "strutil.hpp"
#include "utf8.hpp"

namespace blit {

namespace {

constexpr size_t kNone = std::string_view::npos;
constexpr size_t kLongest = 1u << 16;  // a line longer than this is shown as it is written
constexpr const char* kBar = "\xE2\x96\x8E";       // a quote's
constexpr const char* kThickBar = "\xE2\x96\x8C";  // a callout's
constexpr const char* kBullets[] = {"\xE2\x80\xA2", "\xE2\x97\xA6", "\xE2\x96\xAA"};

bool digit(char c) { return c >= '0' && c <= '9'; }

// A callout's colour: an alert's own, any other kind's one for all.
u8 callout_look(const std::string& kind, std::string* title) {
    for (int level = 1; level < kMdEmbedded; ++level) {
        const MdAlert a = md_alert(level);
        if (a.title && str_lower(a.title) == kind) {
            *title = a.title;
            return a.ink;
        }
    }
    *title = kind;
    if (!title->empty()) (*title)[0] = static_cast<char>(std::toupper(static_cast<unsigned char>((*title)[0])));
    return kMdAnsiBlue;
}

u32 columns(std::string_view s) {
    u32 n = 0;
    Joiner j;
    const u8* p = reinterpret_cast<const u8*>(s.data());
    for (size_t i = 0; i < s.size();) {
        const Decoded d = decode_utf8(p + i, s.size() - i);
        n += j.width(d.cp);
        i += d.len;
    }
    return n;
}

// Whether a paragraph's text may have a picture in it (looked at closer then).
bool may_have_picture(std::string_view s) { return s.find("![") != kNone || s.find("<img") != kNone || s.find("<IMG") != kNone; }

}  // namespace

std::vector<u32> live_columns(std::string_view s, u32 tab) {
    std::vector<u32> out(s.size() + 1);
    u32 col = 0;
    Joiner j;
    const u8* p = reinterpret_cast<const u8*>(s.data());
    for (size_t i = 0; i < s.size();) {
        u32 w = 1;
        size_t len = 1;
        if (p[i] == '\t') {
            w = tab - col % std::max<u32>(1, tab);
            j.reset();
        } else if (p[i] < 0x80) {
            j.reset();
        } else {
            const Decoded d = decode_utf8(p + i, s.size() - i);
            w = j.width(d.cp);
            len = d.len;
        }
        for (size_t k = 0; k < len; ++k) out[i + k] = w || !i ? col : out[i - 1];  // (a mark: with what it is over)
        col += w;
        i += len;
    }
    out[s.size()] = col;
    return out;
}

u32 LiveRow::width() const {
    u32 n = 0;
    for (const LiveRun& r : runs) n += columns(r.text);
    return n;
}

std::string_view LiveNote::text_of(u64 line) const {
    const size_t from = starts_[line], to = line + 1 < starts_.size() ? starts_[line + 1] - 1 : text_.size();
    std::string_view s = std::string_view(text_).substr(from, to - from);
    if (s.ends_with('\r')) s.remove_suffix(1);
    return s;
}

const LiveBlock* LiveNote::block(u64 line) const { return line < of_block_.size() && of_block_[line] ? &blocks_[of_block_[line] - 1] : nullptr; }

void LiveNote::set(std::string text, bool results) {
    if (gen_ && text == text_ && results == results_) return;
    results_ = results;
    LiveNote was;
    was.text_ = std::move(text_), was.starts_ = std::move(starts_), was.lines_ = std::move(lines_), was.inks_ = std::move(inks_);
    was.of_block_ = std::move(of_block_), was.blocks_ = std::move(blocks_), was.refs_ = std::move(refs_), was.stamps_ = std::move(stamps_);
    was.gen_ = gen_++;
    text_ = std::move(text);
    callouts_.clear();
    lines_ = note_lines(text_, &callouts_);
    starts_.clear();
    starts_.reserve(lines_.size());
    starts_.push_back(0);
    for (const char *p = text_.data(), *const end = p + text_.size(); (p = static_cast<const char*>(std::memchr(p, '\n', static_cast<size_t>(end - p)))) != nullptr;) {
        starts_.push_back(static_cast<u32>(++p - text_.data()));
        if (p == end) break;
    }
    lines_.resize(starts_.size());
    std::vector<u8> looks;
    std::string title;
    for (const NoteCallout& c : callouts_) looks.push_back(callout_look(c.kind, &title));
    inks_.assign(lines_.size(), kMdText);
    for (size_t k = 0; k < lines_.size(); ++k)
        if (lines_[k].callout >= 0) inks_[k] = looks[static_cast<size_t>(lines_[k].callout)];
    read_refs();
    mark_outputs();
    find_blocks();
    stamp(was);
}

// The addresses links refer to, and the footnotes, numbered as they are
// first referred to.
void LiveNote::read_refs() {
    refs_ = MdRefs{};
    std::vector<std::string> marks;
    const std::string_view all = text_;
    if (all.find("]:") == kNone) return;
    for (size_t k = 0; k < lines_.size(); ++k) {
        if (lines_[k].kind != NoteLine::kDefinition && lines_[k].kind != NoteLine::kText) continue;
        const std::string_view s = str_trim(text_of(k).substr(std::min<size_t>(lines_[k].text, text_of(k).size())));
        if (!s.starts_with('[')) continue;
        if (!s.starts_with("[^")) {
            if (lines_[k].kind == NoteLine::kDefinition) md_definition(s, refs_);
            continue;
        }
        const size_t close = s.find("]:");
        if (close == kNone || close < 3 || close > 200) continue;
        std::string label = str_lower(s.substr(2, close - 2));
        refs_.longest_note = std::max(refs_.longest_note, label.size());
        refs_.notes.emplace(std::move(label), 0);
    }
    if (refs_.notes.empty()) return;
    for (size_t i = all.find("[^"); i != kNone; i = all.find("[^", i + 2)) {
        const std::string_view after = all.substr(i + 2, refs_.longest_note + 1);
        const size_t close = after.find(']');
        if (close == kNone || (i + 3 + close < all.size() && all[i + 3 + close] == ':')) continue;
        const size_t line = static_cast<size_t>(std::upper_bound(starts_.begin(), starts_.end(), static_cast<u32>(i)) - starts_.begin()) - 1;
        if (lines_[line].kind == NoteLine::kText || lines_[line].kind == NoteLine::kHeading) refs_.number(str_lower(after.substr(0, close)));
    }
}

const MdRefs& LiveNote::refs_with(const char* source, const LiveLook& look) const {
    refs_.source = source;
    refs_.glyphs = look.glyphs;
    refs_.math = look.math;
    return refs_;
}

void LiveNote::mark_outputs() {
    marked_.clear();
    const std::string now = note_outputs_marked(text_);
    if (now == text_) return;
    size_t at = 0;
    for (u32 k = 0; k < lines_.size() && at <= now.size(); ++k) {
        const size_t nl = std::min(now.find('\n', at), now.size());
        std::string_view s = std::string_view(now).substr(at, nl - at);
        if (s.ends_with('\r')) s.remove_suffix(1);
        if (s != text_of(k)) marked_.emplace_back(k, s);
        at = nl + 1;
    }
}

void LiveNote::find_blocks() {
    blocks_.clear();
    of_block_.assign(lines_.size(), 0);
    // The lines [first, end) as one: their text with no indentation, which
    // is kept aside, and the addresses its links are given by elsewhere.
    const auto make = [&](size_t first, size_t end, bool table) {
        LiveBlock b;
        b.first = static_cast<u32>(first), b.end = static_cast<u32>(end), b.table = table;
        size_t cut = kNone;
        for (size_t k = first; k < end; ++k) {
            const std::string_view s = text_of(k);
            if (const size_t in = s.find_first_not_of(" \t"); in != kNone) cut = std::min(cut, in);
        }
        if (cut == kNone) cut = 0;
        b.indent = live_columns(text_of(first).substr(0, cut), 4).back();
        const auto stale = std::ranges::lower_bound(marked_, static_cast<u32>(first), {}, &std::pair<u32, std::string>::first);
        for (size_t k = first; k < end; ++k) {
            const std::string_view s = k == first && stale != marked_.end() && stale->first == first ? std::string_view(stale->second) : text_of(k);
            b.text += s.substr(std::min(cut, s.size()));
            b.text += '\n';
        }
        if (!refs_.to.empty() && b.text.find('[') != kNone) {
            const std::string low = str_lower(b.text);
            std::string defs;
            size_t n = 0;
            for (const auto& [label, to] : refs_.to)
                if (n < 50 && low.find("[" + label + "]") != kNone) defs += "[" + label + "]: " + to + "\n", ++n;
            if (!defs.empty()) b.text += "\n" + defs;
        }
        blocks_.push_back(std::move(b));
        for (size_t k = first; k < end; ++k) of_block_[k] = static_cast<u32>(blocks_.size());
    };
    LiveLook plain;
    for (size_t k = 0; k < lines_.size();) {
        const NoteLine& l = lines_[k];
        size_t end = k + 1;
        if (l.kind == NoteLine::kMath) {
            while (end < lines_.size() && lines_[end].kind == NoteLine::kMath && lines_[end].head == l.head) ++end;
            make(k, end, false);
        } else if (l.kind == NoteLine::kFence) {
            while (end < lines_.size() && lines_[end].kind == NoteLine::kCode && lines_[end].head == k) ++end;
            const bool closed = end < lines_.size() && lines_[end].kind == NoteLine::kFenceEnd;
            end += closed ? 1 : 0;
            const std::string_view s = text_of(k);
            const std::string_view info = str_trim(s.substr(std::min(s.find_first_not_of("`~", std::min<size_t>(s.find_first_of("`~"), s.size())), s.size())));
            const std::string lang = str_lower(info.substr(0, info.find_first_of(" \t,{")));
            if (closed && end > k + 2 && (diagram_fence(lang) || lang == "output" || (results_ && (lang == "result" || lang == "query")))) {
                make(k, end, false);
                CellOutput of;
                blocks_.back().said = cell_output(info, &of) && !of.markdown;
            }
        } else if (l.kind == NoteLine::kText || l.kind == NoteLine::kHeading) {
            const std::string_view s = text_of(k);
            if (l.kind == NoteLine::kText && !l.item && k + 1 < lines_.size() && s.find('|') != kNone) {
                const auto body = [&](size_t n) {
                    const std::string_view t = text_of(n);
                    return t.substr(std::min<size_t>(lines_[n].text, t.size()));
                };
                const auto same = [&](size_t n) { return (lines_[n].kind == NoteLine::kText || lines_[n].kind == NoteLine::kRule) && !lines_[n].item && lines_[n].quote == l.quote; };
                if (same(k + 1) && md_table_head(body(k), body(k + 1))) {
                    end = k + 2;
                    while (end < lines_.size() && lines_[end].kind == NoteLine::kText && same(end) && md_table_row(body(end))) ++end;
                    make(k, end, true);
                    k = end;
                    continue;
                }
            }
            if (s.size() < kLongest && may_have_picture(s)) {
                std::vector<MdSpan> said;
                md_inline(s, {}, refs_with(s.data(), plain), said);
                if (std::ranges::any_of(said, [](const MdSpan& sp) { return !sp.image.empty(); })) make(k, end, false);
            }
        }
        k = end;
    }
}

// Which lines may look otherwise than they did: those written otherwise,
// those that are something else now, and those they are drawn with (their
// paragraph, their block).
void LiveNote::stamp(const LiveNote& was) {
    const size_t n = lines_.size(), m = was.lines_.size();
    stamps_.assign(n, gen_);
    if (!was.gen_ || was.refs_.to != refs_.to || was.refs_.notes != refs_.notes) return;
    const auto alike = [&](size_t a, size_t b) {  // (this one's line a, that one's b)
        NoteLine x = lines_[a], y = was.lines_[b];
        x.head = static_cast<u32>(a) - x.head, y.head = static_cast<u32>(b) - y.head;
        x.callout = y.callout = 0;
        if (!(x == y) || inks_[a] != was.inks_[b] || text_of(a) != was.text_of(b)) return false;
        const LiveBlock *p = block(a), *q = was.block(b);
        return !p == !q && (!p || (p->text == q->text && a - p->first == b - q->first));
    };
    size_t head = 0;
    while (head < std::min(n, m) && alike(head, head)) stamps_[head] = was.stamps_[head], ++head;
    size_t tail = 0;
    while (tail < std::min(n, m) - head && alike(n - 1 - tail, m - 1 - tail)) stamps_[n - 1 - tail] = was.stamps_[m - 1 - tail], ++tail;
    // (In between, line by line where as many are there as were: one edit
    // at each end of a long note.)
    if (n == m)
        for (size_t k = head; k + tail < n; ++k)
            if (alike(k, k)) stamps_[k] = was.stamps_[k];
    // A paragraph's lines are read together.
    for (size_t k = 0; k < n;) {
        size_t end = k + 1;
        bool fresh = stamps_[k] == gen_;
        while (end < n && lines_[end].head == lines_[k].head && lines_[end].kind == lines_[k].kind) fresh |= stamps_[end] == gen_, ++end;
        if (fresh && (lines_[k].kind == NoteLine::kText || lines_[k].kind == NoteLine::kHeading))
            for (size_t j = k; j < end; ++j) stamps_[j] = gen_;
        k = end;
    }
}

const std::vector<MdSpan>& LiveNote::spans(u64 line, const LiveLook& look) const {
    const NoteLine& l = lines_[line];
    const u32 head = l.title ? static_cast<u32>(line) : l.head;
    if (read_gen_ == gen_ && read_head_ == head && read_math_ == look.math) return read_;
    read_gen_ = gen_, read_head_ = head, read_math_ = look.math;
    read_.clear();
    // The paragraph's lines as one text, a space between each two, and where each of them starts in it and in the note.
    std::string joined;
    std::vector<std::pair<u32, u32>> at;
    for (size_t k = head; k < lines_.size() && (k == head || (lines_[k].head == head && lines_[k].kind == l.kind && !lines_[k].title && !l.title)); ++k) {
        const std::string_view whole = text_of(k);
        std::string_view s = whole.substr(std::min<size_t>(lines_[k].text, whole.size()));
        if (l.kind == NoteLine::kHeading && lines_[k].text < whole.size() && whole[lines_[k].text] == '#' && l.level == std::min(s.find_first_not_of('#'), s.size())) {
            s = str_trim_left(s.substr(l.level));
            // (Its closing #s, after a space.)
            std::string_view t = str_trim_right(s);
            if (const size_t end = t.find_last_not_of('#'); end == kNone) t = {};
            else if (end + 1 < t.size() && (t[end] == ' ' || t[end] == '\t')) t = str_trim_right(t.substr(0, end));
            s = t;
        } else if (l.title) {
            s = s.substr(std::min(s.find(']') + 1, s.size()));
            if (s.starts_with('-') || s.starts_with('+')) s.remove_prefix(1);
            s = str_trim(s);
        } else {
            s = str_trim_right(s);
        }
        if (k != head) joined += ' ';
        at.emplace_back(static_cast<u32>(joined.size()), static_cast<u32>(s.data() - text_.data()));
        joined += s;
    }
    MdSpan as;
    if (l.kind == NoteLine::kHeading) {
        as.ink = l.level == 1 ? kMdHeading1 : l.level == 2 ? kMdHeading2 : l.level == 3 ? kMdHeading3 : kMdHeading;
        as.style = l.level <= 4 ? kMdBold : l.level == 5 ? kMdBold | kMdItalic : kMdItalic;
    } else if (l.title) {
        as.ink = inks_[line];
        as.style = kMdBold;
    } else if (l.quote && inks_[line] == kMdText) {
        as.ink = kMdQuote;
    }
    if (const u32 box = lines_[head].box; box != ~0u && text_of(head)[box + 1] != ' ') as.ink = kMdMuted;  // (a task done)
    std::vector<MdSpan> said;
    md_inline(joined, as, refs_with(joined.data(), look), said);
    // Each span's places, of the note now; one that goes over the end of a line, in two.
    for (MdSpan& sp : said) {
        if (sp.brk || sp.text.empty()) continue;
        const auto part_of = [&](u32 p) { return static_cast<size_t>(std::upper_bound(at.begin(), at.end(), p, [](u32 v, const auto& e) { return v < e.first; }) - at.begin()) - 1; };
        for (size_t i = 0; i < sp.text.size();) {
            const size_t part = part_of(sp.at[i]);
            const u32 next = part + 1 < at.size() ? at[part + 1].first : ~0u;  // (where the next line starts: the space before it is no text's)
            size_t j = i;
            while (j < sp.text.size() && sp.at[j] < next) ++j;
            MdSpan p = sp;
            p.text = sp.text.substr(i, j - i);
            p.at.assign(sp.at.begin() + static_cast<std::ptrdiff_t>(i), sp.at.begin() + static_cast<std::ptrdiff_t>(j));
            if (sp.tex.empty() && p.at.back() + 1 == next && p.text.ends_with(' ')) p.text.pop_back(), p.at.pop_back();
            for (u32& v : p.at) v = v - at[part].first + at[part].second;
            if (!p.text.empty()) read_.push_back(std::move(p));
            i = j;
        }
    }
    // A tag among the text, in the colour of what stands out.
    if (l.kind == NoteLine::kText)
        for (size_t k = 0; k < read_.size(); ++k) {
            if (!read_[k].link.empty() || read_[k].tone || !read_[k].tex.empty()) continue;
            const std::string& s = read_[k].text;
            for (size_t i = s.find('#'); i != std::string::npos; i = s.find('#', i + 1)) {
                if (i > 0 && !std::strchr(" \t([{*_~=|,;", s[i - 1])) continue;
                const u32 off = read_[k].at[i];
                if (i == 0 && off > 0 && !std::strchr(" \t\n>([{*_~=|,;", text_[off - 1])) continue;  // (an escaped one, a link's)
                const size_t n = note_tag_length(std::string_view(s).substr(i + 1));
                if (!n) continue;
                MdSpan tag = read_[k], rest = read_[k];
                const auto cut = [](MdSpan& sp, size_t from, size_t count) {
                    sp.text = sp.text.substr(from, count);
                    sp.at = std::vector<u32>(sp.at.begin() + static_cast<std::ptrdiff_t>(from), sp.at.begin() + static_cast<std::ptrdiff_t>(from + sp.text.size()));
                };
                cut(tag, i, n + 1), cut(rest, i + n + 1, kNone), cut(read_[k], 0, i);
                tag.ink = kMdAccent;
                read_.insert(read_.begin() + static_cast<std::ptrdiff_t>(k) + 1, {std::move(tag), std::move(rest)});
                ++k;
                break;
            }
        }
    return read_;
}

// A property of the note: its name, which opens it as a field, then what
// it is, a yes or no with a box before it. A line of a longer one: as it is written.
bool LiveNote::property(std::string_view s, const LiveLook& look, std::vector<LiveRow>* rows) const {
    const size_t colon = s.find(':');
    if (colon == kNone || colon == 0 || s[0] == ' ' || s[0] == '\t' || s[0] == '#' || s[0] == '-') return false;
    const std::vector<u32> col = live_columns(s, look.tab);
    if (col.back() + 2 > look.width) return false;  // (it goes on in a second row)
    LiveRow row;
    const auto add = [&](size_t from, size_t to, u8 ink) -> LiveRun& {
        LiveRun& r = row.runs.emplace_back();
        r.text = s.substr(from, to - from), r.ink = ink;
        for (size_t k = from; k < to; ++k) r.cols.push_back(col[k]);
        return r;
    };
    add(0, colon, kMdMuted).link = "prop:";
    const size_t from = std::min(s.find_first_not_of(" \t", colon + 1), s.size());
    add(colon, from, kMdMuted);
    if (from == s.size()) return rows->push_back(std::move(row)), true;
    const NoteValue v = note_value(s.substr(from));
    if (v.kind == NotePropType::kYesNo) {
        LiveRun& box = row.runs.emplace_back();
        box.text = v.num != 0 ? "\xE2\x8A\xA0" : "\xE2\x96\xA1", box.ink = v.num != 0 ? kMdAccent : kMdMuted;
        box.cols.assign(box.text.size(), col[from]);
        box.link = "prop-turn:";
        LiveRun& space = row.runs.emplace_back();
        space.text = " ", space.cols = {~0u};
    }
    add(from, s.size(), v.kind == NotePropType::kLink ? kMdLink : kMdText);
    rows->push_back(std::move(row));
    return true;
}

bool LiveNote::show(u64 n, const LiveLook& look, std::vector<LiveRow>* rows) const {
    rows->clear();
    if (n >= lines_.size() || of_block_[n]) return false;
    const NoteLine& l = lines_[n];
    const std::string_view s = text_of(n);
    if (s.size() > kLongest) return false;
    switch (l.kind) {
        case NoteLine::kText:
        case NoteLine::kHeading:
        case NoteLine::kUnderline:
        case NoteLine::kRule:
        case NoteLine::kFence:
        case NoteLine::kFenceEnd: break;
        case NoteLine::kFront: return property(s, look, rows);
        case NoteLine::kBlank:
            if (l.quote) break;
            return false;
        default: return false;
    }
    const std::vector<u32> col = live_columns(s, look.tab);
    std::vector<LiveRun> front, later;  // what is in front of its text: on its first row, on those after
    const auto add = [&](std::vector<LiveRun>& to, std::string_view text, u32 c, u8 ink) {
        if (to.empty() || to.back().ink != ink || !to.back().link.empty()) to.emplace_back(), to.back().ink = ink;
        to.back().text += text;
        to.back().cols.insert(to.back().cols.end(), text.size(), c);
    };
    const bool callout = l.callout >= 0 && inks_[n] != kMdText;
    const size_t body = l.kind == NoteLine::kBlank ? s.size() : std::min<size_t>(l.text, s.size());
    u32 quotes = 0;
    for (size_t i = 0; i < body;) {
        const char c = s[i];
        if (i == l.box) {
            const bool done = s[i + 1] != ' ';
            add(front, done ? "\xE2\x8A\xA0" : "\xE2\x96\xA1", col[i], done ? kMdAccent : kMdMuted);
            add(front, " ", col[i + 2], kMdText);
            add(later, "  ", ~0u, kMdText);
            break;
        }
        if (c == '>' && quotes < l.quote) {
            ++quotes;
            const u8 ink = callout ? inks_[n] : static_cast<u8>(kMdAccent);
            const char* const bar = callout && quotes == l.quote ? kThickBar : kBar;
            add(front, bar, col[i], ink), add(later, bar, ~0u, ink);
        } else if (l.item && (c == '-' || c == '*' || c == '+')) {
            const u32 deep = l.depth ? l.depth - 1u : 0u;
            add(front, kBullets[deep % 3], col[i], kMdAccent), add(later, " ", ~0u, kMdText);
        } else if (l.item && (digit(c) || c == '.' || c == ')')) {
            add(front, s.substr(i, 1), col[i], kMdAccent), add(later, " ", ~0u, kMdText);
        } else {
            const u32 w = std::max<u32>(1, col[i + 1] - col[i]);
            add(front, std::string(w, ' '), col[i], kMdText), add(later, std::string(w, ' '), ~0u, kMdText);
        }
        ++i;
    }
    const auto width_of = [](const std::vector<LiveRun>& runs) {
        u32 w = 0;
        for (const LiveRun& r : runs) w += columns(r.text);
        return w;
    };
    LiveRow first;
    first.runs = front;
    if (l.kind == NoteLine::kRule || l.kind == NoteLine::kUnderline || l.kind == NoteLine::kFenceEnd || l.kind == NoteLine::kBlank) {  // (lines, a background: painted under it)
        rows->push_back(std::move(first));
        return true;
    }
    // Its text.
    std::vector<LiveRun> said;
    std::vector<std::shared_ptr<const MdPic>> pics;
    const u32 from = starts_[n];
    if (l.kind == NoteLine::kFence) {
        const size_t mark = s.find_first_of("`~", body);
        const size_t info = mark == kNone ? kNone : s.find_first_not_of("`~ \t", mark);
        if (info != kNone) {
            LiveRun r;
            r.text = str_trim_right(s.substr(info));
            r.ink = kMdMuted, r.style = kMdItalic;
            for (size_t k = 0; k < r.text.size(); ++k) r.cols.push_back(col[info + k]);
            said.push_back(std::move(r)), pics.emplace_back();
        }
    } else {
        for (const MdSpan& sp : spans(n, look)) {
            if (sp.at.empty() || sp.at.front() < from || sp.at.front() > from + s.size()) continue;
            LiveRun r;
            r.text = sp.text;
            for (char& c : r.text)
                if (c == '\n' || c == '\t') c = ' ';
            r.ink = sp.ink, r.style = sp.style, r.tone = sp.tone, r.link = sp.link;
            for (const u32 a : sp.at) r.cols.push_back(col[std::min<size_t>(a - from, s.size())]);
            said.push_back(std::move(r)), pics.push_back(sp.pic);
        }
        if (l.title && said.empty()) {
            std::string title;
            callout_look(callouts_[static_cast<size_t>(l.callout)].kind, &title);
            LiveRun r;
            r.text = title, r.ink = inks_[n], r.style = kMdBold;
            r.cols.assign(title.size(), col[body]);
            said.push_back(std::move(r)), pics.emplace_back();
        }
        // (All of it something that is not shown, <details>: as it is written.)
        if (said.empty() && !l.item && !str_trim(s.substr(body)).empty() && l.kind == NoteLine::kText) return false;
    }
    // Broken into rows after the last space that fits, or where the width ends.
    if (width_of(later) > look.width / 2) later.clear();
    struct Cell {
        u32 run = 0, at = 0, len = 0, w = 0, col = 0;
        bool space = false;
    };
    std::vector<Cell> cells;
    for (u32 r = 0; r < said.size(); ++r) {
        const std::string& t = said[r].text;
        if (pics[r]) {
            cells.push_back({r, 0, static_cast<u32>(t.size()), pics[r]->cols, said[r].cols[0], false});
            continue;
        }
        Joiner j;
        const u8* p = reinterpret_cast<const u8*>(t.data());
        for (u32 i = 0; i < t.size();) {
            const Decoded d = decode_utf8(p + i, t.size() - i);
            const u32 w = j.width(d.cp);
            if (!w && i > 0) cells.back().len += d.len;
            else cells.push_back({r, i, d.len, w, said[r].cols[i], d.cp == ' '});
            i += d.len;
        }
    }
    const u32 hang = width_of(later), lead = width_of(front);
    std::vector<size_t> breaks{0};
    {
        size_t start = 0, after = 0;
        u32 used = lead, used_after = 0;
        for (size_t k = 0; k < cells.size(); ++k) {
            if (!cells[k].space && used + cells[k].w > look.width && k > start) {
                if (after > start) used = hang + used - used_after, start = after;
                else used = hang, start = k;
                breaks.push_back(start);
                if (used + cells[k].w > look.width && k > start) used = hang, start = k, breaks.push_back(start);
            }
            used += cells[k].w;
            if (cells[k].space) after = k + 1, used_after = used;
        }
        breaks.push_back(cells.size());
    }
    u32 at_least = 0;  // (a row's start never goes back)
    for (size_t b = 0; b + 1 < breaks.size(); ++b) {
        LiveRow row;
        row.runs = b ? later : first.runs;
        row.start = b && breaks[b] < cells.size() ? std::max(at_least, cells[breaks[b]].col) : 0;
        at_least = row.start;
        u32 x = b ? hang : lead, above = 0, below = 0;
        std::vector<MdPic> formulas;
        for (size_t k = breaks[b]; k < breaks[b + 1];) {
            const u32 r = cells[k].run;
            LiveRun run = said[r];
            if (pics[r]) {
                run.text.assign(pics[r]->cols, ' ');
                run.cols.assign(run.text.size(), cells[k].col);
                formulas.push_back(*pics[r]);
                formulas.back().col = x;
                above = std::max(above, pics[r]->text_row), below = std::max(below, pics[r]->rows - 1 - std::min(pics[r]->rows - 1, pics[r]->text_row));
                x += cells[k].w;
                ++k;
            } else {
                const u32 a = cells[k].at;
                u32 z = a;
                for (; k < breaks[b + 1] && cells[k].run == r; ++k) z = cells[k].at + cells[k].len, x += cells[k].w;
                run.text = said[r].text.substr(a, z - a);
                run.cols.assign(said[r].cols.begin() + a, said[r].cols.begin() + z);
            }
            row.runs.push_back(std::move(run));
        }
        // Rows above and below it for the formulas taller than it.
        const auto blank = [&](int off) {
            LiveRow o;
            o.runs = later;
            o.start = off < 0 ? row.start : LiveRow::kNoText;
            for (const MdPic& p : formulas)
                if (const int part = static_cast<int>(p.text_row) + off; part >= 0 && part < static_cast<int>(p.rows)) o.pics.push_back(p), o.pics.back().part = static_cast<u32>(part);
            return o;
        };
        for (u32 k = above; k > 0; --k) rows->push_back(blank(-static_cast<int>(k)));
        for (const MdPic& p : formulas) row.pics.push_back(p), row.pics.back().part = p.text_row;
        rows->push_back(std::move(row));
        for (u32 k = 1; k <= below; ++k) rows->push_back(blank(static_cast<int>(k)));
    }
    // (Rows under one that goes on: they start where the next one does.)
    for (size_t k = rows->size(); k-- > 1;)
        if ((*rows)[k - 1].start == LiveRow::kNoText && (*rows)[k].start != LiveRow::kNoText) (*rows)[k - 1].start = (*rows)[k].start;
    return true;
}

}  // namespace blit
