#include "bundleclean.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>

#include "json.hpp"
#include "redact.hpp"
#include "secretscan.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr std::string_view kGone = "[left out]";
constexpr size_t kLongEnough = 6;  // (a shorter value is found everywhere by chance)
constexpr const char* kNamed = "values named as secrets";
constexpr const char* kShape = "keys and tokens, by their shape";
constexpr const char* kPrivate = "private keys";
constexpr const char* kAgain = "those values found again elsewhere";
constexpr const char* kEnv = "environment variables";
constexpr const char* kPlaces = "home folders, and names of the user and the machine";
constexpr const char* kAsked = "words you asked to leave out";

bool word(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; }
bool name_char(char c) { return word(c) || c == '.' || c == '-'; }

// A value that is no secret whatever its name: a setting's word, a
// variable's name, a pattern, one character over and over.
bool says_nothing(std::string_view v) {
    const std::string l = str_lower(v);
    for (const char* w : {"true", "false", "none", "null", "enabled", "disabled", "password", "passwd", "secret", "string", "default", "optional", "required"})
        if (l == w) return true;
    if (v.starts_with("${") || v.starts_with("{{") || v.starts_with("$(") || v.starts_with(kGone) || v.find('%') != std::string_view::npos) return true;
    return std::ranges::all_of(v, [&](char c) { return c == v.front(); });
}

// The string literals of a line that come after a name that says secret
// ([begin, end) without their quotes): `#define WIFI_PASS "x"`,
// `{"password", "x"}`, `cfg.psk = "x"`. A string that is itself such a name
// counts as one too.
std::vector<SecretSpan> literals_named(std::string_view s) {
    std::vector<SecretSpan> out;
    bool named = false;
    for (size_t i = 0; i < s.size();) {
        const char c = s[i];
        if (c == '"' || c == '\'') {
            size_t e = i + 1;
            while (e < s.size() && s[e] != c) e += s[e] == '\\' ? 2 : 1;
            e = std::min(e, s.size());
            const std::string_view in = s.substr(i + 1, e - i - 1);
            if (named && !in.empty() && !says_nothing(in)) out.push_back({static_cast<u32>(i + 1), static_cast<u32>(e)});
            // (A sentence is no name: "password: " is printed, "wifi_password" is a key.)
            else if (!in.empty() && in.find(' ') == std::string_view::npos && secret_name(in)) named = true;
            i = e + 1;
        } else if (word(c)) {
            size_t e = i;
            while (e < s.size() && word(s[e])) ++e;
            if (secret_name(s.substr(i, e - i))) named = true;
            i = e;
        } else {
            if (c == ';') named = false;  // (another statement)
            ++i;
        }
    }
    return out;
}

// "password=x", "Token: x", "psk 'x'" anywhere in a log's line: the word
// after a name that says secret and a mark between them.
void pairs_named(std::string_view s, std::vector<SecretSpan>* out) {
    for (size_t i = 0; i < s.size();) {
        if (!word(s[i])) {
            ++i;
            continue;
        }
        size_t e = i;
        while (e < s.size() && word(s[e])) ++e;
        const bool named = secret_name(s.substr(i, e - i));
        i = e;
        if (!named) continue;
        size_t v = e;
        if (v < s.size() && (s[v] == '"' || s[v] == '\'')) ++v;
        while (v < s.size() && s[v] == ' ') ++v;
        if (v >= s.size() || (s[v] != '=' && s[v] != ':')) continue;
        ++v;
        while (v < s.size() && (s[v] == ' ' || s[v] == '"' || s[v] == '\'')) ++v;
        if (s.substr(v).starts_with(kGone)) {  // (taken out already)
            i = v + kGone.size();
            continue;
        }
        size_t to = v;
        while (to < s.size() && !std::string_view(" \t\r\"',;").contains(s[to])) ++to;
        // ("Authorization: Bearer x": what comes after the word.)
        if (const std::string l = str_lower(s.substr(v, to - v)); (l == "bearer" || l == "basic") && to < s.size() && s[to] == ' ') {
            v = to + 1, to = v;
            while (to < s.size() && !std::string_view(" \t\r\"',;").contains(s[to])) ++to;
        }
        if (to > v && !says_nothing(s.substr(v, to - v))) out->push_back({static_cast<u32>(v), static_cast<u32>(to)});
        i = to;
    }
}

