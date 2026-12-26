// Spelling's languages (spell.hpp): which dictionary is a language's, which
// words are of its letters, and words asked of dictionaries in an old
// encoding, several at once.
#include "spell.hpp"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>

using namespace blit;

namespace {

int failures = 0;
void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failures;
    std::printf("FAILED %s\n  got:  %s\n  want: %s\n", what.c_str(), got.c_str(), want.c_str());
}

std::string joined(const std::vector<std::string>& v) {
    std::string out;
    for (const std::string& s : v) out += (out.empty() ? "" : " ") + s;
    return out;
}
std::string words(std::string_view text, std::string_view languages) {
    std::string out;
    for (const auto& [at, n] : spell_words(text, spell_scripts(spell_languages(languages)))) out += (out.empty() ? "" : " ") + std::string(text.substr(at, n));
    return out;
}
void file(const std::filesystem::path& p, const std::string& text) { std::ofstream(p, std::ios::binary) << text; }

}  // namespace

int main() {
    check("the languages of a setting", joined(spell_languages("en, pt-BR;de  EN")), "en pt-BR de");
    check("none: English", joined(spell_languages(" , ")), "en");

    const std::vector<std::string> there = {"de_AT", "de_DE_frami", "en_GB", "en_US", "fr", "pt_BR", "pt_PT", "sr-Latn"};
    check("a country's", spell_pick("pt-br", there), "pt_BR");
    check("no country: its home's", spell_pick("pt", there), "pt_PT");
    check("English: American first", spell_pick("en", there), "en_US");
    check("a language alone", spell_pick("fr_CA", there), "fr");
    check("any other of it", spell_pick("de", there), "de_AT");
    check("written with a hyphen", spell_pick("sr_latn", there), "sr-Latn");
    check("none", spell_pick("nl", there), "");

    const std::string text = "The caf\u00e9s \u00dcbung \u00c9COLE pr\u00fcfeWert \u043f\u0440\u0438\u0432\u0435\u0442 \u041c\u0418\u0420\u0410 \u65e5\u672c\u8a9e\u6587";
    check("English: ASCII's words", words(text, "en"), "The");
    check("German: accents too, not capitals nor names in code", words(text, "de"), "The caf\u00e9s \u00dcbung");
    check("Russian: its own letters only", words(text, "ru"), "\u043f\u0440\u0438\u0432\u0435\u0442");
    check("both", words(text, "ru,en"), "The \u043f\u0440\u0438\u0432\u0435\u0442");
    check("letters counted, not bytes", words("\u00fc\u00fc \u00fcber", "de"), "\u00fcber");

    const char* tmp = std::getenv("TMPDIR");
    const std::filesystem::path dir = std::filesystem::path(tmp && *tmp ? tmp : "/tmp") / ("blit-spell-" + std::to_string(std::rand()));
    std::filesystem::create_directories(dir);
    file(dir / "de_DE.aff", "SET ISO8859-1\nTRY \xfc" "abenr\n");
    file(dir / "de_DE.dic", "2\npr\xfc" "fen\nWert\n");
    file(dir / "en_US.aff", "SET UTF-8\n");
    file(dir / "en_US.dic", "1\ncheck\n");
    ::setenv("BLIT_HUNSPELL_DIRS", dir.c_str(), 1);
    ::setenv("XDG_DATA_HOME", dir.c_str(), 1);
    std::filesystem::create_directories(dir / "blit");

    auto known = [](const char* word) { return std::string(spell_ok(word) ? "right" : "wrong"); };
    check("English until told", known("check") + " " + known("Wert"), "right wrong");
    spell_use(spell_languages("de"));
    check("German, its dictionary in Latin-1", known("pr\u00fcfen") + " " + known("pr\u00fcfn") + " " + known("check"), "right wrong wrong");
    check("a guess, as UTF-8", joined(spell_suggest("pr\u00fcfn")), "pr\u00fcfen");
    check("a letter the encoding has not", known("pr\u0151fen"), "wrong");
    spell_use(spell_languages("en,de"));
    check("two languages: a word of either", known("pr\u00fcfen") + " " + known("check") + " " + known("chek"), "right right wrong");
    check("nothing missing", spell_missing(), "");
    spell_learn("gr\u00fcn");
    check("a word learned", known("gr\u00fcn"), "right");
    spell_use(spell_languages("de"));
    check("kept, and read again", known("gr\u00fcn"), "right");
    spell_use(spell_languages("en,nl"));
    check("one there: checked", spell_ready() ? known("check") + " " + known("chek") : "not ready", "right wrong");
    check("and which is not, said", spell_missing().substr(0, 47), "there is no dictionary of \"nl\" for Hunspell on ");
    spell_use(spell_languages("nl"));
    check("none there", spell_ready() ? "ready" : "not ready", "not ready");
    std::filesystem::remove_all(dir);
    if (failures) std::printf("%d failures\n", failures);
    else std::printf("ok\n");
    return failures != 0;
}
