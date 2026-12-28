#pragma once
// A terminal: the screen a program running under a pseudo-terminal draws
// on, as an xterm draws it. Bytes from the program go in (feed); what is on
// the screen, the lines scrolled off its top, the cursor and the modes the
// program has set come out. Nothing here knows about windows or processes
// (appterm.cpp shows it, and runs the program).
//
// What it understands: UTF-8 text with wide characters, the C0 controls,
// the escape and CSI sequences xterm-compatible programs use (cursor
// movement, erasing, inserting and deleting, scrolling regions, colours
// in 16, 256 and 24 bits, bold, italic, underline, inverse), the
// alternate screen, bracketed paste, application cursor keys, DEC's
// line-drawing characters, window titles and the working directory (OSC 0,
// 2 and 7), the modes in which a program asks for the mouse (9, 1000,
// 1002, 1003, and 1006 for how it is told), and pictures: sixel, and the
// kitty graphics protocol. Its lines are kept as the program wrote them: a
// change of width wraps them again. And what a shell or a program says of
// itself: where its prompts, commands and their output are and how each
// command ended (OSC 133, from blit's shell integration or a shell's own),
// links on its text (OSC 8), text for the clipboard (OSC 52, written, never
// read) and notifications (OSC 9 and 777); those inside tmux's passthrough
// (DCS tmux; ... ST) too.
#include <algorithm>
#include <deque>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// A colour: the default, one of 256, or red-green-blue.
inline constexpr u32 kTermDefault = 0;
inline constexpr u32 kTermIndexed = 1u << 24;  // | index (0-255)
inline constexpr u32 kTermRgb = 2u << 24;      // | 0xRRGGBB

// A cell's character is the low 21 bits of its cp; above them, the number
// of the cluster it heads (term_cluster), 0 for none: the marks and joiners
// of no width that came after it (an accent, as a Mac's file names have
// them; a variation selector; a skin tone; a zero width joiner).
inline constexpr u32 kTermCpMask = 0x1FFFFF;
inline constexpr u32 kTermClusterShift = 21;

struct TermCell {
    u32 cp = ' ';
    u32 fg = kTermDefault, bg = kTermDefault;
    u16 attr = 0;
    enum : u16 {
        kBold = 1,
        kDim = 2,
        kItalic = 4,
        kUnderline = 8,
        kInverse = 16,
        kHidden = 32,
        kStrike = 64,
        kWide = 128,      // the left half of a character two columns wide
        kWideTail = 256,  // and its right half (no character of its own)
        kWrapped = 512,   // (a row's last cell) the line went on into the next row: one line, not two
        kPad = 1024,      // (a row's last cell) left blank where a wide character did not fit: not part of the line
        kMark = 7 * 2048,  // (three bits) lit by blit, not by the program: 1 to 6, one of six colours behind it (mark_line)
    };
    static constexpr u32 kMarkShift = 11;
    u32 mark() const { return (attr & kMark) >> kMarkShift; }
    u16 link = 0;  // the link it is part of (OSC 8): Term::link's number, 0 none (it fits where the cell had padding)
    bool operator==(const TermCell&) const = default;
};

// A command a shell ran, as its marks (OSC 133) say: where its prompt
// starts (A), where what was typed starts (B), its output's first line (C),
// and where it ended (D), with its exit code. Lines are counted as a
// picture's are, from the first the terminal ever had; ~0: not marked.
struct TermCommand {
    u64 id = 0;  // its own number, which stays as lines and commands go
    u64 prompt = 0;
    u64 input = ~0ull;
    u32 input_col = 0;
    u64 output = ~0ull;
    u64 end = ~0ull;
    int exit = -1;  // (D's code; -1 when it gave none)
    bool ended = false;
    u64 began_ns = 0, ended_ns = 0;  // when C and D came, in now_ns()'s time (0: they did not)
    std::string line;  // what was typed, where the shell says it (C's cmdline_url=, as fish 4 and blit's integration do; else "": term_command_line reads it off the screen)
    // How long it ran, as its marks came (0: not known, or still running).
    u64 took_ns() const { return began_ns && ended_ns > began_ns ? ended_ns - began_ns : 0; }
    u64 last() const {  // its last line marked
        u64 l = prompt;
        for (const u64 x : {input, output, end})
            if (x != ~0ull) l = std::max(l, x);
        return l;
    }
};

// A notification a program asked for (OSC 9's text, OSC 777's title and text).
struct TermNote {
    std::string title, body;
};

