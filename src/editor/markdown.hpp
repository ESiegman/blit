#pragma once
// Markdown, drawn as cells: headings, paragraphs with their emphasis, code,
// links and math, lists (and task lists), quotes, tables, code blocks, rules, and
// Mermaid diagrams (as pictures: diagram.hpp), laid out to a width, with
// room left for pictures. What blit's preview tab shows (appmarkdown.cpp);
// nothing here knows about the window, or reads a picture.
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// The colours a drawn document uses: indices into the preview's palette.
enum MdInk : u8 {
    kMdText,
    kMdHeading1,
    kMdHeading2,
    kMdHeading3,
    kMdHeading,  // the levels below
    kMdCode,
    kMdLink,
    kMdQuote,
    kMdMuted,
    kMdAccent,
    kMdBorder,  // a diagram's boxes, a table's lines
    kMdEdge,    // a diagram's arrows
    kMdLabel,   // what an arrow says
    kMdError,
    kMdSlice0,  // a pie's slices, these and the headings' colours in turn
    kMdSlice1,
    kMdSlice2,
    kMdSlice3,
    // A code block in a language with a grammar: its kinds of token, a few
    // inks between all the captures a grammar has.
    kMdCodeKeyword,
    kMdCodeString,
    kMdCodeComment,
    kMdCodeFunction,
    kMdCodeType,
    kMdCodeConstant,  // numbers, booleans, constants
    kMdCodeOperator,  // operators and punctuation
    kMdCodePlain,     // the rest of such a block
    // The colours a terminal's text names (a notebook's outputs), as the
    // theme has them: red is kMdError, black and white the text's own.
    kMdAnsiGreen,
    kMdAnsiYellow,
    kMdAnsiBlue,
    kMdAnsiMagenta,
    kMdAnsiCyan,
    kMdAdded,  // a diff's added lines, as the Git views have them (its removed ones are kMdError)
    kMdInkCount
};
static_assert(kMdInkCount <= 32);  // (a popup's palette)
// Backgrounds behind runs or rows (the preview's tones; an error's in a notebook).
enum MdTone : u8 { kMdNoTone, kMdCodeTone, kMdHeaderTone, kMdNodeTone, kMdErrorTone, kMdMarkTone };  // (kMdMarkTone: <mark>, ==text==)
// Styles, which the preview maps to the font's.
enum : u8 { kMdBold = 1, kMdItalic = 2, kMdStrike = 4, kMdUnderline = 8 };

struct MdPic;
struct MdRun {
    std::string text;
    u8 ink = kMdText, style = 0, tone = kMdNoTone;
    std::string link;  // where a click on it goes ("" if nowhere)
    std::shared_ptr<const MdPic> pic;  // a formula drawn over it: the text is blanks, as wide
    MdRun() = default;
    MdRun(std::string t, u8 i = kMdText, u8 s = 0, u8 tn = kMdNoTone, std::string l = {}) : text(std::move(t)), ink(i), style(s), tone(tn), link(std::move(l)) {}
};
// A picture made in memory (a diagram's, a formula's): its pixels.
struct MdDiagramPicture;
// A picture: the room it takes, in cells, and its size in pixels in that room.
struct MdPic {
    std::string src;   // the file, as the text names it
    std::string link;  // where a click on it goes
    u32 col = 0;       // its first column
    u32 part = 0;      // which of its rows a row is (from 0)
    u32 cols = 0, rows = 0, w = 0, h = 0;
    // A formula's: its pixels; where they start from its room's corner, in
    // pixels (what it is drawn over is a little larger than its room); what
    // it says as text (md_math_text); and in a line of text, that, and the
    // one of its rows that the line is.
    std::shared_ptr<const MdDiagramPicture> made;
    i32 dx = 0, dy = 0;
    std::string said;
    bool in_text = false;
    u32 text_row = 0;
    bool faint = false;  // a note's saved output that is out of date (celloutput.hpp): drawn dim
};
struct MdRow {
    std::vector<MdRun> runs;
    u32 line = 0;          // the line of the source it comes from (from 0)
    u8 fill = kMdNoTone;   // a background for the rest of the row (a code block's)
    u32 fill_from = 0, fill_to = 0;  // the columns it covers, [from, to)
    std::vector<MdPic> pics;  // the pictures over it, each a row of its own
    std::string heading;      // the name a heading's first row goes by in a link ("#setup-guide")
    std::string id;           // what a link in the text calls it ("#id" goes to it): a footnote's first row, "fn-1"
};

