#include "keptoutput.hpp"

#include <algorithm>

namespace blit {

namespace {

constexpr size_t kPieceMost = 64u << 10;
constexpr u64 kPieceNs = 50'000'000ull;  // (what comes within this of a piece's start is part of it: a command's time is known this well)

void colour(std::string* s, u32 c, bool back) {
    if (c == kTermDefault) return;
    const u32 v = c & 0xFFFFFF;
    if (c & kTermRgb)
        *s += (back ? ";48;2;" : ";38;2;") + std::to_string(v >> 16) + ";" + std::to_string((v >> 8) & 255) + ";" + std::to_string(v & 255);
    else
        *s += (back ? ";48;5;" : ";38;5;") + std::to_string(v & 255);
}

constexpr u16 kDrawn = TermCell::kBold | TermCell::kDim | TermCell::kItalic | TermCell::kUnderline | TermCell::kInverse | TermCell::kHidden | TermCell::kStrike;

// The pen's colours and attributes set whole.
std::string sgr(const TermCell& c) {
    std::string s = "\x1b[0";
    static constexpr std::pair<u16, int> kCodes[] = {{TermCell::kBold, 1},    {TermCell::kDim, 2},    {TermCell::kItalic, 3}, {TermCell::kUnderline, 4},
                                                     {TermCell::kInverse, 7}, {TermCell::kHidden, 8}, {TermCell::kStrike, 9}};
    for (const auto& [bit, code] : kCodes)
        if (c.attr & bit) s += ";" + std::to_string(code);
    colour(&s, c.fg, false);
    colour(&s, c.bg, true);
    return s + "m";
}

bool same_pen(const TermCell& a, const TermCell& b) { return a.fg == b.fg && a.bg == b.bg && ((a.attr ^ b.attr) & kDrawn) == 0; }

}  // namespace

std::string term_screen_bytes(const Term& t) {
    std::string s;
    // (How its keys are asked for, on each screen: a program that leaves the
    // alternate one finds the main one's as they were.)
    auto keys = [&](bool alt) {
        for (const u32 flags : t.kitty_keys_stack(alt)) s += "\x1b[>" + std::to_string(flags) + "u";
    };
    keys(false);
    if (t.alt_screen()) s += "\x1b[?1049h", keys(true);
    s += "\x1b[H";
    TermCell pen;
    u16 link = 0;
    const u32 cols = t.cols();
    for (u32 r = 0; r < t.rows(); ++r) {
        const bool goes_on = (t.at(r, cols - 1).attr & TermCell::kWrapped) != 0 && r + 1 < t.rows();
        u32 n = cols;
        // (The blanks a line ends with, but those of a line that goes on
        // into the next: written, so that it wraps as it did.)
        while (!goes_on && n > 0 && t.at(r, n - 1).cp == ' ' && same_pen(t.at(r, n - 1), TermCell{}) && !t.at(r, n - 1).link) --n;
        for (u32 c = 0; c < n; ++c) {
            const TermCell& cell = t.at(r, c);
            if (cell.attr & (TermCell::kWideTail | TermCell::kPad)) continue;  // (a wide character's other half, or the place left where one did not fit: made again by it)
            if (!same_pen(cell, pen)) s += sgr(cell), pen = cell;
            if (cell.link != link) {
                link = cell.link;
                s += "\x1b]8;;" + t.link(link) + "\x1b\\";
            }
            term_append_utf8(&s, cell.cp ? cell.cp : u32{' '});
        }
        if (!goes_on && r + 1 < t.rows()) {
            if (!same_pen(pen, TermCell{})) s += "\x1b[0m", pen = {};  // (a new line's blanks take no colour)
            s += "\r\n";
        }
    }
    if (link) s += "\x1b]8;;\x1b\\";
    s += "\x1b[" + std::to_string(t.cursor_row() + 1) + ";" + std::to_string(t.cursor_col() + 1) + "H" + sgr(t.pen());
    if (!t.title().empty()) s += "\x1b]2;" + t.title() + "\x1b\\";
    if (!t.cwd().empty()) {
        s += "\x1b]7;file://";
        for (const char c : t.cwd()) {
            if (c == '%') s += "%25";
            else s += c;
        }
        s += "\x1b\\";
    }
    auto mode = [&](bool on, const char* seq) {
        if (on) s += seq;
    };
    mode(!t.cursor_visible(), "\x1b[?25l");
    mode(t.app_cursor_keys(), "\x1b[?1h");
    mode(t.bracketed_paste(), "\x1b[?2004h");
    mode(t.focus_events(), "\x1b[?1004h");
    if (t.mouse_mode()) s += "\x1b[?" + std::to_string(t.mouse_mode()) + "h";
    mode(t.mouse_sgr(), "\x1b[?1006h");
    if (t.cursor_shape()) s += "\x1b[" + std::to_string(t.cursor_shape()) + " q";
    if (t.modify_other_keys()) s += "\x1b[>4;" + std::to_string(t.modify_other_keys()) + "m";
    return s;
}

KeptOutput::KeptOutput(u32 cols, u32 rows, size_t most) : before_(cols, rows, 0), most_(most) {}

void KeptOutput::wrote(std::string_view b, u64 at_ns) {
    while (!b.empty()) {
        if (pieces_.empty() || pieces_.back().cols || pieces_.back().bytes.size() >= kPieceMost || at_ns - pieces_.back().at_ns > kPieceNs)
            pieces_.push_back({at_ns, 0, 0, {}});
        std::string& into = pieces_.back().bytes;
        const size_t n = std::min(b.size(), kPieceMost - into.size());
        into.append(b.substr(0, n));
        bytes_ += n;
        b.remove_prefix(n);
    }
    trim();
}

void KeptOutput::resized(u32 cols, u32 rows, u64 at_ns) {
    if (!cols || !rows) return;
    if (!pieces_.empty() && pieces_.back().cols) {  // (nothing written between: only the last counts)
        pieces_.back() = {at_ns, cols, rows, {}};
        return;
    }
    pieces_.push_back({at_ns, cols, rows, {}});
}

// The oldest let go of, onto the screen it leaves; what is kept starts at a
// line's start, not in the middle of an escape sequence or a character
// (where there is one: a program that writes no line's end for long is cut
// where it is, and its next line is right again).
void KeptOutput::trim() {
    while (bytes_ > most_ && pieces_.size() > 1) {
        KeptPiece p = std::move(pieces_.front());
        pieces_.pop_front();
        any_before_ = true;
        if (p.cols) {
            before_.resize(p.cols, p.rows);
            continue;
        }
        bytes_ -= p.bytes.size();
        before_.feed(p.bytes);
        if (!p.bytes.ends_with('\n') && !pieces_.front().cols) {
            std::string& next = pieces_.front().bytes;
            if (const size_t nl = next.find('\n'); nl != std::string::npos) {
                before_.feed(std::string_view(next).substr(0, nl + 1));
                next.erase(0, nl + 1);
                bytes_ -= nl + 1;
            }
        }
        // (What it would have asked, answered or told is not for anyone now.)
        std::string gone;
        (void)before_.take_reply();
        (void)before_.take_clipboard(&gone);
        (void)before_.take_notes();
    }
}

std::vector<KeptPiece> KeptOutput::all() const {
    const u64 from = pieces_.empty() ? 0 : pieces_.front().at_ns;
    std::vector<KeptPiece> out = {{from, before_.cols(), before_.rows(), {}}};
    if (any_before_) out.push_back({from, 0, 0, term_screen_bytes(before_)});
    out.insert(out.end(), pieces_.begin(), pieces_.end());
    return out;
}

}  // namespace blit
