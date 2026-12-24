// The streams unpack.hpp lists, but for LZMA's (unpacklzma.cpp): deflate's
// through zlib, zstd's through the zstd blit_openexr carries, LZ4's, bzip2's
// and LZO's read here.
#include "unpack.hpp"

#include <zlib.h>
#include <zstd.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <utility>

namespace blit {

namespace {

bool too_large(std::string* why) { return *why = "larger than blit unpacks", false; }
bool cut_short(std::string* why) { return *why = "cut short", false; }

// zlib's streams, by the window bits inflateInit2 takes.
bool inflated(std::string_view in, int bits, u64 most, std::string* out, u64* used, std::string* why) {
    z_stream z{};
    if (inflateInit2(&z, bits) != Z_OK) return *why = "zlib could not start", false;
    const size_t start = out->size();
    size_t given = 0;
    std::string buf(1u << 16, '\0');
    int r = Z_OK;
    bool large = false;
    while (r != Z_STREAM_END) {
        if (!z.avail_in && given < in.size()) {
            const size_t n = std::min<size_t>(in.size() - given, 1u << 30);
            z.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(in.data() + given));
            z.avail_in = static_cast<uInt>(n), given += n;
        }
        z.next_out = reinterpret_cast<Bytef*>(buf.data());
        z.avail_out = static_cast<uInt>(buf.size());
        r = inflate(&z, Z_NO_FLUSH);
        if (r != Z_OK && r != Z_STREAM_END) break;
        const size_t made = buf.size() - z.avail_out;
        if (made > most - (out->size() - start)) {
            large = true;
            break;
        }
        out->append(buf.data(), made);
    }
    *used = given - z.avail_in;
    inflateEnd(&z);
    if (large) return too_large(why);
    if (r == Z_BUF_ERROR) return cut_short(why);
    if (r != Z_STREAM_END) return *why = "damaged", false;
    return true;
}

bool unpack_gzip(std::string_view in, u64 most, std::string* out, u64* used, std::string* why) {
    const size_t start = out->size();
    u64 n = 0;
    if (!inflated(in, 16 + MAX_WBITS, most, out, &n, why)) return false;
    *used = n;
    while (in.substr(static_cast<size_t>(*used)).starts_with("\x1F\x8B\x08")) {  // (members one after another are one file)
        const size_t kept = out->size();
        if (!inflated(in.substr(static_cast<size_t>(*used)), 16 + MAX_WBITS, most - (kept - start), out, &n, why)) {
            out->resize(kept);
            break;
        }
        *used += n;
    }
    return true;
}

// ---------------------------------------------------------------- LZ4

// A block's sequences, matches reaching back as far as `from` in *out.
bool lz4_sequences(std::string_view in, size_t from, u64 most, std::string* out, std::string* why) {
    size_t at = 0;
    const size_t start = out->size();
    const auto more = [&](u64* n) {  // (a length past its nibble)
        for (;;) {
            if (at >= in.size()) return false;
            const u8 b = static_cast<u8>(in[at++]);
            *n += b;
            if (b != 255) return true;
        }
    };
    while (at < in.size()) {
        const u8 token = static_cast<u8>(in[at++]);
        u64 literals = token >> 4;
        if (literals == 15 && !more(&literals)) return cut_short(why);
        if (literals > in.size() - at) return cut_short(why);
        if (literals > most - (out->size() - start)) return too_large(why);
        out->append(in.substr(at, static_cast<size_t>(literals)));
        at += static_cast<size_t>(literals);
        if (at == in.size()) return true;  // (the last is literals alone)
        if (in.size() - at < 2) return cut_short(why);
        const size_t back = static_cast<u8>(in[at]) | static_cast<size_t>(static_cast<u8>(in[at + 1])) << 8;
        at += 2;
        u64 length = token & 15;
        if (length == 15 && !more(&length)) return cut_short(why);
        length += 4;
        if (!back || back > out->size() - from) return *why = "damaged", false;
        if (length > most - (out->size() - start)) return too_large(why);
        for (u64 i = 0; i < length; ++i) out->push_back((*out)[out->size() - back]);
    }
    return cut_short(why);
}

bool unpack_lz4(std::string_view in, u64 most, std::string* out, u64* used, std::string* why) {
    PackedBytes b{in};
    const size_t start = out->size();
    u64 at = 0;
    if (b.u32_at(0) == 0x184C2102) {  // (the legacy frame, a Linux kernel's: 8 MB blocks until something else follows)
        at = 4;
        while (b.has(at, 4)) {
            const u32 n = b.u32_at(at);
            if (n == 0x184C2102) {
                at += 4;
                continue;
            }
            if (!n || n > (8u << 20) + (8u << 20) / 255 + 16 || !b.has(at + 4, n)) break;
            const size_t kept = out->size();
            if (!lz4_sequences(b.cut(at + 4, n), kept, std::min<u64>(8u << 20, most - (kept - start)), out, why)) {
                if (kept == start) return false;
                out->resize(kept);
                break;
            }
            at += 4 + u64{n};
            if (out->size() - kept < (8u << 20)) break;  // (only the last is shorter)
        }
        *used = at;
        return out->size() > start ? true : cut_short(why);
    }
    if (b.u32_at(0) != 0x184D2204) return *why = "not an LZ4 frame", false;
    const u32 flags = static_cast<u32>(b.at(4, 1));
    if (flags >> 6 != 1) return *why = "an LZ4 frame of another version", false;
    const u32 size_id = static_cast<u32>(b.at(5, 1)) >> 4 & 7;
    if (size_id < 4) return *why = "damaged", false;
    const u64 block_most = u64{1} << (8 + 2 * size_id);
    at = 6 + (flags & 8 ? 8 : 0) + (flags & 1 ? 4 : 0) + 1;
    if (flags & 1) return *why = "packed with a dictionary it does not carry", false;
    for (;;) {
        const u32 head = b.u32_at(at);
        if (!b.ok) return cut_short(why);
        at += 4;
        if (!head) break;
        const u32 n = head & 0x7FFFFFFF;
        if (n > block_most || !b.has(at, n)) return cut_short(why);
        if (head & 0x80000000) {
            if (n > most - (out->size() - start)) return too_large(why);
            out->append(b.cut(at, n));
        } else if (!lz4_sequences(b.cut(at, n), flags & 0x20 ? out->size() : start, std::min(block_most, most - (out->size() - start)), out, why)) {
            return false;
        }
        at += n + (flags & 0x10 ? 4 : 0);
    }
    at += flags & 4 ? 4 : 0;
    if (at > in.size()) return cut_short(why);
    *used = at;
    return true;
}

// ---------------------------------------------------------------- bzip2

struct BitsMsb {
    std::string_view in;
    size_t at = 0;
    u64 held = 0;
    u32 have = 0;
    bool ok = true;
    u32 take(u32 n) {
        while (have < n) {
            if (at >= in.size()) return ok = false, 0;
            held = held << 8 | static_cast<u8>(in[at++]), have += 8;
        }
        have -= n;
        return static_cast<u32>(held >> have & ((u64{1} << n) - 1));
    }
};

u32 bz_crc(std::string_view s) {
    static const std::array<u32, 256> kTable = [] {
        std::array<u32, 256> t{};
        for (u32 i = 0; i < 256; ++i) {
            u32 c = i << 24;
            for (int k = 0; k < 8; ++k) c = c & 0x80000000 ? c << 1 ^ 0x04C11DB7 : c << 1;
            t[i] = c;
        }
        return t;
    }();
    u32 c = ~0u;
    for (const char ch : s) c = c << 8 ^ kTable[c >> 24 ^ static_cast<u8>(ch)];
    return ~c;
}

struct BzCode {
    std::array<u32, 21> first{}, count{}, index{};
    std::array<u16, 258> symbols{};
};

bool bz_block(BitsMsb& in, u32 level, u64 most, std::string* out, std::string* why) {
    const auto damaged = [&] { return *why = in.ok ? "damaged" : "cut short", false; };
    if (in.take(1)) return *why = "a bzip2 of a kind no longer made (randomised)", false;
    const u32 origin = in.take(24);
    std::array<u8, 256> seen{};
    u32 kinds = 0;
    const u32 rows = in.take(16);
    for (u32 r = 0; r < 16; ++r)
        if (rows >> (15 - r) & 1) {
            const u32 cols = in.take(16);
            for (u32 c = 0; c < 16; ++c)
                if (cols >> (15 - c) & 1) seen[kinds++] = static_cast<u8>(r * 16 + c);
        }
    const u32 groups = in.take(3), choices = in.take(15);
    if (!in.ok || !kinds || groups < 2 || groups > 6 || !choices) return damaged();
    std::vector<u8> chosen(choices);
    std::array<u8, 6> order{0, 1, 2, 3, 4, 5};
    for (u32 i = 0; i < choices; ++i) {
        u32 j = 0;
        while (in.take(1))
            if (++j >= groups) return damaged();
        std::rotate(order.begin(), order.begin() + j, order.begin() + j + 1);
        chosen[i] = order[0];
    }
    const u32 alphabet = kinds + 2;
    std::array<BzCode, 6> codes;
    for (u32 g = 0; g < groups; ++g) {
        std::array<u8, 258> lengths{};
        u32 len = in.take(5);
        for (u32 s = 0; s < alphabet; ++s) {
            for (;;) {
                if (len < 1 || len > 20 || !in.ok) return damaged();
                if (!in.take(1)) break;
                in.take(1) ? --len : ++len;
            }
            lengths[s] = static_cast<u8>(len);
        }
        BzCode& c = codes[g];
        u32 code = 0, at = 0;
        for (u32 l = 1; l <= 20; ++l) {
            c.first[l] = code, c.index[l] = at;
            for (u32 s = 0; s < alphabet; ++s)
                if (lengths[s] == l) c.symbols[at++] = static_cast<u16>(s), ++c.count[l];
            code = (code + c.count[l]) << 1;
        }
    }
    std::vector<u32> block;
    const size_t room = size_t{level} * 100'000;
    std::array<u8, 256> front = seen;
    std::array<u32, 256> count{};
    u32 group = 0, left = 0, run = 0, step = 1;
    for (;;) {
        if (!left) {
            if (group >= choices) return damaged();
            ++group, left = 50;
        }
        --left;
        const BzCode& c = codes[chosen[group - 1]];
        u32 code = 0, len = 0, symbol = ~0u;
        while (++len <= 20) {
            code = code << 1 | in.take(1);
            if (!in.ok) return damaged();
            if (code - c.first[len] < c.count[len] && code >= c.first[len]) {
                symbol = c.symbols[c.index[len] + code - c.first[len]];
                break;
            }
        }
        if (symbol == ~0u) return damaged();
        if (symbol < 2) {  // (a run of the front byte, its length in bijective base 2)
            if (step > room) return damaged();
            run += step << symbol, step <<= 1;
            continue;
        }
        if (run) {
            if (run > room - block.size()) return damaged();
            block.insert(block.end(), run, front[0]);
            count[front[0]] += run;
            run = 0, step = 1;
        }
        if (symbol == alphabet - 1) break;
        const u32 pos = symbol - 1;
        std::rotate(front.begin(), front.begin() + pos, front.begin() + pos + 1);
        if (block.size() >= room) return damaged();
        block.push_back(front[0]), ++count[front[0]];
    }
    if (origin >= block.size()) return damaged();
    u32 sum = 0;
    for (u32& n : count) sum += std::exchange(n, sum);
    for (u32 i = 0; i < block.size(); ++i) block[count[block[i] & 0xFF]++] |= i << 8;
    u32 at = block[origin] >> 8;
    u32 same = 0;
    int last = -1;
    const size_t start = out->size();
    for (size_t i = 0; i < block.size(); ++i) {
        const u32 e = block[at];
        const u8 byte = static_cast<u8>(e);
        at = e >> 8;
        if (same == 4) {  // (four alike, then how many more)
            if (byte > most - (out->size() - start)) return too_large(why);
            out->append(byte, static_cast<char>(last));
            same = 0, last = -1;
            continue;
        }
        same = byte == last ? same + 1 : 1;
        last = byte;
        if (out->size() - start >= most) return too_large(why);
        out->push_back(static_cast<char>(byte));
    }
    return true;
}

bool unpack_bzip2(std::string_view in, u64 most, std::string* out, u64* used, std::string* why) {
    const size_t start = out->size();
    *used = 0;
    while (in.substr(static_cast<size_t>(*used)).starts_with("BZh")) {
        BitsMsb bits{in, static_cast<size_t>(*used) + 3};
        const u32 level = bits.take(8) - '0';
        if (level < 1 || level > 9) return *used ? true : (*why = "damaged", false);
        const size_t kept = out->size();
        u32 all = 0;
        for (;;) {
            const u64 mark = u64{bits.take(24)} << 24 | bits.take(24);
            const u32 crc = bits.take(16) << 16 | bits.take(16);
            if (!bits.ok) return cut_short(why);
            if (mark == 0x177245385090) {
                if (crc != all) return *why = "damaged: its checksum does not match", false;
                break;
            }
            if (mark != 0x314159265359) {
                if (!*used) return *why = "damaged", false;
                return out->resize(kept), true;  // (another file begins as one would)
            }
            const size_t at = out->size();
            if (!bz_block(bits, level, most - (at - start), out, why)) return false;
            if (bz_crc(std::string_view(*out).substr(at)) != crc) return *why = "damaged: its checksum does not match", false;
            all = (all << 1 | all >> 31) ^ crc;
        }
        *used = bits.at - bits.have / 8;
    }
    return *used ? true : (*why = "not a bzip2 stream", false);
}

}  // namespace