// The raised and lowered characters the font can draw (it, or the fonts it
// falls back to): where it can, a footnote's mark is ¹ and x<sup>2</sup> is
// x²; where it cannot, they are spelt out ([1], x^2).
enum : u8 { kMdSuperDigits = 1, kMdSubDigits = 2, kMdSuperLetters = 4, kMdSubLetters = 8, kMdAllGlyphs = 15 };

// The size of a picture that is a paragraph of its own (or one of a row
// of them), at most `room` columns wide; want_w and want_h are what the
// text asks for (<img width=...>, in points; 0: nothing). False if it is
// not known (not there, not read yet): it is shown as text then.
using MdPictureFn = std::function<bool(const std::string& src, u32 room, u32 want_w, u32 want_h, MdPic* out)>;

// The colours of a fenced code block: `lang` is the word after the fence,
// `code` its lines, each ended by a newline. Out: an ink for each byte of
// it. False when the language is not one there is a grammar for: the block
// stays in kMdCode.
using MdCodeFn = std::function<bool(std::string_view lang, std::string_view code, std::vector<u8>* inks)>;

// A Mermaid diagram (a ```mermaid block's text) drawn as a picture at
// most `room` columns wide. kMdDiagramPicture: drawn, its size in `out`
// (its src the picture's name); kMdDiagramError: a mistake in it, why in
// `note` (its code is shown, under that; a kind not drawn says so there
// too); kMdDiagramLater: not drawn yet (its code is shown until it is).
enum MdDiagram : u8 { kMdDiagramLater, kMdDiagramPicture, kMdDiagramError };
using MdDiagramFn = std::function<u8(std::string_view source, u32 room, MdPic* out, std::string* note)>;

// TeX's math (what is between the dollars) drawn as a picture in the colour
// `ink`: `display` as a formula on lines of its own is, at most `room`
// columns wide; else as in a line of text, which is on the picture's row
// text_row (a line of text with a formula taller than it has rows above and
// below it for that). False when it cannot be, or not yet: it is shown as
// text then (md_math_text).
using MdMathFn = std::function<bool(std::string_view tex, bool display, u32 room, u8 ink, MdPic* out)>;

// The text drawn `width` columns wide. A footnote's mark is a link to
// "#fn-N" (its number, by the order they are first referred to), the row
// its text starts on at the end has that id, and the mark after that text
// is a link back, to "#fnref-N": the first row with a link to "#fn-N".
// The places a traceback names made links: "trace:path:N" a file's line,
// "cell:COUNT:N" a line of the cell with that count (a note's: its COUNTth).
void md_link_traces(std::vector<MdRun>& runs);
std::vector<MdRow> md_render(std::string_view text, u32 width, const MdPictureFn& picture = {}, const MdCodeFn& code = {}, const MdDiagramFn& diagram = {},
                             u8 glyphs = kMdAllGlyphs, const MdMathFn& math = {});
// Code drawn as a fenced block of it in `lang` is (without the language's
// name over it), and a table as one in Markdown is, its first row the
// header; align, for each column: -1 left, 0 centre, 1 right. The table's
// cells are Markdown (md_escape: text that says only itself).
std::vector<MdRow> md_code(std::string_view lang, std::string_view code, u32 width, const MdCodeFn& colour = {});
std::vector<MdRow> md_table(const std::vector<std::vector<std::string>>& cells, const std::vector<int>& align, u32 width);
std::string md_escape(std::string_view text);
// A link to `to`, a path that may hold spaces or brackets (as it is, it would end at the first).
inline std::string md_link(std::string_view text, std::string_view to) {
    const bool whole = to.find_first_of(" \t()") == std::string_view::npos;
    return "[" + std::string(text) + "](" + (whole ? "" : "<") + std::string(to) + (whole ? ")" : ">)");
}
// TeX's math as text (what the preview shows of $...$ and $$...$$ when it
// is not drawn, and a notebook of its outputs' math): Greek, operators, relations and arrows as
// Unicode's characters (\alpha α, \le ≤, \to →, \int ∫), a power or an
// index raised or lowered where Unicode has every character of it and the
// font draws them (x², a_{ij} aᵢⱼ; else x^(n+1)), \frac{a}{b} a/b (with
// brackets round a part that needs them), \sqrt{x} √x, \mathbb{R} ℝ,
// \text{} as it is, spacing as spaces, braces and sizing gone. What is not
// known stays as its TeX. All on one line.
std::string md_math_text(std::string_view tex, u8 glyphs = kMdAllGlyphs);
// A row as plain text (for the tests, and a heading's name): what its runs
// say, and the formulas among them (as md_math_text has them).
std::string md_row_text(const MdRow& r);

}  // namespace blit
