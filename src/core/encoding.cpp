#include "encoding.hpp"

#include "utf8.hpp"

namespace blit {

const char* encoding_name(Encoding e) {
    switch (e) {
        case Encoding::kUtf8: return "UTF-8";
        case Encoding::kUtf8Bom: return "UTF-8 BOM";
        case Encoding::kUtf16Le: return "UTF-16 LE";
        case Encoding::kUtf16Be: return "UTF-16 BE";
        case Encoding::kLatin1: return "Latin-1";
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
    return bad == 0 || good >= bad ? Encoding::kUtf8 : Encoding::kLatin1;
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
        case Encoding::kUtf16Le:
        case Encoding::kUtf16Be:
        case Encoding::kUtf16LePlain:
        case Encoding::kUtf16BePlain: {
            const bool le = e == Encoding::kUtf16Le || e == Encoding::kUtf16LePlain;
            if ((le && bytes.starts_with("\xFF\xFE")) || (!le && bytes.starts_with("\xFE\xFF"))) bytes.remove_prefix(2);
            if (bytes.size() % 2) return false;
            out->reserve(bytes.size() / 2 * 3 / 2);
            auto unit = [&](size_t i) { return le ? static_cast<u32>(static_cast<u8>(bytes[i])) | static_cast<u32>(static_cast<u8>(bytes[i + 1])) << 8 : static_cast<u32>(static_cast<u8>(bytes[i])) << 8 | static_cast<u8>(bytes[i + 1]); };
            for (size_t i = 0; i < bytes.size(); i += 2) {
                u32 u = unit(i);
                if (u >= 0xD800 && u < 0xDC00) {
                    if (i + 3 >= bytes.size()) return false;
                    const u32 lo = unit(i + 2);
                    if (lo < 0xDC00 || lo >= 0xE000) return false;
                    u = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00);
                    i += 2;
                } else if (u >= 0xDC00 && u < 0xE000) {
                    return false;
                }
                append_utf8(out, u);
            }
            return true;
        }
    }
    return false;
}

Encoding encoding_as_read(std::string_view bytes, Encoding e) {
    switch (e) {
        case Encoding::kUtf8Bom: return bytes.starts_with("\xEF\xBB\xBF") ? e : Encoding::kUtf8;
        case Encoding::kUtf16Le:
        case Encoding::kUtf16LePlain: return bytes.starts_with("\xFF\xFE") ? Encoding::kUtf16Le : Encoding::kUtf16LePlain;
        case Encoding::kUtf16Be:
        case Encoding::kUtf16BePlain: return bytes.starts_with("\xFE\xFF") ? Encoding::kUtf16Be : Encoding::kUtf16BePlain;
        case Encoding::kUtf8:
        case Encoding::kLatin1: break;
    }
    return e;
}

std::string encoding_text(std::string_view bytes, Encoding like) {
    constexpr size_t kHead = 64u << 10;
    const std::string_view head = bytes.substr(0, kHead);
    const bool whole = bytes.size() <= kHead;
    Encoding e = encoding_guess(head, whole);
    if (e == Encoding::kUtf8 && like == Encoding::kLatin1 && utf8_stray_bytes(head, whole)) e = like;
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
        if (e == Encoding::kLatin1) {
            if (cp < 0x100) {
                out += static_cast<char>(cp);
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

}  // namespace blit
