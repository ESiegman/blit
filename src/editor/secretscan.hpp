#pragma once
// Keys and tokens about to be committed: the lines a diff adds, looked at
// for the shapes secrets have (an AWS key id, a private key's header,
// GitHub's, Slack's, Google's, Stripe's and Anthropic's and OpenAI's
// tokens, a password or key assigned a long string of high entropy), and
// gitleaks' JSON report read where gitleaks is installed. What was found
// is shown cut short, never whole, and known again by a hash of its text
// (what a project accepts is kept by that: accepted.hpp).
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct SecretHit {
    std::string path;  // as the diff names it (relative)
    u32 line = 0;
    std::string rule;  // "aws-access-key-id", "private-key", ...
    std::string shown; // the match cut short: "AKIA…"
    std::string hash = {};  // secret_hash of it (a private key's: of the whole key, where all of it is there)
    u32 begin = 0, end = 0;  // where on its line: bytes [begin, end) (both 0: not known)
};
// The lines a unified diff (git diff -U0) adds, looked at: every secret on
// each (where two rules' matches overlap, one secret, by the first rule).
std::vector<SecretHit> secret_scan_diff(std::string_view diff);
// A whole file's lines, the same way (the path left empty).
std::vector<SecretHit> secret_scan_text(std::string_view text);
// 32 hex digits that say whether two secrets are one, and not what they
// are (the start of their SHA-256; the spaces around their lines left out).
std::string secret_hash(std::string_view secret);
// Whether blit has a rule of that name (else it is one of gitleaks').
bool secret_rule(std::string_view name);
// One more finding put with those there are, unless it is of a secret that
// is among them: the same place, or the same text on the same line.
void secret_add(std::vector<SecretHit>* hits, SecretHit hit);
// Whether a text has a secret in it, by blit's rules or as one of its words (`hash`: its secret_hash).
bool secret_said(std::string_view text, std::string_view hash);
// One line looked at (path and line left empty). Each rule is scanned
// for by hand, in time linear in the line's length: a line of any length
// is safe to give it.
std::optional<SecretHit> secret_in_line(std::string_view text);
// Where in a line each of those shapes is (the same rules, every match of
// each, in order, those that overlap joined): bytes [begin, end). Linear
// in the line's length too.
struct SecretSpan {
    u32 begin = 0, end = 0;
    bool operator==(const SecretSpan&) const = default;
};
std::vector<SecretSpan> secret_spans(std::string_view text);
// gitleaks' JSON report (an array of findings: File, StartLine, StartColumn,
// EndLine, EndColumn, RuleID, Secret).
std::vector<SecretHit> secret_gitleaks(std::string_view json);
// A file whose name says it holds secrets (.env and .env.local, a private
// key's .pem or .key, id_rsa, .netrc, credentials.json ...): blit keeps no
// copy of it of its own (local history).
bool secret_file(std::string_view path);
// "AKIAIOSFODNN7EXAMPLE": "AKIA…" (four characters, then an ellipsis).
std::string secret_cut(std::string_view s);

}  // namespace blit
