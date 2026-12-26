#pragma once
// Text put into Markdown that blit writes (its pages, a note's lines), so
// that it says itself: a name, a path or a program's words with a mark of
// Markdown's in it stay what they are. One place for each of them, as
// Markdown is read by one reader (markdown.hpp); what is written here is
// what that reader takes back out.
#include <string>
#include <string_view>

#include "common.hpp"

namespace blit {

// Text as Markdown's own, whatever is in it: a backslash before what would
// be a mark where it stands, a line's end or a tab as a space. For a
// paragraph, a heading, a table's cell or a link's words alike.
// `in_words`: an _ between two letters is escaped too, which only Markdown
// of another reader's than blit's could need; not for a text the user edits.
std::string md_escape(std::string_view text, bool in_words = true);

// What is Markdown already, as a table's cell: its | and its lines' ends.
std::string md_cell(std::string_view md);

// Code in a paragraph, and in a table's cell: `text`, with more backticks
// around it than it has in it. "" for none.
std::string md_code_span(std::string_view text);
std::string md_code_cell(std::string_view text);

// A link to `to`, an address that may hold spaces or brackets (as it is, it would end at the first).
std::string md_link(std::string_view text, std::string_view to);
// A file's path as a link's address holds it: as it is, but for what would
// end it there, which is percent-escaped. Read back with percent_decoded().
std::string md_path(std::string_view path);
// A link to a line of a file (from 1; 0: to the file), whatever its path
// has in it: "[text](/a/b.c#L12)". `text` is Markdown (md_escape).
std::string md_line_link(std::string_view text, std::string_view path, u64 line);
// The same with the file as it is shown, and the line, for its words: "[b.c:12](/a/b.c#L12)".
std::string md_file_link(std::string_view shown, std::string_view path, u64 line);

}  // namespace blit
