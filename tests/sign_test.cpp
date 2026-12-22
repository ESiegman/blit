// Release signatures (sign.hpp): SHA-512 and SHA-256 against FIPS's and
// Python's answers, and minisign's files: Ed25519 (prehashed and legacy),
// against signatures Python's cryptography made with a fixed key (seed
// 00 01 .. 1f), and SLH-DSA (minisign 2.0's), against signatures OpenSSL
// made (sign_test_slhdsa.inc): good ones taken, and each way of being
// wrong refused.
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <string>

#include "scratch.hpp"
#include "sign.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string hex(const uint8_t* p, size_t n) {
    static const char* d = "0123456789abcdef";
    std::string s;
    for (size_t i = 0; i < n; ++i) s += d[p[i] >> 4], s += d[p[i] & 15];
    return s;
}

static std::string sha512(const std::string& m, size_t piece = 0) {
    Sha512 h;
    if (!piece) h.add(m.data(), m.size());
    else
        for (size_t at = 0; at < m.size(); at += piece) h.add(m.data() + at, std::min(piece, m.size() - at));
    uint8_t out[64];
    h.done(out);
    return hex(out, 64);
}

static std::string sha256(const std::string& m, size_t piece = 0) {
    Sha256 h;
    if (!piece) h.add(m.data(), m.size());
    else
        for (size_t at = 0; at < m.size(); at += piece) h.add(m.data() + at, std::min(piece, m.size() - at));
    uint8_t out[32];
    h.done(out);
    return hex(out, 32);
}

#include "sign_test_slhdsa.inc"

static const char* kPub = "untrusted comment: minisign public key 1\nRWTvzauJZ0UjAQOhB7/zzhC+HXDdGOdLwJln5NYwm6UNXx3chmQSVTG4\n";
static const char* kSigPre = "untrusted comment: signature from minisign secret key\nRUTvzauJZ0UjAZHNmfxAm9h16gttDzxIkmAwvH854cwXvoqvYb2evV14oXMPNmgAptcyM15WRXhmKdmOVY2T+whoLIyVy8F9gQI=\ntrusted comment: timestamp:1765000000\tfile:blit-1.0.0.zip\thashed\nuUqDsScK2x0lGHHJak1PIb6Fab9UGVXRwDGX9x7bjnuqXBWGzXVylGYlpOLkCowmugooPvvTGRpczpxlOnJUBw==\n";
static const char* kSigLegacy = "untrusted comment: signature from minisign secret key\nRWTvzauJZ0UjAc3wyenKjn+AbSd/+c3PtOieZAsIulO75oDqlRi9g3/mx5dce7ylWdSR1HYZZoaruwfNWbz/JpdO2KwwyTpujAY=\ntrusted comment: timestamp:1765000000\tfile:blit-1.0.0.zip\thashed\nEJWmUYuGTlwYdyYmYkrfTnw61DYAjcIpndgfQ+iiRGqSeIUUnvIYRyIc3Q3bT1uRpXxdWskruvWK3mzep2/mDg==\n";
static const char* kSha512Abc = "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f";
static const char* kSha512Long = "67ba5535a46e3f86dbfbed8cbbaf0125c76ed549ff8b0b9e03e0c88cf90fa634fa7b12b47d77b694de488ace8d9a65967dc96df599727d3292a8d9d447709c97";
static const char* kSha512_111 = "419c4a5a61a60515b115bc4c67f412b9d5e3a9b044451cccf91fd9cf917ff1488c05942ea6598d2fc40183befd85786cff8ac0bcd5fd7fff666968a198f22e21";
static const char* kSha512_112 = "fd29e3caf85c0e469f0f157a3d8dad942e776c4cf8fcd1e10fc5592af6024ade7e2c163a127cee9f6053311cae50c40d682260c8f1d4d2b63608a55a66e44f1d";
static const char* kSigOther = "untrusted comment: x\nRWTvzauJZ0UjAcYdeGT/wgM5vmtLBMJZ2hznb5KzdmCudHbHZ961EBNJUhqVdDi+uuEUiwBGtfVimpjh5RX8jjphvZqVRPIlKAQ=\ntrusted comment: t\n2ERmELjKNVmo0x7LV47KMLsMjL+PJw1vkS6n2pGS1f7AAxCxOpPkErIjpeJqBgia5HxYZZwboVivFjYn9NpIDg==\n";

static std::string verdict(const SignKey& k, const std::string& sig, const std::string& msg) {
    std::string trusted, why;
    return sign_verify(k, sig, msg, &trusted, &why) ? "good: " + trusted : "refused: " + why;
}

