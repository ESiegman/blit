// Checksums, CRCs and hashes worked out (checksum.hpp).
#include "checksum.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>

#include "sign.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

u32 word_at(const char* p) {
    u32 v = 0;
    for (int i = 3; i >= 0; --i) v = v << 8 | static_cast<u8>(p[i]);
    return v;
}
u32 word_be(const char* p) { return std::byteswap(word_at(p)); }

std::string big(u64 v, u32 bytes) {
    std::string s(bytes, '\0');
    for (u32 i = bytes; i-- > 0; v >>= 8) s[i] = static_cast<char>(v);
    return s;
}

// The bytes a piece at a time, so that a stop is heard.
template <typename F>
bool pieces(std::string_view b, const std::stop_token& stop, F&& each) {
    for (; !b.empty(); b.remove_prefix(std::min<size_t>(b.size(), 1u << 20))) {
        if (stop.stop_requested()) return false;
        each(b.substr(0, 1u << 20));
    }
    return true;
}

// ---------------------------------------------------------------- sums

// The sum of its bytes, or of its words of `W` bytes (a last one cut short
// has zeros after it), kept to `Keep` bytes.
template <u32 W, u32 Keep, bool Negated = false>
std::string sum(std::string_view b, std::stop_token stop) {
    u64 s = 0;
    if (!pieces(b, stop, [&](std::string_view p) {
            for (size_t i = 0; i < p.size(); ++i) s += u64{static_cast<u8>(p[i])} << 8 * (i % W);
        }))
        return {};
    return big(Negated ? 0 - s : s, Keep);
}

std::string xor8(std::string_view b, std::stop_token stop) {
    u8 x = 0;
    if (!pieces(b, stop, [&](std::string_view p) {
            for (const char c : p) x ^= static_cast<u8>(c);
        }))
        return {};
    return big(x, 1);
}

// IP's, UDP's and TCP's: ones' complement of the sum of big-endian halves.
std::string internet(std::string_view b, std::stop_token stop) {
    u64 s = 0;
    if (!pieces(b, stop, [&](std::string_view p) {
            for (size_t i = 0; i < p.size(); ++i) s += i % 2 ? static_cast<u8>(p[i]) : u64{static_cast<u8>(p[i])} << 8;
        }))
        return {};
    while (s >> 16) s = (s & 0xFFFF) + (s >> 16);
    return big(~s & 0xFFFF, 2);
}

// Two sums, the second of the first: over bytes (Fletcher-16, Adler-32) or
// little-endian halves (Fletcher-32, a last byte with a zero after it).
template <u32 W, u32 Mod, u32 First>
std::string double_sum(std::string_view b, std::stop_token stop) {
    u64 lo = First, hi = 0;
    if (!pieces(b, stop, [&](std::string_view p) {
            for (size_t i = 0; i < p.size(); i += W) {
                u32 v = static_cast<u8>(p[i]);
                if (W == 2 && i + 1 < p.size()) v |= u32{static_cast<u8>(p[i + 1])} << 8;
                lo += v, hi += lo;
                if (i % 4096 == 0) lo %= Mod, hi %= Mod;  // (4,096 of them fit in 64 bits many times over)
            }
        }))
        return {};
    lo %= Mod, hi %= Mod;
    return W == 1 && Mod == 255 ? big(hi << 8 | lo, 2) : big(hi << 16 | lo, 4);
}

// ---------------------------------------------------------------- hashes

// MD5 (RFC 1321) and SHA-1 (RFC 3174) take 64 bytes at a time and end the
// same way, but for the order of the length's bytes. Neither is safe against
// a file made to fool it; they are here because files still carry them.
template <typename Block>
bool blocks(std::string_view b, bool little, const std::stop_token& stop, Block&& block) {
    const u64 bits = u64{b.size()} * 8;
    if (!pieces(b.substr(0, b.size() / 64 * 64), stop, [&](std::string_view p) {
            for (size_t i = 0; i < p.size(); i += 64) block(p.data() + i);
        }))
        return false;
    std::string end(b.substr(b.size() / 64 * 64));
    end += '\x80';
    end.resize((end.size() + 8 + 63) / 64 * 64, '\0');
    for (u32 i = 0; i < 8; ++i) end[end.size() - 8 + i] = static_cast<char>(bits >> 8 * (little ? i : 7 - i));
    for (size_t i = 0; i < end.size(); i += 64) block(end.data() + i);
    return true;
}

