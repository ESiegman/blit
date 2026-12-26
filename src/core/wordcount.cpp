#include "wordcount.hpp"

#include "utf8.hpp"

namespace blit {

bool prose_language(std::string_view lang) { return lang == "markdown" || lang == "latex" || lang == "typst"; }

u64 word_count(std::string_view text) {
    u64 n = 0;
    bool in = false;  // (in a word that is counted already)
    for (size_t i = 0; i < text.size();) {
        const u8 c = static_cast<u8>(text[i]);
        if (c < 0x80) {
            ++i;
            if (c <= ' ') in = false;
            else if (!in && ((c >= '0' && c <= '9') || ((c | 0x20) >= 'a' && (c | 0x20) <= 'z'))) in = true, ++n;
            continue;
        }
        const auto d = decode_utf8(reinterpret_cast<const u8*>(text.data()) + i, text.size() - i);
        i += d.len ? d.len : 1;
        const u32 cp = d.cp;
        if (cp == 0xA0 || cp == 0x85 || (cp >= 0x2000 && cp <= 0x200A) || cp == 0x2014 || cp == 0x2015 || cp == 0x2028 || cp == 0x2029 || cp == 0x202F || cp == 0x3000) {
            in = false;
        } else if ((cp >= 0x3041 && cp <= 0x30FA) || (cp >= 0x3400 && cp <= 0x9FFF) || (cp >= 0xF900 && cp <= 0xFAFF) || (cp >= 0x20000 && cp <= 0x3FFFF)) {
            in = false, ++n;
        } else if (!in && cp != 0xFFFD && !(cp < 0xC0 && cp != 0xAA && cp != 0xB5 && cp != 0xBA) && cp != 0xD7 && cp != 0xF7 && !(cp >= 0x2010 && cp <= 0x2BFF) && !(cp >= 0x3001 && cp <= 0x3040) &&
                   !(cp >= 0xFE00 && cp <= 0xFE0F) && !(cp >= 0xFF01 && cp <= 0xFF0F) && !(cp >= 0x1F000 && cp <= 0x1FAFF)) {  // (signs, arrows, emoji: no word by themselves)
            in = true, ++n;
        }
    }
    return n;
}

}  // namespace blit