std::vector<SecretSpan> named_spans(std::string_view line, CleanAs as) {
    std::vector<SecretSpan> out = as == CleanAs::kConfig ? redact_line(line, RedactKind::kConfig) : std::vector<SecretSpan>{};
    if (as == CleanAs::kLog) pairs_named(line, &out);
    for (const SecretSpan& s : literals_named(line)) out.push_back(s);
    std::ranges::sort(out, {}, &SecretSpan::begin);
    std::vector<SecretSpan> whole;
    for (const SecretSpan& s : out) {
        if (!whole.empty() && s.begin <= whole.back().end) whole.back().end = std::max(whole.back().end, s.end);
        else whole.push_back(s);
    }
    return whole;
}

// A source's arrays of numbers named a secret, over as many lines as they
// are: `u8 aes_key[16] = { 0x2b, 0x7e, ... }`. fn: where its numbers are,
// and the bytes they are ("" where one is none).
template <class Fn>
void arrays_named(std::string_view s, Fn&& fn) {
    for (size_t open = s.find('{'); open != std::string_view::npos; open = s.find('{', open + 1)) {
        // (Back over "= ", "[16]", to the name.)
        size_t b = open;
        auto back = [&] {
            while (b > 0 && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\n' || s[b - 1] == '\r')) --b;
        };
        back();
        if (b > 0 && s[b - 1] == '=') --b, back();
        while (b > 0 && s[b - 1] == ']') {
            const size_t o = s.rfind('[', b - 1);
            if (o == std::string_view::npos) break;
            b = o;
            back();
        }
        size_t n = b;
        while (n > 0 && word(s[n - 1])) --n;
        if (n == b || !secret_name(s.substr(n, b - n))) continue;
        const size_t close = s.find('}', open);
        if (close == std::string_view::npos || close - open > 65536) continue;
        std::string bytes;
        size_t numbers = 0;
        bool all = true;
        for (size_t i = open + 1; i < close;) {
            if (!word(s[i])) {
                if (s[i] == '"' || s[i] == '\'') all = false;
                ++i;
                continue;
            }
            size_t e = i;
            while (e < close && word(s[e])) ++e;
            char* end = nullptr;
            const std::string one(s.substr(i, e - i));
            const unsigned long v = std::strtoul(one.c_str(), &end, 0);
            if (*end && *end != 'u' && *end != 'U') all = false;
            else ++numbers, bytes += static_cast<char>(v);
            all &= v < 256;
            i = e;
        }
        if (numbers) fn(open + 1, close, all ? bytes : std::string());
    }
}

// A string literal as the program has it: its escapes read.
std::string unescaped(std::string_view s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '\\' || i + 1 >= s.size()) {
            out += s[i];
            continue;
        }
        const char c = s[++i];
        if (c == 'x') {
            int v = 0;
            size_t n = 0;
            for (; n < 2 && i + 1 < s.size() && std::isxdigit(static_cast<u8>(s[i + 1])); ++n) {
                const char h = s[++i];
                v = v * 16 + (h <= '9' ? h - '0' : (h | 0x20) - 'a' + 10);
            }
            out += static_cast<char>(v);
        } else {
            out += c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c;
        }
    }
    return out;
}

template <class Fn>
void each_line(std::string_view text, Fn&& fn) {
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        fn(text.substr(at, nl - at), nl < text.size());
        at = nl + 1;
    }
}

