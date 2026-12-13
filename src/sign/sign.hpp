#pragma once
// Signatures on blit's releases: minisign's (https://jedisct1.github.io/minisign/).
// Two kinds. minisign 2.0's default, SLH-DSA-SHA2-128s (FIPS 205, "SL",
// post-quantum; a .minisig2 file): one signature, over the file's SHA-256
// and the trusted comment, in the context "minisign". And Ed25519 ("-E",
// and every minisign before 2.0; a .minisig file), with the key's SHA-512,
// over the file itself ("Ed", minisign -l) or its BLAKE2b-512 ("ED"), and
// a second signature over the first and the trusted comment. The release's
// public key is in packaging/release-key.pub, built into blit
// (BLIT_RELEASE_KEY); the secret key never goes near GitHub
// (packaging/sign.sh signs a release with it, where it is kept). The
// updater installs nothing whose signature this does not take
// (appupdate.cpp). Ed25519's arithmetic is Monocypher's
// (third_party/monocypher), SLH-DSA's slh-dsa.h's (third_party/slh-dsa),
// the SHAs here. Knows no window.
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace blit {

// SHA-512 of the bytes (64 of them), streamed: init, add, done.
struct Sha512 {
    uint64_t h[8];
    uint8_t buf[128];
    uint64_t total = 0;  // (bytes)
    size_t used = 0;
    Sha512();
    void add(const void* data, size_t n);
    void done(uint8_t out[64]);
};

// SHA-256 of the bytes (32 of them), the same way.
struct Sha256 {
    uint32_t h[8];
    uint8_t buf[64];
    uint64_t total = 0;  // (bytes)
    size_t used = 0;
    Sha256();
    void add(const void* data, size_t n);
    void done(uint8_t out[32]);
};

// A minisign public key, read from its file's text (or the base64 line
// alone): its kind, key id and key (32 bytes either way). False, and why,
// if it is not one.
struct SignKey {
    bool slhdsa = false;  // (else Ed25519)
    uint8_t id[8];
    uint8_t pk[32];
};
bool sign_key_read(std::string_view text, SignKey* out, std::string* why);

// Whether `sig_text` (a .minisig2 or .minisig file's text) is `key`'s
// signature of the file at `path`: of the key's kind, its key id that
// key's, its signature of the file good, and its trusted comment signed
// too (put in *trusted: minisign's "timestamp:... file:..."). False, and
// why, otherwise.
bool sign_verify_file(const SignKey& key, std::string_view sig_text, const std::string& path, std::string* trusted, std::string* why);

// The same over bytes in memory (the tests).
bool sign_verify(const SignKey& key, std::string_view sig_text, std::string_view message, std::string* trusted, std::string* why);

// The file a trusted comment names (minisign's "file:NAME"), "" if none:
// a release's signature is taken only for the file it was made for, so an
// older release's signed file cannot be passed off as a newer one.
std::string sign_trusted_file(std::string_view trusted);

// `blit --verify-release FILE NAME`: FILE checked against FILE.minisig2
// (or, failing that file, FILE.minisig) with release_key(), its trusted
// comment naming NAME. Prints what it found;
// 0 when good, 1 when not (the updater runs it, apart from the window).
int sign_verify_release(const std::string& file, const std::string& name);

// The signature file beside a release's file the key's kind makes:
// ".minisig2" for SLH-DSA, ".minisig" for Ed25519 (minisign's own names).
const char* sign_suffix(const SignKey& key);

// The public keys built into this blit (packaging/release-key.pub's base64
// lines, BLIT_RELEASE_KEY, commas between them): the release key first,
// then any backup keys kept offline, any of whose signatures is taken (a
// lost key does not strand every blit that updates itself). None when it
// was built without one; in a Debug build, BLIT_RELEASE_KEY in the
// environment instead, if set (the tests'). release_key(): the first, ""
// for none.
std::vector<std::string> release_keys();
std::string release_key();

}  // namespace blit
