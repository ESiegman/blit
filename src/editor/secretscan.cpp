#include "secretscan.hpp"

#include <cmath>
#include <algorithm>
#include <cstdlib>
#include <optional>

#include "json.hpp"
#include "patchfiles.hpp"
#include "sha256.hpp"
#include "strutil.hpp"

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

// Where a rule's matches go: every one (all), or only the leftmost, the
// rule's scan stopping at the first (secret_in_line).
struct Sink {
    std::vector<SecretSpan>* all = nullptr;
    size_t b = std::string_view::npos, e = 0;
    // True: stop looking.
    bool add(size_t from, size_t to) {
        if (all) {
            all->push_back({static_cast<u32>(from), static_cast<u32>(to)});
            return false;
        }
        if (from < b) b = from, e = to;
        return true;
    }
};

// \b(AKIA|ASIA|AGPA|AIDA|AROA)[0-9A-Z]{16}\b
void aws_key(std::string_view s, Sink& k) {
    for (size_t p = 0; p + 20 <= s.size(); ++p) {
        if (!boundary(s, p)) continue;
        if (!starts_at(s, p, "AKIA") && !starts_at(s, p, "ASIA") && !starts_at(s, p, "AGPA") && !starts_at(s, p, "AIDA") && !starts_at(s, p, "AROA")) continue;
        if (run(s.substr(0, p + 20), p + 4, upper_digit) == 16 && boundary(s, p + 20)) {
            if (k.add(p, p + 20)) return;
            p += 19;
        }
    }
}

// -----BEGIN ((RSA|EC|DSA|OPENSSH|PGP|ENCRYPTED) )?PRIVATE KEY( BLOCK)?-----
void private_key(std::string_view s, Sink& k) {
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
        if (starts_at(s, q, " BLOCK-----")) {
            if (k.add(p, q + 11)) return;
        } else if (starts_at(s, q, "-----")) {
            if (k.add(p, q + 5)) return;
        }
    }
}

// \b(gh[pousr]_[A-Za-z0-9]{36,}|github_pat_[A-Za-z0-9_]{60,})
//
// (A run too short to match: a match that starts further into it would
// end where it does, and be shorter still, so the search goes on after
// it. That keeps a line like "sk-sk-sk-..." from being looked at again
// and again. After a match, the same: it goes on after the match.)
void github_token(std::string_view s, Sink& k) {
    for (size_t p = s.find("gh"); p != std::string_view::npos; p = s.find("gh", p + 1)) {
        if (!boundary(s, p) || p + 3 >= s.size() || std::string_view("pousr").find(s[p + 2]) == std::string_view::npos || s[p + 3] != '_') continue;
        const size_t n = run(s, p + 4, alnum);
        if (n >= 36 && k.add(p, p + 4 + n)) break;
        p += 3 + n;
    }
    for (size_t p = s.find("github_pat_"); p != std::string_view::npos; p = s.find("github_pat_", p + 1)) {
        if (!boundary(s, p)) continue;
        const size_t n = run(s, p + 11, word);
        if (n >= 60 && k.add(p, p + 11 + n)) break;
        p += 10 + n;
    }
}

// \bxox[baprs]-[0-9A-Za-z-]{10,}
void slack_token(std::string_view s, Sink& k) {
    for (size_t p = s.find("xox"); p != std::string_view::npos; p = s.find("xox", p + 1)) {
        if (!boundary(s, p) || p + 4 >= s.size() || std::string_view("baprs").find(s[p + 3]) == std::string_view::npos || s[p + 4] != '-') continue;
        const size_t n = run(s, p + 5, [](char c) { return alnum(c) || c == '-'; });
        if (n >= 10 && k.add(p, p + 5 + n)) return;
        p += 4 + n;
    }
}

// \bAIza[0-9A-Za-z_-]{35}\b
void google_key(std::string_view s, Sink& k) {
    for (size_t p = s.find("AIza"); p != std::string_view::npos; p = s.find("AIza", p + 1)) {
        if (!boundary(s, p) || p + 39 > s.size()) continue;
        if (run(s.substr(0, p + 39), p + 4, key_char) == 35 && boundary(s, p + 39)) {
            if (k.add(p, p + 39)) return;
            p += 38;
        }
    }
}