std::string md5(std::string_view b, std::stop_token stop) {
    // (2^32 times the sine of each step's number, as the RFC has them.)
    static constexpr u32 kSine[64] = {
        0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501, 0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
        0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8, 0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
        0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70, 0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
        0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1, 0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391};
    static constexpr int kTurn[4][4] = {{7, 12, 17, 22}, {5, 9, 14, 20}, {4, 11, 16, 23}, {6, 10, 15, 21}};
    u32 h[4] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
    if (!blocks(b, true, stop, [&](const char* p) {
            u32 w[16];
            for (u32 i = 0; i < 16; ++i) w[i] = word_at(p + i * 4);
            u32 a = h[0], c1 = h[1], c = h[2], d = h[3];
            for (u32 i = 0; i < 64; ++i) {
                const u32 f = i < 16 ? (c1 & c) | (~c1 & d) : i < 32 ? (d & c1) | (~d & c) : i < 48 ? c1 ^ c ^ d : c ^ (c1 | ~d);
                const u32 g = i < 16 ? i : i < 32 ? (5 * i + 1) % 16 : i < 48 ? (3 * i + 5) % 16 : 7 * i % 16;
                const u32 t = a + f + kSine[i] + w[g];
                a = d, d = c, c = c1, c1 += std::rotl(t, kTurn[i / 16][i % 4]);
            }
            h[0] += a, h[1] += c1, h[2] += c, h[3] += d;
        }))
        return {};
    std::string out;
    for (const u32 v : h) out += big(std::byteswap(v), 4);
    return out;
}

std::string sha1(std::string_view b, std::stop_token stop) {
    u32 h[5] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0};
    if (!blocks(b, false, stop, [&](const char* p) {
            u32 w[80];
            for (u32 i = 0; i < 16; ++i) w[i] = word_be(p + i * 4);
            for (u32 i = 16; i < 80; ++i) w[i] = std::rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
            u32 a = h[0], c1 = h[1], c = h[2], d = h[3], e = h[4];
            for (u32 i = 0; i < 80; ++i) {
                const u32 f = i < 20 ? (c1 & c) | (~c1 & d) : i < 40 || i >= 60 ? c1 ^ c ^ d : (c1 & c) | (c1 & d) | (c & d);
                static constexpr u32 kAdd[4] = {0x5a827999, 0x6ed9eba1, 0x8f1bbcdc, 0xca62c1d6};
                const u32 t = std::rotl(a, 5) + f + e + kAdd[i / 20] + w[i];
                e = d, d = c, c = std::rotl(c1, 30), c1 = a, a = t;
            }
            h[0] += a, h[1] += c1, h[2] += c, h[3] += d, h[4] += e;
        }))
        return {};
    std::string out;
    for (const u32 v : h) out += big(v, 4);
    return out;
}

