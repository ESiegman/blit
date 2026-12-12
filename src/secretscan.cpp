#include "secretscan.hpp"

#include <cmath>
#include <cstdlib>
#include <optional>

#include "json.hpp"

namespace blit {

namespace {

// Each rule is a small scanner of its own, written out by hand rather
// than as a std::regex: libstdc++'s regex engine recurses once per
// character a repeat takes, so a long run (40,000 characters after
// "sk-", a minified bundle, a base64 data URI) overflowed the stack and
// took blit down mid-commit, and it was slow besides. These look at each
// character a bounded number of times, so a line of any length costs
// time in proportion to it. Each gives the leftmost match on a line (the
// whole of it, or for the generic rule its value), as the patterns in
// the comments would.

bool word(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; }
bool alnum(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); }
bool upper_digit(char c) { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); }
bool key_char(char c) { return word(c) || c == '-'; }  // [A-Za-z0-9_-]
bool space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v'; }
bool quote(char c) { return c == '"' || c == '\''; }
// \b at p: a word character on one side and not on the other.
bool boundary(std::string_view s, size_t p) { return (p > 0 && word(s[p - 1])) != (p < s.size() && word(s[p])); }
// How many characters from p on are of the kind.
template <class F>
size_t run(std::string_view s, size_t p, F of) {
    size_t q = p;
    while (q < s.size() && of(s[q])) ++q;
    return q - p;
}
bool starts_at(std::string_view s, size_t p, std::string_view what) { return p <= s.size() && s.substr(p, what.size()) == what; }
char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }
bool at_nocase(std::string_view s, size_t p, std::string_view what) {
    if (s.size() - std::min(p, s.size()) < what.size()) return false;
    for (size_t k = 0; k < what.size(); ++k)
        if (lower(s[p + k]) != what[k]) return false;
    return true;
}

using Found = std::optional<std::string_view>;

// \b(AKIA|ASIA|AGPA|AIDA|AROA)[0-9A-Z]{16}\b
Found aws_key(std::string_view s) {
    for (size_t p = 0; p + 20 <= s.size(); ++p) {
        if (!boundary(s, p)) continue;
        if (!starts_at(s, p, "AKIA") && !starts_at(s, p, "ASIA") && !starts_at(s, p, "AGPA") && !starts_at(s, p, "AIDA") && !starts_at(s, p, "AROA")) continue;
        if (run(s.substr(0, p + 20), p + 4, upper_digit) == 16 && boundary(s, p + 20)) return s.substr(p, 20);
    }
    return {};
}

// -----BEGIN ((RSA|EC|DSA|OPENSSH|PGP|ENCRYPTED) )?PRIVATE KEY( BLOCK)?-----
Found private_key(std::string_view s) {
    constexpr std::string_view begin = "-----BEGIN ";
    for (size_t p = s.find(begin); p != std::string_view::npos; p = s.find(begin, p + 1)) {
        size_t q = p + begin.size();
        if (!starts_at(s, q, "PRIVATE KEY"))
            for (const std::string_view kind : {"RSA ", "EC ", "DSA ", "OPENSSH ", "PGP ", "ENCRYPTED "})
                if (starts_at(s, q, kind)) {
                    q += kind.size();
                    break;
                }
        if (!starts_at(s, q, "PRIVATE KEY")) continue;
        q += 11;
        if (starts_at(s, q, " BLOCK-----")) return s.substr(p, q + 11 - p);
        if (starts_at(s, q, "-----")) return s.substr(p, q + 5 - p);
    }
    return {};
}

// \b(gh[pousr]_[A-Za-z0-9]{36,}|github_pat_[A-Za-z0-9_]{60,})
//
// (A run too short to match: a match that starts further into it would
// end where it does, and be shorter still, so the search goes on after
// it. That keeps a line like "sk-sk-sk-..." from being looked at again
// and again.)
Found github_token(std::string_view s) {
    Found gh, pat;
    for (size_t p = s.find("gh"); p != std::string_view::npos && !gh; p = s.find("gh", p + 1)) {
        if (!boundary(s, p) || p + 3 >= s.size() || std::string_view("pousr").find(s[p + 2]) == std::string_view::npos || s[p + 3] != '_') continue;
        const size_t n = run(s, p + 4, alnum);
        if (n >= 36) gh = s.substr(p, 4 + n);
        p += 3 + n;
    }
    for (size_t p = s.find("github_pat_"); p != std::string_view::npos && !pat; p = s.find("github_pat_", p + 1)) {
        if (!boundary(s, p)) continue;
        const size_t n = run(s, p + 11, word);
        if (n >= 60) pat = s.substr(p, 11 + n);
        p += 10 + n;
    }
    if (gh && pat) return gh->data() < pat->data() ? gh : pat;  // (the one further left, as the pattern finds)
    return gh ? gh : pat;
}