// `what` replaced in s wherever it is (whole: only where no letter or digit
// is joined to it), by `with`, or by as many x. How often.
u32 replace_all(std::string* s, std::string_view what, std::string_view with, bool same_length, bool whole) {
    if (what.empty()) return 0;
    u32 n = 0;
    std::string out;
    size_t from = 0;
    for (size_t p = s->find(what); p != std::string::npos; p = s->find(what, p)) {
        const size_t e = p + what.size();
        if (whole && ((p > 0 && word((*s)[p - 1]) && word(what.front())) || (e < s->size() && word((*s)[e]) && word(what.back())))) {
            ++p;
            continue;
        }
        ++n;
        if (same_length) {
            std::fill(s->begin() + static_cast<std::ptrdiff_t>(p), s->begin() + static_cast<std::ptrdiff_t>(e), 'x');
        } else {
            out.append(*s, from, p - from);
            out += with;
            from = e;
        }
        p = e;
    }
    if (n && !same_length) {
        out.append(*s, from, std::string::npos);
        *s = std::move(out);
    }
    return n;
}

// A folder's path replaced so, where it is one (not the end of a longer
// path, "/src" in "lib/src"); as many bytes, its slashes kept.
u32 replace_path(std::string* s, std::string_view path, std::string_view with, bool same_length) {
    if (path.size() < 2) return 0;
    u32 n = 0;
    for (size_t p = s->find(path); p != std::string::npos; p = s->find(path, p)) {
        const size_t e = p + path.size();
        if ((p > 0 && (name_char((*s)[p - 1]) || (*s)[p - 1] == '/')) || (e < s->size() && name_char((*s)[e]))) {
            ++p;
            continue;
        }
        ++n;
        if (same_length) {
            for (size_t i = p; i < e; ++i)
                if ((*s)[i] != '/') (*s)[i] = 'x';
            p = e;
        } else {
            s->replace(p, path.size(), with);
            p += with.size();
        }
    }
    return n;
}

// Names every machine has: replacing them would hide nothing and break words.
bool common_name(std::string_view n) {
    if (n.size() < 3) return true;
    const std::string l = str_lower(n);
    for (const char* w : {"root", "user", "admin", "pi", "ubuntu", "debian", "arch", "archlinux", "fedora", "localhost", "machine", "linux", "mac", "host", "home", "build", "test", "runner", "docker", "main", "local"})
        if (l == w) return true;
    return false;
}

}  // namespace

bool secret_name(std::string_view name) {
    if (redact_secret_key(name)) return true;
    const std::string l = str_lower(name);
    // (A cipher's: aes_key, hmacKey, device_key; not a keyboard's or a map's key.)
    if (l.ends_with("key"))
        for (const std::string_view w : {"aes", "hmac", "device", "shared", "root", "encrypt", "crypt", "tls", "ecdsa", "ed25519", "rsa", "sign", "network", "net", "app", "link", "join", "nwk"})
            if (const std::string_view before = std::string_view(l).substr(0, l.size() - 3); before.ends_with(w) || before.ends_with(std::string(w) + "_"))
                if (const size_t at = l.size() - 3 - w.size() - (before.ends_with('_') ? 1 : 0); at == 0 || !word(l[at - 1]) || l[at - 1] == '_' || (name[at] >= 'A' && name[at] <= 'Z')) return true;
    for (const std::string_view w : {"psk", "passphrase", "passcode"})
        for (size_t p = l.find(w); p != std::string::npos; p = l.find(w, p + 1)) {
            // (A word of it: wifi_psk, WifiPsk; not "upskill".)
            const bool starts = p == 0 || !word(l[p - 1]) || l[p - 1] == '_' || (name[p] >= 'A' && name[p] <= 'Z');
            const size_t e = p + w.size();
            const bool ends = e == l.size() || !word(l[e]) || l[e] == '_' || (l[e] >= '0' && l[e] <= '9') || (name[e] >= 'A' && name[e] <= 'Z');
            if (starts && ends) return true;
        }
    return false;
}

CleanAs clean_as(std::string_view path) {
    const std::string name = str_lower(path.substr(path.find_last_of('/') + 1));
    if (secret_file(path) || name.starts_with("sdkconfig") || name.starts_with(".config") || redact_kind(path) != RedactKind::kText) return CleanAs::kConfig;
    for (const char* e : {".conf", ".cfg", ".ini", ".toml", ".yaml", ".yml", ".json", ".properties", ".env", ".defaults"})
        if (name.ends_with(e)) return CleanAs::kConfig;
    return CleanAs::kSource;
}