bool unpack_zlib(std::string_view in, u64 most, std::string* out, u64* used, std::string* why) { return inflated(in, MAX_WBITS, most, out, used, why); }

bool unpack_zstd(std::string_view in, u64 most, std::string* out, u64* used, std::string* why) {
    ZSTD_DStream* const z = ZSTD_createDStream();
    if (!z) return *why = "zstd could not start", false;
    ZSTD_inBuffer src{in.data(), in.size(), 0};
    std::string buf(ZSTD_DStreamOutSize(), '\0');
    const size_t start = out->size();
    bool ok = true;
    *used = 0;
    while (ok) {
        ZSTD_outBuffer dst{buf.data(), buf.size(), 0};
        const size_t r = ZSTD_decompressStream(z, &dst, &src);
        if (ZSTD_isError(r)) {
            *why = std::string("damaged: ") + ZSTD_getErrorName(r), ok = false;
        } else if (dst.pos > most - (out->size() - start)) {
            ok = too_large(why);
        } else {
            out->append(buf.data(), dst.pos);
            if (!r) {
                *used = src.pos;
                if (!in.substr(src.pos).starts_with("\x28\xB5\x2F\xFD")) break;  // (frames one after another are one file)
            } else if (src.pos == src.size && !dst.pos) {
                ok = cut_short(why);
            }
        }
    }
    ZSTD_freeDStream(z);
    return ok;
}

