#pragma once
// How every box looks, in one place: the spacing every box takes its
// numbers from (App::look() turns these points into pixels), the inks of
// each role (indices into a box's palette, so a change of theme needs no
// cells drawn again), keys written as macOS writes them, and hint lines.
//
// The rules (README, "Looks"):
// - Text starts kLookEdgePt from a box's edge, or the window's, in every
//   box and bar. A lit row's rounded bar reaches to kLookInsetPt from the
//   box's edge, and a floating box is rounded by the bar's radius plus that
//   inset, so both curves keep one centre.
// - One left edge for the text of a box: its title, input, rows and footer.
// - The accent is for "you are here, or yours": the caret, matched letters,
//   the current item, the active segment, the one button that does it.
//   Headings are muted bold; secondary text muted; keys in hints plain.
// - Nothing is cut off without an ellipsis (fit_text).
#include <cmath>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "font.hpp"
#include "grid.hpp"
#include "textbox.hpp"

namespace blit {

inline constexpr float kLookEdgePt = 11;   // a box's edge (or the window's) to its text
inline constexpr float kLookInsetPt = 4;   // a box's edge to the bar behind a lit row
inline constexpr float kLookGapPt = 3;     // a floating box to what it belongs to
inline constexpr u32 kLookPageCols = 72;   // a whole-page column (the start screen, New project)
inline constexpr u32 kLookPickerCols = 80; // the widest a picker (Go to file, the command search) grows

// The spacing and the corners, in pixels (App::look() makes them from the
// points above, for the display's density).
struct Look {
    // Corner radii, in pixels: of a floating box, of a lit row or tab, of
    // what is selected in the text, of a search match, of the cursor.
    // And how far a floating box's shadow reaches (0: no shadows).
    float box = 0, pill = 0, sel = 0, match = 0, cursor = 0, shadow = 0;
    // Spacing, in pixels (set in points, so the same on any display; see
    // above): from a box's edge, or the window's, to its text; from a
    // box's edge to the rounded bar behind a lit row (so that box and bar
    // are rounded about the same centre); above the first row of a box
    // and below its last; from a floating box to what it belongs to; an
    // outline or a rule.
    int edge = 0, inset = 0, pad_y = 0, gap = 0, hair = 1;
};

struct Theme;        // render.hpp
struct ThemeColors;  // config.hpp

// What a tab drawn by a class of its own is drawn with (App::tab_looks()):
// the font, the theme (its palette, and its colours by name), and the
// spacing; pixels a point, and pixels a window coordinate.
struct TabLooks {
    Font* font = nullptr;
    const Theme* theme = nullptr;
    const ThemeColors* colours = nullptr;
    u64 theme_gen = 0;  // counts up each time the theme's colours change
    float scale = 1, density = 1;
    Look look;
    bool redact = false;  // secrets (token shapes, a URL's password) drawn masked in a terminal's output (redact.hpp)
};

// The rows a wheel's event turns a tab by. A touchpad's are a fraction of a
// row each, slowly moved: kept until they make a whole one, but not when it
// turns back.
struct WheelRows {
    double rest = 0;
    i64 turn(double rows) {
        if (rows == std::floor(rows) || rows * rest < 0) rest = 0;
        rest += rows;
        const i64 whole = static_cast<i64>(rest);
        rest -= static_cast<double>(whole);
        return whole;
    }
};

// An ink and a face, by what the text is for.
struct Ink {
    u32 ink = 0, style = 0;
};
namespace ink {
inline constexpr Ink kText{0, 0};                            // what a row is: a file's name, a command
inline constexpr Ink kStrong{0, Font::kBold};                // the name that matters most (the file in the status bar)
inline constexpr Ink kHeading{kInkMuted, Font::kBold};       // a box's or a section's title
inline constexpr Ink kMuted{kInkMuted, 0};                   // secondary: paths, counts, descriptions, placeholders
inline constexpr Ink kAccent{kInkAccent, 0};                 // you are here: the current item, the key that does it
inline constexpr Ink kAccentStrong{kInkAccent, Font::kBold}; // the active segment, matched letters, the one button
inline constexpr Ink kKey{0, 0};                             // a key in a hint line
inline constexpr Ink kHint{kInkMuted, 0};                    // what that key does
inline constexpr Ink kError{kInkDiagnostic, 0};
inline constexpr Ink kWarning{kInkDiagnostic + 1, 0};
inline constexpr Ink kInfo{kInkDiagnostic + 2, 0};
inline constexpr Ink kAdded{kInkAdded, 0};                   // git: a new line, an added file
inline constexpr Ink kChanged{kInkChanged, 0};               // git: a changed line, a modified file
inline constexpr Ink kRemoved{kInkDiagnostic, 0};            // git: a removed line, a deleted file
}  // namespace ink

// Values (a debugger's variables and watches, a live watch's): each in its
// kind's ink, in the code font, so that a number, a string, a pointer and
// a struct read apart at a glance. The inks are palette entries a box that
// shows values sets (App::value_palette(): the theme's own colours for
// numbers, strings, constants and types); they are among the syntax inks,
// which the UI face leaves in the code font.
inline constexpr u32 kInkValueNumber = 1;   // 42, -3.5e-2, 0x1f
inline constexpr u32 kInkValueString = 2;   // "text", 'c'
inline constexpr u32 kInkValueConst = 3;    // true, false, nullptr, None
inline constexpr u32 kInkValueType = 4;     // a type's name
inline constexpr u32 kInkValuePlain = 5;    // what is none of those (a struct's summary, an enum's name)
inline constexpr u32 kInkValueAddress = 6;  // a pointer: 0x00007ff7bfeff6a8
inline constexpr u32 kInkValueChanged = 7;  // changed since the last stop
inline constexpr u32 kInkValueQuiet = 8;    // what it was; {…} and <…> summaries
// The ink a value is shown in, by what it looks like.
u32 value_ink(std::string_view value);
// A value as a debugger writes it ("42  (int)", the type after it where it
// is short) taken apart: the value, and the type ("" none).
std::pair<std::string, std::string> value_and_type(std::string_view text);

// Text written into a box in an ink's role. Returns the column after it.
inline u32 put(TextBox& box, Font& font, u32 row, u32 col, std::string_view s, Ink in, PaintSite by = PaintSite::current()) { return box.put(font, row, col, s, in.ink, in.style, by); }

// Keys as macOS writes them ("Cmd+Shift+P" becomes "⇧⌘P", "Ctrl+`" "⌃`",
// "Enter" "↩"), where the font (or a fallback) can draw the symbols; in
// words elsewhere (key_words()). Several chords ("Ctrl+Tab / Ctrl+Shift+Tab", "F4,
// Shift+F4") keep what is between them.
std::string key_symbols(std::string_view keys, Font& font);
// Keys written as for a Mac ("Cmd+Option+B") in the words of the system
// blit runs on: as they are on a Mac, Ctrl and Alt elsewhere ("Ctrl+Alt+B").
std::string key_words(std::string_view keys);

// A hint line: each pair is the keys (written by key_symbols) and what they
// do: the keys plain, what they do muted, three columns between pairs.
using Hint = std::pair<std::string_view, std::string_view>;
u32 hints_width(std::span<const Hint> hints, Font& font);
u32 put_hints(TextBox& box, Font& font, u32 row, u32 col, std::span<const Hint> hints);
// The hints that fit in `cols`, by one rule everywhere: the ones for moving
// about (arrows, j k, Tab) go first, as they are the ones known without
// being told; then the last; what the screen is for, its first action,
// goes last of all.
std::vector<Hint> fit_hints(std::span<const Hint> hints, u32 cols, Font& font);

// Text cut to at most `cols` columns, an ellipsis at the end where it was
// cut ("render.c…"), or at the start for a path ("…/blit/src").
std::string fit_text(std::string_view s, u32 cols, bool path = false);
// A line found, put in at most `room` columns: what was found in it (the
// bytes `at`; none if empty) brighter than the rest, and in view: where it is
// far along, the line starts nearer to it.
void put_found(TextBox& box, Font& font, u32 row, u32 col, u32 room, std::string_view text, std::pair<u32, u32> at);
// Text in lines of at most `cols` columns, broken between words (a word
// longer than a line cut as fit_text cuts it).
std::vector<std::string> wrap_words(std::string_view text, u32 cols);

}  // namespace blit
