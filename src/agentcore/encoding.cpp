#include "encoding.hpp"

#include <utility>

#include "utf16.hpp"
#include "utf8.hpp"

namespace blit {

const char* encoding_name(Encoding e) {
    switch (e) {
        case Encoding::kUtf8: return "UTF-8";
        case Encoding::kUtf8Bom: return "UTF-8 BOM";
        case Encoding::kUtf16Le: return "UTF-16 LE";
        case Encoding::kUtf16Be: return "UTF-16 BE";
        case Encoding::kLatin1: return "Latin-1";
        case Encoding::kWindows1252: return "Windows-1252";
        case Encoding::kUtf16LePlain: return "UTF-16 LE without BOM";
        case Encoding::kUtf16BePlain: return "UTF-16 BE without BOM";
    }
    return "UTF-8";
}

namespace {

// The UTF-8 sequences past ASCII in the bytes, and the bytes that are not
// UTF-8 (a sequence cut off at the end of what was looked at counts as
// one, unless that is the whole).
void utf8_counts(std::string_view s, bool whole, size_t* good, size_t* bad) {
    *good = *bad = 0;
    for (size_t i = 0; i < s.size();) {
        const u8 c = static_cast<u8>(s[i]);
        if (c < 0x80) {
            ++i;
            continue;
        }
        const size_t n = c >= 0xF0 && c < 0xF5 ? 4 : c >= 0xE0 && c < 0xF0 ? 3 : c >= 0xC2 && c < 0xE0 ? 2 : 0;
        bool ok = n != 0;
        if (ok && i + n > s.size()) {
            if (!whole) {
                for (size_t k = i + 1; k < s.size(); ++k) ok = ok && (static_cast<u8>(s[k]) & 0xC0) == 0x80;
                *good += ok, *bad += !ok;
                return;
            }
            ok = false;
        }
        for (size_t k = 1; ok && k < n; ++k) ok = (static_cast<u8>(s[i + k]) & 0xC0) == 0x80;
        if (ok) ++*good, i += n;
        else ++*bad, ++i;
    }
}

// Windows-1252's characters from 0x80 to 0x9F (0: it has none there; the
// byte is read as Latin-1's control character, and written back so).
constexpr u16 kWindows[32] = {0x20AC, 0,      0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0, 0x017D, 0,
                              0,      0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0, 0x017E, 0x0178};

// Bytes of one character each: Windows-1252 where one of them is a
// character only there, and none is one it has not.
Encoding one_byte_guess(std::string_view s) {
    bool own = false;
    for (const char c : s) {
        const u32 at = static_cast<u8>(c) - 0x80u;
        if (at >= 32) continue;
        if (!kWindows[at]) return Encoding::kLatin1;
        own = true;
    }
    return own ? Encoding::kWindows1252 : Encoding::kLatin1;
}

// The byte a character is in the encoding (-1: it has none).
int one_byte(u32 cp, Encoding e) {
    if (cp >= 0x100 || cp - 0x80 < 32)
        if (e == Encoding::kWindows1252) {
            for (int i = 0; i < 32; ++i)
                if (kWindows[i] ? kWindows[i] == cp : 0x80u + static_cast<u32>(i) == cp) return 0x80 + i;
            return -1;
        }
    return cp < 0x100 ? static_cast<int>(cp) : -1;
}

}  // namespace

Encoding encoding_guess(std::string_view head, bool whole) {
    if (head.starts_with("\xEF\xBB\xBF")) return Encoding::kUtf8Bom;
    if (head.starts_with("\xFF\xFE")) return Encoding::kUtf16Le;
    if (head.starts_with("\xFE\xFF")) return Encoding::kUtf16Be;
    // UTF-16 without a BOM: mostly ASCII, so a NUL at every other byte.
    if (head.size() >= 4) {
        size_t even = 0, odd = 0;
        const size_t n = head.size() & ~size_t{1};
        for (size_t i = 0; i < n; i += 2) even += head[i] == 0, odd += head[i + 1] == 0;
        if (odd > n / 4 && even == 0) return Encoding::kUtf16LePlain;
        if (even > n / 4 && odd == 0) return Encoding::kUtf16BePlain;
    }
    if (head.find('\0') != std::string_view::npos) return Encoding::kUtf8;  // (a binary file: as it is)
    // (Mostly UTF-8, a stray byte or two among it, an old header's © in
    // Latin-1: UTF-8, the stray bytes kept. Latin-1 only where there is no
    // more UTF-8 past ASCII than stray bytes.)
    size_t good = 0, bad = 0;
    utf8_counts(head, whole, &good, &bad);
    return bad == 0 || good >= bad ? Encoding::kUtf8 : one_byte_guess(head);
}

Encoding encoding_of(std::string_view bytes) {
    constexpr size_t kHead = 64u << 10;
    const Encoding e = encoding_guess(bytes.substr(0, kHead), bytes.size() <= kHead);
    return encoding_one_byte(e) && bytes.size() > kHead ? one_byte_guess(bytes) : e;
}

size_t utf8_stray_bytes(std::string_view s, bool whole) {
    size_t good = 0, bad = 0;
    utf8_counts(s, whole, &good, &bad);
    return bad;
}

bool encoding_decode(std::string_view bytes, Encoding e, std::string* out) {
    out->clear();
    switch (e) {
        case Encoding::kUtf8:
            *out = bytes;
            return true;
        case Encoding::kUtf8Bom:
            *out = bytes.starts_with("\xEF\xBB\xBF") ? bytes.substr(3) : bytes;
            return true;
        case Encoding::kLatin1:
            out->reserve(bytes.size() + bytes.size() / 8);
            for (const char c : bytes) append_utf8(out, static_cast<u8>(c));
            return true;
        case Encoding::kWindows1252:
            out->reserve(bytes.size() + bytes.size() / 8);
            for (const char c : bytes) {
                const u32 b = static_cast<u8>(c);
                append_utf8(out, b - 0x80 < 32 && kWindows[b - 0x80] ? kWindows[b - 0x80] : b);
            }
            return true;
        case Encoding::kUtf16Le:
        case Encoding::kUtf16Be:
        case Encoding::kUtf16LePlain:
        case Encoding::kUtf16BePlain: {
            const bool le = e == Encoding::kUtf16Le || e == Encoding::kUtf16LePlain;
            if ((le && bytes.starts_with("\xFF\xFE")) || (!le && bytes.starts_with("\xFE\xFF"))) bytes.remove_prefix(2);
            return utf16_decode(bytes, le, out);
        }
    }
    return false;
}

Encoding encoding_searched(std::string* bytes) {
    const Encoding e = bytes->starts_with("\xFF\xFE") ? Encoding::kUtf16Le : Encoding::kUtf16Be;
    return utf16_to_utf8(bytes) ? e : Encoding::kUtf8;
}

Encoding encoding_as_read(std::string_view bytes, Encoding e) {
    switch (e) {
        case Encoding::kUtf8Bom: return bytes.starts_with("\xEF\xBB\xBF") ? e : Encoding::kUtf8;
        case Encoding::kUtf16Le:
        case Encoding::kUtf16LePlain: return bytes.starts_with("\xFF\xFE") ? Encoding::kUtf16Le : Encoding::kUtf16LePlain;
        case Encoding::kUtf16Be:
        case Encoding::kUtf16BePlain: return bytes.starts_with("\xFE\xFF") ? Encoding::kUtf16Be : Encoding::kUtf16BePlain;
        case Encoding::kUtf8:
        case Encoding::kLatin1:
        case Encoding::kWindows1252: break;
    }
    return e;
}

std::string encoding_text(std::string_view bytes, Encoding like) {
    constexpr size_t kHead = 64u << 10;
    Encoding e = encoding_of(bytes);
    if (encoding_one_byte(like) && (encoding_one_byte(e) || (e == Encoding::kUtf8 && utf8_stray_bytes(bytes.substr(0, kHead), bytes.size() <= kHead)))) e = like;
    std::string text;
    return e != Encoding::kUtf8 && encoding_decode(bytes, e, &text) ? text : std::string(bytes);
}

std::string encoding_encode(std::string_view s, Encoding e, size_t* lost) {
    if (lost) *lost = 0;
    if (e == Encoding::kUtf8) return std::string(s);
    if (e == Encoding::kUtf8Bom) return "\xEF\xBB\xBF" + std::string(s);
    std::string out;
    const bool le = e == Encoding::kUtf16Le || e == Encoding::kUtf16LePlain;
    if (e == Encoding::kUtf16Le || e == Encoding::kUtf16Be) out = le ? "\xFF\xFE" : "\xFE\xFF";
    auto unit = [&](u32 u) {
        const char a = static_cast<char>(u & 0xFF), b = static_cast<char>(u >> 8);
        out += le ? a : b;
        out += le ? b : a;
    };
    for (size_t i = 0; i < s.size();) {
        const Decoded d = decode_utf8(reinterpret_cast<const u8*>(s.data()) + i, s.size() - i);
        const u32 cp = d.cp;
        if (lost && encoding_utf16(e) && cp == 0xFFFD && d.len < 2) ++*lost;  // (a byte that is no UTF-8, not U+FFFD itself)
        i += d.len ? d.len : 1;
        if (encoding_one_byte(e)) {
            if (const int b = one_byte(cp, e); b >= 0) {
                out += static_cast<char>(b);
            } else {
                out += '?';
                if (lost) ++*lost;
            }
        } else if (cp >= 0x10000) {
            unit(0xD800 + ((cp - 0x10000) >> 10));
            unit(0xDC00 + ((cp - 0x10000) & 0x3FF));
        } else {
            unit(cp);
        }
    }
    return out;
}

std::string encoding_before(std::string text, Encoding e) { return e == Encoding::kUtf8 ? std::move(text) : encoding_encode(text, e); }

}  // namespace blit