bool unpack_lz4_block(std::string_view in, u64 most, std::string* out, std::string* why) { return lz4_sequences(in, out->size(), most, out, why); }
bool unpack_lz4_next(std::string_view in, size_t from, u64 most, std::string* out, std::string* why) { return lz4_sequences(in, from, most, out, why); }

bool unpack_lzo_block(std::string_view in, u64 most, std::string* out, std::string* why) {
    const size_t start = out->size();
    size_t at = 0;
    const auto byte = [&]() -> u32 { return at < in.size() ? static_cast<u8>(in[at++]) : (++at, 0u); };
    const auto literals = [&](u64 n) {
        if (at > in.size() || n > in.size() - at) return cut_short(why);
        if (n > most - (out->size() - start)) return too_large(why);
        out->append(in.substr(at, static_cast<size_t>(n))), at += static_cast<size_t>(n);
        return true;
    };
    const auto longer = [&](u64 base) {  // (a length its bits had no room for: zeroes of 255 each, then the rest)
        while (at < in.size() && !in[at]) base += 255, ++at;
        return base + byte();
    };
    u32 before = 0;  // (the literals the last step ended with: 4, a run of them)
    if (!in.empty() && static_cast<u8>(in[0]) > 17) {
        const u32 n = byte() - 17;
        if (!literals(n)) return false;
        before = std::min(n, 4u);
    }
    while (at < in.size()) {
        const u32 t = byte();
        u64 length, back;
        u32 after = t & 3;
        if (t < 16 && !before) {
            if (!literals(t ? t + 3 : longer(18))) return false;
            before = 4;
            continue;
        }
        if (t < 16) {
            back = (u64{byte()} << 2) + (t >> 2) + (before == 4 ? 2049 : 1), length = before == 4 ? 3 : 2;
        } else if (t < 64) {
            const bool far = t < 32;
            const u32 bits = far ? t & 7 : t & 31;
            length = 2 + (bits ? bits : longer(far ? 7 : 31));
            const u32 low = byte(), high = byte();
            after = low & 3;
            back = (high << 6 | low >> 2) + (far ? 16384 + (u64{t & 8} << 11) : 1);
            if (far && back == 16384) return at > in.size() ? cut_short(why) : true;
        } else {
            length = t < 128 ? 3 + (t >> 5 & 1) : 5 + (t >> 5 & 3);
            back = (u64{byte()} << 3) + (t >> 2 & 7) + 1;
        }
        if (at > in.size()) return cut_short(why);
        if (back > out->size() - start) return *why = "damaged", false;
        if (length > most - (out->size() - start)) return too_large(why);
        for (u64 i = 0; i < length; ++i) out->push_back((*out)[out->size() - static_cast<size_t>(back)]);
        if (!literals(after)) return false;
        before = after;
    }
    return cut_short(why);
}

