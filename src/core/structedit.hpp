#pragma once
// Edits by the structure of the code: an argument, a list's item or a
// statement changed places with the one beside it; a list split onto a
// line each or joined; a block's words, or a string that takes values, put
// around text, taken away or changed. Each is a pure function from the
// text to one replacement in it (StructPlan), which Vim (vim.hpp) carries
// out, so that a key, a command and "." all do the same.
//
// Lists are read from the text (codetext.hpp). Which statements are beside
// each other comes from the syntax tree, as a function that is asked.
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "codetext.hpp"
#include "common.hpp"

namespace blit {

// The statements of one block, in order (a file's, a function's, a class's
// members, a case's), as bytes.
struct CodeStatements {
    struct Item {
        u64 s = 0, e = 0;
        bool fixed = false;  // stays where it is, and nothing passes it ("public:", an `ifdef, what does not parse)
    };
    std::vector<Item> items;
};

// What an edit is made from.
struct StructText {
    std::string_view text;
    u64 cur = 0;
    const CodeStyle* style = nullptr;
    std::string shift = "    ";  // a level of indentation
    std::string nl = "\n";
    // The blocks around a byte, the innermost first. Not set, or false: there is no syntax tree.
    std::function<bool(u64 at, std::vector<CodeStatements>*)> statements;
};

// text[lo, hi) becomes `with`, and the cursor goes to `cursor` (in the text as it is then). Not ok: `why`, to be said.
struct StructPlan {
    bool ok = false;
    std::string why;
    u64 lo = 0, hi = 0;
    std::string with;
    u64 cursor = 0;
};

// The innermost of the list (two items or more) and the block the cursor
// is in: its item there and the next (or the one before) change places,
// each with its comments. The cursor goes along.
StructPlan swap_items(const StructText& in, bool forward);

// The list at the cursor (the innermost of two items or more, else the
// innermost) with each item on a line of its own; or, when each is on one
// already, on one line.
StructPlan split_or_join(const StructText& in);

// A block around the lines [lo, hi) is on: the language's words
// (begin and end, braces), or `header` over them where a block has one
// (Python's "if x:", MATLAB's "for k = 1:3"). Under a line that says when
// ("if (x)"), the block hangs from that line.
StructPlan block_add(const StructText& in, u64 lo, u64 hi, std::string_view header);
// The count-th block around the cursor: its words (or its header) taken away.
StructPlan block_remove(const StructText& in, u32 count);
// And its header changed for another, or its words for `open` and `close`.
StructPlan block_change(const StructText& in, u32 count, std::string_view header, std::string_view open, std::string_view close);
// A pair, [olo, ohi) and [clo, chi), changed for the block's words.
StructPlan pair_to_block(const StructText& in, u64 olo, u64 ohi, u64 clo, u64 chi);

// The string that takes values, around [lo, hi): Python's f"...", or its
// quotes when a string is what is there already.
StructPlan format_add(const StructText& in, u64 lo, u64 hi);
// The one around the cursor: its opening part and its closing part.
bool format_find(const StructText& in, u64* olo, u64* ohi, u64* clo, u64* chi);
// The string at the cursor made one that takes values, its quotes kept.
StructPlan string_to_format(const StructText& in);
// The one around the cursor with its quotes changed to `quote`, no longer taking values.
StructPlan format_to_string(const StructText& in, char quote);

}  // namespace blit
