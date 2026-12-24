// A chunk's packing undone (chunkcodec.hpp).
#include "chunkcodec.hpp"

#include <lz4.h>
#include <zlib.h>
#include <zstd.h>

#include <algorithm>
#include <array>
#include <cstring>

namespace blit {

namespace {

u32 le32(std::string_view b, size_t at) {
    u32 v = 0;
    for (int i = 3; i >= 0; --i) v = v << 8 | static_cast<u8>(b[at + static_cast<size_t>(i)]);
    return v;
}

// zlib's stream or gzip's (one member after another), whichever it is.
bool inflate_all(std::string_view in, std::string* out, u64 most, std::string* why) {
    out->clear();
    z_stream z{};
    if (inflateInit2(&z, 15 + 32) != Z_OK) return *why = "zlib could not start", false;
    z.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(in.data()));
    z.avail_in = static_cast<uInt>(in.size());
    int r = Z_OK;
    while (r == Z_OK) {
        const size_t had = out->size(), room = std::clamp<u64>(most - std::min<u64>(most, had), 1, std::max<u64>(in.size() * 4, 64 << 10));
        out->resize(had + room);
        z.next_out = reinterpret_cast<Bytef*>(out->data() + had);
        z.avail_out = static_cast<uInt>(room);
        r = inflate(&z, Z_NO_FLUSH);
        out->resize(had + room - z.avail_out);
        if (out->size() > most) r = Z_MEM_ERROR;
        if (r == Z_STREAM_END && z.avail_in > 2 && z.next_in[0] == 0x1f && z.next_in[1] == 0x8b) r = inflateReset(&z);
        else if (r == Z_OK && z.avail_out == room && !z.avail_in) r = Z_DATA_ERROR;  // (cut short)
    }
    inflateEnd(&z);
    return r == Z_STREAM_END || (*why = "damaged", false);
}

bool unzstd(std::string_view in, std::string* out, u64 most, std::string* why) {
    const unsigned long long says = ZSTD_getFrameContentSize(in.data(), in.size());
    if (says == ZSTD_CONTENTSIZE_ERROR || (says != ZSTD_CONTENTSIZE_UNKNOWN && says > most)) return *why = "damaged", false;
    out->resize(says == ZSTD_CONTENTSIZE_UNKNOWN ? most : says);  // (a frame that does not say: no more than the chunk)
    const size_t n = ZSTD_decompress(out->data(), out->size(), in.data(), in.size());
    if (ZSTD_isError(n)) return *why = std::string("damaged (") + ZSTD_getErrorName(n) + ")", false;
    out->resize(n);
    return true;
}

// numcodecs' LZ4: the size unpacked, then one block.
bool unlz4(std::string_view in, std::string* out, u64 most, std::string* why) {
    if (in.size() < 4 || le32(in, 0) > most) return *why = "damaged", false;
    out->resize(le32(in, 0));
    const int n = LZ4_decompress_safe(in.data() + 4, out->data(), static_cast<int>(in.size() - 4), static_cast<int>(out->size()));
    return (n >= 0 && static_cast<size_t>(n) == out->size()) || (*why = "damaged", false);
}

// Each cell's first bytes together, then its second bytes... put back.
void unshuffle(std::string_view in, char* out, size_t element) {
    const size_t n = in.size() / element;
    for (size_t b = 0; b < element; ++b)
        for (size_t i = 0; i < n; ++i) out[i * element + b] = in[b * n + i];
    std::memcpy(out + n * element, in.data() + n * element, in.size() - n * element);
}

// The same by bits: a cell's bit b of all cells together (their number a multiple of 8).
void unbitshuffle(std::string_view in, char* out, size_t element) {
    const size_t n = in.size() / element;
    if (n % 8) return void(std::memcpy(out, in.data(), in.size()));
    const size_t row = n / 8;  // (bytes a bit's plane has)
    std::memset(out, 0, n * element);
    for (size_t b = 0; b < element; ++b)
        for (size_t bit = 0; bit < 8; ++bit) {
            const char* plane = in.data() + (b * 8 + bit) * row;
            for (size_t k = 0; k < row; ++k) {
                const u8 v = static_cast<u8>(plane[k]);
                if (!v) continue;
                for (size_t i = 0; i < 8; ++i)
                    if (v >> i & 1) out[(k * 8 + i) * element + b] = static_cast<char>(static_cast<u8>(out[(k * 8 + i) * element + b]) | 1u << bit);
            }
        }
    std::memcpy(out + n * element, in.data() + n * element, in.size() - n * element);
}

// BloscLZ's stream: literals (a count under 32), and matches (their length
// in the top three bits, 255 bytes and more in those after; their distance
// in 13 bits, or 16 more past 8191).
bool unblosclz(std::string_view in, char* out, size_t size) {
    size_t i = 0, o = 0;
    if (in.empty()) return size == 0;
    u32 c = static_cast<u8>(in[i++]) & 31u;
    for (;;) {
        if (c >= 32) {
            size_t length = (c >> 5) - 1, back = static_cast<size_t>(c & 31) << 8;
            const bool far = (c & 31) == 31;
            if (length == 6)
                for (u8 more = 255; more == 255;) {
                    if (i >= in.size()) return false;
                    more = static_cast<u8>(in[i++]);
                    length += more;
                }
            if (i >= in.size()) return false;
            const u8 low = static_cast<u8>(in[i++]);
            length += 3;
            back += low;
            if (low == 255 && far) {
                if (i + 1 >= in.size()) return false;
                back = (static_cast<size_t>(static_cast<u8>(in[i])) << 8) + static_cast<u8>(in[i + 1]) + 8191;
                i += 2;
            }
            ++back;
            if (back > o || o + length > size) return false;
            for (size_t k = 0; k < length; ++k, ++o) out[o] = out[o - back];
        } else {
            const size_t n = c + 1;
            if (i + n > in.size() || o + n > size) return false;
            std::memcpy(out + o, in.data() + i, n);
            i += n, o += n;
        }
        if (i >= in.size()) return o == size;
        c = static_cast<u8>(in[i++]);
    }
}

// What packs a Blosc block, by the number in the container's header.
struct BloscPacker {
    const char* name;
    bool (*unpack)(std::string_view in, char* out, size_t size);
};
constexpr BloscPacker kPackers[] = {
    {"blosclz", unblosclz},
    {"lz4", [](std::string_view in, char* out, size_t size) { return LZ4_decompress_safe(in.data(), out, static_cast<int>(in.size()), static_cast<int>(size)) == static_cast<int>(size); }},
    {"snappy", nullptr},
    {"zlib", [](std::string_view in, char* out, size_t size) {
         uLongf n = size;
         return uncompress(reinterpret_cast<Bytef*>(out), &n, reinterpret_cast<const Bytef*>(in.data()), in.size()) == Z_OK && n == size;
     }},
    {"zstd", [](std::string_view in, char* out, size_t size) { return ZSTD_decompress(out, size, in.data(), in.size()) == size; }},
};

bool unblosc(const ChunkCodec&, std::string_view in, std::string* out, u64 most, std::string* why) { return blosc_unpack(in, out, most, why); }

bool undelta(const ChunkCodec& c, std::string_view in, std::string* out, u64, std::string* why) {
    // (Each number the one before it added: whole ones wrap round, as they did when it was taken.)
    const ArrayType& t = c.type;
    if ((t.kind != 'i' && t.kind != 'u') || t.swap) return *why = "a delta of " + t.name + ", which blit does not undo", false;
    out->assign(in);
    u64 sum = 0;
    for (size_t at = 0; at + t.size <= out->size(); at += t.size) {
        u64 v = 0;
        std::memcpy(&v, out->data() + at, t.size);
        sum += v;
        std::memcpy(out->data() + at, &sum, t.size);
    }
    return true;
}

bool unshuffle_codec(const ChunkCodec& c, std::string_view in, std::string* out, u64, std::string*) {
    out->resize(in.size());
    if (c.element < 2) out->assign(in);
    else unshuffle(in, out->data(), c.element);
    return true;
}

// A checksum of four bytes at the front or the end.
template <bool kFront, class Sum>
bool checked(std::string_view in, std::string* out, std::string* why, Sum sum) {
    if (in.size() < 4) return *why = "damaged", false;
    const std::string_view body = kFront ? in.substr(4) : in.substr(0, in.size() - 4);
    if (sum(body) != le32(in, kFront ? 0 : in.size() - 4)) return *why = "damaged: its checksum is another", false;
    out->assign(body);
    return true;
}

struct Row {
    std::string_view name;
    bool (*unpack)(const ChunkCodec& c, std::string_view in, std::string* out, u64 most, std::string* why);
};
constexpr Row kCodecs[] = {
    {"gzip", [](const ChunkCodec&, std::string_view in, std::string* out, u64 most, std::string* why) { return inflate_all(in, out, most, why); }},
    {"zlib", [](const ChunkCodec&, std::string_view in, std::string* out, u64 most, std::string* why) { return inflate_all(in, out, most, why); }},
    {"zstd", [](const ChunkCodec&, std::string_view in, std::string* out, u64 most, std::string* why) { return unzstd(in, out, most, why); }},
    {"lz4", [](const ChunkCodec&, std::string_view in, std::string* out, u64 most, std::string* why) { return unlz4(in, out, most, why); }},
    {"blosc", unblosc},
    {"shuffle", unshuffle_codec},
    {"delta", undelta},
    {"crc32c", [](const ChunkCodec&, std::string_view in, std::string* out, u64, std::string* why) { return checked<false>(in, out, why, crc32c); }},
    {"crc32", [](const ChunkCodec&, std::string_view in, std::string* out, u64, std::string* why) {
         return checked<true>(in, out, why, [](std::string_view b) { return static_cast<u32>(::crc32(0, reinterpret_cast<const Bytef*>(b.data()), static_cast<uInt>(b.size()))); });
     }},
    {"adler32", [](const ChunkCodec&, std::string_view in, std::string* out, u64, std::string* why) {
         return checked<true>(in, out, why, [](std::string_view b) { return static_cast<u32>(::adler32(1, reinterpret_cast<const Bytef*>(b.data()), static_cast<uInt>(b.size()))); });
     }},
};

}  // namespace