// SHA-2's, by sign.hpp's: SHA-224 and SHA-384 are the longer ones started
// elsewhere (FIPS 180-4) and cut.
template <typename Sha, u32 Full, u32 Keep>
std::string sha2(std::string_view b, std::stop_token stop, const auto* first) {
    Sha s;
    if (first)
        for (u32 i = 0; i < 8; ++i) s.h[i] = first[i];
    if (!pieces(b, stop, [&](std::string_view p) { s.add(p.data(), p.size()); })) return {};
    uint8_t out[Full];
    s.done(out);
    return std::string(reinterpret_cast<const char*>(out), Keep);
}
constexpr uint32_t kFirst224[8] = {0xc1059ed8, 0x367cd507, 0x3070dd17, 0xf70e5939, 0xffc00b31, 0x68581511, 0x64f98fa7, 0xbefa4fa4};
constexpr uint64_t kFirst384[8] = {0xcbbb9d5dc1059ed8, 0x629a292a367cd507, 0x9159015a3070dd17, 0x152fecd8f70e5939, 0x67332667ffc00b31, 0x8eb44a8768581511, 0xdb0c2e0d64f98fa7, 0x47b5481dbefa4fa4};
std::string sha224(std::string_view b, std::stop_token stop) { return sha2<Sha256, 32, 28>(b, std::move(stop), kFirst224); }
std::string sha256(std::string_view b, std::stop_token stop) { return sha2<Sha256, 32, 32>(b, std::move(stop), static_cast<const uint32_t*>(nullptr)); }
std::string sha384(std::string_view b, std::stop_token stop) { return sha2<Sha512, 64, 48>(b, std::move(stop), kFirst384); }
std::string sha512(std::string_view b, std::stop_token stop) { return sha2<Sha512, 64, 64>(b, std::move(stop), static_cast<const uint64_t*>(nullptr)); }

CheckKind crc(const char* name, const char* used, const CrcRule& rule) { return {name, CheckKind::kCrc, (rule.width + 7u) / 8u, used, rule, nullptr}; }
CheckKind other(const char* name, CheckKind::Is is, u32 bytes, const char* used, std::string (*work)(std::string_view, std::stop_token)) { return {name, is, bytes, used, {}, work}; }

u64 mirrored(u64 v, u32 width) {
    u64 out = 0;
    for (u32 i = 0; i < width; ++i) out |= (v >> i & 1) << (width - 1 - i);
    return out;
}

}  // namespace

// The register is kept at the low end for a reflected CRC and at the top
// for the others, so that one table walk does every width, eight bytes a step.
Crc::Crc(const CrcRule& rule) : rule_(rule) {
    const u32 up = 64u - rule.width;
    first_ = rule.reflected ? mirrored(rule.init, rule.width) : rule.init << up;
    const u64 poly = rule.reflected ? mirrored(rule.poly, rule.width) : rule.poly << up;
    for (u32 i = 0; i < 256; ++i) {
        u64 r = rule.reflected ? i : u64{i} << 56;
        for (int bit = 0; bit < 8; ++bit) r = rule.reflected ? r >> 1 ^ (r & 1 ? poly : 0) : r << 1 ^ (r >> 63 ? poly : 0);
        step_[0][i] = r;
    }
    for (u32 k = 1; k < 8; ++k)
        for (u32 i = 0; i < 256; ++i) {
            const u64 r = step_[k - 1][i];
            step_[k][i] = rule.reflected ? r >> 8 ^ step_[0][r & 0xFF] : r << 8 ^ step_[0][r >> 56];
        }
    reg_ = first_;
}

void Crc::add(std::string_view b) {
    const auto byte = [&](char c) {
        reg_ = rule_.reflected ? reg_ >> 8 ^ step_[0][(reg_ ^ static_cast<u8>(c)) & 0xFF] : reg_ << 8 ^ step_[0][reg_ >> 56 ^ static_cast<u8>(c)];
    };
    if (rule_.words) {  // (whole words: check_work lets no other length by)
        for (size_t i = 0; i + 4 <= b.size(); i += 4)
            for (int k = 3; k >= 0; --k) byte(b[i + static_cast<size_t>(k)]);
        return;
    }
    const char* p = b.data();
    size_t n = b.size();
    for (; n >= 8; n -= 8, p += 8) {
        const u64 v = reg_ ^ (rule_.reflected ? word_at(p) | u64{word_at(p + 4)} << 32 : u64{word_be(p)} << 32 | word_be(p + 4));
        reg_ = 0;
        for (u32 k = 0; k < 8; ++k) reg_ ^= step_[rule_.reflected ? 7 - k : k][v >> 8 * k & 0xFF];
    }
    for (; n; --n) byte(*p++);
}

