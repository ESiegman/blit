#include "term.hpp"

#include <algorithm>
#include <set>
#include <array>
#include <bit>
#include <cctype>
#if !defined(_WIN32)
#include <unistd.h>
#endif
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>

#include "base64.hpp"
#include "inflate.hpp"
#include "keyreport.hpp"
#include "uri.hpp"
#include "utf8.hpp"

namespace blit {

namespace {

Term::PictureReader g_picture_reader = nullptr;
// The longest string kept (a picture's data comes as one), and the most a
// terminal keeps of pictures: their count, and the bytes of kitty's images.
constexpr size_t kStringMost = 64u << 20, kPicturesMost = 256, kPictureBytesMost = 256u << 20, kKittyBytesMost = 128u << 20;
constexpr u32 kPictureSideMost = 8192;
// The longest OSC string kept (a title, a link), but for OSC 52's, whose
// text for the clipboard may be up to a MiB (in base64, a third more); and
// how many links a terminal names, and notifications it keeps until taken.
constexpr size_t kOscMost = 4096, kClipboardMost = 1u << 20, kOsc52Most = kClipboardMost / 3 * 4 + 64, kLinksMost = 65535, kLinksBatch = 4096, kNotesMost = 16;

}  // namespace

void Term::set_picture_reader(PictureReader r) { g_picture_reader = r; }

namespace {

// A colour as xterm answers OSC 10, 11, 12 and 4: rgb:RRRR/GGGG/BBBB.
std::string rgb_text(u32 c) {
    char buf[32];
    const u32 r = c >> 16 & 0xFF, g = c >> 8 & 0xFF, b = c & 0xFF;
    std::snprintf(buf, sizeof buf, "rgb:%02x%02x/%02x%02x/%02x%02x", r, r, g, g, b, b);
    return buf;
}

}  // namespace

void Term::set_colours(u32 fg, u32 bg, u32 cursor, const u32 (&palette)[256]) {
    colour_fg_ = fg, colour_bg_ = bg, colour_cursor_ = cursor;
    std::copy(std::begin(palette), std::end(palette), palette_);
}

int term_width(u32 cp) {
    if (cp < 0x300) return 1;
    if (cp == 0x200B) return 0;  // (a zero width space: as wcwidth has it)
    return static_cast<int>(cp_width(cp));
}

namespace {

// The clusters cells head, by number (from 1): every terminal's, each kept
// once (a cell's cp has 11 bits for its number). Past the most, a mark is
// dropped as it always was.
constexpr size_t kClustersMost = (1u << (32 - kTermClusterShift)) - 1;
std::mutex clusters_mu;
std::vector<std::u32string> clusters;            // [n - 1]: what follows the cell's own character
std::map<std::u32string, u32> cluster_numbers;  // (the other way)

// The number of the cluster: what came after a character already, and cp after it (0: no room for another).
u32 cluster_with(u32 had, u32 cp) {
    std::lock_guard lock(clusters_mu);
    std::u32string more = had ? clusters[had - 1] : std::u32string();
    if (more.size() >= 16) return had;  // (a run of marks with no end: the first few)
    more += static_cast<char32_t>(cp);
    if (const auto it = cluster_numbers.find(more); it != cluster_numbers.end()) return it->second;
    if (clusters.size() >= kClustersMost) return 0;
    clusters.push_back(more);
    const u32 n = static_cast<u32>(clusters.size());
    cluster_numbers.emplace(std::move(more), n);
    return n;
}

}  // namespace

std::u32string term_cluster(u32 cp) {
    std::u32string out(1, static_cast<char32_t>(cp & kTermCpMask));
    if (const u32 n = cp >> kTermClusterShift) {
        std::lock_guard lock(clusters_mu);
        if (n <= clusters.size()) out += clusters[n - 1];
    }
    return out;
}

void term_append_utf8(std::string* out, u32 cp) {
    if (!(cp >> kTermClusterShift)) return append_utf8(out, cp);
    for (const char32_t c : term_cluster(cp)) append_utf8(out, static_cast<u32>(c));
}

namespace {

// DEC's special graphics: the line-drawing characters ESC ( 0 selects.
u32 graphics_char(u32 c) {
    static const u16 kMap[] = {0x25C6, 0x2592, 0x2409, 0x240C, 0x240D, 0x240A, 0x00B0, 0x00B1, 0x2424, 0x240B, 0x2518, 0x2510, 0x250C, 0x2514, 0x253C, 0x23BA,
                               0x23BB, 0x2500, 0x23BC, 0x23BD, 0x251C, 0x2524, 0x2534, 0x252C, 0x2502, 0x2264, 0x2265, 0x03C0, 0x2260, 0x00A3, 0x00B7};
    return c >= 0x60 && c <= 0x7E ? kMap[c - 0x60] : c;
}

}  // namespace

Term::Term(u32 cols, u32 rows, size_t scrollback) : cols_(std::max(cols, 1u)), rows_(std::max(rows, 1u)), scrollback_(scrollback) {
    cells_.assign(rows_, std::vector<TermCell>(cols_));
    alt_cells_ = cells_;
    bottom_ = rows_ - 1;
    tabs_.assign(cols_, false);
    for (u32 c = 8; c < cols_; c += 8) tabs_[c] = true;
#if !defined(_WIN32)
    char host[256] = {};
    if (::gethostname(host, sizeof host - 1) == 0) own_host_ = host;
#endif
}

TermCell Term::blank() const {
    TermCell b;
    b.bg = pen_.bg;
    return b;
}

void Term::reset() {
    pen_ = TermCell{};
    row_ = col_ = 0;
    wrap_next_ = false;
    printed_ = 0;
    top_ = 0;
    bottom_ = rows_ - 1;
    graphics_ = insert_ = origin_ = app_cursor_ = bracketed_paste_ = mouse_sgr_ = false;
    mouse_mode_ = 0;
    autowrap_ = cursor_visible_ = true;
    focus_events_ = false, sync_since_ns_ = 0, cursor_shape_ = 0, modify_other_keys_ = 0;  // (and what the program asked of keys and the screen)
    kitty_keys_[0].clear(), kitty_keys_[1].clear();
    if (alt_) alt_ = false;
    for (std::vector<TermCell>& r : cells_) std::ranges::fill(r, TermCell{});
    for (std::vector<TermCell>& r : alt_cells_) std::ranges::fill(r, TermCell{});
    tabs_.assign(cols_, false);
    for (u32 c = 8; c < cols_; c += 8) tabs_[c] = true;
    if (!pictures_.empty() || !kitty_images_.empty()) ++pictures_gen_;
    pictures_.clear();
    kitty_images_.clear();
    kitty_control_.clear(), kitty_payload_.clear();
    forget_commands(lines_gone_ + history_.size());
    ++generation_;
}

void Term::set_scrollback(size_t lines) {
    scrollback_ = lines;
    while (history_.size() > scrollback_) history_pop();
    ++generation_;
}

void Term::clear_history() {
    lines_gone_ += history_.size();  // (a line's number stays what it was)
    history_.clear();
    forget_pictures(false, 0, lines_gone_);
    forget_commands(~0ull);
    ++generation_;
}

// The oldest line of the history goes (and the pictures that were wholly
// above it, and the commands all of whose lines were).
void Term::history_pop() {
    history_.pop_front();
    ++lines_gone_;
    if (!pictures_.empty()) forget_pictures(false, 0, lines_gone_);
    if (!commands_.empty() && commands_.front().last() < lines_gone_) forget_commands(~0ull);
}

// The commands marked on the main screen's lines from `from` on (a screen
// cleared), and those all of whose lines have gone off the top.
void Term::forget_commands(u64 from) {
    const size_t had = commands_.size();
    while (!commands_.empty() && commands_.front().last() < lines_gone_) commands_.pop_front();
    while (!commands_.empty() && commands_.back().prompt >= from) commands_.pop_back();
    if (commands_.size() != had) ++commands_gen_;
}

// The pictures wholly on lines [from, to) of the main screen and its
// history, or (alt) all those on the alternate screen.
void Term::forget_pictures(bool alt, u64 from, u64 to) {
    const size_t had = pictures_.size();
    std::erase_if(pictures_, [&](const TermPicture& p) { return alt ? p.alt : !p.alt && p.line >= from && p.line + std::max(p.rows, 1u) <= to; });
    if (pictures_.size() != had) ++pictures_gen_;
}

void Term::resize(u32 cols, u32 rows) {
    cols = std::max(cols, 1u);
    rows = std::max(rows, 1u);
    if (cols == cols_ && rows == rows_) return;
    // (The main screen's cursor is in alt_saved_ while the alternate screen is up.)
    u32& main_row = alt_ ? alt_saved_.row : row_;
    u32& main_col = alt_ ? alt_saved_.col : col_;
    auto remake = [&](Rows& cells, bool keep_history, u32* cur_row) {
        // Fewer rows: the top ones go (into the history on the main
        // screen), so that the cursor's line stays on show.
        const u32 drop = rows < rows_ && *cur_row >= rows ? *cur_row - rows + 1 : 0;
        for (u32 r = 0; r < drop && keep_history; ++r) {
            history_.push_back(std::move(cells[r]));
            if (history_.size() > scrollback_) history_pop();
        }
        Rows out;
        out.reserve(rows);
        for (u32 r = drop; r < rows_ && out.size() < rows; ++r) out.push_back(std::move(cells[r]));
        while (out.size() < rows) out.emplace_back(cols);
        for (std::vector<TermCell>& r : out) r.resize(cols);
        cells = std::move(out);
        *cur_row -= std::min(*cur_row, drop);
    };
    if (cols != cols_) {  // a new width: the main screen's lines (and the history's) wrapped again
        bool pending = !alt_ && wrap_next_;
        reflow(cols, rows, &main_row, &main_col, &pending);
        if (!alt_) wrap_next_ = pending;
    } else {
        remake(cells_, true, &main_row);
    }
    u32 alt_row = alt_ ? row_ : 0;
    remake(alt_cells_, false, &alt_row);  // (a full-screen program draws its screen again at the new size)
    if (alt_) row_ = alt_row;
    if (cols == cols_ || alt_) wrap_next_ = false;
    row_ = std::min(row_, rows - 1);
    col_ = std::min(col_, cols - 1);
    cols_ = cols;
    rows_ = rows;
    top_ = 0;
    bottom_ = rows_ - 1;
    tabs_.assign(cols_, false);
    for (u32 c = 8; c < cols_; c += 8) tabs_[c] = true;
    saved_.row = std::min(saved_.row, rows_ - 1), saved_.col = std::min(saved_.col, cols_ - 1);
    alt_saved_.row = std::min(alt_saved_.row, rows_ - 1), alt_saved_.col = std::min(alt_saved_.col, cols_ - 1);
    ++generation_;
}

namespace {

bool plain(const TermCell& c) { return c.cp == ' ' && c.fg == kTermDefault && c.bg == kTermDefault && c.link == 0 && (c.attr & ~(TermCell::kWrapped | TermCell::kPad)) == 0; }

}  // namespace

void Term::mark_line(u64 line, u32 mark) {
    if (alt_ || line < lines_gone_) return;
    const u64 at = line - lines_gone_;
    if (at >= history_.size() + rows_) return;
    std::vector<TermCell>& row = at < history_.size() ? history_[at] : cells_[at - history_.size()];
    size_t n = row.size();
    while (n > 0 && plain(row[n - 1])) --n;  // (its text alone: what is blank after it stays so, for a new width)
    for (size_t c = 0; c < n; ++c) row[c].attr = static_cast<u16>((row[c].attr & ~TermCell::kMark) | std::min(mark, 6u) << TermCell::kMarkShift);
}

// The main screen's lines and the history's, wrapped again at a new width
// (and laid out on `rows` rows): rows that a line went on across (kWrapped)
// are one line again, cut into rows of the new width, a wide character
// that would straddle the edge going whole to the next. The row at the top
// of the screen stays there unless the cursor's line would leave the
// screen, so nothing comes back from the history; blank rows below the
// cursor are not kept. The cursor goes with the character it was on.
void Term::reflow(u32 cols, u32 rows, u32* cur_row, u32* cur_col, bool* pending) {
    ++rewraps_;
    const size_t hist = history_.size(), cur_src = hist + std::min(*cur_row, rows_ - 1);
    auto src = [&](size_t i) -> const std::vector<TermCell>& { return i < hist ? history_[i] : cells_[i - hist]; };
    size_t last = cur_src;  // (the last row with anything on it, a picture, or the cursor)
    for (size_t i = hist + rows_; i-- > cur_src + 1;)
        if (!std::ranges::all_of(src(i), plain)) {
            last = i;
            break;
        }
    for (const TermPicture& p : pictures_)
        if (!p.alt && p.line >= lines_gone_) last = std::max<size_t>(last, std::min<size_t>(p.line - lines_gone_ + std::max(p.rows, 1u) - 1, hist + rows_ - 1));
    for (const TermCommand& m : commands_)  // (and a command's marks: their rows are kept)
        if (m.last() >= lines_gone_) last = std::max<size_t>(last, std::min<size_t>(m.last() - lines_gone_, hist + rows_ - 1));
    struct Land {
        u32 row = 0, col = 0;
    };
    std::vector<Land> lands(pictures_.empty() && commands_.empty() ? 0 : last + 1);  // (where each row's first cell lands: a picture's row, a command's marks, go there)
    std::deque<std::vector<TermCell>> out;
    std::vector<TermCell> row;
    row.reserve(cols);
    size_t anchor = 0, cr = 0;
    u32 cc = 0;
    auto end_row = [&](bool wrapped) {
        if (wrapped && row.size() < cols) {  // (a wide character that did not fit: a blank of the row's own)
            TermCell pad;
            pad.attr = TermCell::kPad;
            row.push_back(pad);
        }
        row.resize(cols);
        if (wrapped) row[cols - 1].attr |= TermCell::kWrapped;
        out.push_back(std::move(row));
        row = {};
        row.reserve(cols);
    };
    for (size_t i = 0; i <= last; ++i) {
        const std::vector<TermCell>& r = src(i);
        const u32 n = static_cast<u32>(r.size());
        const bool wrapped = n && (r[n - 1].attr & TermCell::kWrapped) && i < last;
        // What of the row is the line's: all of it but a pad where it went on; up to its
        // last character where it ends (and to the cursor, on the cursor's row).
        u32 len = n;
        if (wrapped) {
            if (r[n - 1].attr & TermCell::kPad) --len;
        } else {
            while (len > 0 && plain(r[len - 1])) --len;
        }
        const bool at_cursor = i == cur_src;
        if (at_cursor) len = std::max(len, std::min(*cur_col, n ? n - 1 : 0) + 1);
        if (i == hist) anchor = out.size() + (row.size() >= cols ? 1 : 0);
        if (!lands.empty()) lands[i] = row.size() >= cols ? Land{static_cast<u32>(out.size() + 1), 0} : Land{static_cast<u32>(out.size()), static_cast<u32>(row.size())};
        for (u32 c = 0; c < len; ++c) {
            TermCell cell = c < n ? r[c] : TermCell{};
            cell.attr &= static_cast<u16>(~(TermCell::kWrapped | TermCell::kPad));
            if (cell.attr & TermCell::kWideTail) continue;  // (with its head)
            u32 w = cell.attr & TermCell::kWide ? 2 : 1;
            if (w == 2 && cols < 2) cell.attr &= static_cast<u16>(~TermCell::kWide), w = 1;
            if (row.size() + w > cols) end_row(true);
            if (at_cursor && (c == *cur_col || (w == 2 && c + 1 == *cur_col))) cr = out.size(), cc = static_cast<u32>(row.size()) + (c + 1 == *cur_col && w == 2 ? 1 : 0);
            row.push_back(cell);
            if (w == 2) {
                TermCell tail = c + 1 < n && (r[c + 1].attr & TermCell::kWideTail) ? r[c + 1] : cell;
                tail.attr = static_cast<u16>((tail.attr & ~(TermCell::kWide | TermCell::kWrapped | TermCell::kPad)) | TermCell::kWideTail);
                row.push_back(tail);
            }
        }
        if (!wrapped) end_row(false);
    }
    // (A cursor waiting to wrap stays after its character, if there is room there now.)
    if (*pending && cc + 1 < cols) ++cc, *pending = false;
    const size_t n_out = out.size();
    size_t top = std::max(anchor, n_out > rows ? n_out - rows : 0);
    top = std::min(top, cr);
    if (cr + 1 > rows) top = std::max(top, cr + 1 - rows);
    const size_t from = top > scrollback_ ? top - scrollback_ : 0;  // (what is past what the history keeps goes)
    if (!pictures_.empty()) {
        for (TermPicture& p : pictures_)
            if (!p.alt && p.line >= lines_gone_ && p.line - lines_gone_ <= last) p.line = lines_gone_ + lands[p.line - lines_gone_].row;
        ++pictures_gen_;
    }
    if (!commands_.empty()) {  // (a mark part way along a row: on the row its column now falls in)
        auto moved = [&](u64& line, u32* col) {
            if (line == ~0ull || line < lines_gone_) return;
            const size_t i = std::min<size_t>(line - lines_gone_, last);
            const u32 c = col ? lands[i].col + *col : 0;  // (the row may go on from the one before it, part way along)
            line = lines_gone_ + lands[i].row + c / cols;
            if (col) *col = c % cols;
        };
        for (TermCommand& m : commands_) {
            moved(m.prompt, nullptr);
            moved(m.input, &m.input_col);
            moved(m.output, nullptr);
            moved(m.end, nullptr);
        }
        ++commands_gen_;
    }
    lines_gone_ += from;
    if (!pictures_.empty()) forget_pictures(false, 0, lines_gone_);
    if (!commands_.empty()) forget_commands(~0ull);
    history_.clear();
    for (size_t k = from; k < top; ++k) history_.push_back(std::move(out[k]));
    Rows screen;
    screen.reserve(rows);
    for (size_t k = top; k < n_out && screen.size() < rows; ++k) screen.push_back(std::move(out[k]));
    while (screen.size() < rows) screen.emplace_back(cols);
    cells_ = std::move(screen);
    *cur_row = static_cast<u32>(cr - top);
    *cur_col = std::min(cc, cols - 1);
}

std::string Term::take_reply() {
    std::string r;
    r.swap(reply_);
    return r;
}

// ---------------------------------------------------------------- reading what the program writes

void Term::feed(std::string_view bytes) {
    ++generation_;
    for (size_t i = 0; i < bytes.size(); ++i) {
        const u8 b = static_cast<u8>(bytes[i]);
        // A run of plain characters (most of what programs write): straight
        // onto the line, without the parser.
        if (state_ == kGround && utf8_left_ == 0 && b >= 0x20 && b < 0x7F && !graphics_ && !insert_) {
            size_t j = i;
            while (j < bytes.size() && static_cast<u8>(bytes[j]) >= 0x20 && static_cast<u8>(bytes[j]) < 0x7F) ++j;
            TermCell c = pen_;
            c.attr = static_cast<u16>(pen_.attr & ~(TermCell::kWide | TermCell::kWideTail));
            printed_ = static_cast<u8>(bytes[j - 1]);
            for (; i < j; ++i) {
                if (wrap_next_) {
                    if (autowrap_) {
                        line(row_)[cols_ - 1].attr |= TermCell::kWrapped;
                        col_ = 0;
                        index();
                    }
                    wrap_next_ = false;
                }
                TermCell* l = line(row_);
                if (l[col_].attr & (TermCell::kWide | TermCell::kWideTail)) {  // (half of a wide one: the careful way)
                    print(static_cast<u8>(bytes[i]));
                    continue;
                }
                c.cp = static_cast<u8>(bytes[i]);
                l[col_] = c;
                if (++col_ >= cols_) {
                    col_ = cols_ - 1;
                    wrap_next_ = true;
                }
            }
            --i;
            continue;
        }
        if (state_ >= kOsc) {
            // A picture's string (sixel, kitty's): taken a run at a time, to the ESC that ends it.
            if (state_ == kDcs || state_ == kApc) {
                const void* esc = std::memchr(bytes.data() + i, 0x1B, bytes.size() - i);
                const size_t end = esc ? static_cast<size_t>(static_cast<const char*>(esc) - bytes.data()) : bytes.size();
                if (dcs_.size() <= kStringMost) dcs_.append(bytes.data() + i, std::min(end - i, kStringMost + 1 - dcs_.size()));
                if (esc) state_ = state_ == kDcs ? kDcsEscape : kApcEscape;
                i = end;  // (the ESC, or the end: the loop goes past it)
                continue;
            }
            if (state_ == kDcsEscape && b == 0x1B && dcs_.starts_with("tmux;")) {  // (tmux's passthrough doubles each ESC in it: one of those, not the end)
                if (dcs_.size() <= kStringMost) dcs_ += "\x1b\x1b";
                state_ = kDcs;
                continue;
            }
            if (state_ == kDcsEscape || state_ == kApcEscape) {
                const bool device = state_ == kDcsEscape;
                state_ = kGround;
                if (b == '\\') {  // (ST)
                    if (dcs_.size() <= kStringMost) device ? dcs() : apc();
                    if (dcs_.capacity() > (1u << 20)) std::string().swap(dcs_);  // (a big picture's: let go of)
                    dcs_.clear();
                    continue;
                }
                dcs_.clear();  // (another sequence began: the string is dropped, and the ESC is that one's)
                state_ = kEscape;
                intermediate_ = 0;
            } else if (state_ == kOsc || state_ == kString) {
                // Strings (a title, and what is not understood) run to BEL or ESC \.
                if (b == 0x07) {
                    osc_bel_ = true;
                    if (state_ == kOsc) osc();
                    state_ = kGround;
                } else if (b == 0x1B) {
                    state_ = state_ == kOsc ? kOscEscape : kStringEscape;
                } else if (state_ == kOsc) {
                    if (osc_.size() < (osc_.starts_with("52;") ? kOsc52Most : kOscMost)) osc_ += static_cast<char>(b);
                    else if (osc_.starts_with("52;")) osc_over_ = true;  // (text for the clipboard is taken whole, or not at all)
                }
                continue;
            } else {
                osc_bel_ = false;
                if (state_ == kOscEscape) osc();
                state_ = kGround;
                if (b == '\\') continue;  // (ST)
            }
        }
        // UTF-8 in the middle of a character.
        if (utf8_left_ > 0) {
            if ((b & 0xC0) == 0x80) {
                utf8_cp_ = utf8_cp_ << 6 | (b & 0x3F);
                if (--utf8_left_ == 0) print(utf8_cp_);
                continue;
            }
            utf8_left_ = 0;
            print(0xFFFD);
        }
        if (b == 0x1B) {  // a sequence starts (and any under way is dropped)
            state_ = kEscape;
            intermediate_ = 0;
            continue;
        }
        if (b < 0x20 || b == 0x7F) {
            if (b != 0x7F) control(b);  // (inside a sequence too, as a VT does)
            continue;
        }
        switch (state_) {
            case kGround:
                if (b < 0x80) print(graphics_ ? graphics_char(b) : b);
                else if ((b & 0xE0) == 0xC0) utf8_cp_ = b & 0x1F, utf8_left_ = 1;
                else if ((b & 0xF0) == 0xE0) utf8_cp_ = b & 0x0F, utf8_left_ = 2;
                else if ((b & 0xF8) == 0xF0) utf8_cp_ = b & 0x07, utf8_left_ = 3;
                else print(0xFFFD);
                break;
            case kEscape:
                if (b == '[') {
                    state_ = kCsi;
                    params_.clear();
                    sub_.clear();
                    param_open_ = false;
                    private_ = intermediate_ = 0;
                } else if (b == ']') {
                    state_ = kOsc;
                    osc_.clear();
                    osc_over_ = false;
                } else if (b == 'P' || b == '_') {
                    state_ = b == 'P' ? kDcs : kApc;  // DCS, APC: a sixel picture, kitty's (anything else is passed over when it ends)
                    dcs_.clear();
                } else if (b == 'X' || b == '^') {
                    state_ = kString;  // SOS, PM: not understood, passed over
                } else if (b >= 0x20 && b <= 0x2F) {
                    designate_ = b;
                    state_ = kEscapeMore;
                } else {
                    state_ = kGround;
                    escape(b);
                }
                break;
            case kEscapeMore:
                if (b >= 0x20 && b <= 0x2F) break;
                if (designate_ == '(') graphics_ = b == '0';  // G0: line drawing, or not
                state_ = kGround;
                break;
            case kCsi:
            case kCsiIgnore:
                if (b >= '0' && b <= '9') {
                    if (!param_open_) {
                        params_.push_back(0);
                        sub_.push_back(0);
                        param_open_ = true;
                    }
                    int& p = params_.back();
                    if (p < 0) p = 0;
                    p = std::min(p * 10 + (b - '0'), 100000);
                } else if (b == ';' || b == ':') {
                    if (!param_open_) {
                        params_.push_back(-1);
                        sub_.push_back(0);
                    }
                    param_open_ = false;
                    if (b == ':') {  // the next is a sub-parameter of this one
                        params_.push_back(-1);
                        sub_.push_back(1);
                        param_open_ = true;
                        params_.back() = -1;
                    }
                } else if (b >= 0x3C && b <= 0x3F) {
                    if (params_.empty()) private_ = b;
                    else state_ = kCsiIgnore;
                } else if (b >= 0x20 && b <= 0x2F) {
                    intermediate_ = b;
                } else if (b >= 0x40 && b <= 0x7E) {
                    if (state_ == kCsi) csi(b);
                    state_ = kGround;
                } else {
                    state_ = kCsiIgnore;
                }
                break;
            default: state_ = kGround; break;
        }
    }
}

int Term::param(size_t i, int otherwise) const {
    // (Sub-parameters are not counted as parameters.)
    size_t k = 0;
    for (size_t j = 0; j < params_.size(); ++j) {
        if (sub_[j]) continue;
        if (k++ == i) return params_[j] < 0 ? otherwise : params_[j];
    }
    return otherwise;
}

void Term::control(u8 c) {
    switch (c) {
        case 0x07: ++bells_; break;
        case 0x08:
            if (col_ > 0) --col_;
            wrap_next_ = false;
            break;
        case 0x09: tab_forward(1); break;
        case 0x0A:
        case 0x0B:
        case 0x0C: index(); break;
        case 0x0D:
            col_ = 0;
            wrap_next_ = false;
            break;
        case 0x0E:
        case 0x0F: break;  // (G1 is not used)
        case 0x18:
        case 0x1A: state_ = kGround; break;
        default: break;
    }
}

// The cursor to the next tab stop, or the one before, `n` times: as far as
// the row goes (and no line is wrapped by it).
void Term::tab_forward(u32 n) {
    for (; n > 0 && col_ < cols_ - 1; --n)
        do ++col_;
        while (col_ < cols_ - 1 && !tabs_[col_]);
    wrap_next_ = false;
}

void Term::tab_back(u32 n) {
    for (; n > 0 && col_ > 0; --n)
        do --col_;
        while (col_ > 0 && !tabs_[col_]);
    wrap_next_ = false;
}

void Term::print(u32 cp) {
    int w = term_width(cp);
    if (w == 0) {  // (a mark, a joiner, a selector: with the character before it, in its cell)
        u32 c = wrap_next_ ? cols_ - 1 : col_;
        if (c == 0 || c > cols_) return;
        if (!wrap_next_) --c;
        TermCell* l = line(row_);
        if ((l[c].attr & TermCell::kWideTail) && c > 0) --c;
        TermCell& had = l[c];
        if ((had.cp & kTermCpMask) < 0x20) return;
        if (const u32 n = cluster_with(had.cp >> kTermClusterShift, cp)) had.cp = (had.cp & kTermCpMask) | n << kTermClusterShift;
        // (A narrow emoji shown as an emoji, VS16, stays one column, as
        // wcwidth has it: a shell's line editor counts it so, and the cursor
        // is where it thinks.)
        ++generation_;
        return;
    }
    printed_ = cp;
    if (w == 2 && cols_ < 2) w = 1;  // (a screen one column wide has no room for both halves)
    if (wrap_next_) {
        if (autowrap_) {
            line(row_)[cols_ - 1].attr |= TermCell::kWrapped;
            col_ = 0;
            index();
        }
        wrap_next_ = false;
    }
    if (w == 2 && col_ + 1 >= cols_) {  // (no room for both halves: on the next line)
        if (autowrap_) {
            erase(row_, col_, cols_);
            line(row_)[cols_ - 1].attr |= TermCell::kWrapped | TermCell::kPad;
            col_ = 0;
            index();
        } else {
            col_ = cols_ >= 2 ? cols_ - 2 : 0;
        }
    }
    TermCell* l = line(row_);
    if (insert_) {
        std::move_backward(l + col_, l + cols_ - w, l + cols_);
    }
    // Writing over half of a wide character leaves the other half blank.
    if (l[col_].attr & TermCell::kWideTail && col_ > 0) l[col_ - 1] = blank();
    if (l[col_].attr & TermCell::kWide && col_ + 1 < cols_) l[col_ + 1] = blank();
    TermCell c = pen_;
    c.cp = cp;
    c.attr = static_cast<u16>(pen_.attr & ~(TermCell::kWide | TermCell::kWideTail));
    if (w == 2) {
        c.attr |= TermCell::kWide;
        l[col_] = c;
        TermCell tail = c;
        tail.cp = ' ';
        tail.attr = static_cast<u16>((c.attr & ~TermCell::kWide) | TermCell::kWideTail);
        if (col_ + 2 < cols_ && (l[col_ + 2].attr & TermCell::kWideTail)) l[col_ + 2] = blank();
        l[col_ + 1] = tail;
    } else {
        l[col_] = c;
    }
    col_ += static_cast<u32>(w);
    if (col_ >= cols_) {
        col_ = cols_ - 1;
        wrap_next_ = true;
    }
}

void Term::index() {
    if (row_ == bottom_) scroll_up(top_, bottom_, 1);
    else if (row_ + 1 < rows_) ++row_;
    wrap_next_ = false;  // (a line filled to its end and then a new line is one line, not two)
}

void Term::reverse_index() {
    if (row_ == top_) scroll_down(top_, bottom_, 1);
    else if (row_ > 0) --row_;
    wrap_next_ = false;
}

void Term::scroll_up(u32 top, u32 bottom, u32 n) {
    n = std::min(n, bottom - top + 1);
    Rows& s = screen();
    const TermCell b = blank();
    for (u32 k = 0; k < n; ++k) {
        std::vector<TermCell> gone = std::move(s[top]);
        std::move(s.begin() + top + 1, s.begin() + bottom + 1, s.begin() + top);
        // A line off the top of the whole main screen is kept; the oldest
        // kept, when there are as many as are kept, makes the new blank line.
        if (!alt_ && top == 0) {
            history_.push_back(std::move(gone));
            gone = {};
            if (history_.size() > scrollback_) {
                gone = std::move(history_.front());
                history_pop();
            }
        }
        gone.assign(cols_, b);
        s[bottom] = std::move(gone);
    }
}

void Term::scroll_down(u32 top, u32 bottom, u32 n) {
    n = std::min(n, bottom - top + 1);
    Rows& s = screen();
    const TermCell b = blank();
    for (u32 k = 0; k < n; ++k) {
        std::vector<TermCell> gone = std::move(s[bottom]);
        std::move_backward(s.begin() + top, s.begin() + bottom, s.begin() + bottom + 1);
        gone.assign(cols_, b);
        s[top] = std::move(gone);
    }
}

void Term::erase(u32 r, u32 c0, u32 c1) {
    TermCell* l = line(r);
    c1 = std::min(c1, cols_);
    if (c0 > 0 && c0 < c1 && (l[c0].attr & TermCell::kWideTail)) l[c0 - 1] = blank();  // (half a wide character goes whole)
    if (c1 < cols_ && c1 > c0 && (l[c1].attr & TermCell::kWideTail)) l[c1] = blank();
    std::fill(l + c0, l + std::max(c0, c1), blank());
}

void Term::move_to(i64 r, i64 c) {
    const i64 lo = origin_ ? top_ : 0, hi = origin_ ? bottom_ : rows_ - 1;
    if (origin_) r += top_;
    row_ = static_cast<u32>(std::clamp<i64>(r, lo, hi));
    col_ = static_cast<u32>(std::clamp<i64>(c, 0, cols_ - 1));
    wrap_next_ = false;
}

void Term::escape(u8 final) {
    switch (final) {
        case 'D': index(); break;
        case 'E':
            col_ = 0;
            index();
            break;
        case 'M': reverse_index(); break;
        case '7': saved_ = {row_, col_, pen_, graphics_}; break;
        case '8':
            row_ = std::min(saved_.row, rows_ - 1);
            col_ = std::min(saved_.col, cols_ - 1);
            pen_ = saved_.pen;
            graphics_ = saved_.graphics;
            wrap_next_ = false;
            break;
        case 'H':
            if (col_ < cols_) tabs_[col_] = true;
            break;
        case 'c': reset(); break;
        default: break;  // (= and > keypad modes, and the rest)
    }
}

void Term::csi(u8 final) {
    const int n1 = std::max(1, param(0, 1));
    if (private_ == '?' && (final == 'h' || final == 'l')) return set_mode(final == 'h');
    if (private_) {  // (a marked sequence is not the plain one of the same final: what is not handled here is dropped)
        if (final == 'c' && (private_ == '>' || private_ == '=')) reply_ += "\x1b[>0;0;0c";  // (secondary device attributes)
        if (final == 'p' && private_ == '?' && intermediate_ == '$') {  // DECRQM: whether a mode is set (1), reset (2), or not known (0)
            const int m = param(0, 0);
            int how = 0;
            switch (m) {
                case 1: how = app_cursor_ ? 1 : 2; break;
                case 6: how = origin_ ? 1 : 2; break;
                case 7: how = autowrap_ ? 1 : 2; break;
                case 25: how = cursor_visible_ ? 1 : 2; break;
                case 47:
                case 1047:
                case 1049: how = alt_ ? 1 : 2; break;
                case 9:
                case 1000:
                case 1002:
                case 1003: how = mouse_mode_ == static_cast<u32>(m) ? 1 : 2; break;
                case 1004: how = focus_events_ ? 1 : 2; break;
                case 1006: how = mouse_sgr_ ? 1 : 2; break;
                case 2004: how = bracketed_paste_ ? 1 : 2; break;
                case 2026: how = sync_since_ns_ ? 1 : 2; break;
                default: break;
            }
            reply_ += "\x1b[?" + std::to_string(m) + ";" + std::to_string(how) + "$y";
        }
        // The kitty keyboard protocol: its flags asked (?), pushed (>), popped
        // (<), set (=). Those kept, and answered, are those done
        // (keyreport.hpp), as the protocol has it, so a program knows.
        if (final == 'u') {
            if (private_ != '?') ++keys_asked_;
            std::vector<u32>& stack = kitty_keys_[alt_ ? 1 : 0];
            if (private_ == '?') {
                reply_ += "\x1b[?" + std::to_string(stack.empty() ? 0 : stack.back()) + "u";
            } else if (private_ == '>') {
                stack.push_back(static_cast<u32>(std::max(0, param(0, 0))) & kKeysFlags);
                if (stack.size() > 64) stack.erase(stack.begin());
            } else if (private_ == '<') {
                for (int k = std::max(1, param(0, 1)); k > 0 && !stack.empty(); --k) stack.pop_back();
            } else if (private_ == '=') {
                const u32 flags = static_cast<u32>(std::max(0, param(0, 0))) & kKeysFlags, mode = static_cast<u32>(param(1, 1));
                if (stack.empty()) stack.push_back(0);
                stack.back() = mode == 2 ? stack.back() | flags : mode == 3 ? stack.back() & ~flags : flags;
            }
        }
        if (final == 'm' && private_ == '>' && param(0, -1) == 4) {  // (xterm's modifyOtherKeys)
            modify_other_keys_ = static_cast<u32>(std::clamp(param(1, 0), 0, 2));
            ++keys_asked_;
        }
        if (final == 'S' && private_ == '?' && param(1, 0) == 1) {  // XTSMGRAPHICS: sixel's colours, and the most a picture may be
            char buf[64];
            if (param(0, 0) == 1) std::snprintf(buf, sizeof buf, "\x1b[?1;0;256S");
            else if (param(0, 0) == 2) std::snprintf(buf, sizeof buf, "\x1b[?2;0;%u;%uS", std::min(cols_ * cell_w_, kPictureSideMost), std::min(rows_ * cell_h_, kPictureSideMost));
            else std::snprintf(buf, sizeof buf, "\x1b[?%d;1;0S", param(0, 0));
            reply_ += buf;
        }
        return;
    }
    switch (intermediate_) {
        case 0: break;
        case ' ':  // DECSCUSR, the cursor's shape
            if (final == 'q') {
                cursor_shape_ = static_cast<u32>(std::clamp(param(0, 0), 0, 6));
                ++generation_;
            }
            return;
        case '$':  // DECRQM of an ANSI mode: insert's (4), known; the rest not
            if (final == 'p') reply_ += "\x1b[" + std::to_string(param(0, 0)) + ";" + (param(0, 0) == 4 ? (insert_ ? "1" : "2") : "0") + "$y";
            return;
        default: return;
    }
    TermCell* l = line(row_);
    switch (final) {
        case 'A': move_to(row_ - static_cast<i64>(n1) - (origin_ ? top_ : 0), col_); break;
        case 'B':
        case 'e': move_to(row_ + static_cast<i64>(n1) - (origin_ ? top_ : 0), col_); break;
        case 'C':
        case 'a': move_to(row_ - (origin_ ? top_ : 0), col_ + static_cast<i64>(n1)); break;
        case 'D': move_to(row_ - (origin_ ? top_ : 0), static_cast<i64>(std::min(col_, cols_ - 1)) - n1); break;
        case 'E': move_to(row_ + static_cast<i64>(n1) - (origin_ ? top_ : 0), 0); break;
        case 'F': move_to(row_ - static_cast<i64>(n1) - (origin_ ? top_ : 0), 0); break;
        case 'G':
        case '`': move_to(row_ - (origin_ ? top_ : 0), n1 - 1); break;
        case 'H':
        case 'f': move_to(param(0, 1) - 1, param(1, 1) - 1); break;
        case 'd': move_to(n1 - 1, col_); break;
        case 'J': {
            const int how = param(0, 0);
            if (how == 0) {
                erase(row_, std::min(col_, cols_ - 1), cols_);
                for (u32 r = row_ + 1; r < rows_; ++r) erase(r, 0, cols_);
            } else if (how == 1) {
                for (u32 r = 0; r < row_; ++r) erase(r, 0, cols_);
                erase(row_, 0, std::min(col_, cols_ - 1) + 1);
            } else if (how == 2) {
                for (u32 r = 0; r < rows_; ++r) erase(r, 0, cols_);
                if (!pictures_.empty()) forget_pictures(alt_, lines_gone_ + history_.size(), ~0ull);
                if (!alt_ && !commands_.empty()) forget_commands(lines_gone_ + history_.size());
            } else if (how == 3) {
                lines_gone_ += history_.size();
                history_.clear();
                if (!pictures_.empty()) forget_pictures(false, 0, lines_gone_);
                if (!commands_.empty()) forget_commands(~0ull);
            }
            break;
        }
        case 'K': {
            const int how = param(0, 0);
            const u32 c = std::min(col_, cols_ - 1);
            if (how == 0) erase(row_, c, cols_);
            else if (how == 1) erase(row_, 0, c + 1);
            else if (how == 2) erase(row_, 0, cols_);
            break;
        }
        case 'L':
            if (row_ >= top_ && row_ <= bottom_) scroll_down(row_, bottom_, static_cast<u32>(n1));
            col_ = 0;
            break;
        case 'M':
            if (row_ >= top_ && row_ <= bottom_) {
                // (Deleting lines inside the region never feeds the history.)
                const u32 n = std::min<u32>(static_cast<u32>(n1), bottom_ - row_ + 1);
                Rows& s = screen();
                const TermCell b = blank();
                for (u32 k = 0; k < n; ++k) {
                    std::vector<TermCell> gone = std::move(s[row_]);
                    std::move(s.begin() + row_ + 1, s.begin() + bottom_ + 1, s.begin() + row_);
                    gone.assign(cols_, b);
                    s[bottom_] = std::move(gone);
                }
            }
            col_ = 0;
            break;
        case 'P': {
            const u32 c = std::min(col_, cols_ - 1), n = std::min<u32>(static_cast<u32>(n1), cols_ - c);
            std::move(l + c + n, l + cols_, l + c);
            std::fill(l + cols_ - n, l + cols_, blank());
            break;
        }
        case '@': {
            const u32 c = std::min(col_, cols_ - 1), n = std::min<u32>(static_cast<u32>(n1), cols_ - c);
            std::move_backward(l + c, l + cols_ - n, l + cols_);
            std::fill(l + c, l + c + n, blank());
            break;
        }
        case 'X': erase(row_, std::min(col_, cols_ - 1), std::min(col_, cols_ - 1) + static_cast<u32>(n1)); break;
        case 'S': scroll_up(top_, bottom_, static_cast<u32>(n1)); break;
        case 'T': scroll_down(top_, bottom_, static_cast<u32>(n1)); break;
        case 'I': tab_forward(static_cast<u32>(n1)); break;
        case 'Z': tab_back(static_cast<u32>(n1)); break;
        case 'b':  // the last character written, again (wherever the cursor has gone since)
            for (int k = 0; printed_ && k < std::min(n1, 10000); ++k) print(printed_);
            break;
        case 'm': sgr(); break;
        case 'r': {
            const u32 t = static_cast<u32>(std::max(1, param(0, 1))) - 1, b = static_cast<u32>(std::max(1, param(1, static_cast<int>(rows_)))) - 1;
            if (t < b && b < rows_) {
                top_ = t;
                bottom_ = b;
                move_to(0, 0);
            }
            break;
        }
        case 's': saved_ = {row_, col_, pen_, graphics_}; break;
        case 'u':
            row_ = std::min(saved_.row, rows_ - 1);
            col_ = std::min(saved_.col, cols_ - 1);
            pen_ = saved_.pen;
            wrap_next_ = false;
            break;
        case 'g':
            if (param(0, 0) == 0 && col_ < cols_) tabs_[col_] = false;
            else if (param(0, 0) == 3) std::ranges::fill(tabs_, false);
            break;
        case 'h':
        case 'l':
            if (param(0, 0) == 4) insert_ = final == 'h';
            break;
        case 'n':
            if (param(0, 0) == 5) reply_ += "\x1b[0n";
            else if (param(0, 0) == 6) {
                char buf[32];
                std::snprintf(buf, sizeof buf, "\x1b[%u;%uR", row_ + 1 - (origin_ ? top_ : 0), std::min(col_, cols_ - 1) + 1);
                reply_ += buf;
            }
            break;
        case 'c':
            if (param(0, 0) == 0) reply_ += "\x1b[?62;4;22c";  // a VT220 with sixel pictures and colour
            break;
        case 't': {  // the size of the text area in characters (18) or pixels (14), and of a cell (16)
            char buf[48];
            const int what = param(0, 0);
            if (what == 18) std::snprintf(buf, sizeof buf, "\x1b[8;%u;%ut", rows_, cols_);
            else if (what == 14) std::snprintf(buf, sizeof buf, "\x1b[4;%u;%ut", rows_ * cell_h_, cols_ * cell_w_);
            else if (what == 16) std::snprintf(buf, sizeof buf, "\x1b[6;%u;%ut", cell_h_, cell_w_);
            else break;  // (moving and sizing the window: not the program's to do)
            reply_ += buf;
            break;
        }
        default: break;
    }
}

void Term::set_mode(bool on) {
    for (size_t i = 0; i < params_.size(); ++i) {
        if (sub_[i]) continue;
        switch (params_[i]) {
            case 1: app_cursor_ = on; break;
            case 6:
                origin_ = on;
                move_to(0, 0);
                break;
            case 7: autowrap_ = on; break;
            case 25: cursor_visible_ = on; break;
            case 47:
            case 1047:
            case 1049:
                if (on == alt_) break;
                if (params_[i] == 1049 && on) alt_saved_ = {row_, col_, pen_, graphics_};
                alt_ = on;
                if (!pictures_.empty()) forget_pictures(true, 0, 0);
                if (on)
                    for (std::vector<TermCell>& r : alt_cells_) std::ranges::fill(r, TermCell{});
                if (params_[i] == 1049 && !on) {
                    row_ = std::min(alt_saved_.row, rows_ - 1);
                    col_ = std::min(alt_saved_.col, cols_ - 1);
                    pen_ = alt_saved_.pen;
                    graphics_ = alt_saved_.graphics;
                }
                top_ = 0;
                bottom_ = rows_ - 1;
                wrap_next_ = false;
                break;
            case 2004: bracketed_paste_ = on; break;
            case 9:
            case 1000:
            case 1002:
            case 1003:
                if (on) mouse_mode_ = static_cast<u32>(params_[i]);
                else if (mouse_mode_ == static_cast<u32>(params_[i])) mouse_mode_ = 0;
                break;
            case 1006: mouse_sgr_ = on; break;
            case 1004: focus_events_ = on; break;
            case 2026:  // (synchronized output: the screen not drawn until it is done)
                if (on && !sync_since_ns_) sync_since_ns_ = now_ns();
                if (!on) sync_since_ns_ = 0;
                break;
            default: break;  // (blinking, other ways of telling the mouse: not done)
        }
    }
}

void Term::sgr() {
    // (A link is no colour: it goes on until OSC 8 ends it.)
    auto plain_pen = [&] {
        const u16 link = pen_.link;
        pen_ = TermCell{};
        pen_.link = link;
    };
    if (params_.empty()) return plain_pen();
    for (size_t i = 0; i < params_.size(); ++i) {
        if (sub_[i]) continue;
        const int p = params_[i] < 0 ? 0 : params_[i];
        // The parameters after this one: its sub-parameters (38:2::r:g:b), or the next ones (38;2;r;g;b).
        auto colour = [&](u32* into) {
            std::vector<int> rest;
            size_t j = i + 1;
            const bool colons = j < params_.size() && sub_[j];
            for (; j < params_.size() && (colons ? sub_[j] != 0 : true) && rest.size() < 6; ++j) rest.push_back(params_[j]);
            if (rest.empty()) return;
            if (rest[0] == 5 && rest.size() >= 2) {
                *into = kTermIndexed | static_cast<u32>(std::clamp(rest[1], 0, 255));
                i += colons ? rest.size() : 2;
            } else if (rest[0] == 2) {
                // 38;2;r;g;b, or 38:2:id:r:g:b (a colour space first), or 38:2:r:g:b.
                const size_t at = colons && rest.size() >= 5 ? rest.size() - 3 : 1;
                if (rest.size() < at + 3) return;
                auto v = [&](size_t k) { return static_cast<u32>(std::clamp(rest[k] < 0 ? 0 : rest[k], 0, 255)); };
                *into = kTermRgb | v(at) << 16 | v(at + 1) << 8 | v(at + 2);
                i += colons ? rest.size() : 4;
            }
        };
        if (p == 0) plain_pen();
        else if (p == 1) pen_.attr |= TermCell::kBold;
        else if (p == 2) pen_.attr |= TermCell::kDim;
        else if (p == 3) pen_.attr |= TermCell::kItalic;
        else if (p == 4 || p == 21) pen_.attr |= TermCell::kUnderline;
        else if (p == 7) pen_.attr |= TermCell::kInverse;
        else if (p == 8) pen_.attr |= TermCell::kHidden;
        else if (p == 9) pen_.attr |= TermCell::kStrike;
        else if (p == 22) pen_.attr &= static_cast<u16>(~(TermCell::kBold | TermCell::kDim));
        else if (p == 23) pen_.attr &= static_cast<u16>(~TermCell::kItalic);
        else if (p == 24) pen_.attr &= static_cast<u16>(~TermCell::kUnderline);
        else if (p == 27) pen_.attr &= static_cast<u16>(~TermCell::kInverse);
        else if (p == 28) pen_.attr &= static_cast<u16>(~TermCell::kHidden);
        else if (p == 29) pen_.attr &= static_cast<u16>(~TermCell::kStrike);
        else if (p >= 30 && p <= 37) pen_.fg = kTermIndexed | static_cast<u32>(p - 30);
        else if (p == 38) colour(&pen_.fg);
        else if (p == 39) pen_.fg = kTermDefault;
        else if (p >= 40 && p <= 47) pen_.bg = kTermIndexed | static_cast<u32>(p - 40);
        else if (p == 48) colour(&pen_.bg);
        else if (p == 49) pen_.bg = kTermDefault;
        else if (p == 58) {  // (an underline's own colour, which is not drawn: read, so that its numbers are not taken for attributes)
            u32 underline = 0;
            colour(&underline);
        }
        else if (p >= 90 && p <= 97) pen_.fg = kTermIndexed | static_cast<u32>(p - 90 + 8);
        else if (p >= 100 && p <= 107) pen_.bg = kTermIndexed | static_cast<u32>(p - 100 + 8);
    }
}

void Term::osc() {
    if (osc_over_) return;
    const size_t semi = osc_.find(';');
    const std::string what = osc_.substr(0, semi), text = semi == std::string::npos ? std::string() : osc_.substr(semi + 1);
    if (what == "133") {  // a shell's marks: A a prompt, B what is typed, C the output, D the end (D;code)
        if (!text.empty()) mark(static_cast<u8>(text[0]), text.size() > 1 && text[1] == ';' ? std::string_view(text).substr(2) : std::string_view());
    } else if (what == "8") {  // a link: 8;params;URI, and 8;; to end it
        const size_t s2 = text.find(';');
        if (s2 != std::string::npos) hyperlink(std::string_view(text).substr(0, s2), std::string_view(text).substr(s2 + 1));
    } else if (what == "52") {  // text for the clipboard: 52;which;base64 (never "?": the clipboard is not read to a program)
        const size_t s2 = text.find(';');
        const std::string_view data = s2 == std::string::npos ? std::string_view() : std::string_view(text).substr(s2 + 1);
        if (!data.empty() && data != "?") {
            std::string decoded = from_base64(data);
            if (decoded.size() <= kClipboardMost) {
                clipboard_ = std::move(decoded);
                clipboard_set_ = true;
            }
        }
    } else if (what == "9") {  // a notification (iTerm2's); ConEmu's 9;N;... (its progress and the rest) are not
        size_t d = 0;
        while (d < text.size() && std::isdigit(static_cast<unsigned char>(text[d]))) ++d;
        if (!text.empty() && !(d > 0 && d < text.size() && text[d] == ';') && !(d == text.size()) && notes_.size() < kNotesMost) notes_.push_back({{}, text});
    } else if (what == "777") {  // urxvt's: 777;notify;TITLE;BODY
        if (text.starts_with("notify;") && notes_.size() < kNotesMost) {
            const std::string rest = text.substr(7);
            const size_t s2 = rest.find(';');
            notes_.push_back({rest.substr(0, s2), s2 == std::string::npos ? std::string() : rest.substr(s2 + 1)});
        }
    } else if ((what == "10" || what == "11" || what == "12") && text == "?") {  // the colours asked: foreground, background, the cursor's
        reply_ += "\x1b]" + what + ";" + rgb_text(what == "10" ? colour_fg_ : what == "11" ? colour_bg_ : colour_cursor_) + (osc_bel_ ? "\x07" : "\x1b\\");
    } else if (what == "4") {  // 4;N;? (pairs of them): one of the 256 colours asked (one set is not: the theme's they stay)
        for (size_t at = 0; at < text.size();) {
            const size_t s1 = text.find(';', at);
            if (s1 == std::string::npos) break;
            const size_t s2 = text.find(';', s1 + 1);
            const std::string n = text.substr(at, s1 - at), spec = text.substr(s1 + 1, s2 == std::string::npos ? std::string::npos : s2 - s1 - 1);
            const int k = n.empty() || n.size() > 3 || !std::ranges::all_of(n, [](char c) { return c >= '0' && c <= '9'; }) ? -1 : std::stoi(n);
            if (spec == "?" && k >= 0 && k < 256) reply_ += "\x1b]4;" + n + ";" + rgb_text(palette_[k]) + (osc_bel_ ? "\x07" : "\x1b\\");
            if (s2 == std::string::npos) break;
            at = s2 + 1;
        }
    } else if (what == "0" || what == "2") {
        title_ = text;
    } else if (what == "7") {  // file://host/path, the shell's working directory
        std::string path = text;
        if (path.starts_with("file://")) {
            const size_t slash = path.find('/', 7);
            // (Another machine's folder, said by the shell of an ssh run in
            // this terminal: not this one's. The same name to its first dot,
            // as hostnames are written with or without their domain.)
            const std::string host = path.substr(7, slash == std::string::npos ? std::string::npos : slash - 7);
            auto first = [](std::string_view h) {
                std::string out(h.substr(0, h.find('.')));
                for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                return out;
            };
            if (!own_host_.empty() && !host.empty() && first(host) != "localhost" && first(host) != first(own_host_)) return;
            path = slash == std::string::npos ? std::string() : path.substr(slash);
        }
        const std::string decoded = percent_decoded(path);
        if (!decoded.empty()) cwd_ = decoded;
    }
}

TermCommand& Term::command_begin(u64 line) {
    TermCommand c;
    c.id = ++command_ids_;
    c.prompt = line;
    commands_.push_back(std::move(c));
    if (commands_.size() > std::max<size_t>(scrollback_, 1)) commands_.pop_front();
    return commands_.back();
}

void Term::forget_keys() {
    kitty_keys_[0].clear(), kitty_keys_[1].clear();
    modify_other_keys_ = 0;
    app_cursor_ = false;
}

// A mark of a shell's (OSC 133) at the cursor: A starts a command at its
// prompt (the one before it, if its output was marked and no end was, ends
// where this prompt is: a prompt drawn again after Ctrl+C); B, C and D mark
// the command started last, until its end. A full-screen program's screen
// has none.
void Term::mark(u8 kind, std::string_view rest) {
    // (A command's end: the keys as any shell expects them, whatever a
    // program that crashed had asked for, on the alternate screen too. A
    // shell that wants its own asks as it draws its prompt, after this.)
    if (kind == 'D' && !passed_) forget_keys();
    if (alt_) return;
    marked_ = true;
    const u64 here = lines_gone_ + history_.size() + row_;
    TermCommand* last = commands_.empty() ? nullptr : &commands_.back();
    switch (kind) {
        case 'A':
            if (last && last->prompt == here && last->output == ~0ull) return;  // (the same prompt drawn again)
            if (last && !last->ended && last->output != ~0ull) last->ended = true, last->end = here, last->ended_ns = clock_ns_ ? clock_ns_ : now_ns();
            command_begin(here);
            break;
        case 'B':
            // (A prompt drawn again on a cleared screen, Ctrl+L's, its A gone with what was there: from here.)
            if (!last || last->ended) last = &command_begin(here);
            last->input = wrap_next_ ? here + 1 : here;
            last->input_col = wrap_next_ ? 0 : std::min(col_, cols_ - 1);
            break;
        case 'C':
            if (!last || last->ended) return;
            last->output = here;
            last->began_ns = clock_ns_ ? clock_ns_ : now_ns();
            for (size_t at = 0; at < rest.size();) {  // (cmdline_url=, among what it says split by ';')
                const size_t end = std::min(rest.find(';', at), rest.size());
                if (const std::string_view p = rest.substr(at, end - at); p.starts_with("cmdline_url=")) last->line = percent_decoded(p.substr(12));
                at = end + 1;
            }
            break;
        case 'D': {
            if (!last || last->ended) return;
            last->ended = true;
            last->end = here;
            last->ended_ns = clock_ns_ ? clock_ns_ : now_ns();
            int code = 0;
            size_t d = 0;
            while (d < rest.size() && d < 9 && std::isdigit(static_cast<unsigned char>(rest[d]))) code = code * 10 + (rest[d++] - '0');
            last->exit = d > 0 ? code : -1;
            break;
        }
        default: return;  // (P and the rest: not marks of a command)
    }
    ++commands_gen_;
}

// OSC 8: the text written from here on is part of a link to `uri` (the
// same address with the same id= is the same link), until one with no
// address ends it.
void Term::hyperlink(std::string_view params, std::string_view uri) {
    if (uri.empty()) {
        pen_.link = 0;
        return;
    }
    std::string key;
    for (size_t at = 0; at <= params.size();) {  // (id=, among params split by ':')
        const size_t end = std::min(params.find(':', at), params.size());
        if (params.substr(at, end - at).starts_with("id=")) key = std::string(params.substr(at + 3, end - at - 3)) + '\n';
        at = end + 1;
    }
    key += uri;
    const auto it = link_ids_.find(key);
    if (it != link_ids_.end()) {
        pen_.link = it->second;
        return;
    }
    // (As many as can be numbered: the numbers no cell holds any more, gone
    // with the history or written over, are used again; with few of those,
    // those of the links last written longest ago.)
    if (links_.size() >= kLinksMost && links_free_.empty()) links_collect();
    if (!links_free_.empty()) {
        pen_.link = links_free_.back();
        links_free_.pop_back();
        links_[pen_.link - 1] = uri;
    } else {
        links_.emplace_back(uri);
        pen_.link = static_cast<u16>(links_.size());
    }
    link_ids_.emplace(std::move(key), pen_.link);
}

// Numbers to use again, at least kLinksBatch of them, as every cell there is
// must be looked at to find them: those no cell holds any more, and with
// fewer of those, those of the links whose last cell is the furthest back,
// which are plain text from then on.
void Term::links_collect() {
    std::vector<u64> held(links_.size() + 1, 0);  // (the last line each is on, counted from 1; 0: none)
    u64 at = 0;
    auto each_line = [&](auto&& what) {
        for (std::vector<TermCell>& l : history_) what(l);
        for (std::vector<TermCell>& l : cells_) what(l);
        for (std::vector<TermCell>& l : alt_cells_) what(l);
    };
    each_line([&](const std::vector<TermCell>& l) {
        ++at;
        for (const TermCell& c : l)
            if (c.link && c.link < held.size()) held[c.link] = at;
    });
    for (const u16 n : {pen_.link, saved_.pen.link, alt_saved_.pen.link})
        if (n < held.size()) held[n] = ~0ull;  // (written with still)
    const size_t none = static_cast<size_t>(std::count(held.begin() + 1, held.end(), u64{0}));
    if (none < kLinksBatch) {
        std::vector<u16> oldest;
        for (size_t n = 1; n < held.size(); ++n)
            if (held[n] && held[n] != ~0ull) oldest.push_back(static_cast<u16>(n));
        const size_t more = std::min(kLinksBatch - none, oldest.size());
        std::ranges::partial_sort(oldest, oldest.begin() + static_cast<std::ptrdiff_t>(more), {}, [&](u16 n) { return held[n]; });
        for (size_t k = 0; k < more; ++k) held[oldest[k]] = 0;
        each_line([&](std::vector<TermCell>& l) {
            for (TermCell& c : l)
                if (c.link && c.link < held.size() && !held[c.link]) c.link = 0;
        });
    }
    for (auto it = link_ids_.begin(); it != link_ids_.end();) {
        if (held[it->second]) {
            ++it;
            continue;
        }
        links_free_.push_back(it->second);
        links_[it->second - 1].clear();
        it = link_ids_.erase(it);
    }
}

const std::string& Term::link(u16 n) const {
    static const std::string none;
    return n > 0 && n <= links_.size() ? links_[n - 1] : none;
}

bool Term::take_clipboard(std::string* text) {
    if (!clipboard_set_) return false;
    clipboard_set_ = false;
    *text = std::move(clipboard_);
    clipboard_.clear();
    return true;
}

std::vector<TermNote> Term::take_notes() {
    std::vector<TermNote> out;
    out.swap(notes_);
    return out;
}

// ---------------------------------------------------------------- pictures

namespace {

// Bytes zlib compressed (kitty's o=z), no more than `most` of them out.
// A sixel picture's colour from DEC's hue (0 blue, 120 red, 240 green), lightness and saturation, in percent.
u32 from_hls(int h, int l, int s) {
    const double hue = std::fmod((h + 240) % 360, 360.0) / 360.0, light = std::clamp(l, 0, 100) / 100.0, sat = std::clamp(s, 0, 100) / 100.0;
    auto part = [](double p, double q, double t) {
        if (t < 0) t += 1;
        if (t > 1) t -= 1;
        if (t < 1.0 / 6) return p + (q - p) * 6 * t;
        if (t < 0.5) return q;
        if (t < 2.0 / 3) return p + (q - p) * (2.0 / 3 - t) * 6;
        return p;
    };
    double r = light, g = light, b = light;
    if (sat > 0) {
        const double q = light < 0.5 ? light * (1 + sat) : light + sat - light * sat, p = 2 * light - q;
        r = part(p, q, hue + 1.0 / 3), g = part(p, q, hue), b = part(p, q, hue - 1.0 / 3);
    }
    auto v = [](double x) { return static_cast<u32>(std::lround(std::clamp(x, 0.0, 1.0) * 255)); };
    return v(r) | v(g) << 8 | v(b) << 16 | 0xFF000000u;
}

}  // namespace

// A device control string: a sixel picture ("P1;P2;P3 q" and its data) is
// read and put at the cursor; the rest is passed over.
void Term::dcs() {
    // Inside tmux: what a program in it said with tmux's passthrough (DCS
    // tmux; ... ST, each ESC in it doubled, tmux's allow-passthrough on). An
    // OSC string there (a shell's marks, a link, the clipboard, a
    // notification) is read as if it had come itself; nothing else is (a
    // picture would not be where tmux's screen has its place).
    if (dcs_.starts_with("tmux;")) {
        std::string inner;
        for (size_t i = 5; i < dcs_.size(); ++i) {
            if (dcs_[i] == '\x1b' && i + 1 < dcs_.size() && dcs_[i + 1] == '\x1b') ++i;
            inner += dcs_[i];
        }
        if (inner.starts_with("\x1b]") && inner.size() < kOsc52Most + 16) {
            passed_ = true;
            feed(inner);
            passed_ = false;
            if (state_ != kGround) state_ = kGround;  // (an OSC that did not end: dropped)
        }
        return;
    }
    size_t q = 0;
    while (q < dcs_.size() && ((dcs_[q] >= '0' && dcs_[q] <= '9') || dcs_[q] == ';')) ++q;
    if (q < dcs_.size() && dcs_[q] == 'q') sixel(std::string_view(dcs_).substr(q + 1));
}

// An application program command: kitty's pictures ("G" keys ";" data).
void Term::apc() {
    if (dcs_.empty() || dcs_[0] != 'G') return;
    const size_t semi = dcs_.find(';');
    kitty(std::string_view(dcs_).substr(1, semi == std::string::npos ? std::string::npos : semi - 1), semi == std::string::npos ? std::string() : dcs_.substr(semi + 1));
}

// Sixel: bands of six rows of pixels, a character a column of six (its
// bits, from the top), in the colour chosen (#n, or #n;2;r;g;b to set it,
// in percent; #n;1;h;l;s in DEC's hue, lightness and saturation); "!n" the
// next n times, "$" back to the band's start, "-" the next band. Pixels no
// character set are clear.
void Term::sixel(std::string_view d) {
    static const u8 kVt340[16][3] = {{0, 0, 0},    {20, 20, 80}, {80, 13, 13}, {20, 80, 20}, {80, 20, 80}, {20, 80, 80}, {80, 80, 20}, {53, 53, 53},
                                     {26, 26, 26}, {33, 33, 60}, {60, 26, 26}, {33, 60, 33}, {60, 33, 60}, {33, 60, 60}, {60, 60, 33}, {80, 80, 80}};
    u32 palette[256];
    for (u32 k = 0; k < 256; ++k) {
        const u8* c = kVt340[k % 16];
        auto v = [](u8 pc) { return static_cast<u32>(pc * 255 / 100); };
        palette[k] = v(c[0]) | v(c[1]) << 8 | v(c[2]) << 16 | 0xFF000000u;
    }
    u32 w = 0, h = 0, stride = 0, rows_had = 0;  // (its pixels so far: rows_had of stride)
    std::vector<u32> px;
    auto room = [&](u32 x, u32 y) {  // (the picture made big enough for (x, y))
        if (x >= kPictureSideMost || y >= kPictureSideMost) return false;
        if (x >= stride || y >= rows_had) {
            const u32 s2 = x >= stride ? std::min(std::max(x + 1, stride * 2), kPictureSideMost) : stride;
            const u32 r2 = y >= rows_had ? std::min(std::max(y + 1, rows_had * 2), kPictureSideMost) : rows_had;
            std::vector<u32> bigger(static_cast<size_t>(s2) * r2, 0);
            for (u32 r = 0; r < rows_had; ++r) std::copy_n(px.data() + static_cast<size_t>(r) * stride, stride, bigger.data() + static_cast<size_t>(r) * s2);
            px.swap(bigger);
            stride = s2, rows_had = r2;
        }
        return true;
    };
    u32 x = 0, y = 0, colour = 0;
    size_t at = 0;
    auto number = [&](int otherwise) {
        if (at >= d.size() || d[at] < '0' || d[at] > '9') return otherwise;
        int n = 0;
        while (at < d.size() && d[at] >= '0' && d[at] <= '9') n = std::min(n * 10 + (d[at++] - '0'), 1000000);
        return n;
    };
    auto numbers = [&](int* out, int most) {  // (n;n;n...: how many)
        int k = 0;
        for (;;) {
            const int n = number(0);
            if (k < most) out[k++] = n;
            if (at < d.size() && d[at] == ';') ++at;
            else break;
        }
        return k;
    };
    while (at < d.size()) {
        const char c = d[at++];
        if (c == '"') {  // the size it says it has
            int ra[4] = {};
            if (numbers(ra, 4) == 4 && ra[2] > 0 && ra[3] > 0) {
                w = std::max(w, std::min<u32>(static_cast<u32>(ra[2]), kPictureSideMost));
                h = std::max(h, std::min<u32>(static_cast<u32>(ra[3]), kPictureSideMost));
            }
        } else if (c == '#') {
            int cd[5] = {};
            const int k = numbers(cd, 5);
            colour = static_cast<u32>(cd[0]) % 256;
            if (k == 5 && cd[1] == 2) {
                auto v = [](int pc) { return static_cast<u32>(std::clamp(pc, 0, 100) * 255 / 100); };
                palette[colour] = v(cd[2]) | v(cd[3]) << 8 | v(cd[4]) << 16 | 0xFF000000u;
            } else if (k == 5 && cd[1] == 1) {
                palette[colour] = from_hls(cd[2], cd[3], cd[4]);
            }
        } else if (c == '$') {
            x = 0;
        } else if (c == '-') {
            x = 0;
            y += 6;
        } else if (c == '!' || (c >= '?' && c <= '~')) {
            u32 times = 1;
            u8 bits = static_cast<u8>(c - '?');
            if (c == '!') {
                times = static_cast<u32>(std::max(1, number(1)));
                if (at >= d.size() || d[at] < '?' || d[at] > '~') continue;
                bits = static_cast<u8>(d[at++] - '?');
            }
            times = std::min(times, kPictureSideMost - std::min(x, kPictureSideMost));
            if (bits && times && room(x + times - 1, y + 5)) {
                const u32 rgba = palette[colour];
                for (u32 b = 0; b < 6; ++b)
                    if (bits >> b & 1) std::fill_n(px.data() + static_cast<size_t>(y + b) * stride + x, times, rgba);
            }
            x += times;
            w = std::max(w, std::min(x, kPictureSideMost));
            if (bits) h = std::max(h, std::min(y + static_cast<u32>(std::bit_width(bits)), kPictureSideMost));  // (to the lowest pixel set)
        }
    }
    if (!w || !h) return;
    auto rgba = std::make_shared<std::vector<u8>>(static_cast<size_t>(w) * h * 4, 0);
    for (u32 r = 0; r < h && r < rows_had; ++r)
        for (u32 k = 0; k < w && k < stride; ++k) {
            const u32 v = px[static_cast<size_t>(r) * stride + k];
            std::memcpy(rgba->data() + (static_cast<size_t>(r) * w + k) * 4, &v, 4);  // (its alpha whole or none: already multiplied)
        }
    TermPicture p;
    p.rgba = std::move(rgba);
    p.w = w, p.h = h;
    place(std::move(p), true, false);
}

// A picture put at the cursor (its cells counted from its size, unless
// set), the oldest going when there are too many. The cursor, if it moves:
// for sixel, to the row under the picture, at the column it started in; for
// kitty, to the cell after it on its last row.
void Term::place(TermPicture p, bool move_cursor, bool kitty_cursor) {
    if (!p.cols) p.cols = std::max(1u, (p.w + p.off_x + cell_w_ - 1) / cell_w_);
    if (!p.rows) p.rows = std::max(1u, (p.h + p.off_y + cell_h_ - 1) / cell_h_);
    p.serial = next_serial_++;
    p.alt = alt_;
    p.col = std::min(col_, cols_ - 1);
    p.line = alt_ ? row_ : lines_gone_ + history_.size() + row_;
    if (p.placement)  // (kitty's: the same image and placement again is a move)
        std::erase_if(pictures_, [&](const TermPicture& q) { return q.image == p.image && q.placement == p.placement; });
    const u32 col = p.col, rows = p.rows, cols = p.cols;
    pictures_.push_back(std::move(p));
    // (The oldest go first, past so many pictures or so many bytes of them:
    // one put there twice shares its pixels, which count once. The one just
    // put there stays whatever its size.)
    size_t keep = pictures_.size() - 1, bytes = 0;
    std::set<const void*> counted;
    for (size_t k = pictures_.size(); k-- > 0; keep = k) {
        const TermPicture& q = pictures_[k];
        if (q.rgba && counted.insert(q.rgba.get()).second) bytes += q.rgba->size();
        if (k + 1 < pictures_.size() && (bytes > kPictureBytesMost || pictures_.size() - k > kPicturesMost)) break;
    }
    pictures_.erase(pictures_.begin(), pictures_.begin() + static_cast<std::ptrdiff_t>(keep));
    ++pictures_gen_;
    if (!move_cursor) return;
    for (u32 k = 1; k < rows; ++k) index();  // (scrolling: the picture goes up with the text)
    if (kitty_cursor) {
        col_ = std::min(col + cols, cols_ - 1);
    } else {
        index();
        col_ = col;
    }
    wrap_next_ = false;
}

// Kitty's graphics protocol: keys ("a=T,f=100,i=2,m=1": what to do, the
// data's form, the image's number, more to come) and the data, base64.
// Images are sent (a=t), put on the screen (a=p), both (a=T), taken away
// (a=d), or asked about (a=q); in parts (m=1 on all but the last); as RGB
// (f=24), RGBA (f=32) or PNG (f=100), zlib compressed (o=z) or not; only
// within the escape codes (t=d). The program is told how it went when it
// gave a number (i or I), unless it asked not to be (q).
void Term::kitty(std::string_view control, std::string payload) {
    auto keys_of = [](std::string_view c) {
        std::map<char, std::string> k;
        for (size_t at = 0; at < c.size();) {
            const size_t comma = std::min(c.find(',', at), c.size());
            const std::string_view kv = c.substr(at, comma - at);
            if (kv.size() >= 2 && kv[1] == '=') k[kv[0]] = std::string(kv.substr(2));
            at = comma + 1;
        }
        return k;
    };
    std::map<char, std::string> keys = keys_of(control);
    // In parts: the first part's keys stand for all of them. A command that
    // says what it does is no part of the one under way, which was cut off
    // (its program ended): that one is dropped. (But an animation's frames,
    // whose parts each say so, as the protocol has it.)
    if (!kitty_control_.empty() && !keys['a'].empty() && !(keys['a'] == "f" && keys_of(kitty_control_)['a'] == "f")) kitty_control_.clear(), kitty_payload_.clear();
    if (!kitty_control_.empty()) {
        if (kitty_payload_.size() + payload.size() <= kStringMost) kitty_payload_ += payload;
        if (keys['m'] == "1") return;
        keys = keys_of(kitty_control_);
        payload = std::move(kitty_payload_);
        kitty_control_.clear(), kitty_payload_.clear();
    } else if (keys['m'] == "1") {
        kitty_control_ = control.empty() ? std::string("a=t") : std::string(control);
        kitty_payload_ = std::move(payload);
        return;
    }
    auto num = [&](char k, u32 otherwise = 0) -> u32 {
        const auto it = keys.find(k);
        return it == keys.end() || it->second.empty() ? otherwise : static_cast<u32>(std::strtoul(it->second.c_str(), nullptr, 10));
    };
    auto ch = [&](char k, char otherwise) {
        const auto it = keys.find(k);
        return it == keys.end() || it->second.empty() ? otherwise : it->second[0];
    };
    const char action = ch('a', 't');
    u32 id = num('i');
    const u32 number = num('I'), placement = num('p'), quiet = num('q');
    auto tell = [&](const std::string& what) {
        const bool ok = what == "OK";
        if ((!id && !number) || quiet >= (ok ? 1u : 2u)) return;
        std::string r = "\x1b_G";
        if (id) r += "i=" + std::to_string(id);
        if (number) r += std::string(id ? "," : "") + "I=" + std::to_string(number);
        if (placement) r += ",p=" + std::to_string(placement);
        reply_ += r + ";" + what + "\x1b\\";
    };
    if (action == 'd') {  // taken away: all of them (a, A), or one image's (i, I)
        const char what = ch('d', 'a');
        const size_t had = pictures_.size();
        if (what == 'i' || what == 'I') {
            std::erase_if(pictures_, [&](const TermPicture& p) { return p.image == id && (!placement || p.placement == placement); });
            if (what == 'I' && !placement) kitty_images_.erase(id);
        } else {
            std::erase_if(pictures_, [&](const TermPicture& p) { return p.image != 0 && p.alt == alt_; });
            if (what == 'A') kitty_images_.clear();
        }
        if (pictures_.size() != had) ++pictures_gen_;
        return;
    }
    KittyImage img;
    if (action == 'p') {
        const auto it = kitty_images_.find(id);
        if (it == kitty_images_.end()) return tell("ENOENT:no such image");
        img = it->second;
    } else {
        if (ch('t', 'd') != 'd') return tell("EINVAL:only data sent in the escape codes is taken");
        const u32 f = num('f', 32), w = num('s'), h = num('v');
        // (The format and the size before the data: compressed, it is let
        // grow to what the size needs and no more, and a size past the
        // most a picture may be once let it grow to gigabytes.)
        if (f != 24 && f != 32 && f != 100) return tell("EINVAL:no such format");
        if (f != 100 && (!w || !h || w > kPictureSideMost || h > kPictureSideMost)) return tell("ENODATA:not enough data for its size");
        std::string data = from_base64(payload);
        if (ch('o', 0) == 'z') {
            std::string raw;
            const size_t most = f == 100 ? kStringMost : static_cast<size_t>(w) * h * (f / 8);
            if (inflate_to(data, Packed::kZlib, most, &raw) != Unpacked::kWhole) return tell("EINVAL:the data would not decompress");
            data = std::move(raw);
        }
        auto rgba = std::make_shared<std::vector<u8>>();
        if (f == 100) {
            if (!g_picture_reader || !g_picture_reader(data, rgba.get(), &img.w, &img.h)) return tell("EBADPNG:the picture could not be read");
        } else {
            const size_t bpp = f / 8;
            if (data.size() < static_cast<size_t>(w) * h * bpp) return tell("ENODATA:not enough data for its size");
            img.w = w, img.h = h;
            rgba->resize(static_cast<size_t>(w) * h * 4);
            const u8* in = reinterpret_cast<const u8*>(data.data());
            u8* out = rgba->data();
            for (size_t k = 0, n = static_cast<size_t>(w) * h; k < n; ++k, in += bpp, out += 4) {
                const u32 a = bpp == 4 ? in[3] : 255;
                out[0] = static_cast<u8>(in[0] * a / 255), out[1] = static_cast<u8>(in[1] * a / 255), out[2] = static_cast<u8>(in[2] * a / 255), out[3] = static_cast<u8>(a);
            }
        }
        if (action == 'q') return tell("OK");
        img.rgba = std::move(rgba);
        if (!id && number) {  // (a number of the program's: the terminal's own for it)
            id = 0x80000000u;
            while (kitty_images_.contains(id)) ++id;
        }
        if (id) {
            kitty_images_[id] = img;
            // (The least used go when they come to more than is kept.)
            size_t bytes = 0;
            for (const auto& [k, v] : kitty_images_) bytes += v.rgba ? v.rgba->size() : 0;
            while (bytes > kKittyBytesMost && kitty_images_.size() > 1) {
                auto oldest = kitty_images_.begin();
                for (auto it = kitty_images_.begin(); it != kitty_images_.end(); ++it)
                    if (it->first != id && (oldest->first == id || it->second.used < oldest->second.used)) oldest = it;
                bytes -= oldest->second.rgba ? oldest->second.rgba->size() : 0;
                kitty_images_.erase(oldest);
            }
        }
        if (action != 'T') return tell("OK");
    }
    if (id)
        if (auto it = kitty_images_.find(id); it != kitty_images_.end()) it->second.used = ++kitty_used_;
    TermPicture p;
    p.rgba = img.rgba;
    p.w = img.w, p.h = img.h;
    p.image = id, p.placement = placement;
    p.off_x = std::min(num('X'), cell_w_ - 1), p.off_y = std::min(num('Y'), cell_h_ - 1);
    // (No more cells than a picture has pixels at most: asked for four
    // billion rows, the cursor was moved down them one at a time.)
    const u32 c = std::min(num('c'), kPictureSideMost), r = std::min(num('r'), kPictureSideMost);
    if (c || r) {  // the cells it fills (one given: the other as its shape has it)
        p.fit = true;
        auto cells = [](double n) { return static_cast<u32>(std::clamp<long>(std::lround(n), 1, kPictureSideMost)); };
        p.cols = c ? c : cells(static_cast<double>(r) * cell_h_ * img.w / std::max(1u, img.h) / cell_w_);
        p.rows = r ? r : cells(static_cast<double>(c) * cell_w_ * img.h / std::max(1u, img.w) / cell_h_);
    }
    place(std::move(p), num('C') != 1, true);
    tell("OK");
}

// ---------------------------------------------------------------- text

std::string Term::line_text(const TermCell* cells, u32 n) {
    std::string out;
    size_t keep = 0;
    for (u32 c = 0; c < n; ++c) {
        if (cells[c].attr & TermCell::kWideTail) continue;
        const u32 cp = cells[c].cp;
        term_append_utf8(&out, cp);  // (with the marks that go with it)
        if (cp != ' ') keep = out.size();
    }
    out.resize(keep);
    return out;
}

std::string Term::paste_safe(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size();) {
        const u8 b = static_cast<u8>(text[i]);
        if (b < 0x80) {  // (C0 and DEL: only tab, line feed and carriage return)
            if ((b >= 0x20 && b != 0x7F) || b == '\t' || b == '\n' || b == '\r') out += static_cast<char>(b);
            ++i;
            continue;
        }
        const Decoded d = decode_utf8(reinterpret_cast<const u8*>(text.data()) + i, text.size() - i);
        if (d.len == 1 ? b <= 0x9F : d.cp >= 0x80 && d.cp <= 0x9F) {  // (C1: CSI, OSC, ST ... as one byte or as UTF-8)
            i += d.len;
            continue;
        }
        out.append(text, i, d.len);
        i += d.len;
    }
    return out;
}

bool Term::at_empty_prompt() const {
    if (alt_ || commands_.empty()) return false;
    const TermCommand& c = commands_.back();
    if (c.input == ~0ull || c.output != ~0ull || c.ended) return false;
    if (c.input != lines_gone() + history() + cursor_row() || c.input_col != cursor_col()) return false;
    const u32 cp = at(cursor_row(), cursor_col()).cp;
    return cp == 0 || cp == ' ';
}

std::string Term::row_text(u32 row) const { return line_text(screen()[row].data(), cols_); }
std::string Term::row_text(u32 row, u32 cols) const { return line_text(screen()[row].data(), std::min(cols, cols_)); }

}  // namespace blit
