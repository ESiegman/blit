#pragma once
// Markdown taken apart, before it is laid out (markdown.cpp): its blocks,
// and a paragraph's text as spans of one look. What draws it otherwise than
// as cells (docpdf.cpp: pages) starts from here, so that both read a text
// the same way.
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "markdown.hpp"

namespace blit {

struct MdSpan {
    std::string text;
    u8 style = 0, ink = kMdText, tone = kMdNoTone;
    std::string link;
    bool brk = false;  // a line break, not text
    std::string image;          // a picture's file (the text is what stands for it, if it cannot be drawn)
    u32 image_w = 0, image_h = 0;  // the size it asks for (<img width=...>; 0: none)
    std::shared_ptr<const MdPic> pic;  // a formula drawn (the text is what it says, for where there is no room for it)
    std::string tex;            // a formula's TeX (the text as above)
    int raise = 0;              // raised (1) or lowered (-1): only with MdRefs::scripts_apart
    std::string id;             // a place links go to (<a id="...">), at this span: no text
    std::vector<u32> at;        // where each byte of its text is in the source (with MdRefs::source alone; what stands for something else, a formula's text, is all at its start)
};

struct MdRefs {
    std::map<std::string, std::string> to;  // a link's label (lower case) -> where it goes
    size_t longest = 0;                     // the longest label (text longer is none of them)
    void set(std::string label, std::string dest) {
        longest = std::max(longest, label.size());
        to[std::move(label)] = std::move(dest);
    }
    // Footnotes: each one defined, by its label (lower case), with its
    // number (0 until something refers to it: they are numbered in the order
    // they are first referred to, as the text is drawn), and the labels in
    // that order.
    mutable std::map<std::string, int> notes;
    mutable std::vector<std::string> noted;
    size_t longest_note = 0;
    int number(const std::string& label) const {  // (0: no such footnote)
        const auto it = notes.find(label);
        if (it == notes.end()) return 0;
        if (!it->second) {
            noted.push_back(label);
            it->second = static_cast<int>(noted.size());
        }
        return it->second;
    }
    u8 glyphs = kMdAllGlyphs;  // the raised and lowered characters the font has
    const MdMathFn* math = nullptr;  // draws formulas (null, or none: they are text)
    const char* source = nullptr;  // the text spans say their places in (md_inline's own, or what holds it): a note shown as it is edited (notelive.hpp), whose [[links]] are links then too
    bool scripts_apart = false;  // raised and lowered text (and a footnote's mark) says so in `raise`, not in Unicode's characters for it
};

// A link's address, of what its brackets hold: <address>, or the address and
// a "title" after a space. A space with no title after it is in the address
// (a page of blit's own links a file by its path).
inline std::string_view md_address(std::string_view inside) {
    const auto trimmed = [](std::string_view s) {
        while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
        while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.remove_suffix(1);
        return s;
    };
    inside = trimmed(inside);
    if (inside.starts_with('<')) return inside.substr(1, std::min(inside.find('>'), inside.size()) - 1);
    for (size_t at = inside.find_first_of(" \t"); at != std::string_view::npos; at = inside.find_first_of(" \t", at + 1)) {
        const std::string_view title = trimmed(inside.substr(at));
        const char open = title.front(), close = open == '(' ? ')' : open;
        if ((open == '"' || open == '\'' || open == '(') && title.size() > 1 && title.back() == close) return trimmed(inside.substr(0, at));
    }
    return inside;
}

struct MdBlock {
    enum Kind { kPara, kHeading, kCode, kQuote, kList, kItem, kTable, kRule, kHtml, kNote, kMath, kTerm } kind = kPara;  // (kNote: a footnote's text, its label in `info`; kMath: display math's TeX; kTerm: a term, its definitions its kids)
    u32 line = 0;
    int level = 0;  // a heading's; a quote's: the alert it is (md_alert), 0 none
    std::vector<std::string> text;
    std::vector<u32> nos;
    std::string info;
    std::vector<MdBlock> kids;
    bool ordered = false, loose = false;
    int start = 1, task = -1;
    std::vector<std::vector<std::string>> table;  // the header first
    std::vector<int> align;                       // -1 left, 0 centre, 1 right
};

// A text's blocks (its front matter left out), and in `refs` what its links
// and footnotes refer to.
std::vector<MdBlock> md_blocks(std::string_view text, MdRefs& refs);
// A paragraph's lines as one text (a hard break a newline); that text, or a
// table's cell, as spans onto `out`, each in the look of `as` but for what
// it says of itself.
std::string md_joined(const std::vector<std::string>& text);
void md_inline(std::string_view text, const MdSpan& as, const MdRefs& refs, std::vector<MdSpan>& out);
// What a text shown line by line asks of one line, as md_blocks reads it: a
// link's definition ("[label]: address"), kept in `refs`; a table's first
// line, by it and the one under it; one of its rows after those.
bool md_definition(std::string_view line, MdRefs& refs);
bool md_table_head(std::string_view line, std::string_view under);
bool md_table_row(std::string_view line);
// The footnotes' texts among these blocks and those inside them, in the file's order.
void md_notes(const std::vector<MdBlock>& blocks, std::vector<const MdBlock*>& out);
// An alert's title and ink ("Note", for a quote's level 1; null title: none).
struct MdAlert {
    const char* title = nullptr;
    u8 ink = kMdText;
};
MdAlert md_alert(int level);
// A note's callout of any kind ("[!definition] Group" the first line of a
// quote md_alert has no title for): that line taken off, *title what it
// says ("Definition: Group"). False: it is none.
bool md_callout(std::vector<MdBlock>* kids, std::string* title);
// A block of HTML's lines as one text, without its comments, scripts and styles.
std::string md_html_text(const MdBlock& b);
// Headings' names as links have them, a text's in order: "Set up" is
// "set-up", a second one "set-up-1" (GitHub's way).
class MdSlugs {
public:
    std::string of(std::string_view title);

private:
    std::map<std::string, int> seen_;
};
// The level of a quote that is a note embedded in another ("[!embed]": noteembed.hpp).
inline constexpr int kMdEmbedded = 6;
// What a note's cell gave, saved as Markdown (```output md, celloutput.hpp): a
// quote too, `info` the fence's.
inline constexpr int kMdOutput = 7;
// An HTML tag's attribute ("" none).
std::string md_attribute(std::string_view tag, std::string_view name);

}  // namespace blit
