#pragma once
// Signatures on blit's releases: minisign's (https://jedisct1.github.io/minisign/),
// Ed25519 with the key's SHA-512, over the file itself ("Ed", minisign -l)
// or its BLAKE2b-512 ("ED", minisign's default), and the second signature
// over the first and the trusted comment. The release's public key is in
// packaging/release-key.pub, built into blit (BLIT_RELEASE_KEY); the secret
// key never goes near GitHub (packaging/sign.sh signs a release with it,
// where it is kept). The updater installs nothing whose signature this
// does not take (appupdate.cpp). Ed25519's arithmetic is Monocypher's
// (third_party/monocypher), its SHA-512 here. Knows no window.
#include <cstdint>
#include <string>
#include <string_view>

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

// A minisign public key, read from its file's text (or the base64 line
// alone): its key id and Ed25519 key. False, and why, if it is not one.
struct SignKey {
    uint8_t id[8];
    uint8_t pk[32];
};
bool sign_key_read(std::string_view text, SignKey* out, std::string* why);

// Whether `sig_text` (a .minisig file's text) is `key`'s signature of the
// file at `path`: its key id that key's, its signature of the file good,
// and its trusted comment signed too (put in *trusted: minisign's
// "timestamp:... file:..."). False, and why, otherwise.
bool sign_verify_file(const SignKey& key, std::string_view sig_text, const std::string& path, std::string* trusted, std::string* why);

// The same over bytes in memory (the tests).
bool sign_verify(const SignKey& key, std::string_view sig_text, std::string_view message, std::string* trusted, std::string* why);

// The file a trusted comment names (minisign's "file:NAME"), "" if none:
// a release's signature is taken only for the file it was made for, so an
// older release's signed file cannot be passed off as a newer one.
std::string sign_trusted_file(std::string_view trusted);

// `blit --verify-release FILE NAME`: FILE checked against FILE.minisig with
// release_key(), its trusted comment naming NAME. Prints what it found;
// 0 when good, 1 when not (the updater runs it, apart from the window).
int sign_verify_release(const std::string& file, const std::string& name);

// The public key built into this blit (packaging/release-key.pub's base64
// line, BLIT_RELEASE_KEY), "" when it was built without one; in a Debug
// build, BLIT_RELEASE_KEY in the environment instead, if set (the tests').
std::string release_key();

}  // namespace blit
