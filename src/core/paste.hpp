#pragma once
// What is done to text as it is pasted (Vim's ]p, p and P, and Cmd+V): its
// lines moved in or out to an indentation, and prompts copied from a
// terminal or a REPL taken off.
#include <string>
#include <string_view>

#include "common.hpp"

namespace blit {

// The lines of `text` moved in or out together, so that the first one that
// is not blank starts at `indent` (a line's leading white space); the rest
// keep their indentation relative to it. The indentation made is of tabs if
// `indent` is, else of spaces. Blank lines are left empty.
std::string paste_reindent(std::string_view text, std::string_view indent, u32 tab_width);
// The same for lines that go in at byte `col` of a line whose text is `line`:
// moved to where that line is indented, the first of them going on from what
// is before `col` there (all of the indentation, if `col` is past it; at the
// indentation, it is made up to the line's). Text of one line is as it was.
std::string paste_reindent_at(std::string_view text, std::string_view line, size_t col, u32 tab_width);
// Prompts at the starts of the lines, if every line that is not blank has
// one: Python's ">>> " and "... " (with `python`), and a shell's "$ " (two
// lines or more). True if they were taken off.
bool paste_strip_prompts(std::string* text, bool python);

}  // namespace blit
