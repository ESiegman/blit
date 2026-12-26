#include "redact.hpp"

#include <algorithm>
#include <string>

namespace blit {

namespace {

bool space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\f' || c == '\v'; }
bool alnum(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); }
bool upper(char c) { return c >= 'A' && c <= 'Z'; }
bool lower_c(char c) { return c >= 'a' && c <= 'z'; }
char lower(char c) { return upper(c) ? static_cast<char>(c - 'A' + 'a') : c; }
bool quote(char c) { return c == '"' || c == '\''; }
size_t skip_space(std::string_view s, size_t p) {
    while (p < s.size() && space(s[p])) ++p;
    return p;
}

// A key's words, lower case: split at what is not a letter or digit, and
// where camelCase turns ("apiKey": api key; "APIKey": api key).
std::vector<std::string> words_of(std::string_view key) {
    std::vector<std::string> out;
    std::string w;
    for (size_t i = 0; i < key.size(); ++i) {
        const char c = key[i];
        if (!alnum(c)) {
            if (!w.empty()) out.push_back(std::move(w)), w.clear();
            continue;
        }
        const bool turn = !w.empty() && upper(c) && (lower_c(key[i - 1]) || (upper(key[i - 1]) && i + 1 < key.size() && lower_c(key[i + 1])));
        if (turn) out.push_back(std::move(w)), w.clear();
        w += lower(c);
    }
    if (!w.empty()) out.push_back(std::move(w));
    return out;
}

// The end of a quoted string that starts at p (its quote): one past its
// closing quote's place, or the line's end.
size_t string_end(std::string_view s, size_t p) {
    const char q = s[p];
    for (size_t i = p + 1; i < s.size(); ++i) {
        if (s[i] == '\\' && q == '"') {
            ++i;
            continue;
        }
        if (s[i] == q) return i;
    }
    return s.size();
}

void add(std::vector<SecretSpan>* out, size_t b, size_t e) {
    if (e > b) out->push_back({static_cast<u32>(b), static_cast<u32>(e)});
}

// scheme://user:password@host: the password.
void url_passwords(std::string_view s, std::vector<SecretSpan>* out) {
    for (size_t p = s.find("://"); p != std::string_view::npos; p = s.find("://", p + 3)) {
        size_t colon = std::string_view::npos, q = p + 3, at = std::string_view::npos;
        for (; q < s.size(); ++q) {
            const char c = s[q];
            if (c == '/' || space(c) || quote(c) || c == '?' || c == '#' || c == '<' || c == '>') break;
            if (c == ':' && colon == std::string_view::npos) colon = q;
            if (c == '@') at = q;  // (the last one ends it: a password may have more)
        }
        if (at != std::string_view::npos && colon < at) add(out, colon + 1, at);
    }
}

// "key": "value" pairs anywhere on the line (JSON, YAML's flow style):
// the value, where the key names a secret.
void quoted_pairs(std::string_view s, std::vector<SecretSpan>* out) {
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '"') continue;
        const size_t end = string_end(s, i);
        const std::string_view key = s.substr(i + 1, end - i - 1);
        size_t j = skip_space(s, end + 1);
        if (j < s.size() && s[j] == ':') {
            j = skip_space(s, j + 1);
            if (j < s.size() && s[j] == '"') {
                const size_t vend = string_end(s, j);
                if (redact_secret_key(key)) add(out, j + 1, vend);
                i = vend;
                continue;
            }
        }
        i = end;
    }
}

// A value a config file uses for no secret: a word for yes or no, a
// variable or a template put in its place, a table or list that follows.
bool placeholder(std::string_view v) {
    std::string l;
    for (const char c : v.substr(0, 8)) l += lower(c);
    if (l == "true" || l == "false" || l == "null" || l == "none" || l == "nil" || l == "~" || l == "yes" || l == "no") return true;
    if (v.starts_with("${") || v.starts_with("{{") || v.starts_with("{") || v.starts_with("[") || v.starts_with("<") || v.starts_with("%(")) return true;
    if (v.size() > 1 && v[0] == '$') {  // ($NAME: the environment's)
        for (const char c : v.substr(1))
            if (!alnum(c) && c != '_') return false;
        return true;
    }
    return false;
}

// netrc's words: "machine h login u password p" (or one a line).
void netrc_words(std::string_view s, std::vector<SecretSpan>* out) {
    size_t p = skip_space(s, 0);
    bool first = true, after_password = false;
    while (p < s.size()) {
        size_t e = p;
        while (e < s.size() && !space(s[e])) ++e;
        const std::string_view w = s.substr(p, e - p);
        if (first) {
            if (w != "machine" && w != "default" && w != "login" && w != "password" && w != "passwd" && w != "account") return;
            first = false;
        }
        if (after_password) add(out, p, e);
        after_password = w == "password" || w == "passwd";
        p = skip_space(s, e);
    }
}

