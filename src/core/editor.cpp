#include <cstring>
#include "editor.hpp"

#include "fsio.hpp"
#include "remote.hpp"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <set>
#include <thread>

#include "scan.hpp"
#include "utf8.hpp"

namespace blit {

namespace {
i64 wall_ms() {  // (the undo tree's times: the clock on the wall)
    timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return static_cast<i64>(ts.tv_sec) * 1000 + ts.tv_nsec / 1'000'000;
}
}  // namespace

namespace {

// 0 = whitespace, 1 = word (letters, digits, '_', any non-ASCII), 2 = other
int char_class(u8 c) {
    if (c == ' ' || c == '\t' || c == '\n' || c == '\r') return 0;
    if (c >= 0x80 || c == '_' || (c >= '0' && c <= '9') || ((c | 0x20) >= 'a' && (c | 0x20) <= 'z'))
        return 1;
    return 2;
}

// True when the CR that ends the reader's chunk is followed by a newline, or
// by nothing: the next piece is looked at, so a CRLF cut in two still counts.
bool cr_ends_line(const Buffer::Reader& rd, size_t n) {
    Buffer::Reader next = rd;
    next.advance(static_cast<u32>(n));
    const std::string_view c = next.chunk();
    return c.empty() || c[0] == '\n';
}

bool is_control(u32 cp) { return cp < 0x20 || cp == 0x7F; }

// The code point that ends at `off` (> 0): where it starts, and what it is
// (U+FFFD for a broken one, a byte long; a CRLF is one, a newline).
u64 point_before(const Buffer& buf, u64 off, u32* cp) {
    char b[4];
    const u32 k = static_cast<u32>(std::min<u64>(off, 4));
    buf.read(off - k, b, k);
    *cp = 0xFFFD;
    if (k >= 2 && b[k - 1] == '\n' && b[k - 2] == '\r') {
        *cp = '\n';
        return off - 2;
    }
    for (u32 back = 1; back <= k; ++back) {
        if (is_cont(static_cast<u8>(b[k - back]))) continue;
        const Decoded d = decode_utf8(reinterpret_cast<const u8*>(&b[k - back]), back);
        if (d.len != back) return off - 1;
        *cp = d.cp;
        return off - back;
    }
    return off - 1;
}

}  // namespace

// ---------------------------------------------------------------- files

// (A snapshot's copy is made at memory speed as soon as the writer takes
// it: a wait here is short, and rare.)
void Editor::PieceReaders::wait() const {
    while (n->load() > 0) std::this_thread::sleep_for(std::chrono::microseconds(200));
}

// The bytes the text is made of go now: nothing may be reading them.
void Editor::before_replace() {
    for (EditListener* l : listeners_) l->before_replace();
    piece_readers.wait();
}

// A file of up to kOwnMost read into the buffer, rather than mapped: false,
// with nothing done, for a larger one, one that is no plain file, or one that
// cannot be read (load_file says why).
bool Editor::read_own(const char* file) {
    std::error_code ec;
    const std::filesystem::path p(file);
    if (!std::filesystem::is_regular_file(p, ec) || ec) return false;
    const u64 size = std::filesystem::file_size(p, ec);
    std::string bytes;
    if (ec || size == 0 || size > kOwnMost || !fs_read(file, &bytes, kOwnMost + 1) || bytes.size() > kOwnMost) return false;
    buf.load_bytes(bytes);
    return true;
}

bool Editor::open(const char* file, std::string* err) {
    if (is_remote(file)) {  // (another machine's is read on a thread, and given to open_bytes)
        *err = std::string("cannot open here: ") + file;
        return false;
    }
    before_replace();
    const bool own = read_own(file), read = own || buf.load_file(file, err);
    if (read) opened(file), mapped_ = !own;
    for (EditListener* l : listeners_) l->replaced(buf);
    return read;
}

void Editor::open_bytes(const std::string& file, std::string_view bytes) {
    before_replace();
    buf.load_bytes(bytes);
    opened(file);
    for (EditListener* l : listeners_) l->replaced(buf);
}

void Editor::opened(const std::string& file) {
    path = file;
    mapped_ = false;
    cursor_ = anchor_ = 0;
    want_col_ = ~0u;
    carets_.clear();
    spans.clear();
    undo_.clear();
    redo_.clear();
    branches_.clear();
    base_id_ = saved_id_ = 0;
    saves_.clear();
    ++revision_, ++openings_;
    opened_revision_ = revision_;
    edits_.note(revision_, 0);  // (all of it)
    crlf_from_text();
}

// The first line break decides what Enter inserts, however long the first
// line is (minified JSON, a CSV's header).
void Editor::crlf_from_text() {
    crlf_ = false;
    if (buf.line_count() > 1) {
        const u64 nl = buf.line_start(1) - 1;
        char before = 0;
        crlf_ = nl > 0 && buf.read(nl - 1, &before, 1) == 1 && before == '\r';
    }
}

bool Editor::save(std::string* err, i64* modified_ns, unsigned flags) {
    if (path.empty()) {
        if (err) *err = "no file name";
        return false;
    }
#if !defined(_WIN32)
    if (is_remote(path)) {  // to another machine: the text whole, through its agent
        std::string there;
        const std::shared_ptr<Remote> r = remote_for(path, &there);  // (no waiting: the connection is up, or saving fails)
        if (!r) return *err = remote_error(path), false;
        if (!r->write(there, buf.text(0, buf.size()), err, modified_ns)) return false;
    } else
#endif
        if (!buf.save_file(path.c_str(), err, flags)) return false;
    if (!undo_.empty()) undo_.back().sealed = true;
    saved_id_ = state_id();
    note_save();
    return true;
}

// ---------------------------------------------------------------- geometry

u64 Editor::widest_columns(std::span<const Piece> pieces, u32 tab_width, std::stop_token stop) {
    const u64 tab = std::max<u32>(1, tab_width);
    u64 best = 0;
    // A line is walked for its exact width only if it could be the widest:
    // one of n bytes is at most n * tab columns wide. Most lines are ruled
    // out by their length alone, which a search for the newline gives.
    // The bytes of the line under way, when it is split between pieces:
    std::vector<std::string_view> parts;
    u64 part_bytes = 0;
    auto measure = [&](std::string_view last) {
        const u64 bytes = part_bytes + last.size();
        if (bytes * tab > best) {
            u64 col = 0;
            Joiner join;
            auto walk = [&](const std::string_view& sv) {
                const u8* p = reinterpret_cast<const u8*>(sv.data());
                const size_t n = sv.size();
                size_t i = 0;
                while (i < n) {
                    // (Long runs are taken a slice at a time so that a
                    // request to stop is heard inside a 64 MB line too.)
                    const size_t run = ascii_run(p + i, std::min<size_t>(n - i, 1u << 16));
                    col += run;
                    i += run;
                    if (run) join.reset();
                    if (i >= n) break;
                    if (p[i] >= 0x20 && p[i] < 0x7F) {
                        if (stop.stop_requested()) return;
                        continue;  // the slice ended, not the run
                    }
                    if (p[i] == '\t') {
                        col = (col / tab + 1) * tab;
                        ++i;
                        join.reset();
                    } else if (p[i] == '\r' && i + 1 == n && &sv == &last) {
                        ++i;  // the CR of a CRLF takes no space
                    } else if (p[i] < 0x80) {
                        ++col;
                        ++i;
                        join.reset();
                    } else {
                        const Decoded d = decode_utf8(p + i, n - i);
                        col += join.width(d.cp);
                        i += d.len;
                    }
                }
            };
            for (const std::string_view& sv : parts) walk(sv);
            walk(last);
            best = std::max(best, col);
        }
        parts.clear();
        part_bytes = 0;
    };
    for (const Piece& pc : pieces) {
        if (stop.stop_requested()) return best;
        const char* p = pc.p;
        size_t n = pc.len;
        while (n > 0) {
            const char* nl = static_cast<const char*>(std::memchr(p, '\n', n));
            if (!nl) {
                parts.emplace_back(p, n);
                part_bytes += n;
                break;
            }
            measure(std::string_view(p, static_cast<size_t>(nl - p)));
            n -= static_cast<size_t>(nl - p) + 1;
            p = nl + 1;
        }
    }
    measure({});
    return best;
}

u32 Editor::guess_indent(bool* tabs, bool* known) const {
    constexpr u64 kLines = 4000;
    constexpr u64 kBytes = 256 << 10;  // nor further than this, whatever the lines are like
    constexpr u32 kMaxStep = 8;
    u32 votes[kMaxStep + 1] = {};
    u32 tabbed = 0, spaced = 0;
    Buffer::Reader r = buf.reader(0);
    u32 prev = 0;       // leading spaces of the last line that had text
    u32 lead = 0;       // of this one, so far
    bool in_lead = true, tab_led = false;
    u64 lines = 0, bytes = 0;
    auto end_lead = [&] {  // the line's first character that is not indentation
        in_lead = false;
        if (tab_led) {
            ++tabbed;
        } else {
            if (lead > 0) ++spaced;
            if (lead > prev && lead - prev <= kMaxStep) ++votes[lead - prev];
            prev = lead;
        }
    };
    while (lines < kLines && bytes < kBytes) {
        std::string_view c = r.chunk();
        if (c.empty()) break;
        c = c.substr(0, static_cast<size_t>(std::min<u64>(c.size(), kBytes - bytes)));
        bytes += c.size();
        size_t i = 0;
        while (i < c.size() && lines < kLines) {
            const char b = c[i];
            if (b == '\n') {
                ++lines;
                lead = 0;
                in_lead = true;
                tab_led = false;
                ++i;
            } else if (!in_lead) {
                // The rest of the line does not matter: on to its end.
                const void* nl = std::memchr(c.data() + i, '\n', c.size() - i);
                i = nl ? static_cast<size_t>(static_cast<const char*>(nl) - c.data()) : c.size();
            } else if (b == ' ') {
                ++lead;
                ++i;
            } else if (b == '\t') {
                tab_led = true;
                ++i;
            } else if (b == '\r') {
                ++i;
            } else {
                end_lead();
            }
        }
        r.advance(static_cast<u32>(c.size()));
    }
    if (tabs) *tabs = tabbed > spaced || (tabbed == 0 && spaced == 0);
    if (known) *known = tabbed || spaced;
    if (tabbed > spaced) return std::max<u32>(1, tab_width);
    u32 step = 0;
    for (u32 k = 2; k <= kMaxStep; ++k)
        if (votes[k] > votes[step]) step = k;
    return step ? step : std::max<u32>(1, tab_width);
}

u64 Editor::line_end(u64 line) const {
    if (line + 1 >= buf.line_count()) return buf.size();
    u64 e = buf.line_start(line + 1) - 1;
    char c;
    if (e > 0 && buf.read(e - 1, &c, 1) == 1 && c == '\r') --e;
    return e;
}

// A character here is a grapheme cluster: a letter with the marks on it,
// an emoji sequence with its joiners, a flag (see cp_extends() and Joiner).
// After a control character (a tab, a line break) one always ends.
u64 Editor::next_char(u64 off) const {
    const u64 size = buf.size();
    if (off >= size) return size;
    char b[16];
    u64 n = buf.read(off, b, sizeof b);
    const u8* p = reinterpret_cast<const u8*>(b);
    if (p[0] == '\r' && n >= 2 && p[1] == '\n') return off + 2;
    if (is_control(p[0])) return off + 1;
    Decoded d = decode_utf8(p, n);
    Joiner join;
    join.joins(d.cp);
    u64 i = d.len;
    for (;;) {
        if (i + 4 > n && off + n < size) {  // (a whole code point in the window)
            off += i;
            n = buf.read(off, b, sizeof b);
            i = 0;
        }
        if (i >= n || p[i] < 0x80) return off + i;  // (nothing in ASCII goes on with a cluster)
        d = decode_utf8(p + i, n - i);
        if (!join.extends(d.cp)) return off + i;
        i += d.len;
    }
}

u64 Editor::prev_char(u64 off) const {
    if (off == 0) return 0;
    u32 cp = 0;
    u64 at = point_before(buf, off, &cp);
    // While the character at `at` goes on with the one before it, the cluster starts further back.
    while (at > 0 && cp >= 0xA9) {
        u32 before = 0;
        const u64 from = point_before(buf, at, &before);
        if (is_control(before)) break;
        if (cp_regional(cp) && cp_regional(before)) {
            // Indicators pair up from the first of a run: this one is the second of a pair if an odd number come before it.
            u32 run = 1;
            for (u64 q = from; q > 0 && run < 64;) {
                u32 c = 0;
                q = point_before(buf, q, &c);
                if (!cp_regional(c)) break;
                ++run;
            }
            if (run % 2) at = from;
            break;
        }
        if (cp >= 0x600 && joins_back(from, before, cp)) {
            at = from;
            cp = before;
            continue;
        }
        if (!cp_extends(cp) && !(before == 0x200D && cp_pictographic(cp))) break;
        at = from;
        cp = before;
    }
    return at;
}

// The rules of Joiner that look back, from cp (after the character
// `before`, which starts at `from`): a prepended sign before it, Hangul's
// jamo making a syllable, or a consonant that a linker (with zero-width
// marks around it) joins to the consonant before.
bool Editor::joins_back(u64 from, u32 before, u32 cp) const {
    if (cp_prepend(before)) return true;
    if (hangul_joins(hangul_kind(before), hangul_kind(cp))) return true;
    if (!cp_conjunct_block(cp) || !ucd::in_ranges(ucd::kConsonant, cp)) return false;
    bool linker = false;
    u64 q = from;
    for (u32 c = before, steps = 0; steps < 32; ++steps) {
        if (ucd::in_ranges(ucd::kLinker, c)) linker = true;
        else if (!(cp_extends(c) && cp_width(c) == 0)) return linker && ucd::in_ranges(ucd::kConsonant, c);
        if (q == 0) return false;
        q = point_before(buf, q, &c);
    }
    return false;
}

u32 Editor::col_between(u64 line_start, u64 off) const {
    constexpr u64 kLong = 1u << 16;  // (shorter walks are not worth remembering)
    u64 from = line_start;
    u32 col = 0;
    // A remembered place holds while every edit since lies at or after it:
    // the text before it is as it was, and the ASCII character just before
    // it ends any cluster.
    auto holds = [&](const ColMemo& m) {
        return m.line_start == line_start && m.off <= off && m.tab_width == tab_width &&
               (m.revision == revision_ || edits_.changed_since(m.revision, revision_) >= m.off);
    };
    if (off - line_start >= kLong) {
        if (holds(col_near_)) {
            from = col_near_.off;
            col = col_near_.col;
        } else if (holds(col_far_)) {
            from = col_far_.off;
            col = col_far_.col;
        }
    }
    Buffer::Reader r = buf.reader(from);
    u64 left = off - from;
    Joiner join;
    // A place the walk passed at least 4 KB before `off`, between two ASCII
    // characters at the end of a piece, to be the older place remembered.
    const bool long_walk = off - line_start >= kLong;
    u64 pos = from, edge = 0;
    u32 edge_col = 0;
    ColMemo passed;
    while (left > 0) {
        std::string_view c = r.chunk();
        if (c.empty()) break;
        const u8* p = reinterpret_cast<const u8*>(c.data());
        if (edge && static_cast<u8>(c[0]) < 0x80) passed = {line_start, edge, revision_, edge_col, tab_width};
        edge = 0;
        size_t n = static_cast<size_t>(std::min<u64>(c.size(), left));
        size_t i = 0;
        while (i < n) {
            size_t run = ascii_run(p + i, n - i);
            col += static_cast<u32>(run);
            i += run;
            if (run) join.reset();
            if (i >= n) break;
            if (p[i] == '\t') {
                col = tab_stop(col);
                ++i;
                join.reset();
            } else if (p[i] < 0x80) {
                ++col;
                ++i;
                join.reset();
            } else {
                Decoded d = decode_utf8(p + i, c.size() - i);
                col += join.width(d.cp);
                i += d.len;
            }
        }
        // A multi-byte character may step past `left`; never past the chunk.
        size_t used = std::min(i, c.size());
        left -= std::min<u64>(used, left);
        r.advance(static_cast<u32>(used));
        pos += used;
        if (long_walk && used == c.size() && pos + 4096 <= off && pos - line_start >= kLong && p[used - 1] < 0x80) {
            edge = pos;
            edge_col = col;
        }
    }
    if (passed.off && !(holds(col_far_) && col_far_.off >= passed.off)) col_far_ = passed;
    // Remembered where the walk ended between two ASCII characters, a
    // place no cluster runs across (so that going on from it is the same as
    // walking all the way).
    if (off - line_start >= kLong && off > 0 && off < buf.size()) {
        char around[2];
        if (buf.read(off - 1, around, 2) == 2 && static_cast<u8>(around[0]) < 0x80 && static_cast<u8>(around[1]) < 0x80) {
            if (holds(col_near_) && col_near_.off + 4096 <= off) col_far_ = col_near_;
            col_near_ = {line_start, off, revision_, col, tab_width};
        }
    }
    return col;
}

u32 Editor::col_of(u64 off) const { return col_between(buf.line_start(buf.line_of(off)), off); }

u64 Editor::off_at(u64 line, u32 want, bool nearest) const {
    u64 off;
    Buffer::Reader r = buf.line_reader(line, &off);
    u32 col = 0;
    // The character (cluster) under way: where it starts, and its column.
    // Once the next one starts, it is known whether `want` was in it.
    u64 start = off;
    u32 start_col = 0;
    auto in_last = [&] { return (nearest && (want - start_col) * 2 >= col - start_col) ? off : start; };
    Joiner join;
    for (;;) {
        std::string_view c = r.chunk();
        if (c.empty()) return want < col ? in_last() : off;
        const u8* p = reinterpret_cast<const u8*>(c.data());
        size_t i = 0;
        while (i < c.size()) {
            u8 b = p[i];
            u32 w, len = 1;
            bool goes_on = false;
            if (b == '\n') return want < col ? in_last() : off;
            if (b == '\r') {
                if (i + 1 < c.size() ? p[i + 1] == '\n' : cr_ends_line(r, c.size())) return want < col ? in_last() : off;
            }
            if (b == '\t') {
                w = tab_stop(col) - col;
                join.reset();
            } else if (b < 0x80) {
                w = 1;
                join.reset();
            } else {
                Decoded d = decode_utf8(p + i, c.size() - i);
                const u8 how = join.joins(d.cp);
                goes_on = how != kJoinNone || cp_extends(d.cp);
                w = how == kJoinZeroWidth ? 0 : cp_width(d.cp);
                len = d.len;
            }
            if (!goes_on) {
                if (want < col) return in_last();
                start = off;
                start_col = col;
            }
            col += w;
            off += len;
            i += len;
        }
        r.advance(static_cast<u32>(c.size()));
    }
}

// ---------------------------------------------------------------- movement

void Editor::move_to(u64 off, bool select) {
    // (A move that is not an edit's ends a typing run: what is typed after
    // it is a step of its own, even back where the run ended.)
    if (!undo_.empty() && std::min(off, buf.size()) != cursor_) undo_.back().sealed = true;
    cursor_ = std::min(off, buf.size());
    if (!select) anchor_ = cursor_;
    want_col_ = ~0u;
}

void Editor::left(bool select) {
    if (!select && has_selection()) return move_to(sel_min(), false);
    move_to(prev_char(cursor_), select);
}

void Editor::right(bool select) {
    if (!select && has_selection()) return move_to(sel_max(), false);
    move_to(next_char(cursor_), select);
}

void Editor::vertical(i64 lines, bool select) {
    u64 line = buf.line_of(cursor_);
    u32 col = want_col_ != ~0u ? want_col_ : col_between(buf.line_start(line), cursor_);
    u64 last = buf.line_count() - 1;
    if (skip) {  // (by rows: a fold is one, and a wrapped line's parts are each one)
        const u32 at_col = col_between(buf.line_start(line), cursor_);
        const u64 row = skip->skip_row_at(line, at_col), rows = skip->skip_rows();
        // (The column kept is along the row: a wrapped line's next row starts further in.)
        const u32 along = want_col_ != ~0u ? want_col_ : at_col - std::min(at_col, skip->skip_col(row));
        if (lines < 0 ? row == 0 : row + 1 >= rows) {
            move_to(lines < 0 ? 0 : buf.size(), select);
            return;
        }
        const u64 to_row = lines < 0 ? (static_cast<u64>(-lines) > row ? 0 : row - static_cast<u64>(-lines)) : std::min(rows - 1, row + static_cast<u64>(lines));
        const u32 start = skip->skip_col(to_row), end = skip->skip_end(to_row);
        u32 to_col = start + along;
        if (end != ~0u && to_col >= end) to_col = end > start ? end - 1 : start;  // (not past the row's end, onto the next)
        move_to(off_at(std::min(last, skip->skip_line(to_row)), to_col), select);
        want_col_ = along;
        return;
    }
    u64 to;
    if (lines < 0) {
        u64 up = static_cast<u64>(-lines);
        if (line == 0) {
            move_to(0, select);
            return;
        }
        to = up > line ? 0 : line - up;
    } else {
        if (line == last) {
            move_to(buf.size(), select);
            return;
        }
        to = std::min(last, line + static_cast<u64>(lines));
    }
    move_to(off_at(to, col), select);
    want_col_ = col;
}

// Next word boundary from off in direction dir (-1 or +1): skips anything
// that is not a word character, then the word itself. It goes a character
// (a cluster) at a time, and a character is of the class of its first
// byte: a mark on a space or a sign is no part of a word. Bytes are read a
// window at a time, and ASCII is a byte a character with no more asked.
u64 Editor::word_edge(u64 off, int dir) const {
    const u64 size = buf.size();
    char win[256];
    u64 base = 0, have = 0;  // win holds the bytes [base, base + have)
    auto byte = [&](u64 at) {
        if (at < base || at >= base + have) {
            base = dir > 0 ? at : at + 1 - std::min<u64>(at + 1, sizeof win);
            have = buf.read(base, win, sizeof win);
        }
        return static_cast<u8>(win[at - base]);
    };
    u32 in_word = 0;  // the kind of word it is in (0: none yet)
    while (dir < 0 ? off > 0 : off < size) {
        u8 c;
        u64 next;
        if (dir > 0) {
            c = byte(off);
            next = c < 0x80 && off + 1 < size && byte(off + 1) < 0x80 ? off + 1 : next_char(off);
        } else {
            c = byte(off - 1);
            next = c < 0x80 ? off - 1 : prev_char(off);
            if (c >= 0x80) c = byte(next);
        }
        // (Past ASCII by its code point, as Vim's word motions have it: an
        // em dash or a curly quote is no part of a word, and kanji, katakana
        // and hiragana are words of their own, as in select_word.)
        u32 word = char_class(c) == 1 ? 2 : 0;
        if (c >= 0x80) {
            u8 b[4] = {};
            const u64 at = dir > 0 ? off : next;
            buf.read(at, reinterpret_cast<char*>(b), 4);
            const u32 w = word_class(decode_utf8(b, 4).cp);
            word = w >= 2 ? w : 0;
        }
        if (in_word && word != in_word) return off;
        in_word = word;
        off = next;
    }
    return off;
}

// A word starts and ends where a character does. Inside a cluster: its
// end, unless that is not before `limit`; then its start.
u64 Editor::cluster_edge(u64 off, u64 limit) const {
    if (off == 0 || off >= buf.size()) return off;
    const u64 start = prev_char(off), end = next_char(start);
    if (end == off) return off;
    return end < limit ? end : start;
}

void Editor::word_left(bool select) { move_to(word_edge(cursor_, -1), select); }
void Editor::word_right(bool select) { move_to(word_edge(cursor_, 1), select); }

void Editor::home(bool select) { move_to(buf.line_start(buf.line_of(cursor_)), select); }
void Editor::end(bool select) { move_to(line_end(buf.line_of(cursor_)), select); }

void Editor::select_all() {
    anchor_ = 0;
    cursor_ = buf.size();
    want_col_ = ~0u;
}

void Editor::select_word(u64 off) {
    off = std::min(off, buf.size());
    // (The run of characters of the class of the one there: a word, signs or
    // blanks; past ASCII by code point, so a CJK run or an emoji is one.)
    auto cls_at = [&](u64 at) -> u32 {
        u8 b[4] = {};
        const u64 n = buf.read(at, reinterpret_cast<char*>(b), 4);
        if (n == 0 || b[0] == '\n' || (b[0] == '\r' && b[1] == '\n')) return ~0u;  // (a line's end)
        if (b[0] < 0x80) return static_cast<u32>(char_class(b[0]));
        const u32 w = word_class(decode_utf8(b, static_cast<size_t>(n)).cp);
        return w == 0 ? 0u : w == 1 ? 2u : w == 2 ? 1u : 0x100u + w;  // (char_class's numbers: 1 a word, 2 a sign)
    };
    const u32 cls = cls_at(off);
    if (cls == ~0u) return move_to(off, false);
    u64 lo = off, hi = next_char(off);
    for (int guard = 0; lo > 0 && guard < (1 << 20); ++guard) {
        const u64 b = prev_char(lo);
        if (cls_at(b) != cls) break;
        lo = b;
    }
    for (int guard = 0; hi < buf.size() && guard < (1 << 20); ++guard) {
        if (cls_at(hi) != cls) break;
        hi = next_char(hi);
    }
    anchor_ = cluster_edge(lo, off + 1);
    cursor_ = cluster_edge(hi, ~0ull);
    want_col_ = ~0u;
}

void Editor::select_line(u64 off) {
    u64 line = buf.line_of(std::min(off, buf.size()));
    anchor_ = buf.line_start(line);
    cursor_ = buf.line_start(line + 1);
    want_col_ = ~0u;
}

// ---------------------------------------------------------------- edits

// The listener needs positions from before and after the change, so an edit
// is bracketed by these two. They do nothing when nobody listens.
TextEdit Editor::begin_edit(u64 off, u64 remove_len) const {
    TextEdit t;
    if (!listening()) return t;
    for (EditListener* l : listeners_) l->before_edit(off, remove_len);
    t.start = off;
    t.old_end = off + remove_len;
    const u64 row = buf.line_of(off), row_start = buf.line_start(row);
    t.start_row = static_cast<u32>(row);
    t.start_col = static_cast<u32>(off - row_start);
    const u64 end_row = remove_len ? buf.line_of(t.old_end) : row;
    t.old_end_row = static_cast<u32>(end_row);
    t.old_end_col = static_cast<u32>(t.old_end - (end_row == row ? row_start : buf.line_start(end_row)));
    return t;
}

void Editor::end_edit(TextEdit& t, u64 insert_len) {
    if (!listening()) return;
    t.new_end = t.start + insert_len;
    const u64 end_row = buf.line_of(t.new_end);
    t.new_end_row = static_cast<u32>(end_row);
    t.new_end_col = static_cast<u32>(t.new_end - buf.line_start(end_row));
    for (EditListener* l : listeners_) l->on_edit(t);
}

bool Editor::apply(u64 off, u64 remove_len, std::string_view text, Kind kind) {
    if (remove_len == 0 && text.empty()) return true;
    if (keeper && !keeper->allow(off, &remove_len, text)) return false;
    TextEdit note = begin_edit(off, remove_len);
    Edit e;
    e.off = off;
    e.cur_len = text.size();
    e.cursor0 = cursor_;
    e.anchor0 = anchor_;
    if (group_depth_ > 0 && undo_.size() == group_from_ && group_cursor_ != ~0ull) e.cursor0 = e.anchor0 = group_cursor_;  // (the group's first edit)
    e.kind = kind;
    if (remove_len) buf.erase(off, remove_len, &e.stash);
    if (!text.empty()) buf.insert(off, text);
    end_edit(note, text.size());
    if (watch) watch->edited(off, off + remove_len, off + text.size());
    if (views) views->edited(off, off + remove_len, off + text.size());
    if (!carets_.empty()) shift_carets(off, remove_len, text.size());
    if (!spans.empty()) shift_spans(off, remove_len, text.size());
    cursor_ = anchor_ = e.cursor1 = off + text.size();
    want_col_ = ~0u;
    ++revision_;
    edits_.note(revision_, off);
    e.when_ms = wall_ms();
    if (!redo_.empty()) {
        // What was undone stays, a branch of the undo tree; the step before
        // is closed (typing goes into a step of its own, not the one the
        // branch forks after).
        if (!undo_.empty()) undo_.back().sealed = true;
        const size_t depth = undo_.size();
        branches_.push_back(Branch{-1, depth, std::move(redo_)});
        for (size_t i = 0; i + 1 < branches_.size(); ++i)
            if (branches_[i].parent == -1 && branches_[i].depth > depth) branches_[i].parent = static_cast<i64>(branches_.size() - 1);
        branches_prune();
    }
    redo_.clear();

    // Runs of typing, backspace and forward delete fold into one undo step.
    if (!undo_.empty() && !undo_.back().sealed && undo_.back().kind == kind) {
        Edit& p = undo_.back();
        // (Typing joins the run before it, unless it comes after a pause
        // of a second or more: a run is what was typed in one go.)
        if (kind == kTyping && remove_len == 0 && p.off + p.cur_len == off && text != "\n" && text != "\r\n" && e.when_ms - p.when_ms < 1000) {
            p.cur_len += text.size();
            p.cursor1 = e.cursor1;
            p.when_ms = e.when_ms;
            return true;
        }
        if (kind == kBackspace && p.cur_len == 0 && off + remove_len == p.off) {
            // Each backspace removes text just before the previous one, so
            // the stash grows at the front. Keeping it reversed makes that an
            // append, and neighbours in memory fold into one piece.
            if (!p.reversed) {
                std::reverse(p.stash.begin(), p.stash.end());
                p.reversed = true;
            }
            for (size_t i = e.stash.size(); i-- > 0;) {
                const Piece& n = e.stash[i];
                if (!p.stash.empty() && n.p + n.len == p.stash.back().p &&
                    n.len + p.stash.back().len <= Buffer::kMaxPiece) {
                    Piece& last = p.stash.back();
                    last.p = n.p;
                    last.len += n.len;
                    last.nl += n.nl;
                } else {
                    p.stash.push_back(n);
                }
            }
            p.off = off;
            p.cursor1 = e.cursor1;
            p.when_ms = e.when_ms;
            return true;
        }
        if (kind == kDelete && p.cur_len == 0 && off == p.off) {
            for (const Piece& n : e.stash) {
                if (!p.stash.empty() && p.stash.back().p + p.stash.back().len == n.p &&
                    n.len + p.stash.back().len <= Buffer::kMaxPiece) {
                    p.stash.back().len += n.len;
                    p.stash.back().nl += n.nl;
                } else {
                    p.stash.push_back(n);
                }
            }
            p.when_ms = e.when_ms;
            return true;
        }
    }
    e.id = next_id_++;
    undo_.push_back(std::move(e));
    if (group_depth_ == 0) undo_trim();
    return true;
}

// Typing at several carets: the step a key's edits made (from `from` on)
// joined to the step of the key before when that was typing at as many
// carets and each caret goes on where it left off, as one caret's typing
// run is joined. One undo then takes back what was typed at each, not one
// character of it. (A line break, a pause of a second, a caret moved: a
// step of its own.)
void Editor::caret_typing_join(size_t from) {
    const size_t n = undo_.size() - std::min(from, undo_.size());
    if (n < 2 || from < n || redo_.size()) return;
    const u64 g = undo_[from].group, pg = undo_[from - 1].group;
    if (g == 0 || pg == 0 || g == pg) return;
    u64 shift = 0;  // (what the carets before this one put in, in this step)
    for (size_t k = 0; k < n; ++k) {
        const Edit& e = undo_[from + k];
        const Edit& p = undo_[from - n + k];
        if (e.group != g || p.group != pg || e.kind != kTyping || p.kind != kTyping || !e.stash.empty() || !p.stash.empty() || e.cur_len == 0) return;
        if (e.off != p.off + p.cur_len + shift || e.when_ms - p.when_ms >= 1000) return;
        char c[8];
        const u64 got = buf.read(e.off, c, std::min<u64>(e.cur_len, sizeof c));
        if (e.cur_len > sizeof c || std::memchr(c, '\n', static_cast<size_t>(got))) return;
        shift += e.cur_len;
    }
    for (size_t k = from; k < undo_.size(); ++k) undo_[k].group = pg;
}

// The oldest undo steps let go of, past undo_levels (a group of edits is
// one step), and the branches that fork from them. The text as it was
// after the last one let go of is where undo stops now, still named by it:
// it is the saved state if it was, and never the text as it was opened.
void Editor::undo_trim() {
    if (group_depth_ > 0 || undo_levels == 0 || undo_.size() <= undo_levels) return;
    auto starts = [&](size_t i) { return i == 0 || undo_[i].group == 0 || undo_[i - 1].group != undo_[i].group; };
    size_t steps = 0;
    for (size_t i = 0; i < undo_.size(); ++i) steps += starts(i);
    if (steps <= undo_levels) return;
    size_t cut = 0;
    for (size_t left = steps - undo_levels; cut < undo_.size(); ++cut)
        if (starts(cut) && left-- == 0) break;
    if (cut == 0 || cut >= undo_.size()) return;
    base_id_ = undo_[cut - 1].id;
    trimmed_ += cut;
    // (A branch forking before the cut, or from one that does, goes; the rest fork as far from the new start less.)
    std::vector<bool> gone(branches_.size());
    for (size_t b = 0; b < branches_.size(); ++b) gone[b] = branches_[b].depth < cut;
    for (bool more = true; more;) {
        more = false;
        for (size_t b = 0; b < branches_.size(); ++b)
            if (!gone[b] && branches_[b].parent >= 0 && gone[static_cast<size_t>(branches_[b].parent)]) gone[b] = more = true;
    }
    std::vector<i64> index(branches_.size(), -1);
    std::vector<Branch> kept;
    for (size_t b = 0; b < branches_.size(); ++b)
        if (!gone[b]) index[b] = static_cast<i64>(kept.size()), kept.push_back(std::move(branches_[b]));
    for (Branch& k : kept) {
        if (k.parent >= 0) k.parent = index[static_cast<size_t>(k.parent)];
        k.depth -= cut;
    }
    branches_ = std::move(kept);
    undo_.erase(undo_.begin(), undo_.begin() + static_cast<std::ptrdiff_t>(cut));
}

// The other carets, through an edit: a place after what was taken out
// moves with the text, one inside it goes to the end of what was put in.
void Editor::lazy_begin() {
    caret_lazy_ = caret_done_max_ = 0;
    caret_next_ = 0;
    caret_lazy_on_ = true;
    lazy_rest_min();
}

void Editor::lazy_rest_min() {
    const size_t n = caret_order_.size();
    caret_rest_min_.assign(n + 1, ~0ull);
    for (size_t k = n; k-- > caret_next_;) {
        const Caret& c = carets_[caret_order_[k]];
        caret_rest_min_[k] = std::min({caret_rest_min_[k + 1], c.cursor, c.anchor});
    }
}

void Editor::shift_carets(u64 off, u64 remove_len, u64 insert_len) {
    auto move = [&](u64& p) {
        if (p >= off + remove_len) p = p - remove_len + insert_len;
        else if (p > off) p = off + insert_len;
    };
    if (caret_lazy_on_) {
        // In each_caret: an edit after every caret worked at and before
        // every one still to be moves those all alike, at once.
        const size_t n = caret_order_.size();
        const bool none_done = caret_next_ <= 1;
        const u64 rest = caret_next_ < n ? caret_rest_min_[caret_next_] + caret_lazy_ : ~0ull;
        if ((none_done || caret_done_max_ < off) && rest >= off + remove_len) {
            caret_lazy_ += insert_len - remove_len;
            return;
        }
        // (Else each one moved: what they have moved by first.)
        for (size_t k = caret_next_; k < n; ++k) {
            Caret& c = carets_[caret_order_[k]];
            c.cursor += caret_lazy_, c.anchor += caret_lazy_;
        }
        caret_lazy_ = 0;
        for (size_t i = 0; i < carets_.size(); ++i) {
            if (static_cast<i64>(i) == active_) continue;
            move(carets_[i].cursor);
            move(carets_[i].anchor);
        }
        caret_done_max_ = 0;
        for (size_t k = 0; k + 1 < caret_next_; ++k) caret_done_max_ = std::max({caret_done_max_, carets_[caret_order_[k]].cursor, carets_[caret_order_[k]].anchor});
        lazy_rest_min();
        return;
    }
    for (size_t i = 0; i < carets_.size(); ++i) {
        if (static_cast<i64>(i) == active_) continue;
        move(carets_[i].cursor);
        move(carets_[i].anchor);
    }
}

void Editor::shift_spans(u64 off, u64 remove_len, u64 insert_len) {
    size_t taker = spans.size();  // the one that takes what is typed at its edges
    for (size_t i = 0; i < spans.size() && !remove_len && taker == spans.size(); ++i)
        if (spans[i].sticky && spans[i].a <= off && off <= spans[i].b) taker = i;
    for (size_t i = 0; i < spans.size(); ++i) {
        Span& s = spans[i];
        if (remove_len) {
            s.a = s.a <= off ? s.a : s.a >= off + remove_len ? s.a - remove_len + insert_len : off;
            s.b = s.b <= off ? s.b : s.b >= off + remove_len ? s.b - remove_len + insert_len : off + insert_len;
        } else {
            if (!s.sticky && s.a == off && s.b == off && taker < spans.size() && i < taker) continue;
            if (s.a > off || (s.a == off && !s.sticky)) s.a += insert_len;
            if (s.b > off || (s.b == off && s.sticky)) s.b += insert_len;
        }
        if (s.b < s.a) s.b = s.a;
    }
}

std::vector<Editor::Caret> Editor::all_carets(size_t* primary) const {
    std::vector<Caret> all = carets_;
    all.push_back(caret());
    std::ranges::stable_sort(all, [](const Caret& x, const Caret& y) { return std::min(x.cursor, x.anchor) < std::min(y.cursor, y.anchor); });
    if (primary)
        for (size_t i = 0; i < all.size(); ++i)
            if (all[i].cursor == cursor_ && all[i].anchor == anchor_) *primary = i;
    return all;
}

std::pair<u64, u64> Editor::same_around(std::string_view before, std::string_view after) const {
    if (cursor_ < before.size() || buf.text(cursor_ - before.size(), before.size() + after.size()) != std::string(before) + std::string(after)) return {cursor_, cursor_};
    return {cursor_ - before.size(), cursor_ + after.size()};
}

// Carets that meet become one: two at one place, or two selections that
// overlap (or touch, where one is no more than a caret), as their union,
// the cursor at the end the later of them had it. The primary stays the
// primary (the caret it merged into, if it did).
void Editor::merge_carets() {
    if (carets_.empty()) return;
    const u64 n = buf.size();
    for (Caret& c : carets_) c.cursor = std::min(c.cursor, n), c.anchor = std::min(c.anchor, n);
    std::vector<std::pair<Caret, bool>> all;
    for (const Caret& c : carets_) all.emplace_back(c, false);
    all.emplace_back(caret(), true);
    std::ranges::stable_sort(all, [](const auto& x, const auto& y) {
        return std::min(x.first.cursor, x.first.anchor) < std::min(y.first.cursor, y.first.anchor);
    });
    std::vector<std::pair<Caret, bool>> out;
    for (auto& [c, primary] : all) {
        if (!out.empty()) {
            Caret& last = out.back().first;
            const u64 lo = std::min(c.cursor, c.anchor), hi = std::max(c.cursor, c.anchor);
            const u64 last_lo = std::min(last.cursor, last.anchor), last_hi = std::max(last.cursor, last.anchor);
            const bool meet = lo < last_hi || (lo == last_hi && (lo == hi || last_lo == last_hi));
            if (meet) {
                const u64 a = last_lo, b = std::max(hi, last_hi);
                const bool forward = c.cursor >= c.anchor;
                last.anchor = forward ? a : b;
                last.cursor = forward ? b : a;
                if (a == b) last.anchor = last.cursor;
                out.back().second = out.back().second || primary;
                continue;
            }
        }
        out.emplace_back(c, primary);
    }
    carets_.clear();
    for (auto& [c, primary] : out) {
        if (primary) {
            cursor_ = c.cursor, anchor_ = c.anchor;
            want_col_ = c.want_col;
        } else {
            carets_.push_back(c);
        }
    }
}

void Editor::swap_edit(Edit& e) {
    if (e.reversed) {
        std::reverse(e.stash.begin(), e.stash.end());
        e.reversed = false;
    }
    TextEdit note = begin_edit(e.off, e.cur_len);
    std::vector<Piece> out;
    if (e.cur_len) buf.erase(e.off, e.cur_len, &out);
    u64 back = 0;
    for (const Piece& p : e.stash) back += p.len;
    buf.insert_pieces(e.off, e.stash);
    end_edit(note, back);
    if (watch) watch->edited(e.off, e.off + e.cur_len, e.off + back);
    if (views) views->edited(e.off, e.off + e.cur_len, e.off + back);
    e.stash = std::move(out);
    e.cur_len = back;
    e.sealed = true;
    ++revision_;
    edits_.note(revision_, e.off);
}

bool Editor::retake(u64 point) {
    if (!redo_.empty()) return false;
    size_t at = undo_.size();
    while (at > 0 && undo_[at - 1].id != point) --at;
    if (at == 0 && point != base_id_) return false;
    if (group_depth_ > 0 && at < group_from_ && undo_.size() > group_from_) return false;  // (a group open around this may have nothing in it yet)
    for (const Branch& b : branches_)
        if (b.parent == -1 && b.depth > at) return false;
    // (The step they are part of starts at `first`; the cursor it puts back, where it is all taken out.)
    const u64 group = at < undo_.size() ? undo_[at].group : 0;
    size_t first = at;
    while (group && first > 0 && undo_[first - 1].group == group) --first;
    const u64 from = at < undo_.size() && first == at ? undo_[at].cursor0 : ~0ull;
    carets_.clear();
    spans.clear();
    while (undo_.size() > at) {
        Edit e = std::move(undo_.back());
        undo_.pop_back();
        swap_edit(e);
        cursor_ = std::min(e.cursor0, buf.size());
        anchor_ = std::min(e.anchor0, buf.size());
    }
    want_col_ = ~0u;
    if (group_depth_++ == 0 || first < group_from_) group_from_ = first, group_cursor_ = from;
    if (!undo_.empty()) undo_.back().sealed = true;
    return true;
}

bool Editor::undo() {
    if (undo_.empty()) return false;
    carets_.clear();
    spans.clear();
    const u64 group = undo_.back().group;
    changed_at_ = ~0ull;
    do {  // the step, and with it the rest of its group
        Edit e = std::move(undo_.back());
        undo_.pop_back();
        swap_edit(e);
        cursor_ = std::min(e.cursor0, buf.size());
        anchor_ = std::min(e.anchor0, buf.size());
        changed_at_ = std::min(changed_at_, e.off);
        redo_.push_back(std::move(e));
    } while (group && !undo_.empty() && undo_.back().group == group);
    want_col_ = ~0u;
    if (group_depth_ > 0) group_from_ = undo_.size();  // (a group open around this takes in only the edits after it)
    return true;
}

int Editor::undo_in(u64 start, u64 end) {
    if (end < start) std::swap(start, end);
    std::set<u64> reverts;  // (edits that put another back: not undone again so)
    for (const auto& [orig, by] : reverted_) reverts.insert(by);
    std::set<u64> live;
    for (const Edit& e : undo_) live.insert(e.id);
    auto removed = [](const Edit& e) {
        u64 n = 0;
        for (const Piece& p : e.stash) n += p.len;
        return n;
    };
    bool covered = false;
    for (size_t i = undo_.size(); i-- > 0;) {
        const Edit& e = undo_[i];
        if (reverts.count(e.id)) continue;
        if (const auto r = reverted_.find(e.id); r != reverted_.end() && live.count(r->second)) continue;
        // Where its text is now: moved by each edit since before it, and
        // written over by one that met it.
        u64 s = e.off, t = e.off + e.cur_len;
        bool over = false;
        for (size_t k = i + 1; k < undo_.size() && !over; ++k) {
            const Edit& later = undo_[k];
            const u64 rem = removed(later);
            if (later.off >= t) continue;
            if (later.off + rem <= s) {
                s = s + later.cur_len - rem, t = t + later.cur_len - rem;
                continue;
            }
            over = true;
        }
        const bool meets = s == t ? (s >= start && s <= end) : start == end ? (start >= s && start <= t) : (s < end && t > start);
        if (!meets) continue;
        if (over) {
            covered = true;
            continue;
        }
        std::string was;
        if (e.reversed)
            for (size_t p = e.stash.size(); p-- > 0;) was.append(e.stash[p].p, e.stash[p].len);
        else
            for (const Piece& p : e.stash) was.append(p.p, p.len);
        const u64 id = e.id;
        if (!undo_.empty()) undo_.back().sealed = true;
        replace(s, t, was);
        if (!undo_.empty()) {
            undo_.back().sealed = true;
            reverted_[id] = undo_.back().id;
        }
        move_to(s + was.size(), false);
        return 1;
    }
    return covered ? -1 : 0;
}

bool Editor::redo() {
    if (redo_.empty()) return false;
    carets_.clear();
    spans.clear();
    const u64 group = redo_.back().group;
    changed_at_ = ~0ull;
    do {
        Edit e = std::move(redo_.back());
        redo_.pop_back();
        swap_edit(e);
        cursor_ = anchor_ = std::min(e.cursor1, buf.size());
        changed_at_ = std::min(changed_at_, e.off);
        undo_.push_back(std::move(e));
    } while (group && !redo_.empty() && redo_.back().group == group);
    want_col_ = ~0u;
    if (group_depth_ > 0) group_from_ = undo_.size();  // (as in undo())
    return true;
}

void Editor::insert(std::string_view text) {
    bool sel = has_selection();
    apply(sel_min(), sel_max() - sel_min(), text, sel ? kOther : kTyping);
}

bool Editor::become(std::string_view text) {
    const std::string was = buf.text(0, buf.size());
    if (was == text) return false;
    size_t head = 0, tail = 0;
    const size_t least = std::min(was.size(), text.size());
    while (head < least && was[head] == text[head]) ++head;
    while (head && head < was.size() && (static_cast<u8>(was[head]) & 0xC0) == 0x80) --head;
    while (tail < least - head && was[was.size() - 1 - tail] == text[text.size() - 1 - tail]) ++tail;
    while (tail && (static_cast<u8>(was[was.size() - tail]) & 0xC0) == 0x80) --tail;
    const u64 line = buf.line_of(cursor()), col = cursor() - buf.line_start(line), under = buf.line_count() - line;
    const bool above = cursor() >= was.size() - tail;  // (what changed is over it: it goes with its text)
    if (!replace(head, was.size() - tail, text.substr(head, text.size() - tail - head))) return false;
    const u64 to = above ? buf.line_count() - std::min(under, buf.line_count()) : std::min(line, buf.line_count() - 1);
    move_to(std::min(buf.line_start(to) + col, line_end(to)), false);
    return true;
}

bool Editor::replace(u64 start, u64 end, std::string_view text) {
    // As if the range were selected and typed over, but with the cursor
    // from before kept for undo (selecting the range first kept its end:
    // "o" undone left the cursor at the end of the line above).
    start = std::min(start, buf.size()), end = std::min(end, buf.size());
    if (end < start) std::swap(start, end);
    if (start == end && text.empty()) return move_to(start, false), true;
    return apply(start, end - start, text, end > start ? kOther : kTyping);
}

bool Editor::remote_cuts(u64 off, u64 remove_len) const {
    u64 o = off;
    for (size_t i = undo_.size(); i-- > 0;) {
        const Edit& e = undo_[i];
        if (o + remove_len <= e.off) continue;
        if (o < e.off + e.cur_len) return true;
        u64 stash = 0;
        for (const Piece& p : e.stash) stash += p.len;
        o = o - e.cur_len + stash;
    }
    return !redo_.empty();
}

void Editor::apply_remote(u64 off, u64 remove_len, std::string_view text) {
    off = std::min(off, buf.size());
    remove_len = std::min(remove_len, buf.size() - off);
    if (remove_len == 0 && text.empty()) return;
    const u64 ins = text.size();
    TextEdit note = begin_edit(off, remove_len);
    if (remove_len) buf.erase(off, remove_len);
    if (!text.empty()) buf.insert(off, text);
    end_edit(note, ins);
    if (watch) watch->edited(off, off + remove_len, off + ins);
    if (views) views->edited(off, off + remove_len, off + ins);
    if (!carets_.empty()) shift_carets(off, remove_len, ins);
    if (!spans.empty()) shift_spans(off, remove_len, ins);
    // The cursor stays by the text it was by: after what was put in before
    // it or where it is, at the edit's start if what it was in was taken out.
    auto move_at = [&](u64& p, u64 at) {
        if (p >= at + remove_len) p = p - remove_len + ins;
        else if (p > at) p = at;
    };
    move_at(cursor_, off);
    move_at(anchor_, off);
    ++revision_;
    edits_.note(revision_, off);

    // The undo steps, newest first, each moved past the edit (an edit
    // before one moves it; one after it is moved back to the text as it
    // was before that step, for the steps older than it). The first one
    // it overlaps, and every one older, are let go of.
    u64 o = off, r = remove_len;
    size_t cut = 0;
    for (size_t i = undo_.size(); i-- > 0;) {
        Edit& e = undo_[i];
        u64 stash = 0;
        for (const Piece& p : e.stash) stash += p.len;
        if (o + r <= e.off) {
            e.off = e.off - r + ins;
            move_at(e.cursor0, o), move_at(e.anchor0, o), move_at(e.cursor1, o);
        } else if (o >= e.off + e.cur_len) {
            // (Its cursors are places in the text before and after it, and may be past the edit all the same.)
            move_at(e.cursor1, o);
            o = o - e.cur_len + stash;
            move_at(e.cursor0, o), move_at(e.anchor0, o);
        } else {
            cut = i + 1;
            while (cut < undo_.size() && undo_[cut].group != 0 && undo_[cut].group == undo_[cut - 1].group) ++cut;  // (a step's group goes whole)
            break;
        }
    }
    if (cut) base_id_ = undo_[cut - 1].id, undo_.erase(undo_.begin(), undo_.begin() + static_cast<std::ptrdiff_t>(cut));
    if (!undo_.empty()) undo_.back().sealed = true;  // (what is typed next is a step of its own)
    if (group_depth_ > 0) group_from_ = std::min(group_from_, undo_.size());
    redo_.clear();  // (what was undone is not kept: it was of a text that is no more)
    branches_.clear();
    saved_id_ = ~0ull;
    want_col_ = ~0u;
}

void Editor::newline() { insert(crlf_ ? "\r\n" : "\n"); }

void Editor::backspace() {
    if (has_selection()) return static_cast<void>(apply(sel_min(), sel_max() - sel_min(), {}, kOther));
    u64 p = prev_char(cursor_);
    apply(p, cursor_ - p, {}, kBackspace);
}

void Editor::backspace_indent(u32 width) {
    if (has_selection() || width < 2 || multi()) return backspace();
    const u64 start = buf.line_start(buf.line_of(cursor_));
    if (cursor_ == start || cursor_ - start > 4096) return backspace();
    const std::string lead = buf.text(start, cursor_ - start);
    if (lead.find_first_not_of(' ') != std::string::npos) return backspace();
    const u64 n = lead.size(), back = n % width ? n % width : width;
    apply(cursor_ - back, back, {}, kBackspace);
}

void Editor::del() {
    if (has_selection()) return static_cast<void>(apply(sel_min(), sel_max() - sel_min(), {}, kOther));
    u64 n = next_char(cursor_);
    apply(cursor_, n - cursor_, {}, kDelete);
}

void Editor::backspace_word() {
    if (has_selection()) return backspace();
    u64 p = word_edge(cursor_, -1);
    apply(p, cursor_ - p, {}, kOther);
}

void Editor::delete_word() {
    if (has_selection()) return del();
    u64 n = word_edge(cursor_, 1);
    apply(cursor_, n - cursor_, {}, kOther);
}

}  // namespace blit
