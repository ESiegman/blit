#pragma once
// The outline filtered by kind and by visibility: which group a symbol is
// in, whether it is public, protected or private (as its language says so:
// a table of rules, read from the text), which symbols a filter keeps, and
// the lines they are on (the minimap lights those and fades the rest).
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "lsp.hpp"

namespace blit {

// The groups of kinds a filter chooses among, as bits.
enum SymbolGroup : u8 { kGroupTypes = 1, kGroupFunctions = 2, kGroupVariables = 4, kGroupOther = 8, kGroupAll = 15 };
SymbolGroup symbol_group(u8 kind);

// Visibility, as bits. kVisUnknown: the file does not say (a member defined
// outside its class, whose header is another file); no filter hides it.
enum SymbolVis : u8 { kVisPublic = 1, kVisProtected = 2, kVisPrivate = 4, kVisUnknown = 8, kVisAll = 7 };

struct SymbolFilter {
    u8 groups = kGroupAll;
    u8 vis = kVisAll;
    bool on() const { return groups != kGroupAll || vis != kVisAll; }
    bool operator==(const SymbolFilter&) const = default;
};
// What it keeps, in words: "functions, private" ("" when it is off).
std::string filter_words(const SymbolFilter& f);

// Whether blit knows how a language (by its grammar's name) says what is
// public and what is not.
bool visibility_known(std::string_view lang);
// Each symbol's visibility. `text` is the whole file; the symbols in order,
// nested by depth, with their offsets into it.
std::vector<u8> symbol_visibility(std::string_view lang, std::string_view text, const std::vector<LspSymbol>& syms);

// What a filter does with each symbol: 2 kept, 1 not kept but something in
// it is (shown for its place), 0 hidden. `vis` may be empty (none known).
std::vector<u8> symbols_kept(const SymbolFilter& f, const std::vector<LspSymbol>& syms, const std::vector<u8>& vis);

// The lines [first, last) of the kept symbols, in order: a line is of the
// innermost symbol it is in. `lines`: how many the file has.
std::vector<std::pair<u64, u64>> kept_lines(const std::vector<LspSymbol>& syms, const std::vector<u8>& kept, u64 lines);

// A document's symbols as last found, kept with it for the minimap, and
// the lines the filter keeps of them.
struct DocOutline {
    u64 rev = ~0ull;  // the text they are of
    std::vector<LspSymbol> syms;
    SymbolFilter made;  // the filter `lit` is for
    bool have = false;  // (`lit` is made)
    std::vector<std::pair<u64, u64>> lit;
    u64 key = 0;  // changes with `lit`
};

}  // namespace blit
