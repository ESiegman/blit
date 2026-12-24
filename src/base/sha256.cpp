#include "sha256.hpp"

#include <bit>
#include <cstddef>

namespace blit {

namespace {

constexpr u32 kRound[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

void block(std::array<u32, 8>& h, const unsigned char* p) {
    u32 w[64];
    for (size_t i = 0; i < 16; ++i) w[i] = static_cast<u32>(p[4 * i]) << 24 | static_cast<u32>(p[4 * i + 1]) << 16 | static_cast<u32>(p[4 * i + 2]) << 8 | p[4 * i + 3];
    for (size_t i = 16; i < 64; ++i) {
        const u32 a = std::rotr(w[i - 15], 7) ^ std::rotr(w[i - 15], 18) ^ w[i - 15] >> 3;
        const u32 b = std::rotr(w[i - 2], 17) ^ std::rotr(w[i - 2], 19) ^ w[i - 2] >> 10;
        w[i] = w[i - 16] + a + w[i - 7] + b;
    }
    std::array<u32, 8> s = h;
    for (size_t i = 0; i < 64; ++i) {
        const u32 e = std::rotr(s[4], 6) ^ std::rotr(s[4], 11) ^ std::rotr(s[4], 25);
        const u32 t = s[7] + e + ((s[4] & s[5]) ^ (~s[4] & s[6])) + kRound[i] + w[i];
        const u32 a = std::rotr(s[0], 2) ^ std::rotr(s[0], 13) ^ std::rotr(s[0], 22);
        const u32 m = (s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]);
        s = {t + a + m, s[0], s[1], s[2], s[3] + t, s[4], s[5], s[6]};
    }
    for (size_t i = 0; i < 8; ++i) h[i] += s[i];
}

}  // namespace

std::array<u8, 32> sha256(std::string_view bytes) {
    std::array<u32, 8> h = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    const auto* p = reinterpret_cast<const unsigned char*>(bytes.data());
    size_t left = bytes.size();
    for (; left >= 64; p += 64, left -= 64) block(h, p);
    // The end: a one bit, zeros, and how many bits there were.
    unsigned char end[128] = {};
    for (size_t i = 0; i < left; ++i) end[i] = p[i];
    end[left] = 0x80;
    const size_t whole = left < 56 ? 64 : 128;
    const u64 bits = static_cast<u64>(bytes.size()) * 8;
    for (size_t i = 0; i < 8; ++i) end[whole - 1 - i] = static_cast<unsigned char>(bits >> (8 * i));
    block(h, end);
    if (whole == 128) block(h, end + 64);
    std::array<u8, 32> out{};
    for (size_t i = 0; i < 32; ++i) out[i] = static_cast<u8>(h[i / 4] >> (24 - 8 * (i % 4)));
    return out;
}

std::string sha256_hex(std::string_view bytes) {
    std::string s;
    for (const u8 b : sha256(bytes)) s += "0123456789abcdef"[b >> 4], s += "0123456789abcdef"[b & 15];
    return s;
}

}  // namespace blit
