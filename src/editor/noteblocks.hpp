#pragma once
// A note's code blocks as parts of each other, as noweb has it: one with a
// name (```cpp name=skip-blanks) is included by a line of another that is
// that name alone, <<skip-blanks>>, each of its lines behind what is in
// front of the <<. Blocks of one name, or of one file, go one after another.
// Such a line that is code itself is written @<<so>>. The code that comes of
// it keeps where in the note each of its lines is, so that an error in it is
// led there, and an edit to it brought back (literate.hpp). Pure.
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "fencewords.hpp"
#include "notemd.hpp"

namespace blit {

struct NoteCodeBlock {
    NoteCell cell;
    FenceWords says;
    std::vector<std::string> lines;  // its code, no line ends
};

// The name a line includes ("" none): "    <<skip-blanks>>".
std::string_view note_code_reference(std::string_view line);
// A line of a block as the code has it, a line of code as a block has it (the @ off, and on).
std::string note_code_plain(std::string_view line);
std::string note_code_escaped(std::string_view line);

// Blocks put together.
struct NoteCodeOut {
    static constexpr u32 kNone = ~0u;
    // A block's lines in one of the places it is in.
    struct Part {
        u32 block = 0;
        std::string lead;    // what is in front of each of its lines
        u32 parent = kNone;  // the part that includes it, and that one's line of it (of the note)
        u32 at = 0;
    };
    struct From {
        u32 line = 0;  // of the note
        u32 part = 0;
    };
    struct Wrong {
        u32 line = 0;  // of the note
        std::string what;
    };
    std::vector<std::string> lines;
    std::vector<From> from;  // (as many)
    std::vector<Part> parts;
    std::vector<Wrong> wrong;
    std::string text() const;  // each line with its end
};

class NoteCode {
public:
    NoteCode() = default;
    NoteCode(std::string_view text, const Note& note);

    const std::vector<NoteCodeBlock>& blocks() const { return blocks_; }  // those closed, outputs left out, in order
    std::vector<u32> named(std::string_view name) const;
    bool included(u32 block) const { return included_[block]; }  // another block has it in it
    std::optional<u32> at_line(u32 line) const;                  // the block a line of the note is in, its fences with it
    // These blocks one after another, what they include in its place.
    NoteCodeOut put_together(const std::vector<u32>& blocks) const;

private:
    void put(u32 block, u32 parent, u32 at, const std::string& lead, std::vector<u32>& open, NoteCodeOut& out) const;
    std::vector<NoteCodeBlock> blocks_;
    std::vector<bool> included_;
};

}  // namespace blit