u64 Crc::value() const { return (rule_.reflected ? reg_ : reg_ >> (64u - rule_.width)) ^ rule_.xorout; }

const std::vector<CheckKind>& check_kinds() {
    using K = CheckKind;
    static const std::vector<CheckKind> kinds = {
        crc("CRC-32", "zlib, zip, gzip, PNG, Ethernet, U-Boot", {32, 0x04C11DB7, 0xFFFFFFFF, true, 0xFFFFFFFF}),
        crc("CRC-32C", "iSCSI, ext4, Btrfs, SCTP", {32, 0x1EDC6F41, 0xFFFFFFFF, true, 0xFFFFFFFF}),
        crc("CRC-32/MPEG-2", "MPEG, an RP2040's boot2", {32, 0x04C11DB7, 0xFFFFFFFF, false, 0}),
        crc("CRC-32/STM32", "an STM32's CRC unit, fed words", {32, 0x04C11DB7, 0xFFFFFFFF, false, 0, true}),
        crc("CRC-32/BZIP2", "bzip2, an FPGA's bitstream", {32, 0x04C11DB7, 0xFFFFFFFF, false, 0xFFFFFFFF}),
        crc("CRC-32/JAMCRC", "zlib's without its last step", {32, 0x04C11DB7, 0xFFFFFFFF, true, 0}),
        crc("CRC-32, from 0", "ESP-IDF's OTA data", {32, 0x04C11DB7, 0, true, 0xFFFFFFFF}),
        crc("CRC-32/POSIX", "cksum, without the length", {32, 0x04C11DB7, 0, false, 0xFFFFFFFF}),
        crc("CRC-64/XZ", "xz, 7-Zip", {64, 0x42F0E1EBA9EA3693, ~0ull, true, ~0ull}),
        crc("CRC-64/ECMA-182", "tape drives", {64, 0x42F0E1EBA9EA3693, 0, false, 0}),
        crc("CRC-64/ISO", "Go's hash/crc64", {64, 0x1B, ~0ull, true, ~0ull}),
        crc("CRC-24", "OpenPGP's armour", {24, 0x864CFB, 0xB704CE, false, 0}),
        crc("CRC-24/BLE", "Bluetooth LE advertising", {24, 0x00065B, 0x555555, true, 0}),
        crc("CRC-16/ARC", "LHA, ARC", {16, 0x8005, 0, true, 0}),
        crc("CRC-16/MODBUS", "Modbus RTU", {16, 0x8005, 0xFFFF, true, 0}),
        crc("CRC-16/USB", "USB data packets", {16, 0x8005, 0xFFFF, true, 0xFFFF}),
        crc("CRC-16/XMODEM", "XMODEM, ZMODEM, MCUmgr", {16, 0x1021, 0, false, 0}),
        crc("CRC-16/CCITT-FALSE", "Nordic's DFU, many vendors' CCITT", {16, 0x1021, 0xFFFF, false, 0}),
        crc("CRC-16/KERMIT", "Kermit, the true CCITT", {16, 0x1021, 0, true, 0}),
        crc("CRC-16/X-25", "HDLC, PPP, IrDA", {16, 0x1021, 0xFFFF, true, 0xFFFF}),
        crc("CRC-16/MCRF4XX", "MAVLink, RFID", {16, 0x1021, 0xFFFF, true, 0}),
        crc("CRC-16/GENIBUS", "EPC Gen 2 tags", {16, 0x1021, 0xFFFF, false, 0xFFFF}),
        crc("CRC-16/UMTS", "UMTS, Verifone", {16, 0x8005, 0, false, 0}),
        crc("CRC-16/DNP", "DNP3, M-Bus", {16, 0x3D65, 0, true, 0xFFFF}),
        crc("CRC-8", "SMBus, ATM", {8, 0x07, 0, false, 0}),
        crc("CRC-8/MAXIM", "1-Wire", {8, 0x31, 0, true, 0}),
        crc("CRC-8/J1850", "car buses", {8, 0x1D, 0xFF, false, 0xFF}),
        crc("CRC-8/AUTOSAR", "AUTOSAR's 8H2F", {8, 0x2F, 0xFF, false, 0xFF}),
        crc("CRC-8/NRSC-5", "Sensirion's sensors", {8, 0x31, 0xFF, false, 0}),
        other("Adler-32", K::kSum, 4, "zlib's streams", double_sum<1, 65521, 1>),
        other("Fletcher-32", K::kSum, 4, "file systems, network gear", double_sum<2, 65535, 0>),
        other("Fletcher-16", K::kSum, 2, "OSI, small boot loaders", double_sum<1, 255, 0>),
        other("Sum of words", K::kSum, 4, "32-bit little-endian words added", sum<4, 4>),
        other("Sum of words, negated", K::kSum, 4, "an LPC's vector table", sum<4, 4, true>),
        other("Sum of halves", K::kSum, 2, "16-bit little-endian halves added", sum<2, 2>),
        other("Sum of bytes, 32 bits", K::kSum, 4, "boot loaders", sum<1, 4>),
        other("Sum of bytes, 16 bits", K::kSum, 2, "boot loaders", sum<1, 2>),
        other("Sum of bytes", K::kSum, 1, "serial protocols", sum<1, 1>),
        other("Sum of bytes, negated", K::kSum, 1, "Intel HEX's lines", sum<1, 1, true>),
        other("XOR of bytes", K::kSum, 1, "NMEA, serial protocols", xor8),
        other("Internet checksum", K::kSum, 2, "IP, TCP, UDP", internet),
        other("MD5", K::kHash, 16, "downloads, ESP-IDF's partition table", md5),
        other("SHA-1", K::kHash, 20, "Git, FIT images, downloads", sha1),
        other("SHA-224", K::kHash, 28, "", sha224),
        other("SHA-256", K::kHash, 32, "downloads, MCUboot, ESP images", sha256),
        other("SHA-384", K::kHash, 48, "MCUboot, signed firmware", sha384),
        other("SHA-512", K::kHash, 64, "downloads", sha512),
    };
    return kinds;
}