u32 crc32c(std::string_view bytes) {
    static const auto kTable = [] {
        std::array<u32, 256> t{};
        for (u32 i = 0; i < 256; ++i) {
            u32 c = i;
            for (int k = 0; k < 8; ++k) c = c & 1 ? 0x82F63B78u ^ c >> 1 : c >> 1;
            t[i] = c;
        }
        return t;
    }();
    u32 c = ~0u;
    for (const char b : bytes) c = kTable[(c ^ static_cast<u8>(b)) & 0xff] ^ c >> 8;
    return ~c;
}

bool deflate_undone(std::string_view in, u64 size, std::string* out) {
    out->resize(size);
    z_stream z{};
    if (inflateInit2(&z, -15) != Z_OK) return false;
    char none = 0;
    z.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(in.data()));
    z.avail_in = static_cast<uInt>(in.size());
    z.next_out = reinterpret_cast<Bytef*>(size ? out->data() : &none);
    z.avail_out = static_cast<uInt>(size ? size : 1);
    const int r = inflate(&z, Z_FINISH);
    inflateEnd(&z);
    return r == Z_STREAM_END && z.total_out == size;
}

bool blosc_unpack(std::string_view in, std::string* out, u64 most, std::string* why) {
    // Its header: versions, flags, bytes a cell, then its size unpacked, a
    // block's and its own. Then where each block starts; a block is one
    // stream, or one for each byte of a cell.
    if (in.size() < 16) return *why = "damaged", false;
    const u8 flags = static_cast<u8>(in[2]);
    const size_t element = std::max<u8>(1, static_cast<u8>(in[3]));
    const size_t size = le32(in, 4), block = le32(in, 8), packed = le32(in, 12);
    if (size > most || packed > in.size() || (size && !block)) return *why = "damaged", false;
    in = in.substr(0, packed);
    out->resize(size);
    if (!size) return true;
    if (flags & 2) {  // (kept as it was)
        if (in.size() < 16 + size) return *why = "damaged", false;
        std::memcpy(out->data(), in.data() + 16, size);
        return true;
    }
    const size_t which = flags >> 5;
    if (which >= std::size(kPackers)) return *why = "a Blosc container with an unknown packer in it", false;
    const BloscPacker& p = kPackers[which];
    if (!p.unpack) return *why = std::string("Blosc with ") + p.name + " in it, which blit does not unpack", false;
    const size_t blocks = (size + block - 1) / block;
    if (16 + blocks * 4 > in.size()) return *why = "damaged", false;
    std::string held;
    for (size_t k = 0; k < blocks; ++k) {
        const size_t n = std::min(block, size - k * block);
        const bool shuffled = (flags & 1) && element > 1, bits = !shuffled && (flags & 4) && n >= element;
        char* const to = out->data() + k * block;
        held.resize(n);
        char* const raw = shuffled || bits ? held.data() : to;
        const size_t parts = !(flags & 0x10) && element <= 16 && n / element >= 128 && n == block ? element : 1, one = n / parts;
        size_t at = le32(in, 16 + k * 4);
        for (size_t s = 0; s < parts; ++s) {
            if (at + 4 > in.size()) return *why = "damaged", false;
            const size_t length = le32(in, at);
            at += 4;
            if (length > in.size() - at) return *why = "damaged", false;
            const std::string_view piece = in.substr(at, length);
            if (length == one) std::memcpy(raw + s * one, piece.data(), one);
            else if (!p.unpack(piece, raw + s * one, one)) return *why = "damaged", false;
            at += length;
        }
        if (shuffled) unshuffle(std::string_view(held).substr(0, n), to, element);
        else if (bits) unbitshuffle(std::string_view(held).substr(0, n), to, element);
    }
    return true;
}

bool chunk_codec_known(std::string_view name) { return std::ranges::find(kCodecs, name, &Row::name) != std::end(kCodecs); }

bool chunk_unpack(const ChunkCodec& c, std::string* bytes, u64 most, std::string* why) {
    const Row* const r = std::ranges::find(kCodecs, std::string_view(c.name), &Row::name);
    if (r == std::end(kCodecs)) return *why = c.name + ", which blit does not unpack", false;
    std::string out;
    if (!r->unpack(c, *bytes, &out, most, why)) return false;
    *bytes = std::move(out);
    return true;
}

}  // namespace blit
