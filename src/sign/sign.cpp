#include "sign.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "monocypher.h"
#include "slh-dsa.h"

namespace blit {

// ---------------------------------------------------------------- SHA-512 (FIPS 180-4)

namespace {

constexpr uint64_t kK[80] = {
    0x428a2f98d728ae22, 0x7137449123ef65cd, 0xb5c0fbcfec4d3b2f, 0xe9b5dba58189dbbc, 0x3956c25bf348b538, 0x59f111f1b605d019, 0x923f82a4af194f9b, 0xab1c5ed5da6d8118,
    0xd807aa98a3030242, 0x12835b0145706fbe, 0x243185be4ee4b28c, 0x550c7dc3d5ffb4e2, 0x72be5d74f27b896f, 0x80deb1fe3b1696b1, 0x9bdc06a725c71235, 0xc19bf174cf692694,
    0xe49b69c19ef14ad2, 0xefbe4786384f25e3, 0x0fc19dc68b8cd5b5, 0x240ca1cc77ac9c65, 0x2de92c6f592b0275, 0x4a7484aa6ea6e483, 0x5cb0a9dcbd41fbd4, 0x76f988da831153b5,
    0x983e5152ee66dfab, 0xa831c66d2db43210, 0xb00327c898fb213f, 0xbf597fc7beef0ee4, 0xc6e00bf33da88fc2, 0xd5a79147930aa725, 0x06ca6351e003826f, 0x142929670a0e6e70,
    0x27b70a8546d22ffc, 0x2e1b21385c26c926, 0x4d2c6dfc5ac42aed, 0x53380d139d95b3df, 0x650a73548baf63de, 0x766a0abb3c77b2a8, 0x81c2c92e47edaee6, 0x92722c851482353b,
    0xa2bfe8a14cf10364, 0xa81a664bbc423001, 0xc24b8b70d0f89791, 0xc76c51a30654be30, 0xd192e819d6ef5218, 0xd69906245565a910, 0xf40e35855771202a, 0x106aa07032bbd1b8,
    0x19a4c116b8d2d0c8, 0x1e376c085141ab53, 0x2748774cdf8eeb99, 0x34b0bcb5e19b48a8, 0x391c0cb3c5c95a63, 0x4ed8aa4ae3418acb, 0x5b9cca4f7763e373, 0x682e6ff3d6b2b8a3,
    0x748f82ee5defb2fc, 0x78a5636f43172f60, 0x84c87814a1f0ab72, 0x8cc702081a6439ec, 0x90befffa23631e28, 0xa4506cebde82bde9, 0xbef9a3f7b2c67915, 0xc67178f2e372532b,
    0xca273eceea26619c, 0xd186b8c721c0c207, 0xeada7dd6cde0eb1e, 0xf57d4f7fee6ed178, 0x06f067aa72176fba, 0x0a637dc5a2c898a6, 0x113f9804bef90dae, 0x1b710b35131c471b,
    0x28db77f523047d84, 0x32caab7b40c72493, 0x3c9ebe0a15c9bebc, 0x431d67c49c100d4c, 0x4cc5d4becb3e42b6, 0x597f299cfc657e2a, 0x5fcb6fab3ad6faec, 0x6c44198c4a475817,
};

uint64_t rotr(uint64_t x, int n) { return (x >> n) | (x << (64 - n)); }

void block(uint64_t h[8], const uint8_t* p) {
    uint64_t w[80];
    for (int i = 0; i < 16; ++i) {
        uint64_t v = 0;
        for (int k = 0; k < 8; ++k) v = (v << 8) | p[i * 8 + k];
        w[i] = v;
    }
    for (int i = 16; i < 80; ++i) {
        const uint64_t s0 = rotr(w[i - 15], 1) ^ rotr(w[i - 15], 8) ^ (w[i - 15] >> 7);
        const uint64_t s1 = rotr(w[i - 2], 19) ^ rotr(w[i - 2], 61) ^ (w[i - 2] >> 6);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint64_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
    for (int i = 0; i < 80; ++i) {
        const uint64_t t1 = hh + (rotr(e, 14) ^ rotr(e, 18) ^ rotr(e, 41)) + ((e & f) ^ (~e & g)) + kK[i] + w[i];
        const uint64_t t2 = (rotr(a, 28) ^ rotr(a, 34) ^ rotr(a, 39)) + ((a & b) ^ (a & c) ^ (b & c));
        hh = g, g = f, f = e, e = d + t1, d = c, c = b, b = a, a = t1 + t2;
    }
    h[0] += a, h[1] += b, h[2] += c, h[3] += d, h[4] += e, h[5] += f, h[6] += g, h[7] += hh;
}

}  // namespace

Sha512::Sha512() {
    static constexpr uint64_t kInit[8] = {0x6a09e667f3bcc908, 0xbb67ae8584caa73b, 0x3c6ef372fe94f82b, 0xa54ff53a5f1d36f1,
                                          0x510e527fade682d1, 0x9b05688c2b3e6c1f, 0x1f83d9abfb41bd6b, 0x5be0cd19137e2179};
    std::memcpy(h, kInit, sizeof h);
}

void Sha512::add(const void* data, size_t n) {
    const auto* p = static_cast<const uint8_t*>(data);
    total += n;
    while (n > 0) {
        const size_t take = std::min(n, sizeof buf - used);
        std::memcpy(buf + used, p, take);
        used += take, p += take, n -= take;
        if (used == sizeof buf) block(h, buf), used = 0;
    }
}

void Sha512::done(uint8_t out[64]) {
    const uint64_t bits = total * 8;
    buf[used++] = 0x80;
    if (used > 112) {
        std::memset(buf + used, 0, sizeof buf - used);
        block(h, buf);
        used = 0;
    }
    std::memset(buf + used, 0, 120 - used);  // (the length's top 64 bits: 0)
    for (int k = 0; k < 8; ++k) buf[120 + k] = static_cast<uint8_t>(bits >> (56 - 8 * k));
    block(h, buf);
    for (int i = 0; i < 8; ++i)
        for (int k = 0; k < 8; ++k) out[i * 8 + k] = static_cast<uint8_t>(h[i] >> (56 - 8 * k));
}

// ---------------------------------------------------------------- SHA-256 (FIPS 180-4)

namespace {

constexpr uint32_t kK256[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74,
    0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d,
    0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e,
    0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5,
    0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

uint32_t rotr32(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

void block256(uint32_t h[8], const uint8_t* p) {
    uint32_t w[64];
    for (int i = 0; i < 16; ++i) w[i] = uint32_t(p[i * 4]) << 24 | uint32_t(p[i * 4 + 1]) << 16 | uint32_t(p[i * 4 + 2]) << 8 | p[i * 4 + 3];
    for (int i = 16; i < 64; ++i) {
        const uint32_t s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
        const uint32_t s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
    for (int i = 0; i < 64; ++i) {
        const uint32_t t1 = hh + (rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25)) + ((e & f) ^ (~e & g)) + kK256[i] + w[i];
        const uint32_t t2 = (rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        hh = g, g = f, f = e, e = d + t1, d = c, c = b, b = a, a = t1 + t2;
    }
    h[0] += a, h[1] += b, h[2] += c, h[3] += d, h[4] += e, h[5] += f, h[6] += g, h[7] += hh;
}

}  // namespace

Sha256::Sha256() {
    static constexpr uint32_t kInit[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    std::memcpy(h, kInit, sizeof h);
}

void Sha256::add(const void* data, size_t n) {
    const auto* p = static_cast<const uint8_t*>(data);
    total += n;
    while (n > 0) {
        const size_t take = std::min(n, sizeof buf - used);
        std::memcpy(buf + used, p, take);
        used += take, p += take, n -= take;
        if (used == sizeof buf) block256(h, buf), used = 0;
    }
}

void Sha256::done(uint8_t out[32]) {
    const uint64_t bits = total * 8;
    buf[used++] = 0x80;
    if (used > 56) {
        std::memset(buf + used, 0, sizeof buf - used);
        block256(h, buf);
        used = 0;
    }
    std::memset(buf + used, 0, 56 - used);
    for (int k = 0; k < 8; ++k) buf[56 + k] = static_cast<uint8_t>(bits >> (56 - 8 * k));
    block256(h, buf);
    for (int i = 0; i < 8; ++i)
        for (int k = 0; k < 4; ++k) out[i * 4 + k] = static_cast<uint8_t>(h[i] >> (24 - 8 * k));
}

// ---------------------------------------------------------------- minisign

namespace {

bool base64(std::string_view in, std::vector<uint8_t>* out) {
    out->clear();
    uint32_t acc = 0;
    int bits = 0;
    for (const char c : in) {
        int v;
        if (c >= 'A' && c <= 'Z') v = c - 'A';
        else if (c >= 'a' && c <= 'z') v = c - 'a' + 26;
        else if (c >= '0' && c <= '9') v = c - '0' + 52;
        else if (c == '+') v = 62;
        else if (c == '/') v = 63;
        else if (c == '=') break;
        else if (c == '\r' || c == ' ') continue;
        else return false;
        acc = (acc << 6) | static_cast<uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out->push_back(static_cast<uint8_t>(acc >> bits));
        }
    }
    return true;
}

// The file's lines, without their line ends.
std::vector<std::string_view> lines_of(std::string_view text) {
    std::vector<std::string_view> out;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        std::string_view l = text.substr(at, nl - at);
        if (!l.empty() && l.back() == '\r') l.remove_suffix(1);
        out.push_back(l);
        at = nl + 1;
    }
    return out;
}

struct Sig {
    bool slhdsa = false;     // ("SL": the signature slhdsa_BYTES, no global one)
    bool prehashed = false;  // ("ED")
    uint8_t id[8];
    std::vector<uint8_t> sig;
    std::string trusted;
    uint8_t global[64];
};

bool sig_read(std::string_view text, Sig* s, std::string* why) {
    const std::vector<std::string_view> l = lines_of(text);
    if (l.size() < 3 || !l[0].starts_with("untrusted comment:") || !l[2].starts_with("trusted comment: ")) return *why = "not a minisign signature", false;
    std::vector<uint8_t> b;
    if (!base64(l[1], &b) || b.size() < 10) return *why = "not a minisign signature (its first line of base64)", false;
    s->slhdsa = b[0] == 'S' && b[1] == 'L';
    if (s->slhdsa) s->prehashed = true;
    else if (b[0] == 'E' && b[1] == 'd') s->prehashed = false;
    else if (b[0] == 'E' && b[1] == 'D') s->prehashed = true;
    else return *why = "a signature of a kind minisign does not make", false;
    if (b.size() != 10 + (s->slhdsa ? slhdsa_BYTES : 64)) return *why = "the signature is cut short or damaged", false;
    std::memcpy(s->id, b.data() + 2, 8);
    s->sig.assign(b.begin() + 10, b.end());
    s->trusted = std::string(l[2].substr(17));
    for (const char c : s->trusted)
        if ((static_cast<unsigned char>(c) < 0x20 && c != '\t') || c == 0x7f) return *why = "its trusted comment holds what is not text", false;
    if (s->slhdsa) return true;  // (its one signature has the trusted comment in it)
    if (l.size() < 4 || !base64(l[3], &b) || b.size() != 64) return *why = "not a minisign signature (its global signature)", false;
    std::memcpy(s->global, b.data(), 64);
    return true;
}

// Ed25519's check of a signature whose message SHA-512 has been given,
// after R and A, by `feed`.
template <typename Feed>
bool ed25519_check(const uint8_t sig[64], const uint8_t pk[32], Feed feed) {
    Sha512 h;
    h.add(sig, 32);
    h.add(pk, 32);
    feed(h);
    uint8_t full[64], reduced[32];
    h.done(full);
    crypto_eddsa_reduce(reduced, full);
    return crypto_eddsa_check_equation(sig, pk, reduced) == 0;
}

// The signature (and its global one) checked, the message given by
// `whole` (for "Ed": the message itself into the hash), its BLAKE2b-512
// by `blake` (for "ED") or its SHA-256 by `sha256` (for "SL").
template <typename Whole, typename Blake, typename Sha>
bool check(const SignKey& key, std::string_view sig_text, Whole whole, Blake blake, Sha sha256, std::string* trusted, std::string* why) {
    Sig s;
    if (!sig_read(sig_text, &s, why)) return false;
    if (s.slhdsa != key.slhdsa)
        return *why = s.slhdsa ? "an SLH-DSA signature, but this blit's key is an Ed25519 one" : "an Ed25519 signature, but this blit's key is an SLH-DSA one", false;
    if (std::memcmp(s.id, key.id, 8) != 0) return *why = "signed with another key than this blit's", false;
    if (s.slhdsa) {
        // (minisign 2.0: SLH-DSA over SHA-256(file) || trusted comment, its context "minisign")
        std::vector<uint8_t> message(32);
        if (!sha256(message.data())) return *why = "the file could not be read", false;
        message.insert(message.end(), s.trusted.begin(), s.trusted.end());
        static constexpr char kCtx[] = "minisign";
        if (slhdsa_verify_detached_ctx(s.sig.data(), s.sig.size(), message.data(), message.size(), reinterpret_cast<const uint8_t*>(kCtx), sizeof kCtx - 1, key.pk) != 0)
            return *why = "the signature does not match the file and its trusted comment", false;
        *trusted = s.trusted;
        return true;
    }
    bool good;
    if (s.prehashed) {
        uint8_t digest[64];
        if (!blake(digest)) return *why = "the file could not be read", false;
        good = ed25519_check(s.sig.data(), key.pk, [&](Sha512& h) { h.add(digest, 64); });
    } else {
        bool read = true;
        good = ed25519_check(s.sig.data(), key.pk, [&](Sha512& h) { read = whole(h); });
        if (!read) return *why = "the file could not be read", false;
    }
    if (!good) return *why = "the signature does not match the file", false;
    std::string both(reinterpret_cast<const char*>(s.sig.data()), 64);
    both += s.trusted;
    if (!ed25519_check(s.global, key.pk, [&](Sha512& h) { h.add(both.data(), both.size()); })) return *why = "the trusted comment's signature does not match", false;
    *trusted = s.trusted;
    return true;
}

}  // namespace

bool sign_key_read(std::string_view text, SignKey* out, std::string* why) {
    std::string_view line;
    for (const std::string_view l : lines_of(text))
        if (!l.empty() && !l.starts_with("untrusted comment:")) {
            line = l;
            break;
        }
    std::vector<uint8_t> b;
    if (line.empty() || !base64(line, &b) || b.size() != 42) return *why = "not a minisign public key", false;
    if (b[0] == 'S' && b[1] == 'L') out->slhdsa = true;  // (minisign 2.0's default)
    else if (b[0] == 'E' && b[1] == 'd') out->slhdsa = false;
    else return *why = "not a minisign public key (of a kind it does not make)", false;
    std::memcpy(out->id, b.data() + 2, 8);
    std::memcpy(out->pk, b.data() + 10, 32);
    return true;
}

bool sign_verify(const SignKey& key, std::string_view sig_text, std::string_view message, std::string* trusted, std::string* why) {
    return check(
        key, sig_text,
        [&](Sha512& h) {
            h.add(message.data(), message.size());
            return true;
        },
        [&](uint8_t digest[64]) {
            crypto_blake2b(digest, 64, reinterpret_cast<const uint8_t*>(message.data()), message.size());
            return true;
        },
        [&](uint8_t digest[32]) {
            Sha256 h;
            h.add(message.data(), message.size());
            h.done(digest);
            return true;
        },
        trusted, why);
}

bool sign_verify_file(const SignKey& key, std::string_view sig_text, const std::string& path, std::string* trusted, std::string* why) {
    auto each = [&](auto take) {
        FILE* f = std::fopen(path.c_str(), "rb");
        if (!f) return false;
        std::vector<char> buf(1u << 20);
        for (size_t n; (n = std::fread(buf.data(), 1, buf.size(), f)) > 0;) take(buf.data(), n);
        const bool ok = !std::ferror(f);
        std::fclose(f);
        return ok;
    };
    return check(
        key, sig_text, [&](Sha512& h) { return each([&](const char* p, size_t n) { h.add(p, n); }); },
        [&](uint8_t digest[64]) {
            crypto_blake2b_ctx c;
            crypto_blake2b_init(&c, 64);
            const bool ok = each([&](const char* p, size_t n) { crypto_blake2b_update(&c, reinterpret_cast<const uint8_t*>(p), n); });
            crypto_blake2b_final(&c, digest);
            return ok;
        },
        [&](uint8_t digest[32]) {
            Sha256 h;
            const bool ok = each([&](const char* p, size_t n) { h.add(p, n); });
            h.done(digest);
            return ok;
        },
        trusted, why);
}

std::string sign_trusted_file(std::string_view trusted) {
    // (minisign: "timestamp:N\tfile:NAME\thashed"; NAME as given to minisign -m, its folders taken off here)
    const size_t at = trusted.find("file:");
    if (at == std::string_view::npos || (at > 0 && trusted[at - 1] != '\t' && trusted[at - 1] != ' ')) return {};
    std::string_view name = trusted.substr(at + 5);
    name = name.substr(0, name.find('\t'));
    if (const size_t slash = name.find_last_of('/'); slash != std::string_view::npos) name.remove_prefix(slash + 1);
    return std::string(name);
}

int sign_verify_release(const std::string& file, const std::string& name) {
    const std::vector<std::string> keys = release_keys();
    if (keys.empty()) {
        std::fprintf(stderr, "this blit was built without a release key\n");
        return 1;
    }
    // (Each key built in, the release key first, then its backups: a
    // release signed with any of them is taken, so that losing one key
    // does not strand every blit that updates itself.)
    std::string why, trusted;
    bool good = false, any_sig = false;
    for (const std::string& key_text : keys) {
        SignKey key;
        std::string said;
        if (!sign_key_read(key_text, &key, &said)) {
            why = "the release key built in: " + said;
            continue;
        }
        // (The key's own kind's file first; a signature's own kind is in it, so the other name is taken too.)
        const std::string mine = file + sign_suffix(key), other = file + (key.slhdsa ? ".minisig" : ".minisig2");
        FILE* f = std::fopen(mine.c_str(), "rb");
        if (!f) f = std::fopen(other.c_str(), "rb");
        if (!f) {
            if (!any_sig) why = "no signature (" + mine + ")";
            continue;
        }
        any_sig = true;
        std::string sig;
        char buf[4096];
        for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0 && sig.size() < 65536;) sig.append(buf, n);
        std::fclose(f);
        if (sign_verify_file(key, sig, file, &trusted, &said)) {
            good = true;
            break;
        }
        why = said;
    }
    if (!good) {
        std::fprintf(stderr, "%s\n", why.c_str());
        return 1;
    }
    if (const std::string signed_for = sign_trusted_file(trusted); signed_for != name) {
        std::fprintf(stderr, "its signature is for %s, not %s\n", signed_for.empty() ? "no file it names" : signed_for.c_str(), name.c_str());
        return 1;
    }
    std::printf("good: %s\n", trusted.c_str());
    return 0;
}

const char* sign_suffix(const SignKey& key) { return key.slhdsa ? ".minisig2" : ".minisig"; }

#ifndef BLIT_RELEASE_KEY
#define BLIT_RELEASE_KEY ""
#endif

std::vector<std::string> release_keys() {
    std::string all = BLIT_RELEASE_KEY;
#if BLIT_DEV
    if (const char* own = std::getenv("BLIT_RELEASE_KEY")) all = own;
#endif
    std::vector<std::string> out;
    for (size_t at = 0; at < all.size();) {
        size_t comma = all.find(',', at);
        if (comma == std::string::npos) comma = all.size();
        if (comma > at) out.push_back(all.substr(at, comma - at));
        at = comma + 1;
    }
    return out;
}

std::string release_key() {
    const std::vector<std::string> keys = release_keys();
    return keys.empty() ? std::string() : keys.front();
}

}  // namespace blit
