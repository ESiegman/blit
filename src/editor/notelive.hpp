#pragma once
// A note shown finished where it is edited: each line of its text drawn
// with its Markdown as what it means (a heading in its colour with no #s, a
// link as its text, a quote's bar, a box for [ ]), while the text itself is
// as it was. What draws it (appnotelive.cpp) leaves the cursor's line as it
// is written. Each character shown knows the column of the line it stands
// for, so that a selection, a click and what is marked in the text find
// their way. What cannot be shown a line at a time (a table, a formula on
// lines of its own, a diagram, a picture) is given as the text to draw by
// itself (markdown.hpp's renderer), in place of the lines it is. Pure: a
// text in, rows out.
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "markdown.hpp"
#include "mdparse.hpp"
#include "notemd.hpp"

namespace blit {

// Characters of one look, and the display column of its line each byte
// stands for (~0u: none, a bar or an indentation repeated on a later row).
struct LiveRun {
    std::string text;
    std::vector<u32> cols;
    u8 ink = kMdText, style = 0, tone = kMdNoTone;
    std::string link;
};
struct LiveRow {
    static constexpr u32 kNoText = ~0u - 1;
    u32 start = 0;  // the column of its line it starts at (kNoText: it has none of its text)
    std::vector<LiveRun> runs;
    std::vector<MdPic> pics;  // formulas over its blanks
    u32 width() const;        // the columns its runs take
};
// Lines drawn as one thing, [first, end): their text, to be drawn by
// itself, `indent` columns in.
struct LiveBlock {
    u32 first = 0, end = 0;
    u32 indent = 0;
    bool table = false;
    bool said = false;  // what a cell printed, saved under it (noteoutput.hpp): drawn at once, no picture or formula is in it
    std::string text;   // (an output's that is out of date says so)
};
struct LiveLook {
    u32 width = 80, tab = 4;
    u8 glyphs = kMdAllGlyphs;
    // A formula in a line drawn, in an ink; false: not, or not yet (it is text then).
    const MdMathFn* math = nullptr;
};

class LiveNote {
public:
    // The note's text as it is now: read again, and each line whose look
    // may be another stamped with the new gen(). `results`: a live result's
    // block, or a query's, is drawn too (noteresult.hpp, notequery.hpp: a note of the notes folder has them).
    void set(std::string text, bool results = false);
    u64 gen() const { return gen_; }
    u64 changed(u64 line) const { return line < stamps_.size() ? stamps_[line] : gen_; }

    size_t lines() const { return lines_.size(); }
    const NoteLine& line(u64 n) const { return lines_[n]; }
    std::string_view text() const { return text_; }
    std::string_view text_of(u64 line) const;  // (without its line break)
    // The lines drawn as one that this one is among; null: it is by itself.
    const LiveBlock* block(u64 line) const;
    const std::vector<LiveBlock>& blocks() const { return blocks_; }
    // The callout a line is in: its ink (kMdText: none).
    u8 callout_ink(u64 line) const { return inks_[line]; }

    // The rows a line takes, drawn. False: it is shown as it is written
    // (code, a comment, one of a block's, front matter that is no property's
    // name and value). A property's name is a link to "prop:", and the box
    // before a yes or a no one to "prop-turn:".
    bool show(u64 line, const LiveLook& look, std::vector<LiveRow>* rows) const;

private:
    bool property(std::string_view s, const LiveLook& look, std::vector<LiveRow>* rows) const;
    void find_blocks();
    void mark_outputs();
    void read_refs();
    void stamp(const LiveNote& was);
    // A paragraph's text, or a heading's or a title's, as spans whose places are of the whole text.
    const std::vector<MdSpan>& spans(u64 line, const LiveLook& look) const;
    const MdRefs& refs_with(const char* source, const LiveLook& look) const;

    std::string text_;
    std::vector<u32> starts_;
    std::vector<NoteLine> lines_;
    std::vector<NoteCallout> callouts_;
    std::vector<u8> inks_;        // each line's callout's
    std::vector<u32> of_block_;   // each line's block, from 1 (0: none)
    std::vector<LiveBlock> blocks_;
    std::vector<std::pair<u32, std::string>> marked_;  // the lines of outputs that are out of date, marked (note_outputs_marked)
    mutable MdRefs refs_;  // (what a text is read for, too: refs_with)
    std::vector<u64> stamps_;
    bool results_ = false;
    u64 gen_ = 0;
    // The paragraph read last: a paragraph's lines are asked for one after another.
    mutable std::vector<MdSpan> read_;
    mutable u64 read_gen_ = 0;
    mutable u32 read_head_ = ~0u;
    mutable const MdMathFn* read_math_ = nullptr;
};

// The display column of each byte of a line, and one past its end.
std::vector<u32> live_columns(std::string_view line, u32 tab);

}  // namespace blit
