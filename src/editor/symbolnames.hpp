#pragma once
// Characters by name: Unicode's names and those of the icons of Nerd Fonts,
// searched by the words typed, a number (U+2192) or a character itself.
// What it knows is symbolnames/names.z, made by the script beside it; it is
// unpacked at the first search.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

enum class SymbolSet : u8 { kAll, kUnicode, kMath, kNerd };
inline constexpr size_t kSymbolSets = 4;
const char* symbol_set_name(SymbolSet s);

struct Symbol {
    u32 cp = 0;
    bool math = false, nerd = false;
    std::string_view name;  // (lower case; a Nerd Fonts icon's as its cheat sheet has it: "cod-account")
};

// Every name, in the order of the characters. (One with two names is there twice.)
const std::vector<Symbol>& symbols_all();
// Those of a set that what is typed finds, the best first, `most` of them:
// each word somewhere in the name, in any order; or U+2192, 0x2192; or the
// character itself. Nothing typed: the set's first.
std::vector<const Symbol*> symbols_find(std::string_view typed, SymbolSet set, size_t most);
// A character's name (null: none known).
const Symbol* symbol_of(u32 cp);

}  // namespace blit
