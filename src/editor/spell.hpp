#pragma once
// Spelling: the system's checker (NSSpellChecker on a Mac, spell_mac.m;
// elsewhere Hunspell and its dictionaries, loaded when first wanted), in the
// languages it is told (English until then). Safe to call from any thread.
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

// The languages a setting names, "en, pt-BR" as {"en", "pt_BR"}: none, or
// nothing readable, is English.
std::vector<std::string> spell_languages(std::string_view setting);
// Which of the dictionaries there is a language's: its own ("pt_BR"), else
// one of the same language: with no country, its home's ("de_DE"; English's
// en_US, then en_GB), any other ("" with none).
std::string spell_pick(std::string_view language, const std::vector<std::string>& there);

bool spell_english(const std::vector<std::string>& languages);  // whether English is among them

// A word is right from now on when one of these languages has it.
void spell_use(const std::vector<std::string>& languages);
// A checker and the words of one of them are there (false: spelling is not checked).
bool spell_ready();
// What is missing, in words, once spell_ready() has been asked: which
// languages have no dictionary on this machine ("" when all have).
std::string spell_missing();
bool spell_ok(std::string_view word);
std::vector<std::string> spell_suggest(std::string_view word);
// Not wrong from now on: the system's own list on a Mac; elsewhere blit's
// (a file of words in its data folder, read at the start).
void spell_learn(std::string_view word);

// The letters words are looked for in, a bit each: those the languages are
// written with (Russian's none of the Latin ones: a comment's English words
// are not Russian ones misspelt). English alone has ASCII's only: a word
// with an accent is a name or another language's.
using SpellScripts = u32;
inline constexpr SpellScripts kSpellAscii = 1;
SpellScripts spell_scripts(const std::vector<std::string>& languages);

// The words worth checking in some text: (offset, length) of each run of
// letters (with apostrophes inside) of three or more, all of them in the
// scripts, that is not a name in code (a digit, an underscore, a capital
// past the first letter, a letter run on from a dot or a slash: a path, an
// address).
std::vector<std::pair<u32, u32>> spell_words(std::string_view text, SpellScripts scripts = kSpellAscii);

// A word of programming every programmer writes in a comment, that an
// English dictionary lacks (malloc, struct, testbench, posedge, wavefront,
// numpy...): not wrong. And a British spelling (colour, initialise,
// behaviour) of a word the dictionary has in its American spelling (asked
// only where English is one of the languages).
bool spell_technical(std::string_view word);
bool spell_british(std::string_view word);

}  // namespace blit