int main() {
    check("SHA-512 of abc", sha512("abc"), kSha512Abc);
    check("of 1000 bytes", sha512(std::string(1000, 'a')), kSha512Long);
    check("of 1000 bytes, given 7 at a time", sha512(std::string(1000, 'a'), 7), kSha512Long);
    check("of 111 bytes (the length fits the last block)", sha512(std::string(111, 'b')), kSha512_111);
    check("of 112 bytes (a block more for it)", sha512(std::string(112, 'b')), kSha512_112);

    check("SHA-256 of abc", sha256("abc"), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    check("of 1000 bytes, given 7 at a time", sha256(std::string(1000, 'a'), 7), "41edece42d63e8d9bf515a9ba6932e1c20cbc9f5a5d134645adb5db1b9737ea3");
    check("of 55 bytes (the length fits the last block)", sha256(std::string(55, 'b')), "eb2c86e932179f4ba13fe8715a26124b77d6bad290b9b4c1cc140cf633300c19");
    check("of 56 bytes (a block more for it)", sha256(std::string(56, 'b')), "a5fc6e203a4c2b657d0d153885932414b2ffc6a93f0f8bf8b3183315e5a7212c");

    SignKey k;
    std::string why;
    check("the public key read", sign_key_read(kPub, &k, &why) ? "yes" : why, "yes");
    check("its base64 line alone too", sign_key_read("RWTvzauJZ0UjAQOhB7/zzhC+HXDdGOdLwJln5NYwm6UNXx3chmQSVTG4", &k, &why) ? "yes" : why, "yes");
    SignKey bad;
    check("not a key", sign_key_read("untrusted comment: x\nAAAA\n", &bad, &why) ? "yes" : why, "not a minisign public key");

    std::string msg;
    for (int i = 0; i < 1000; ++i) msg += "blit release ";
    const std::string trusted = "timestamp:1765000000\tfile:blit-1.0.0.zip\thashed";
    check("minisign's default (BLAKE2b-512 signed)", verdict(k, kSigPre, msg), "good: " + trusted);
    check("legacy (the file itself signed)", verdict(k, kSigLegacy, msg), "good: " + trusted);
    std::string changed = msg;
    changed[500] ^= 1;
    check("a changed file", verdict(k, kSigPre, changed), "refused: the signature does not match the file");
    check("a changed file (legacy)", verdict(k, kSigLegacy, changed), "refused: the signature does not match the file");
    std::string comment = kSigPre;
    comment.replace(comment.find("1765000000"), 10, "1765000001");
    check("a changed trusted comment", verdict(k, comment, msg), "refused: the trusted comment's signature does not match");
    check("another key's signature, its id made this key's", verdict(k, kSigOther, msg), "refused: the signature does not match the file");
    std::string other_id = kSigPre;
    other_id[other_id.find("RUTv") + 3] = 'w';
    check("a signature by another key's id", verdict(k, other_id, msg).substr(0, 9), "refused: ");
    check("not a signature", verdict(k, "hello\n", msg), "refused: not a minisign signature");

    check("the file a trusted comment names", sign_trusted_file(trusted), "blit-1.0.0.zip");
    check("its folders left out", sign_trusted_file("timestamp:1\tfile:out/blit-1.0.0.zip"), "blit-1.0.0.zip");
    check("none named", sign_trusted_file("timestamp:1"), "");
    check("not a word ending in file:", sign_trusted_file("profile:x"), "");

    // SLH-DSA (minisign 2.0's default): one signature, over the file's SHA-256 and the trusted comment.
    SignKey sl;
    check("an SLH-DSA public key read", sign_key_read(kPubSl, &sl, &why) ? "yes" : why, "yes");
    check("as SLH-DSA", sl.slhdsa ? "yes" : "no", "yes");
    check("an Ed25519 key's kind", k.slhdsa ? "yes" : "no", "no");
    check("their signature files", std::string(sign_suffix(sl)) + " " + sign_suffix(k), ".minisig2 .minisig");
    check("an SLH-DSA signature", verdict(sl, kSigSl, msg), "good: " + trusted);
    check("a changed file (SLH-DSA)", verdict(sl, kSigSl, changed), "refused: the signature does not match the file and its trusted comment");
    std::string sl_comment = kSigSl;
    sl_comment.replace(sl_comment.find("1765000000"), 10, "1765000001");
    check("a changed trusted comment (SLH-DSA)", verdict(sl, sl_comment, msg), "refused: the signature does not match the file and its trusted comment");
    check("another SLH-DSA key's signature, its id made this key's", verdict(sl, kSigSlOther, msg), "refused: the signature does not match the file and its trusted comment");
    std::string sl_cut = kSigSl;
    sl_cut.erase(sl_cut.find("U0w") + 100, 8);
    check("a signature cut short", verdict(sl, sl_cut, msg), "refused: the signature is cut short or damaged");
    std::string sl_id = kSigSl;
    sl_id[sl_id.find("U0w") + 4] ^= 1;
    check("a signature by another key's id (SLH-DSA)", verdict(sl, sl_id, msg), "refused: signed with another key than this blit's");
    check("an SLH-DSA signature, an Ed25519 key", verdict(k, kSigSl, msg), "refused: an SLH-DSA signature, but this blit's key is an Ed25519 one");
    check("an Ed25519 signature, an SLH-DSA key", verdict(sl, kSigPre, msg), "refused: an Ed25519 signature, but this blit's key is an SLH-DSA one");
    std::string sl_bad = kSigSl;
    sl_bad.replace(sl_bad.find("file:"), 0, "\x01");
    check("a trusted comment of what is not text", verdict(sl, sl_bad, msg), "refused: its trusted comment holds what is not text");

    // The file read in pieces, as the updater reads a release's.
    std::string path_name = scratch_name("blit-sign-XXXXXX");
    char* const path = path_name.data();
    const int fd = mkstemp(path);
    if (fd < 0) return 1;
    (void)!write(fd, msg.data(), msg.size());
    close(fd);
    std::string t;
    check("a file, prehashed", sign_verify_file(k, kSigPre, path, &t, &why) ? "good" : why, "good");
    check("a file, legacy", sign_verify_file(k, kSigLegacy, path, &t, &why) ? "good" : why, "good");
    check("no such file", sign_verify_file(k, kSigPre, "/nonexistent/blit", &t, &why) ? "good" : why, "the file could not be read");
    check("a file, SLH-DSA", sign_verify_file(sl, kSigSl, path, &t, &why) ? "good: " + t : why, "good: " + trusted);
    check("no such file (SLH-DSA)", sign_verify_file(sl, kSigSl, "/nonexistent/blit", &t, &why) ? "good" : why, "the file could not be read");
    unlink(path);

    if (!failed) std::printf("sign: all passed\n");
    return failed ? 1 : 0;
}
