#pragma once
// Secrets hidden on screen: for one line of a .env file, a config file
// (.npmrc, .pypirc, .netrc, .git-credentials, credentials, TOML, YAML,
// JSON, INI, .conf, .properties) or any other text (a source file, a
// terminal's output), the bytes to draw masked. The value of a key that
// names a secret (TOKEN, SECRET, PASSWORD, API_KEY, AUTH, CREDENTIAL ...),
// a password in a URL (scheme://user:password@host), and anything shaped
// like a known token (secretscan.hpp's rules). Only what is drawn changes:
// the text itself, copying, saving, searching and undo see it whole.
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "common.hpp"
#include "secretscan.hpp"

namespace blit {

enum class RedactKind : u8 {
    kText,    // any text: token shapes and URL passwords only
    kConfig,  // KEY=VALUE, KEY: VALUE, "key": "value" with a secret's name
    kEnv,     // a .env file: every value of a secret's name, and token shapes
};

// What a file is, by its path's name.
RedactKind redact_kind(std::string_view path);
// Whether a key ("DB_PASSWORD", "apiKey", "//registry/:_authToken") names
// a secret. "author", "max_tokens" and "tokenizer" do not.
bool redact_secret_key(std::string_view key);
// The byte ranges of `line` (without its newline) to hide, sorted, none
// overlapping. Time linear in the line's length.
std::vector<SecretSpan> redact_line(std::string_view line, RedactKind kind);

// What redact_line() said of the lines of one text, kept from frame to
// frame: a line is read and looked at again only once the text (its
// revision) or its kind has changed, never for a frame alone. A long line's
// (past kLong: it takes a while to look at) outlive a change elsewhere: they
// go by what is on it.
class RedactLines {
public:
    static constexpr size_t kLong = 64u << 10;
    static constexpr u64 kMost = 16u << 20;  // (a line longer than this: its start alone)
    // The line's spans; `text` gives the line when they are not kept.
    const std::vector<SecretSpan>& of(u64 doc, u64 revision, RedactKind kind, u64 line, const std::function<std::string()>& text);
    size_t looked_at() const { return looked_; }  // (how many lines have been looked at: the tests')

private:
    u64 doc_ = 0, revision_ = ~0ull;
    RedactKind kind_ = RedactKind::kText;
    std::unordered_map<u64, std::vector<SecretSpan>> lines_;
    struct Long {
        size_t hash = 0, size = 0;
        RedactKind kind = RedactKind::kText;
        std::vector<SecretSpan> spans;
    };
    std::vector<Long> long_;  // (the last few looked at, the newest last)
    size_t looked_ = 0;
};

}  // namespace blit