// A picture a program put on the screen (sixel, or kitty's protocol): its
// pixels, and the cell its top left is in, on a line counted from the first
// the terminal ever had (so that it goes up with the text as it scrolls).
struct TermPicture {
    u64 serial = 0;  // its own number: a new one for each picture put there
    std::shared_ptr<const std::vector<u8>> rgba;  // w * h pixels, colours multiplied by alpha
    u32 w = 0, h = 0;
    u64 line = 0;            // (on the alternate screen: its row)
    u32 col = 0;
    u32 cols = 0, rows = 0;  // the cells it covers
    bool fit = false;        // drawn to fill those cells (kitty's c and r), not at its own size
    u32 off_x = 0, off_y = 0;  // pixels into its first cell (kitty's X and Y)
    bool alt = false;        // on the alternate screen
    u32 image = 0, placement = 0;  // kitty's numbers for it
};

class Term {
public:
    // What reads a PNG (kitty's f=100) into pixels, colours multiplied by
    // alpha; set by whoever has a reader (none: such a picture is refused).
    using PictureReader = bool (*)(std::string_view bytes, std::vector<u8>* rgba, u32* w, u32* h);
    static void set_picture_reader(PictureReader r);
    explicit Term(u32 cols = 80, u32 rows = 24, size_t scrollback = 10000);
    // How many lines the history keeps (the oldest beyond that go now).
    void set_scrollback(size_t lines);

    void resize(u32 cols, u32 rows);
    // A cell's size in pixels, as it is drawn: what a picture's size is
    // counted in, and what a program that asks is told.
    void set_cell_px(u32 w, u32 h) { cell_w_ = std::max(w, 1u), cell_h_ = std::max(h, 1u); }
    u32 cell_w() const { return cell_w_; }
    u32 cell_h() const { return cell_h_; }
    void feed(std::string_view bytes);
    // What the terminal says back to the program (answers to its questions:
    // where the cursor is, what kind of terminal this is), taken once.
    std::string take_reply();

    u32 cols() const { return cols_; }
    u32 rows() const { return rows_; }
    // The screen, row 0 at the top.
    const TermCell& at(u32 row, u32 col) const { return screen()[row][col]; }
    // The lines scrolled off its top, the oldest first (none on the alternate screen).
    size_t history() const { return alt_ ? 0 : history_.size(); }
    const std::vector<TermCell>& history_line(size_t i) const { return history_[i]; }
    void clear_history();
    // The text of a line, counted from the first there ever was (lines_gone()
    // the oldest kept), lit in one of six colours (1 to 6; 0: not lit). None
    // on the alternate screen.
    void mark_line(u64 line, u32 mark);
    // The pictures on the screen and in the history, oldest first; how many
    // lines have gone off the top of the history (a picture's line, less
    // this, is its row in the history and the screen together); and a count
    // that changes whenever a picture comes or goes.
    const std::vector<TermPicture>& pictures() const { return pictures_; }
    u64 lines_gone() const { return lines_gone_; }
    u64 pictures_generation() const { return pictures_gen_; }

    u32 cursor_row() const { return row_; }
    u32 cursor_col() const { return std::min(col_, cols_ - 1); }
    bool cursor_visible() const { return cursor_visible_; }
    bool alt_screen() const { return alt_; }
    bool app_cursor_keys() const { return app_cursor_; }
    bool bracketed_paste() const { return bracketed_paste_; }
    // The mouse, as the program asked for it: 0 not at all; 9 presses; 1000
    // presses and releases; 1002 and moves while a button is held; 1003 and
    // every move. And whether it is told in SGR's form (1006) or X10's.
    u32 mouse_mode() const { return mouse_mode_; }
    bool mouse_sgr() const { return mouse_sgr_; }
    // Focus events asked for (1004): told CSI I and CSI O as the keyboard
    // comes and goes. Synchronized output (2026): while it is set the screen
    // is mid-change, and not drawn (for no more than a moment: whoever draws
    // it decides); since when, in now_ns()'s time (0: not set).
    bool focus_events() const { return focus_events_; }
    u64 synchronized_since() const { return sync_since_ns_; }
    // The cursor's shape asked for (DECSCUSR): 0 or 1 a blinking block, 2 a
    // block, 3 and 4 an underline, 5 and 6 a bar.
    u32 cursor_shape() const { return cursor_shape_; }
    // How keys are to be told (what the program asked for): the kitty
    // keyboard protocol's flags (keyreport.hpp's kKeys*; its stack, the
    // screen's own), and xterm's modifyOtherKeys (0, 1, 2).
    u32 kitty_keys() const { return kitty_keys_[alt_ ? 1 : 0].empty() ? 0 : kitty_keys_[alt_ ? 1 : 0].back(); }
    const std::vector<u32>& kitty_keys_stack(bool alt) const { return kitty_keys_[alt ? 1 : 0]; }  // (as it was pushed, to be pushed again: keptoutput.cpp)
    u32 modify_other_keys() const { return modify_other_keys_; }
    // How often a program has asked for either; and all of it forgotten,
    // the arrows' application keys too: whoever asked has gone without
    // taking it back (a shell's mark that its command ended does this).
    u64 keys_asked() const { return keys_asked_; }
    void forget_keys();
    // The colours it is drawn with, for a program that asks (OSC 10, 11, 12
    // and 4: a light or dark theme told): 0xRRGGBB each, the 256 too.
    void set_colours(u32 fg, u32 bg, u32 cursor, const u32 (&palette)[256]);
    // The pen the program writes with (its colours and attributes) as it is
    // now, and set: text of blit's own put among the program's (a serial
    // tab's times) is written with a pen of its own, and the program's put back.
    const TermCell& pen() const { return pen_; }
    void set_pen(const TermCell& p) { pen_ = p; }
    const std::string& title() const { return title_; }
    const std::string& cwd() const { return cwd_; }  // from OSC 7, a path
    // The machine its shell runs on, by name (this one's, at first; ""
    // for a terminal on another machine: whatever its shell says). An OSC 7
    // naming another host (the shell of an ssh run in it) is not its folder.
    void set_own_host(std::string host) { own_host_ = std::move(host); }
    // The time what is fed now came at, for one that is fed what a program
    // wrote before (termkeep.hpp): its commands' times are when they ran
    // (0: now, as it is by itself).
    void set_clock(u64 ns) { clock_ns_ = ns; }
    u64 bells() const { return bells_; }
    u64 generation() const { return generation_; }  // counts up with every change