void secret_values(std::string_view text, CleanAs as, std::set<std::string>* out) {
    const auto add = [out](std::string v) {
        if (v.size() >= kLongEnough && !says_nothing(v)) out->insert(std::move(v));
    };
    each_line(text, [&](std::string_view line, bool) {
        if (line.size() > 4096) return;  // (made by a program: nobody named anything there)
        for (const SecretSpan& s : named_spans(line, as)) {
            const std::string_view v = line.substr(s.begin, s.end - s.begin);
            add(std::string(v));
            if (v.contains('\\')) add(unescaped(v));
        }
    });
    if (as == CleanAs::kSource) arrays_named(text, [&](size_t, size_t, const std::string& bytes) { add(bytes); });
}

bool secret_values_in(std::string_view path) {
    const std::string name = str_lower(path.substr(path.find_last_of('/') + 1));
    if (secret_file(path) || name.starts_with("sdkconfig") || name.starts_with(".config")) return true;
    for (const char* e : {".h", ".hpp", ".hh", ".c", ".cc", ".cpp", ".cxx", ".ino", ".rs", ".zig", ".go", ".py", ".s", ".inc", ".conf", ".cfg", ".ini", ".toml", ".yaml", ".yml", ".json", ".properties", ".env", ".cmake", ".overlay", ".defaults"})
        if (name.ends_with(e)) return true;
    return name == "kconfig" || name == "makefile" || name == "cmakelists.txt";
}

// -----BEGIN ... PRIVATE KEY----- to its END, over as many lines as it is
// (in a program too, its lines ended by \n or by the bytes of it).
void BundleCleaner::keys_blocks(std::string* s, bool same_length) {
    constexpr std::string_view kBegin = "-----BEGIN ", kEnd = "-----END ";
    for (size_t p = s->find(kBegin); p != std::string::npos; p = s->find(kBegin, p + 1)) {
        const size_t head = s->find("-----", p + kBegin.size());
        if (head == std::string::npos || head - p > 64 || std::string_view(*s).substr(p, head - p).find("PRIVATE KEY") == std::string_view::npos) continue;
        const size_t body = head + 5;
        size_t e = s->find(kEnd, body);
        // (Cut short, in a log: to where the characters of one end.)
        if (e == std::string::npos || e - body > 65536) {
            e = body;
            while (e < s->size() && (word((*s)[e]) || std::string_view("+/=\r\n \\").find((*s)[e]) != std::string_view::npos)) ++e;
        }
        if (e == body) continue;
        count(kPrivate);
        if (same_length) std::fill(s->begin() + static_cast<std::ptrdiff_t>(body), s->begin() + static_cast<std::ptrdiff_t>(e), 'x');
        else s->replace(body, e - body, std::string(kGone) + std::string(static_cast<size_t>(std::ranges::count(s->begin() + static_cast<std::ptrdiff_t>(body), s->begin() + static_cast<std::ptrdiff_t>(e), '\n')), '\n'));
    }
}

void BundleCleaner::known(std::string* s, bool same_length) {
    // (The longest first: one may be the start of another.)
    std::vector<std::string_view> by(values.begin(), values.end());
    std::ranges::stable_sort(by, [](std::string_view a, std::string_view b) { return a.size() > b.size(); });
    for (const std::string_view v : by)
        if (v.size() >= kLongEnough)
            if (const u32 n = replace_all(s, v, kGone, same_length, false)) count(kAgain, n);
    // (In a program, a string of wide characters too: two or four bytes each.)
    if (same_length)
        for (const std::string_view v : by)
            for (const size_t each : {size_t{2}, size_t{4}}) {
                if (v.size() < kLongEnough) continue;
                std::string wide;
                for (const char c : v) wide += c, wide.append(each - 1, '\0');
                if (const u32 n = replace_all(s, wide, {}, true, false)) count(kAgain, n);
            }
    for (const std::string& w : also)
        if (const u32 n = replace_all(s, w, kGone, same_length, false)) count(kAsked, n);
}

