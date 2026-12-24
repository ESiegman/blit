// Characters by name (src/editor/symbolnames.hpp): the names packed with
// blit read, and searched.
#include "symbolnames.hpp"

#include <cstdio>
#include <string>

using namespace blit;

namespace {

int failures = 0;

void is(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::fprintf(stderr, "%s:\n  got  %s\n  want %s\n", what.c_str(), got.c_str(), want.c_str());
    ++failures;
}

std::string find(const char* typed, SymbolSet set, size_t most) {
    std::string out;
    for (const Symbol* s : symbols_find(typed, set, most)) {
        char buf[16];
        std::snprintf(buf, sizeof buf, "%X ", s->cp);
        out += (out.empty() ? "" : "; ") + std::string(buf) + std::string(s->name);
    }
    return out;
}

}  // namespace

int main() {
    const std::vector<Symbol>& all = symbols_all();
    size_t math = 0, nerd = 0, disorder = 0, empty = 0;
    for (size_t i = 0; i < all.size(); ++i) {
        math += all[i].math, nerd += all[i].nerd, empty += all[i].name.empty();
        disorder += i && all[i].cp < all[i - 1].cp;
    }
    if (all.size() < 45000 || math < 2000 || nerd < 10000 || disorder || empty) std::fprintf(stderr, "%zu names, %zu math, %zu Nerd Fonts, %zu out of order, %zu empty\n", all.size(), math, nerd, disorder, empty), ++failures;

    is("words in any order, a word's start enough", find("right arrow", SymbolSet::kUnicode, 1) + " | " + find("Arrow RIGHT", SymbolSet::kAll, 1), "2192 rightwards arrow | 2192 rightwards arrow");
    is("a whole name", find("for all", SymbolSet::kAll, 1) + "; " + find("integral", SymbolSet::kMath, 1) + "; " + find("greek small letter alpha", SymbolSet::kAll, 1), "2200 for all; 222B integral; 3B1 greek small letter alpha");
    is("lambda, spelled either way", find("greek small letter lambda", SymbolSet::kAll, 1) + "; " + find("small letter lamda", SymbolSet::kAll, 1), "3BB greek small letter lambda; 3BB greek small letter lambda");
    is("Nerd Fonts'", find("git branch", SymbolSet::kNerd, 1) + "; " + find("cod-account", SymbolSet::kAll, 1), "E725 dev-git_branch; EB99 cod-account");
    is("math alone", find("account", SymbolSet::kMath, 5), "");
    is("a number", find("U+2192", SymbolSet::kNerd, 5) + "; " + find("0x222b", SymbolSet::kAll, 5) + "; " + find("u+zz", SymbolSet::kAll, 5), "2192 rightwards arrow; 222B integral; ");
    is("the character itself", find("\xE2\x88\x80", SymbolSet::kAll, 5), "2200 for all");
    is("one with several names", find("U+F00D", SymbolSet::kAll, 9), "F00D fa-close; F00D fa-remove; F00D fa-times; F00D fa-xmark");
    is("nothing typed", find("", SymbolSet::kMath, 2) + "; " + find(" ", SymbolSet::kAll, 1), "2B plus sign; 3C less-than sign; A1 inverted exclamation mark");
    is("nothing found", find("no such thing", SymbolSet::kAll, 5), "");
    is("no more than asked for", std::to_string(symbols_find("a", SymbolSet::kAll, 200).size()), "200");
    is("a character's name", std::string(symbol_of(0x41)->name) + (symbol_of(0x4E00) ? " and" : ""), "latin capital letter a");
    if (failures) std::fprintf(stderr, "%d failed\n", failures);
    return failures != 0;
}