const std::vector<Packing>& packings() {
    using namespace std::string_view_literals;
    static const std::vector<Packing> kPackings = {
        {"gzip", ".gz", {"\x1F\x8B\x08"sv}, true, unpack_gzip},
        {"xz", ".xz", {"\xFD"
                       "7zXZ\0"sv},
         true, unpack_xz},
        {"zstd", ".zst", {"\x28\xB5\x2F\xFD"sv}, true, unpack_zstd},
        {"LZ4", ".lz4", {"\x04\x22\x4D\x18"sv, "\x02\x21\x4C\x18"sv}, true, unpack_lz4},
        {"bzip2", ".bz2", {"BZh"sv}, true, unpack_bzip2},
        // (Neither has a magic of its own: the usual settings' first bytes.)
        {"LZMA", ".lzma", {"\x5D\0\0"sv}, false, unpack_lzma},
        {"zlib", ".zlib", {"\x78\x01"sv, "\x78\x5E"sv, "\x78\x9C"sv, "\x78\xDA"sv}, false, unpack_zlib},
    };
    return kPackings;
}

const Packing* packing_of(std::string_view head) {
    for (const Packing& p : packings())
        for (const std::string_view m : p.magics)
            if (head.starts_with(m)) return &p;
    return nullptr;
}

u64 PackedBytes::at(u64 off, u32 n) {
    if (!has(off, n)) return ok = false, 0;
    u64 v = 0;
    for (u32 i = 0; i < n; ++i) v |= u64{static_cast<u8>(b[static_cast<size_t>(off + (little ? i : n - 1 - i))])} << (8 * i);
    return v;
}

std::string_view PackedBytes::cut(u64 off, u64 n) const { return has(off, n) ? b.substr(static_cast<size_t>(off), static_cast<size_t>(n)) : std::string_view(); }

}  // namespace blit
