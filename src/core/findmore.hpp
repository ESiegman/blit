#pragma once
// blit's finder (finder.hpp, which its agent has too) with what only blit
// has: folders on another machine, listed and searched there by its agent
// (remote.hpp); the session's other folders and what the build made, on
// the list's end; and phrases and patterns in Vim's syntax (vim.hpp).
#include <string_view>
#include <vector>

#include "finder.hpp"

namespace blit {

// What blit's Finders are made with (Finder(&finder_hooks())) and its
// walks walked with (Finder::walk(..., &finder_hooks())).
const FinderHooks& finder_hooks();

// The lines of `text` a phrase or a pattern is on (TextQuery), each with
// how many matches start there; false for a binary file.
bool grep_pattern(std::string_view text, std::string_view typed, TextQuery how, u32 file, size_t room, std::vector<FindHit>* out);

}  // namespace blit