// \bxox[baprs]-[0-9A-Za-z-]{10,}
Found slack_token(std::string_view s) {
    for (size_t p = s.find("xox"); p != std::string_view::npos; p = s.find("xox", p + 1)) {
        if (!boundary(s, p) || p + 4 >= s.size() || std::string_view("baprs").find(s[p + 3]) == std::string_view::npos || s[p + 4] != '-') continue;
        const size_t n = run(s, p + 5, [](char c) { return alnum(c) || c == '-'; });
        if (n >= 10) return s.substr(p, 5 + n);
        p += 4 + n;
    }
    return {};
}

// \bAIza[0-9A-Za-z_-]{35}\b
Found google_key(std::string_view s) {
    for (size_t p = s.find("AIza"); p != std::string_view::npos; p = s.find("AIza", p + 1)) {
        if (!boundary(s, p) || p + 39 > s.size()) continue;
        if (run(s.substr(0, p + 39), p + 4, key_char) == 35 && boundary(s, p + 39)) return s.substr(p, 39);
    }
    return {};
}

// \b(sk|rk)_live_[0-9A-Za-z]{20,}
Found stripe_key(std::string_view s) {
    for (size_t p = s.find("_live_"); p != std::string_view::npos; p = s.find("_live_", p + 1)) {
        if (p < 2 || (!starts_at(s, p - 2, "sk") && !starts_at(s, p - 2, "rk")) || !boundary(s, p - 2)) continue;
        const size_t n = run(s, p + 6, alnum);
        if (n >= 20) return s.substr(p - 2, 8 + n);
        p += 5 + n;
    }
    return {};
}

// \bsk-ant-[A-Za-z0-9_-]{20,}
Found anthropic_key(std::string_view s) {
    for (size_t p = s.find("sk-ant-"); p != std::string_view::npos; p = s.find("sk-ant-", p + 1)) {
        if (!boundary(s, p)) continue;
        const size_t n = run(s, p + 7, key_char);
        if (n >= 20) return s.substr(p, 7 + n);
        p += 6 + n;
    }
    return {};
}

// \bsk-(proj-)?[A-Za-z0-9_-]{32,} ("proj-" is of the kind that follows,
// so the run after "sk-" is what counts.)
Found openai_key(std::string_view s) {
    for (size_t p = s.find("sk-"); p != std::string_view::npos; p = s.find("sk-", p + 1)) {
        if (!boundary(s, p)) continue;
        const size_t n = run(s, p + 3, key_char);
        if (n >= 32) return s.substr(p, 3 + n);
        p += 2 + n;
    }
    return {};
}

// (?:api[_-]?key|apikey|secret|passw(?:or)?d|token|auth)[A-Za-z0-9_]*["']?\s*[:=]\s*["']([^"'\s]{16,})["']
// with case ignored: the value, for each place it matches in turn
// (want says whether it is the one).
template <class F>
Found generic_secret(std::string_view s, F want) {
    for (size_t p = 0; p < s.size(); ++p) {
        size_t q = p;
        if (at_nocase(s, p, "api_key") || at_nocase(s, p, "api-key")) q += 7;
        else if (at_nocase(s, p, "apikey")) q += 6;
        else if (at_nocase(s, p, "secret") || at_nocase(s, p, "passwd")) q += 6;
        else if (at_nocase(s, p, "password")) q += 8;
        else if (at_nocase(s, p, "token")) q += 5;
        else if (at_nocase(s, p, "auth")) q += 4;
        else continue;
        // (Every word character after a keyword is taken: a keyword that
        // starts further into the same word ends up where this one does,
        // and would fail as it does. So the next try is after the word.)
        q += run(s, q, word);
        const size_t word_end = q;
        if (q < s.size() && quote(s[q])) ++q;
        q += run(s, q, space);
        if (q < s.size() && (s[q] == ':' || s[q] == '=')) {
            ++q;
            q += run(s, q, space);
            if (q < s.size() && quote(s[q])) {
                const size_t n = run(s, q + 1, [](char c) { return !quote(c) && !space(c); });
                if (n >= 16 && q + 1 + n < s.size() && quote(s[q + 1 + n]) && want(s.substr(q + 1, n))) return s.substr(q + 1, n);
            }
        }
        p = word_end - 1;
    }
    return {};
}

