#pragma once
// A comment in code put into a note: the comment at a place (by the few
// facts codetext.hpp has of each language), its text as Markdown, what is
// left in the code, and what the note gets. The two are tied by an id
// written in both, not by a line's number: "// [[Lexer#^k3f9a2]]" in the
// code, "lexer.cpp#L142&note=k3f9a2" in the note's link, so each is found
// again wherever either has moved to. Text in, text out: appcodenotes.cpp
// asks, writes and opens.
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "codetext.hpp"
#include "common.hpp"
#include "textchange.hpp"

namespace blit {

// A comment: lines of line comments under each other, or one with an end.
struct CodeComment {
    u64 from = 0, to = 0;      // its bytes, from its marker on (its first line's indentation and its last line's end are not in it)
    bool block = false;        // one with an end ("/* */")
    bool code_before = false;  // there is code on its first line before it
    bool code_after = false;   // and on its last line after it
    std::string text;          // what it says, as Markdown: no markers, rulers nor links to notes ("": nothing)
};
// The one at a byte of the text, else the first on that byte's line.
std::optional<CodeComment> code_comment_at(std::string_view text, const CodeStyle& style, u64 at);

// A new id: six letters and digits, at random.
std::string code_note_id();
// What the code has of a note: "[[Lexer#^k3f9a2]]" (name "": "[[#^k3f9a2]]").
std::string code_note_mark(std::string_view name, std::string_view id);
// Those in a text (a line's, a file's), in its order.
struct CodeNoteMark {
    u64 from = 0, to = 0;
    u32 line = 0;  // from 0
    std::string name, id;
};
std::vector<CodeNoteMark> code_note_marks(std::string_view text);

// The change that leaves the mark in the code: in the comment's place, as a
// comment of the language's own (move), or beside it, the comment staying.
// Nothing where the language has no comment that could hold it.
std::optional<TextChange> code_note_edit(std::string_view text, const CodeStyle& style, const CodeComment& c, const std::string& mark, bool move);

// What the note gets: a link to the code, and the comment's text under it.
std::string code_note_entry(std::string_view path, u64 line, std::string_view id, std::string_view text);
// It put after everything a note says, an empty line between them.
std::string note_part_after(std::string_view have, std::string_view part);
// Such a link's heading read ("L142&note=k3f9a2"), and its target as the
// path it is of. False: it is a link of another kind.
struct CodeNotePlace {
    std::string path;
    u64 line = 0;  // from 0: where the comment was
    std::string id;
};
bool code_note_place(std::string_view target, std::string_view heading, CodeNotePlace* out);

// The program (for sh) that looks for a mark on the file's machine: in the
// file, else in the files of its repository, or of the folder nearest to it
// that is there. And what it said, read.
std::vector<std::string> code_note_search(const std::string& path, const std::string& id);
struct CodeNoteFound {
    bool there = false;  // the file itself is there
    std::string path;    // where the mark is ("" nowhere)
    u64 line = 0;        // from 0
};
CodeNoteFound code_note_found(std::string_view said, const std::string& path);

}  // namespace blit