// \b(sk|rk)_live_[0-9A-Za-z]{20,}
void stripe_key(std::string_view s, Sink& k) {
    for (size_t p = s.find("_live_"); p != std::string_view::npos; p = s.find("_live_", p + 1)) {
        if (p < 2 || (!starts_at(s, p - 2, "sk") && !starts_at(s, p - 2, "rk")) || !boundary(s, p - 2)) continue;
        const size_t n = run(s, p + 6, alnum);
        if (n >= 20 && k.add(p - 2, p + 6 + n)) return;
        p += 5 + n;
    }
}

// \bsk-ant-[A-Za-z0-9_-]{20,}
void anthropic_key(std::string_view s, Sink& k) {
    for (size_t p = s.find("sk-ant-"); p != std::string_view::npos; p = s.find("sk-ant-", p + 1)) {
        if (!boundary(s, p)) continue;
        const size_t n = run(s, p + 7, key_char);
        if (n >= 20 && k.add(p, p + 7 + n)) return;
        p += 6 + n;
    }
}

// \bsk-(proj-)?[A-Za-z0-9_-]{32,} ("proj-" is of the kind that follows,
// so the run after "sk-" is what counts.)
void openai_key(std::string_view s, Sink& k) {
    for (size_t p = s.find("sk-"); p != std::string_view::npos; p = s.find("sk-", p + 1)) {
        if (!boundary(s, p)) continue;
        const size_t n = run(s, p + 3, key_char);
        if (n >= 32 && k.add(p, p + 3 + n)) return;
        p += 2 + n;
    }
}

// (?:api[_-]?key|apikey|secret|passw(?:or)?d|token|auth)[A-Za-z0-9_]*["']?\s*[:=]\s*["']([^"'\s]{16,})["']
// with case ignored: the value, for each place it matches in turn
// (want says whether it is one).
template <class F>
void generic_secret(std::string_view s, Sink& k, F want) {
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
        // and would fail as it does. So the next try is after the word,
        // or after the value it was given.)
        q += run(s, q, word);
        size_t next = q;
        if (q < s.size() && quote(s[q])) ++q;
        q += run(s, q, space);
        if (q < s.size() && (s[q] == ':' || s[q] == '=')) {
            ++q;
            q += run(s, q, space);
            if (q < s.size() && quote(s[q])) {
                const size_t n = run(s, q + 1, [](char c) { return !quote(c) && !space(c); });
                if (n >= 16 && q + 1 + n < s.size() && quote(s[q + 1 + n]) && want(s.substr(q + 1, n))) {
                    if (k.add(q + 1, q + 1 + n)) return;
                    next = q + 2 + n;
                }
            }
        }
        p = next - 1;
    }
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

namespace {

struct Rule {
    const char* name;
    void (*find)(std::string_view, Sink&);
};
// (Not a placeholder, a variable, or a word: random enough to be a key.)
bool random_enough(std::string_view v) {
    return entropy(v) >= 3.5 && v.find("${") == std::string_view::npos && v.find("{{") == std::string_view::npos && v.find('<') == std::string_view::npos;
}
void generic(std::string_view s, Sink& k) { generic_secret(s, k, random_enough); }
constexpr Rule kRules[] = {
    {"aws-access-key-id", aws_key},  {"private-key", private_key},       {"github-token", github_token},           {"slack-token", slack_token},
    {"google-api-key", google_key},  {"stripe-secret-key", stripe_key}, {"anthropic-api-key", anthropic_key}, {"openai-api-key", openai_key},
    {"generic-secret", generic},
};

}  // namespace

std::optional<SecretHit> secret_in_line(std::string_view text) {
    for (const Rule& r : kRules) {
        Sink k;
        r.find(text, k);
        if (k.b != std::string_view::npos) return SecretHit{{}, 0, r.name, secret_cut(text.substr(k.b, k.e - k.b))};
    }
    return std::nullopt;
}