// The pair at the line's head: KEY=VALUE, export KEY=VALUE, KEY: VALUE,
// - key: value, "key": value, key = "value". False when the line is not one.
bool head_pair(std::string_view s, RedactKind kind, std::vector<SecretSpan>* out) {
    size_t p = skip_space(s, 0);
    if (p >= s.size() || s[p] == '#' || s[p] == ';' || s.substr(p).starts_with("// ") || s.substr(p) == "//") return true;  // (a comment)
    if (s.substr(p).starts_with("- ")) p = skip_space(s, p + 2);
    if (s.substr(p).starts_with("export ")) p = skip_space(s, p + 7);
    std::string_view key;
    size_t q = p;
    if (q < s.size() && quote(s[q])) {
        const size_t end = string_end(s, q);
        key = s.substr(q + 1, end - q - 1);
        q = skip_space(s, end + 1);
        if (q >= s.size() || (s[q] != '=' && s[q] != ':')) return false;
    } else {
        // (A bare key ends at '=', at ':' then a space or the end, or at a
        // space; npm's "//registry/:_authToken" has a ':' in it.)
        while (q < s.size() && s[q] != '=' && !space(s[q]) && !(s[q] == ':' && (q + 1 == s.size() || space(s[q + 1])))) ++q;
        key = s.substr(p, q - p);
        q = skip_space(s, q);
        if (key.empty() || q >= s.size() || (s[q] != '=' && s[q] != ':')) return false;
    }
    if (!redact_secret_key(key)) return true;
    size_t v = skip_space(s, q + 1), e;
    if (v < s.size() && quote(s[v])) {
        e = string_end(s, v);
        ++v;
    } else {
        e = v;
        while (e < s.size() && !(s[e] == '#' && e > v && space(s[e - 1])) && !(kind == RedactKind::kConfig && s[e] == ';' && e > v && space(s[e - 1]))) ++e;
        while (e > v && (space(s[e - 1]) || (kind == RedactKind::kConfig && s[e - 1] == ','))) --e;
    }
    if (e <= v) return true;
    if (kind == RedactKind::kConfig && placeholder(s.substr(v, e - v))) return true;
    add(out, v, e);
    return true;
}

}  // namespace

RedactKind redact_kind(std::string_view path) {
    std::string name(path.substr(path.find_last_of('/') + 1));
    for (char& c : name) c = lower(c);
    if (name == ".env" || name.starts_with(".env.") || name.ends_with(".env")) return RedactKind::kEnv;
    for (const char* n : {".npmrc", ".pypirc", ".netrc", "_netrc", ".git-credentials", "credentials", ".pgpass", ".yarnrc", ".dockercfg", ".s3cfg", ".boto", ".gitconfig"})
        if (name == n) return RedactKind::kConfig;
    for (const char* e : {".toml", ".yaml", ".yml", ".json", ".jsonc", ".ini", ".conf", ".cfg", ".properties", ".tfvars", ".config"})
        if (name.ends_with(e)) return RedactKind::kConfig;
    return RedactKind::kText;
}

bool redact_secret_key(std::string_view key) {
    const std::vector<std::string> w = words_of(key);
    if (w.empty()) return false;
    // (Words that say what the key is about rather than the secret itself:
    // TOKEN_URL, PASSWORD_FILE, SECRET_NAME, AUTH_METHOD.)
    for (const char* n : {"url", "uri", "endpoint", "host", "port", "path", "file", "dir", "type", "method", "mode", "provider", "enabled", "enable", "domain", "name",
                          "user", "username", "id", "length", "min", "max", "policy", "timeout", "ttl", "expiry", "expires", "header", "prefix", "scheme", "realm", "kind",
                          "format", "region", "command", "cmd", "helper", "env", "var", "count", "limit", "required", "store", "source"})
        if (w.back() == n) return false;
    for (size_t i = 0; i < w.size(); ++i) {
        const std::string& s = w[i];
        if (s == "token" || s.ends_with("token") || s == "pass" || s == "pwd" || s == "passphrase" || s == "auth" || s == "authorization" || s == "credential" || s == "credentials" ||
            s == "apikey" || s == "privatekey" || s == "accesskey" || s == "secretkey" || s == "bearer" || s == "dsn")
            return true;
        if (s.find("password") != std::string::npos || s.find("passwd") != std::string::npos || s.find("secret") != std::string::npos) return true;
        if (i > 0 && s == "key") {
            const std::string& b = w[i - 1];
            if (b == "api" || b == "access" || b == "private" || b == "signing" || b == "encryption" || b == "master" || b == "session" || b == "account" || b == "auth" ||
                b == "license" || b == "client")
                return true;
        }
    }
    return false;
}

std::vector<SecretSpan> redact_line(std::string_view line, RedactKind kind) {
    std::vector<SecretSpan> all = secret_spans(line);
    url_passwords(line, &all);
    if (kind != RedactKind::kText) {
        if (!head_pair(line, kind, &all)) netrc_words(line, &all);
        quoted_pairs(line, &all);
    }
    std::ranges::sort(all, [](const SecretSpan& a, const SecretSpan& b) { return a.begin < b.begin; });
    std::vector<SecretSpan> out;
    for (const SecretSpan& sp : all) {
        if (!out.empty() && sp.begin <= out.back().end) out.back().end = std::max(out.back().end, sp.end);
        else out.push_back(sp);
    }
    return out;
}

const std::vector<SecretSpan>& RedactLines::of(u64 doc, u64 revision, RedactKind kind, u64 line, const std::function<std::string()>& text) {
    if (doc != doc_ || revision != revision_ || kind != kind_ || lines_.size() > 8192) {
        lines_.clear();
        doc_ = doc, revision_ = revision, kind_ = kind;
    }
    if (const auto it = lines_.find(line); it != lines_.end()) return it->second;
    const std::string t = text();
    if (t.size() < kLong) {
        ++looked_;
        return lines_[line] = redact_line(t, kind);
    }
    const size_t hash = std::hash<std::string_view>{}(t);
    const auto same = std::ranges::find_if(long_, [&](const Long& l) { return l.hash == hash && l.size == t.size() && l.kind == kind; });
    if (same != long_.end()) return lines_[line] = same->spans;
    ++looked_;
    if (long_.size() >= 8) long_.erase(long_.begin());
    long_.push_back({hash, t.size(), kind, redact_line(t, kind)});
    return lines_[line] = long_.back().spans;
}

}  // namespace blit
