#pragma once
// A tab named on Vim's command line, by its place or a piece of its name
// (:b main.c, :sb rc/ma), and what Tab makes of a piece typed there.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// Which of the tabs (each its file's path, or the title of one with none) a
// name typed says: the one it is all of (its path, else its file's name,
// with or without the folders before it), else those whose file's name starts with it, else those it is somewhere
// in. One: that is the tab; several: it could be any of them.
std::vector<size_t> tabs_named(const std::vector<std::string>& tabs, std::string_view typed);

// What Tab puts in for a piece typed: for each tab it could be (those whose
// file's name starts with it first), the least of the end of its path that
// has the piece in it and names that tab alone ("main.c", or "lib/main.c"
// where there are two). A tab that nothing names alone is left out.
std::vector<std::string> tab_completions(const std::vector<std::string>& tabs, std::string_view typed);

}  // namespace blit