std::vector<SecretSpan> secret_spans(std::string_view text) {
    std::vector<SecretSpan> all;
    Sink k;
    k.all = &all;
    for (const Rule& r : kRules) r.find(text, k);
    std::ranges::sort(all, [](const SecretSpan& a, const SecretSpan& b) { return a.begin < b.begin; });
    std::vector<SecretSpan> out;  // (overlaps joined: "sk-ant-..." is OpenAI's shape too)
    for (const SecretSpan& sp : all) {
        if (!out.empty() && sp.begin <= out.back().end) out.back().end = std::max(out.back().end, sp.end);
        else out.push_back(sp);
    }
    return out;
}

namespace {

// Each secret on a line, in order: the spans of every rule, those that
// overlap one, under the rule that is first in kRules.
std::vector<SecretHit> secrets_in_line(std::string_view text) {
    struct Found {
        SecretSpan at;
        size_t rule;
    };
    std::vector<Found> all;
    std::vector<SecretSpan> spans;
    for (size_t r = 0; r < std::size(kRules); ++r) {
        Sink k;
        spans.clear();
        k.all = &spans;
        kRules[r].find(text, k);
        for (const SecretSpan& s : spans) all.push_back({s, r});
    }
    std::ranges::stable_sort(all, {}, [](const Found& f) { return f.at.begin; });
    std::vector<SecretHit> out;
    size_t rule = 0;
    for (const Found& f : all) {
        const bool more = !out.empty() && f.at.begin < out.back().end;
        if (!more) out.emplace_back().begin = f.at.begin;
        SecretHit& h = out.back();
        h.end = std::max(h.end, f.at.end);
        if (!more || f.rule < rule) rule = f.rule, h.rule = kRules[rule].name, h.shown = secret_cut(text.substr(f.at.begin, f.at.end - f.at.begin));
    }
    for (SecretHit& h : out) h.hash = secret_hash(text.substr(h.begin, h.end - h.begin));
    return out;
}

// Lines looked at one after another. A private key's match is its first
// line, which every key of its kind has: it is known by all of its lines, to
// its last ("-----END"). Where that is not among the lines that follow (a
// program that names the header, a key cut off), by the header's own line,
// or, where that has nothing else on it, by what follows.
class LineScan {
public:
    explicit LineScan(std::vector<SecretHit>* out) : out_(out) {}
    void line(std::string_view text, const std::string& path, u32 number) {
        if (open_) body(text);
        for (SecretHit& h : secrets_in_line(text)) {
            h.path = path, h.line = number;
            const bool key = h.rule == kRules[kKeyRule].name;
            const size_t from = h.begin, header = h.end;
            out_->push_back(std::move(h));
            if (!key) continue;
            over();
            at_ = out_->size() - 1, open_ = true;
            bare_ = str_trim(text, kSpaces).size() == header - from;
            alone_ = str_trim(text, kSpaces);
            body(text.substr(from));
        }
    }
    // The lines looked at end here (or some between were not).
    void over() {
        if (open_) (*out_)[at_].hash = secret_hash(bare_ ? body_ : alone_);
        open_ = false, body_.clear();
    }

private:
    static constexpr size_t kKeyRule = 1, kMostBody = 1u << 20;
    static constexpr std::string_view kSpaces = " \t\r";

    void body(std::string_view text) {
        const size_t end = text.find("-----END ");
        body_ += str_trim(text.substr(0, end), kSpaces);
        body_ += '\n';
        if (end != std::string_view::npos) (*out_)[at_].hash = secret_hash(body_), open_ = false, body_.clear();
        else if (body_.size() > kMostBody) over();
    }

    std::vector<SecretHit>* out_;
    size_t at_ = 0;
    bool open_ = false, bare_ = false;
    std::string body_, alone_;
};

}  // namespace

std::string secret_hash(std::string_view secret) {
    std::string plain;
    for (const std::string_view l : str_lines(secret)) {
        const std::string_view t = str_trim(l, " \t\r");
        if (!t.empty()) plain += std::string(t) + "\n";
    }
    return sha256_hex(plain).substr(0, 32);
}