void BundleCleaner::places(std::string* s, bool same_length) {
    u32 n = 0;
    n += replace_path(s, root, "<project>", same_length);
    n += replace_path(s, home, "~", same_length);
    // (Anybody's: a log from another machine, a library built elsewhere.)
    for (const std::string_view homes : {"/home/", "/Users/", "C:\\Users\\", "C:/Users/"}) {
        for (size_t p = s->find(homes); p != std::string::npos; p = s->find(homes, p + 1)) {
            const size_t b = p + homes.size();
            size_t e = b;
            while (e < s->size() && name_char((*s)[e])) ++e;
            if (e == b || (same_length && std::string_view(*s).substr(b, e - b).find_first_not_of('x') == std::string_view::npos)) continue;
            ++n;
            if (same_length) std::fill(s->begin() + static_cast<std::ptrdiff_t>(b), s->begin() + static_cast<std::ptrdiff_t>(e), 'x');
            else s->replace(p, e - p, "~");
        }
    }
    for (const std::string& u : users)
        if (!common_name(u)) n += replace_all(s, u, "user", same_length, true);
    for (const std::string& m : machines)
        if (!common_name(m)) n += replace_all(s, m, "machine", same_length, true);
    if (n) count(kPlaces, n);
}

std::vector<CleanLeft> BundleCleaner::left(std::string_view s) const {
    constexpr size_t kMost = 200;  // (of each: a page of them says enough)
    std::vector<CleanLeft> out;
    const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; };
    const auto letter = [&](char c) { return lower(c) >= 'a' && lower(c) <= 'z'; };
    const auto look = [&](std::string_view word, const char* what, bool any_case, bool alone) {
        const std::string w = any_case ? str_lower(word) : std::string(word);
        size_t n = 0;
        for (size_t p = 0; n < kMost && p + w.size() <= s.size(); ++p) {
            size_t k = 0;
            while (k < w.size() && (any_case ? lower(s[p + k]) : s[p + k]) == w[k]) ++k;
            if (k < w.size()) continue;
            // (Between letters it is another word: "ada" in "adapter".)
            if (alone && ((p > 0 && letter(s[p - 1]) && letter(w.front())) || (p + k < s.size() && letter(s[p + k]) && letter(w.back())))) continue;
            out.push_back({p, what}), ++n;
            p += k - 1;
        }
    };
    for (const std::string& v : values)
        if (v.size() >= kLongEnough) look(v, "a value known to be a secret", false, false);
    for (const std::string& w : also)
        if (!w.empty()) look(w, "a word you asked to leave out", true, false);
    for (const std::string& dir : {home, root})
        if (std::ranges::count(dir, '/') >= 2 && dir.size() >= 8) look(dir, "a folder of this machine", true, true);
    for (const auto& [names, what] : {std::pair{&users, "a user's name"}, std::pair{&machines, "a machine's name"}})
        for (const std::string& name : *names)
            if (name.size() >= 4 && !common_name(name)) look(name, what, true, true);
    std::ranges::stable_sort(out, {}, &CleanLeft::at);
    return out;
}

std::string BundleCleaner::text(std::string_view s, CleanAs as) {
    std::string whole(s);
    keys_blocks(&whole, false);
    if (as == CleanAs::kSource) {
        std::vector<std::pair<size_t, size_t>> cut;
        arrays_named(whole, [&](size_t b, size_t e, const std::string&) { cut.emplace_back(b, e); });
        for (size_t i = cut.size(); i-- > 0;) {
            // (Its lines stay as many: a stack's line numbers are of this text.)
            const auto lines = std::ranges::count(whole.begin() + static_cast<std::ptrdiff_t>(cut[i].first), whole.begin() + static_cast<std::ptrdiff_t>(cut[i].second), '\n');
            whole.replace(cut[i].first, cut[i].second - cut[i].first, std::string(kGone) + std::string(static_cast<size_t>(lines), '\n'));
            count(kNamed);
        }
    }
    std::string out;
    out.reserve(whole.size());
    each_line(whole, [&](std::string_view line, bool nl) {
        std::vector<std::pair<SecretSpan, const char*>> cut;
        for (const SecretSpan& p : named_spans(line, as)) cut.emplace_back(p, kNamed);
        for (const SecretSpan& p : redact_line(line, RedactKind::kText))
            if (line.substr(p.begin, p.end - p.begin).find("PRIVATE KEY") == std::string_view::npos) cut.emplace_back(p, kShape);  // (a key's heading, its body gone already)
        std::ranges::stable_sort(cut, {}, [](const auto& c) { return c.first.begin; });
        size_t at = 0;
        for (const auto& [p, why] : cut) {
            if (p.end <= at) continue;
            if (p.begin >= at) {
                out += line.substr(at, p.begin - at);
                // (Taken out already, a cleaned text cleaned again.)
                if (const std::string_view v = line.substr(p.begin, p.end - p.begin); v != kGone) count(why);
                out += kGone;
            }
            at = p.end;
        }
        out += line.substr(at);
        if (nl) out += '\n';
    });
    known(&out, false);
    places(&out, false);
    return out;
}

