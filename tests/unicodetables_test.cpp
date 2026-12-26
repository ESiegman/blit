// The rules utf8.hpp has in code, against the tables .github/ci/unicode_tables.py
// writes beside them: Hangul's jamo, what is put before a cluster, and the
// blocks its Indic consonants and viramas are looked for in. A new Unicode
// version's tables that have grown past a rule fail here.
#include <cstdio>
#include <string>

#include "utf8.hpp"

using namespace blit;

static int failed = 0;

static void differ(const char* what, u32 cp, bool ok) {
    if (ok) return;
    if (failed++ < 20) std::printf("FAIL: %s: U+%04X\n", what, cp);
}

int main() {
    for (u32 cp = 0; cp < 0x110000; ++cp) {
        u8 jamo = kJamoNone;
        for (const auto& r : ucd::kJamo)
            if (cp >= r[0] && cp <= r[1]) jamo = r[2] == 1 ? kJamoL : r[2] == 2 ? kJamoV : kJamoT;
        if (cp >= 0xAC00 && cp <= 0xD7A3) jamo = (cp - 0xAC00) % 28 ? kJamoLVT : kJamoLV;  // (syllables: what they are is worked out)
        differ("hangul_kind", cp, hangul_kind(cp) == jamo);
        differ("cp_prepend", cp, cp_prepend(cp) == ucd::in_ranges(ucd::kPrepend, cp));
        const bool consonant = ucd::in_ranges(ucd::kConsonant, cp), linker = ucd::in_ranges(ucd::kLinker, cp);
        differ("cp_conjunct_block", cp, cp_conjunct_block(cp) || !(consonant || linker));
        // (In each script: a consonant, a virama, a consonant are one cluster.)
        if (consonant || linker) {
            Joiner j;
            j.joins(consonant ? cp : u32{ucd::kConsonant[0][0]});
            j.joins(linker ? cp : u32{ucd::kLinker[0][0]});
            differ("a conjunct", cp, j.joins(consonant ? cp : u32{ucd::kConsonant[0][0]}) == kJoinKeepsWidth);
        }
    }
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("unicodetables: all passed\n");
    return failed ? 1 : 0;
}