    // The commands its shell marked (OSC 133), the oldest first: those whose
    // lines have all gone off the top of the history go with them. A count
    // that changes whenever one comes, goes or is marked again.
    const std::deque<TermCommand>& commands() const { return commands_; }
    u64 commands_generation() const { return commands_gen_; }
    // How often its lines have been wrapped again (a new width): a line kept
    // by its number is another line after.
    u64 rewraps() const { return rewraps_; }
    // Whether its shell has marked anything yet: a shell with blit's
    // integration (or its own) has.
    bool marked() const { return marked_; }
    // Whether its shell waits at an empty prompt, as its marks say: the
    // last command has its prompt's end marked and nothing after it, the
    // cursor is there, and nothing is typed. (False where it marks nothing.)
    bool at_empty_prompt() const;
    // A link's address (OSC 8), by the number a cell has (0: none, "").
    const std::string& link(u16 n) const;
    // What a program put on the clipboard (OSC 52), taken once: whether
    // there is any. And its notifications, taken once.
    bool take_clipboard(std::string* text);
    std::vector<TermNote> take_notes();

    // Text made safe to paste: no escape character, no C1 control (as one
    // byte or in UTF-8) and no C0 control but tab and the line breaks. So a
    // paste cannot end a bracketed paste early (ESC [ 2 0 1 ~) and run what
    // follows it, nor send keys or sequences of its own.
    static std::string paste_safe(std::string_view text);

    // A row as text (trailing blanks dropped): of the screen, and of the history.
    std::string row_text(u32 row) const;
    std::string row_text(u32 row, u32 cols) const;  // its first columns only
    static std::string line_text(const TermCell* cells, u32 n);

private:
    // A screen is its rows, each a line of cells of its own: scrolling moves
    // rows, not cells, and a row scrolled into the history goes there whole.
    using Rows = std::vector<std::vector<TermCell>>;
    Rows& screen() { return alt_ ? alt_cells_ : cells_; }
    const Rows& screen() const { return alt_ ? alt_cells_ : cells_; }
    TermCell blank() const;  // an erased cell: the current background
    TermCell* line(u32 r) { return screen()[r].data(); }

    void print(u32 cp);
    void tab_forward(u32 n);
    void tab_back(u32 n);
    void control(u8 c);
    void escape(u8 final);
    void csi(u8 final);
    void osc();
    void sgr();
    void set_mode(bool on);
    void index();          // down a line, scrolling at the bottom margin
    void reverse_index();  // up a line, scrolling at the top margin
    void scroll_up(u32 top, u32 bottom, u32 n);
    void scroll_down(u32 top, u32 bottom, u32 n);
    void erase(u32 r, u32 c0, u32 c1);  // [c0, c1) on row r
    void reflow(u32 cols, u32 rows, u32* cur_row, u32* cur_col, bool* pending);
    void dcs();  // a device control string (sixel), and an application program command (kitty's pictures)
    void apc();
    void sixel(std::string_view data);
    void kitty(std::string_view control, std::string payload);
    void place(TermPicture p, bool move_cursor, bool kitty_cursor);
    void forget_pictures(bool alt, u64 from_line, u64 to_line);  // those on the screen given (and on lines [from, to) on the main one)
    void forget_commands(u64 from_line);  // those on the main screen from that line on, and those all of whose lines are gone off the top
    void mark(u8 kind, std::string_view rest);  // OSC 133's
    TermCommand& command_begin(u64 line);       // (A's, or B's where there was none)
    void hyperlink(std::string_view params, std::string_view uri);  // OSC 8's
    void history_pop();
    void move_to(i64 r, i64 c);
    void reset();
    int param(size_t i, int otherwise) const;