double entropy(std::string_view s) {
    size_t n[256] = {};
    for (const char c : s) ++n[static_cast<unsigned char>(c)];
    double h = 0;
    for (const size_t k : n) {
        if (!k) continue;
        const double p = static_cast<double>(k) / static_cast<double>(s.size());
        h -= p * std::log2(p);
    }
    return h;
}

}  // namespace

bool secret_file(std::string_view path) {
    std::string name(path.substr(path.find_last_of('/') + 1));
    for (char& c : name) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    if (name == ".env" || name.starts_with(".env.") || name.ends_with(".env")) return !name.ends_with(".example") && !name.ends_with(".sample") && !name.ends_with(".template");
    for (const char* n : {".netrc", "_netrc", ".npmrc", ".pypirc", ".pgpass", ".git-credentials", ".htpasswd", "credentials", "credentials.json", "secrets.json", "secrets.yaml", "secrets.yml",
                          "service-account.json", "terraform.tfvars"})
        if (name == n) return true;
    for (const char* e : {".pem", ".key", ".p12", ".pfx", ".jks", ".keystore", ".kdbx", ".gpg", ".asc", ".ovpn", ".tfstate"})
        if (name.ends_with(e)) return true;
    for (const char* k : {"id_rsa", "id_dsa", "id_ecdsa", "id_ed25519"})
        if (name.starts_with(k) && !name.ends_with(".pub")) return true;
    return false;
}

std::string secret_cut(std::string_view s) { return std::string(s.substr(0, 4)) + "\xE2\x80\xA6"; }

std::optional<SecretHit> secret_in_line(std::string_view text) {
    struct Rule {
        const char* name;
        Found (*find)(std::string_view);
    };
    static constexpr Rule kRules[] = {
        {"aws-access-key-id", aws_key},       {"private-key", private_key}, {"github-token", github_token},           {"slack-token", slack_token},
        {"google-api-key", google_key},       {"stripe-secret-key", stripe_key},                                      {"anthropic-api-key", anthropic_key},
        {"openai-api-key", openai_key},
    };
    for (const Rule& r : kRules)
        if (const Found f = r.find(text)) return SecretHit{{}, 0, r.name, secret_cut(*f)};
    // (Not a placeholder, a variable, or a word: random enough to be a key.)
    const Found f = generic_secret(text, [](std::string_view v) {
        return entropy(v) >= 3.5 && v.find("${") == std::string_view::npos && v.find("{{") == std::string_view::npos && v.find('<') == std::string_view::npos;
    });
    if (f) return SecretHit{{}, 0, "generic-secret", secret_cut(*f)};
    return std::nullopt;
}

std::vector<SecretHit> secret_scan_diff(std::string_view diff) {
    std::vector<SecretHit> out;
    std::string path;
    u32 line = 0;
    size_t at = 0;
    while (at < diff.size()) {
        size_t nl = diff.find('\n', at);
        if (nl == std::string_view::npos) nl = diff.size();
        const std::string_view l = diff.substr(at, nl - at);
        at = nl + 1;
        if (l.starts_with("+++ ")) {
            path = std::string(l.substr(4));
            if (path.starts_with("b/")) path = path.substr(2);
            continue;
        }
        if (l.starts_with("@@ ")) {
            const size_t plus = l.find(" +");
            line = plus == std::string_view::npos ? 0 : static_cast<u32>(std::strtoul(std::string(l.substr(plus + 2, 12)).c_str(), nullptr, 10));
            continue;
        }
        if (l.starts_with("-") || l.starts_with("diff ") || l.starts_with("index ") || l.starts_with("--- ")) continue;
        if (!l.starts_with("+")) {
            if (l.starts_with(" ")) ++line;
            continue;
        }
        if (const std::optional<SecretHit> hit = secret_in_line(l.substr(1))) {
            out.push_back(*hit);
            out.back().path = path;
            out.back().line = line;
        }
        ++line;
    }
    return out;
}

std::vector<SecretHit> secret_gitleaks(std::string_view text) {
    std::vector<SecretHit> out;
    json::Doc doc;
    if (!doc.parse(std::string(text)) || !doc.root().is_array()) return out;
    for (const json::Value f : doc.root()) {
        SecretHit h;
        h.path = std::string(f["File"].str());
        h.line = static_cast<u32>(f["StartLine"].integer());
        h.rule = std::string(f["RuleID"].str());
        h.shown = secret_cut(f["Secret"].str().empty() ? f["Match"].str() : f["Secret"].str());
        out.push_back(std::move(h));
    }
    return out;
}

}  // namespace blit
