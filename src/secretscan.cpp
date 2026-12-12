#include "secretscan.hpp"

#include <cmath>
#include <cstdlib>
#include <map>
#include <regex>

#include "json.hpp"

namespace blit {

namespace {

struct Rule {
    const char* name;
    std::regex re;
    bool entropy;  // (a generic one: the value must look random)
};

const std::vector<Rule>& rules() {
    static const std::vector<Rule> r = {
        {"aws-access-key-id", std::regex(R"(\b(AKIA|ASIA|AGPA|AIDA|AROA)[0-9A-Z]{16}\b)"), false},
        {"private-key", std::regex(R"(-----BEGIN ((RSA|EC|DSA|OPENSSH|PGP|ENCRYPTED) )?PRIVATE KEY( BLOCK)?-----)"), false},
        {"github-token", std::regex(R"(\b(gh[pousr]_[A-Za-z0-9]{36,}|github_pat_[A-Za-z0-9_]{60,}))"), false},
        {"slack-token", std::regex(R"(\bxox[baprs]-[0-9A-Za-z-]{10,})"), false},
        {"google-api-key", std::regex(R"(\bAIza[0-9A-Za-z_-]{35}\b)"), false},
        {"stripe-secret-key", std::regex(R"(\b(sk|rk)_live_[0-9A-Za-z]{20,})"), false},
        {"anthropic-api-key", std::regex(R"(\bsk-ant-[A-Za-z0-9_-]{20,})"), false},
        {"openai-api-key", std::regex(R"(\bsk-(proj-)?[A-Za-z0-9_-]{32,})"), false},
        {"generic-secret", std::regex(R"((?:api[_-]?key|apikey|secret|passw(?:or)?d|token|auth)[A-Za-z0-9_]*["']?\s*[:=]\s*["']([^"'\s]{16,})["'])", std::regex::icase), true},
    };
    return r;
}

double entropy(std::string_view s) {
    std::map<char, int> n;
    for (char c : s) ++n[c];
    double h = 0;
    for (const auto& [c, k] : n) {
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
        const std::string text(l.substr(1));
        for (const Rule& r : rules()) {
            std::smatch m;
            if (!std::regex_search(text, m, r.re)) continue;
            const std::string found = r.entropy ? m[1].str() : m[0].str();
            if (r.entropy) {
                // (Not a placeholder, a variable, or a word: random enough to be a key.)
                if (entropy(found) < 3.5 || found.find("${") != std::string::npos || found.find("{{") != std::string::npos || found.find("<") != std::string::npos) continue;
            }
            out.push_back({path, line, r.name, secret_cut(found)});
            break;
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