    u32 cols_, rows_;
    size_t scrollback_;
    Rows cells_, alt_cells_;
    std::deque<std::vector<TermCell>> history_;
    bool alt_ = false;

    // The cursor, the pen it writes with, and what is saved of them.
    u32 row_ = 0, col_ = 0;
    bool wrap_next_ = false;  // the last column was just written: the next character starts a new line
    TermCell pen_;
    u32 printed_ = 0;  // the character written last (what CSI b repeats; 0: none yet)
    struct Saved {
        u32 row = 0, col = 0;
        TermCell pen;
        bool graphics = false;
    } saved_, alt_saved_;
    u32 top_ = 0, bottom_ = 0;  // the scrolling region, rows [top, bottom]
    std::vector<bool> tabs_;
    bool graphics_ = false;     // G0 is DEC's line-drawing set
    bool autowrap_ = true, insert_ = false, origin_ = false;
    bool cursor_visible_ = true, app_cursor_ = false, bracketed_paste_ = false;
    u32 mouse_mode_ = 0;
    bool mouse_sgr_ = false;
    bool focus_events_ = false;
    u64 sync_since_ns_ = 0;
    u32 cursor_shape_ = 0;
    std::vector<u32> kitty_keys_[2];  // (the main screen's stack, the alternate's)
    u32 modify_other_keys_ = 0;
    u64 keys_asked_ = 0;
    bool passed_ = false;  // (what is read now came through tmux: its keys are tmux's)
    u32 colour_fg_ = 0xD4D4D4, colour_bg_ = 0x1E1E1E, colour_cursor_ = 0xD4D4D4;
    u32 palette_[256] = {};
    bool osc_bel_ = false;  // (the OSC under way ended with BEL, not ST: an answer ends the same way)

    // Pictures, and kitty's images (sent once, put on the screen as often as wanted), by number.
    std::vector<TermPicture> pictures_;
    struct KittyImage {
        std::shared_ptr<const std::vector<u8>> rgba;
        u32 w = 0, h = 0;
        u64 used = 0;  // (when it was last put on the screen: the least used go first)
    };
    std::map<u32, KittyImage> kitty_images_;
    std::string kitty_control_, kitty_payload_;  // (a picture coming in parts: its first part's keys, and its data so far)
    u64 lines_gone_ = 0, pictures_gen_ = 0, next_serial_ = 1, kitty_used_ = 0;
    u32 cell_w_ = 8, cell_h_ = 16;

    // The parser.
    enum State : u8 { kGround, kEscape, kEscapeMore, kCsi, kCsiIgnore, kOsc, kOscEscape, kString, kStringEscape, kDcs, kDcsEscape, kApc, kApcEscape };
    State state_ = kGround;
    std::vector<int> params_;   // -1: not given
    std::vector<u8> sub_;       // with each parameter, whether it came after ':' (a sub-parameter)
    bool param_open_ = false;
    u8 private_ = 0, intermediate_ = 0;
    u8 designate_ = 0;          // ESC ( and the like: which set comes next
    std::string osc_;
    std::string dcs_;  // (a device control string, or an application program command, as it comes)
    u32 utf8_cp_ = 0;
    int utf8_left_ = 0;

    std::string reply_, title_, cwd_, own_host_;
    u64 clock_ns_ = 0;
    u64 bells_ = 0, generation_ = 0;

    // What a shell says of its commands; links; the clipboard and notifications, until taken.
    std::deque<TermCommand> commands_;
    u64 commands_gen_ = 0;
    u64 command_ids_ = 0;
    u64 rewraps_ = 0;
    bool marked_ = false;
    std::vector<std::string> links_;       // [n - 1]: link n's address
    std::map<std::string, u16> link_ids_;  // (an address with its id= parameter, to its number)
    std::vector<u16> links_free_;          // (numbers no cell holds any more: links_collect)
    void links_collect();
    std::string clipboard_;
    bool clipboard_set_ = false;
    std::vector<TermNote> notes_;
    bool osc_over_ = false;  // (the string under way grew past what is kept: dropped when it ends)
};

// How many columns a character takes, as the editor has it (utf8.hpp's
// cp_width, Unicode 18's data): 2 for East Asian wide ones and emoji, 0 for
// combining marks, joiners and selectors, 1 for the rest.
int term_width(u32 cp);
// The characters a cell's cp stands for: its own, then those of no width
// that go with it (term.hpp's kTermCpMask); and the same as UTF-8, appended.
std::u32string term_cluster(u32 cp);
void term_append_utf8(std::string* out, u32 cp);

}  // namespace blit