const CheckKind* check_kind(std::string_view name) {
    for (const CheckKind& k : check_kinds())
        if (k.name == name) return &k;
    return nullptr;
}

std::string check_work(const CheckKind& k, std::string_view bytes, std::stop_token stop) {
    if (k.is != CheckKind::kCrc) return k.work(bytes, std::move(stop));
    if (k.crc.words && bytes.size() % 4) return {};
    Crc c(k.crc);
    if (!pieces(bytes, stop, [&](std::string_view p) { c.add(p); })) return {};
    return big(c.value(), k.bytes);
}

std::string check_text(const CheckKind& k, std::string_view value) {
    std::string out = k.is == CheckKind::kHash ? "" : "0x";
    for (const char c : value) {
        const char* const digits = k.is == CheckKind::kHash ? "0123456789abcdef" : "0123456789ABCDEF";
        out += digits[static_cast<u8>(c) >> 4], out += digits[static_cast<u8>(c) & 15];
    }
    return out;
}

std::string check_typed(std::string_view text) {
    text = str_trim(text);
    // (A line of a checksum file: "HASH  NAME", or BSD's "SHA256 (NAME) = HASH".)
    if (const size_t is = text.rfind(") = "); is != std::string_view::npos) text = text.substr(is + 4);
    else if (const size_t gap = text.find("  "); gap != std::string_view::npos && gap >= 8) text = text.substr(0, gap);
    if (text.starts_with("0x") || text.starts_with("0X")) text.remove_prefix(2);
    std::string out;
    int half = -1;
    for (const char c : text) {
        if (c == ' ' || c == ':' || c == '-' || c == '_') continue;
        if (!std::isxdigit(static_cast<unsigned char>(c))) return {};
        const int v = c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10;
        if (half < 0) half = v;
        else out += static_cast<char>(half << 4 | v), half = -1;
    }
    return half < 0 ? out : std::string();
}

}  // namespace blit