bool secret_rule(std::string_view name) {
    return std::ranges::any_of(kRules, [&](const Rule& r) { return name == r.name; });
}

void secret_add(std::vector<SecretHit>* hits, SecretHit hit) {
    for (const SecretHit& h : *hits) {
        if (h.path != hit.path || h.line != hit.line) continue;
        // (By more than an edge: gitleaks counts a column off at times.)
        if (h.hash == hit.hash || (h.end && hit.end && std::min(h.end, hit.end) > std::max(h.begin, hit.begin) + 1)) return;
    }
    hits->push_back(std::move(hit));
}

bool secret_said(std::string_view text, std::string_view hash) {
    if (secret_in_line(text)) return true;
    constexpr std::string_view kAround = "\"'`.,;:()[]<>";
    while (!text.empty()) {
        const size_t gap = std::min(text.find_first_of(" \t\r\n"), text.size());
        const std::string_view word = text.substr(0, gap);
        if (!word.empty() && (secret_hash(word) == hash || secret_hash(str_trim(word, kAround)) == hash)) return true;
        text.remove_prefix(std::min(gap + 1, text.size()));
    }
    return false;
}

std::vector<SecretHit> secret_scan_text(std::string_view text) {
    std::vector<SecretHit> out;
    LineScan scan(&out);
    u32 n = 0;
    for (const std::string_view l : str_lines(text)) scan.line(l, {}, ++n);
    scan.over();
    return out;
}

std::vector<SecretHit> secret_scan_diff(std::string_view diff) {
    std::vector<SecretHit> out;
    LineScan scan(&out);
    std::string path;
    u32 line = 0;
    // A file's headers are read only outside its hunks, whose lines are
    // counted: an added line that begins "++ " is "+++ " there. (A merge's
    // "@@@ -1,2 -1,3 +1,4 @@@" is not counted: what follows it, to the next
    // file, is its lines.)
    PatchHunk hunk;
    bool merged = false;
    size_t at = 0;
    while (at < diff.size()) {
        size_t nl = diff.find('\n', at);
        if (nl == std::string_view::npos) nl = diff.size();
        const std::string_view l = diff.substr(at, nl - at);
        at = nl + 1;
        const bool in_hunk = hunk.old_n || hunk.new_n;
        if (!in_hunk) {
            if (!merged || l.starts_with("diff ")) scan.over();
            if (l.starts_with("diff ")) {
                merged = false;
                continue;
            }
            if (!merged && l.starts_with("+++ ")) {
                path = patch_path(l.substr(4), true);
                continue;
            }
            if (patch_hunk(l, &hunk)) {
                line = static_cast<u32>(hunk.new_at);
                continue;
            }
            if (l.starts_with("@@@ ")) merged = true;
        }
        const char sign = l.empty() ? ' ' : l[0];  // (a blank line of context whose space was trimmed)
        if (in_hunk && sign != '+' && sign != '\\' && hunk.old_n) --hunk.old_n;
        if (in_hunk && sign != '-' && sign != '\\' && hunk.new_n) --hunk.new_n;
        if (sign != '+') {
            if (sign != '-' && sign != '\\') scan.over();
            if (sign == ' ' && (in_hunk || !l.empty())) ++line;
            continue;
        }
        scan.line(l.substr(1), path, line);
        ++line;
    }
    scan.over();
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
        const std::string_view secret = f["Secret"].str().empty() ? f["Match"].str() : f["Secret"].str();
        h.shown = secret_cut(secret);
        h.hash = secret_hash(secret);
        // (Columns from 1, the last one in it; one over several lines goes on to the end of its first.)
        if (const i64 from = f["StartColumn"].integer(), to = f["EndColumn"].integer(); from > 0)
            h.begin = static_cast<u32>(from - 1), h.end = f["EndLine"].integer() > f["StartLine"].integer() ? ~0u : static_cast<u32>(std::max(to, from));
        out.push_back(std::move(h));
    }
    return out;
}

}  // namespace blit
