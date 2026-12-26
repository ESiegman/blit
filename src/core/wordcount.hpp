#pragma once
// The words of a text one writes rather than programs, for the status bar.
#include <string_view>

#include "common.hpp"

namespace blit {

// Whether files of this language (syntax.hpp's name) are prose: Markdown, LaTeX, Typst.
bool prose_language(std::string_view lang);

// How many words: what blanks and long dashes part, so long as it has a
// letter or a digit in it (not a list's "-", a heading's "#", a table's "|");
// of Chinese and Japanese, which part none, each character. Markup is
// counted as it is written.
u64 word_count(std::string_view text);

}  // namespace blit