std::string BundleCleaner::gone() {
    count(kNamed);
    return std::string(kGone);
}

std::string BundleCleaner::value(std::string_view name, std::string_view s) {
    if (secret_name(name)) {
        // (Where it points stays: only what is there is private.)
        std::string v(s);
        if (const size_t q = v.find('"'); q != std::string::npos) return count(kNamed), v.substr(0, q) + std::string(kGone);
        const bool number = v.find_first_not_of("0123456789abcdefABCDEFx-") == std::string::npos;
        if (v.empty() || v == kGone || (number && v.starts_with("0x")) || v == "{...}") return v;
        return count(kNamed), std::string(kGone);
    }
    return text(s, CleanAs::kLog);
}

bool BundleCleaner::json(std::string_view s, std::string* out) {
    json::Doc doc;
    if (!doc.parse(std::string(s))) return false;
    json::Writer w;
    const auto env_key = [](std::string_view k) {
        const std::string l = str_lower(k);
        return l == "env" || l == "environment" || l == "environmentvariables" || l == "envfile" || l == "penv";
    };
    const auto walk = [&](const auto& self, const json::Value& v, std::string_view key, bool env) -> void {
        switch (v.type()) {
            case json::Type::Object:
                w.begin_object();
                for (const json::Value m : v) {
                    w.key(m.key());
                    self(self, m, m.key(), env || env_key(m.key()));
                }
                w.end_object();
                break;
            case json::Type::Array:
                w.begin_array();
                for (const json::Value m : v) self(self, m, key, env);
                w.end_array();
                break;
            case json::Type::String:
                if (env) {
                    count(kEnv);
                    // ("NAME=value": the name stays.)
                    const std::string_view t = v.str();
                    const size_t eq = t.find('=');
                    w.value((eq == std::string_view::npos ? std::string() : std::string(t.substr(0, eq + 1))) + std::string(kGone));
                } else {
                    w.value(value(key, v.str()));
                }
                break;
            default: {
                std::string raw;
                json::dump(raw, v);
                if (env) count(kEnv), w.value(kGone);
                else w.raw(raw);
            }
        }
    };
    walk(walk, doc.root(), {}, false);
    *out = std::move(w.out);
    return true;
}

void BundleCleaner::bytes(std::string* b) {
    keys_blocks(b, true);
    known(b, true);
    // (The program's strings: runs of text, each looked at as a line is.)
    u32 shapes = 0;
    for (size_t i = 0; i < b->size();) {
        const auto print = [&](size_t k) { return static_cast<u8>((*b)[k]) >= 0x20 && static_cast<u8>((*b)[k]) < 0x7F; };
        if (!print(i)) {
            ++i;
            continue;
        }
        size_t e = i;
        while (e < b->size() && print(e)) ++e;
        if (e - i >= 12)
            for (const SecretSpan& p : redact_line(std::string_view(*b).substr(i, e - i), RedactKind::kText)) {
                const size_t from = i + p.begin, to = i + p.end;
                if (std::string_view(*b).substr(from, to - from).find("PRIVATE KEY") != std::string_view::npos) continue;
                std::fill(b->begin() + static_cast<std::ptrdiff_t>(from), b->begin() + static_cast<std::ptrdiff_t>(to), 'x');
                ++shapes;
            }
        i = e;
    }
    if (shapes) count(kShape, shapes);
    places(b, true);
}

}  // namespace blit
