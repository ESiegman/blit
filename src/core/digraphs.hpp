#pragma once
// Vim's digraphs: a character by two that are easy to type (Ctrl-K e ' in
// Insert mode is é, Ctrl-K - > is →), as RFC 1345 names them.
#include <string_view>

#include "common.hpp"

namespace blit {

// The character `a` and `b` make, in either order when only one of the two
// is a digraph; a blank and a character, that one with its high bit set; and
// the second as it is where they make none.
u32 digraph(u32 a, u32 b);

}  // namespace blit
