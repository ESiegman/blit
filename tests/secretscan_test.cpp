// Keys and tokens in a diff's added lines (secretscan.hpp), at their
// lines, cut short; placeholders and low-entropy words left; gitleaks'
// report read. The hand-written scanners: the same answers as the
// std::regex patterns they replaced, on many made-up lines, and lines
// that crashed those (a 40,000-character run after "sk-" or token=")
// looked at quickly.
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <regex>
#include <string>
#include <vector>

#include "secretscan.hpp"
#include "slowdown.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

// What a secret is known by again once it was accepted: a hash of its text.
// (The keys here are made up, and put together from parts.)
static void accepted() {
    const std::string id = std::string("AK") + "IA" + "QWERTYUIOP234567", two = std::string("AK") + "IA" + "ZXCVBNMASD765432";
    const auto added = [](const std::string& lines, unsigned at = 1) { return secret_scan_diff("+++ b/k.py\n@@ -0,0 +" + std::to_string(at) + ",99 @@\n" + lines); };
    const auto hash = [](const std::vector<SecretHit>& v, size_t i = 0) { return i < v.size() ? v[i].hash : std::string("no such hit"); };
    const auto said = [](const std::vector<SecretHit>& v) {
        std::string out;
        for (const SecretHit& h : v) out += std::to_string(h.line) + " " + h.rule + "; ";
        return out;
    };
    const auto first = added("+a = '" + id + "'\n");
    check("a hash: 32 digits, and nothing of the secret", std::to_string(hash(first).size()) + (hash(first).find_first_not_of("0123456789abcdef") == std::string::npos ? " hex" : " other"), "32 hex");
    check("ten lines down, in another line: the same", hash(added("+    other(\"" + id + "\")  # moved\n", 11)), hash(first));
    check("another key: another", hash(added("+a = '" + two + "'\n")) == hash(first) ? "the same" : "another", "another");
    const auto both = added("+a = ['" + id + "', '" + two + "']\n");
    check("two on a line are two", said(both) + (hash(both, 0) == hash(first) && hash(both, 1) != hash(first) ? "each its own" : "not told apart"), "1 aws-access-key-id; 1 aws-access-key-id; each its own");
    const std::string ant = std::string("sk-") + "ant-" + "q8Zr2Lx9TfW3kPm7vB1nYc4H";
    check("one that two rules match is one", said(added("+api_key = \"" + ant + "\"\n")), "1 anthropic-api-key; ");

    // A private key's first line is every key's: the whole of it counts.
    const std::string begin = std::string("-----BEGIN ") + "PRIVATE KEY-----", end = std::string("-----END ") + "PRIVATE KEY-----";
    const auto key = [&](const std::string& body, const std::string& in = "") { return "+" + in + begin + "\n+" + in + body + "\n+" + in + "AAAA\n+" + in + end + "\n"; };
    check("one key, moved and set in", hash(added(key("MIIabc", "    "), 11)), hash(added(key("MIIabc"))));
    check("another key under the same first line", hash(added(key("MIIabd"))) == hash(added(key("MIIabc"))) ? "the same" : "another", "another");
    check("on one line, as in a string", hash(added("+k = \"" + begin + "\\nMIIabc\\n" + end + "\"\n")) == hash(added("+k = \"" + begin + "\\nMIIabd\\n" + end + "\"\n")) ? "the same" : "another", "another");
    check("cut off before its end: by what is there", hash(added("+" + begin + "\n+MIIabc\n")) == hash(added("+" + begin + "\n+MIIabd\n")) ? "the same" : "another", "another");
    check("a program that names the header: by its line alone", hash(added("+if text.startswith('" + begin + "'):\n+    one()\n")), hash(added("+  if text.startswith('" + begin + "'):\n+    two()\n")));
    check("a file's lines, as a diff's", hash(secret_scan_text("x\n" + begin + "\nMIIabc\nAAAA\n" + end + "\n")), hash(added(key("MIIabc"))));

    // gitleaks' findings beside blit's: one of the same secret is left out,
    // one of another on the same line is not (else accepting the first would hide it).
    const auto leak = [](const std::string& secret, int from, int to) {
        const auto v = secret_gitleaks("[{\"File\":\"k.py\",\"StartLine\":1,\"EndLine\":1,\"StartColumn\":" + std::to_string(from) + ",\"EndColumn\":" + std::to_string(to) + ",\"RuleID\":\"leak\",\"Secret\":\"" + secret + "\"}]");
        return v.empty() ? SecretHit{} : v[0];
    };
    const auto with = [&](const SecretHit& h) {
        auto v = first;
        secret_add(&v, h);
        return said(v);
    };
    check("gitleaks: the same text", with(leak(id, 0, 0)), "1 aws-access-key-id; ");
    check("gitleaks: the same place, a little more of it", with(leak("'" + id, 6, 26)), "1 aws-access-key-id; ");
    check("gitleaks: another beside it", with(leak("hunter2hunter2", 30, 44)), "1 aws-access-key-id; 1 leak; ");

    const std::string word = std::string("correct") + "horse";
    check("a reason with the secret in it", std::string(secret_said("it is only '" + word + "', see", secret_hash(word)) ? "y" : "n") + (secret_said("as " + id + " is", "") ? "y" : "n") + (secret_said("made up for the test", secret_hash(word)) ? "y" : "n"), "yyn");
    check("blit's own rules", std::string(secret_rule("private-key") ? "y" : "n") + (secret_rule("leak") ? "y" : "n"), "yn");
}

int main() {
    const char* diff =
        "diff --git a/cfg.py b/cfg.py\nindex 1..2 100644\n--- a/cfg.py\n+++ b/cfg.py\n@@ -3,0 +4,6 @@ x\n"
        "+AWS_ID = \"AKIAIOSFODNN7EXAMPLE\"\n"
        "+password = \"${DB_PASSWORD}xxxxxxxxxx\"\n"
        "+api_key = \"aaaaaaaaaaaaaaaaaaaa\"\n"
        "+API_TOKEN = 'q8Zr2Lx9TfW3kPm7vB1nYc4H'\n"
        "+name = \"ordinary value\"\n"
        "+-----BEGIN OPENSSH PRIVATE KEY-----\n"
        "diff --git a/b.c b/b.c\n--- a/b.c\n+++ b/b.c\n@@ -10 +10 @@\n-old\n+const char* t = \"ghp_abcdefghijklmnopqrstuvwxyz0123456789AB\";\n";
    const auto hits = secret_scan_diff(diff);
    std::string got;
    for (const SecretHit& h : hits) got += h.path + ":" + std::to_string(h.line) + " " + h.rule + " " + h.shown + "; ";
    check("found", got,
          "cfg.py:4 aws-access-key-id AKIA\xE2\x80\xA6; cfg.py:7 generic-secret q8Zr\xE2\x80\xA6; cfg.py:9 private-key ----\xE2\x80\xA6; b.c:10 github-token ghp_\xE2\x80\xA6; ");
    // A name with a space (git ends it with a tab), one git quotes; an added
    // line that begins "++ ", which is no file's header, and one after it.
    const std::string key = "AKIAIOSFODNN7EXAMPLE";
    got.clear();
    for (const SecretHit& h : secret_scan_diff("diff --git a/my keys.py b/my keys.py\n--- a/my keys.py\t\n+++ b/my keys.py\t\n@@ -0,0 +1,3 @@\n+x\n+++ " + key + "\n+" + key +
                                               "\ndiff --git \"a/caf\\303\\251.py\" \"b/caf\\303\\251.py\"\n--- \"a/caf\\303\\251.py\"\n+++ \"b/caf\\303\\251.py\"\n@@ -4 +5 @@\n--- a\n+" + key + "\n"))
        got += h.path + ":" + std::to_string(h.line) + "; ";
    check("paths with spaces and quotes; a line that begins ++", got, "my keys.py:2; my keys.py:3; caf\xC3\xA9.py:5; ");
    const auto g = secret_gitleaks(R"([{"File":"src/k.py","StartLine":3,"RuleID":"generic-api-key","Secret":"abcd1234efgh","Match":"key=abcd1234efgh"}])");
    check("gitleaks", g.size() == 1 ? g[0].path + ":" + std::to_string(g[0].line) + " " + g[0].rule + " " + g[0].shown : "none", "src/k.py:3 generic-api-key abcd\xE2\x80\xA6");
    check("gitleaks, nothing", std::to_string(secret_gitleaks("[]").size() + secret_gitleaks("").size()), "0");
    accepted();
    std::string kept;
    for (const char* f : {"/p/.env", "/p/.env.local", "/p/.env.example", "/p/prod.env", "/p/certs/server.PEM", "/p/tls.key", "/h/.ssh/id_ed25519", "/h/.ssh/id_ed25519.pub",
                          "/h/.netrc", "/p/credentials.json", "/p/main.c", "/p/keyboard.c", "/p/environment.py"})
        kept += std::string(secret_file(f) ? "S " : "- ");
    check("secret files", kept, "S S - S S S S - S S - - - ");

    // A line std::regex recursed through once per character, and ran out
    // of stack on (blit crashed as a commit was made): looked at, and
    // quickly. And a megabyte of added lines in well under a second.
    for (const char* lead : {"+k = sk-", "+token=\"", "+x = ghp_", "+AIza", "+xoxb-", "+sk-ant-"}) {
        const std::string long_line = std::string(lead) + std::string(400'000, 'A') + "\n";
        const auto t0 = std::chrono::steady_clock::now();
        const auto found = secret_scan_diff("+++ b/big.js\n@@ -0,0 +1 @@\n" + long_line);
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        check((std::string("a 400,000-character run after ") + (lead + 1) + ": quick").c_str(), ms < 500 * kSlowdown ? "yes" : std::to_string(ms) + " ms", "yes");
    }
    check("a long key after sk-: found", secret_scan_diff("+++ b/k\n@@ -0,0 +1 @@\n+k = sk-" + std::string(40'000, 'A') + "\n").size() == 1 ? "yes" : "no", "yes");
    check("token=\" and no closing quote: nothing", std::to_string(secret_scan_diff("+++ b/k\n@@ -0,0 +1 @@\n+token=\"" + std::string(40'000, 'x') + "\n").size()), "0");
    {
        std::string big = "+++ b/bundle.min.js\n@@ -0,0 +1,4000 @@\n";
        while (big.size() < (1u << 20)) big += "+var a=function(t){return t.token=\"x\"+t.sk-1,secret_value(t)};\n";
        const auto t0 = std::chrono::steady_clock::now();
        const auto found = secret_scan_diff(big);
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        check("a megabyte of added lines: quick, nothing found", found.empty() && ms < 1000 * kSlowdown ? "yes" : std::to_string(found.size()) + " found, " + std::to_string(ms) + " ms", "yes");
    }

    // The same as the patterns they replaced, on lines made of pieces of
    // keys (short enough for std::regex to manage). The generic rule now
    // goes on past a first match that is a placeholder to a later one on
    // the line, where the pattern stopped: the only difference allowed.
    {
        struct Old {
            const char* name;
            std::regex re;
            bool entropy;
        };
        const std::vector<Old> old = {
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
        auto old_entropy = [](const std::string& v) {
            int n[256] = {};
            for (const char c : v) ++n[static_cast<unsigned char>(c)];
            double h = 0;
            for (const int k : n)
                if (k) h -= static_cast<double>(k) / static_cast<double>(v.size()) * std::log2(static_cast<double>(k) / static_cast<double>(v.size()));
            return h;
        };
        auto old_scan = [&](const std::string& text) -> std::string {
            for (const Old& r : old) {
                std::smatch m;
                if (!std::regex_search(text, m, r.re)) continue;
                const std::string found = r.entropy ? m[1].str() : m[0].str();
                if (r.entropy && (old_entropy(found) < 3.5 || found.find("${") != std::string::npos || found.find("{{") != std::string::npos || found.find('<') != std::string::npos)) continue;
                return std::string(r.name) + " " + secret_cut(found);
            }
            return "none";
        };
        const char* pieces[] = {"AKIA", "ASIA", "AROA", "IOSFODNN7EXAMPLE", "ABCDEFGHIJ0123456789", "ghp_", "gho_", "github_pat_", "xoxb-", "xoxz-", "AIza",
                                "sk-", "sk-ant-", "proj-", "sk_live_", "rk_live_", "-----BEGIN ", "RSA ", "OPENSSH ", "PRIVATE KEY", " BLOCK", "-----", "token", "API_KEY",
                                "api-key", "apikey", "Password", "passwd", "SECRET", "auth", "=", ":", " ", "  ", "\t", "\"", "'", "q8Zr2Lx9TfW3kPm7vB1nYc4H", "aaaaaaaaaaaaaaaa",
                                "_", "-", "x", "${", "{{", "<", ".", "0123456789abcdefABCDEF", "Zz9_-Yy8",
                                "token = \"", "api_key: '", "Auth_Token=\"", "\"q8Zr2Lx9TfW3kPm7vB1nYc4H\"", "-----BEGIN PRIVATE KEY-----", "-----BEGIN EC PRIVATE KEY BLOCK-----"};
        constexpr size_t kPieces = sizeof pieces / sizeof pieces[0];
        uint64_t seed = 88172645463325252ull;
        auto next = [&] { return seed ^= seed << 13, seed ^= seed >> 7, seed ^= seed << 17, seed; };
        int differ = 0;
        std::string first;
        for (int i = 0; i < 40'000; ++i) {
            std::string text;
            for (uint64_t k = 0, n = 1 + next() % 14; k < n; ++k) {
                const uint64_t r = next();
                if (r % 5 == 0) {  // (a run of key characters, long or short)
                    for (uint64_t c = 0, len = next() % 70; c < len; ++c) text += "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-"[next() % 64];
                } else {
                    text += pieces[r % kPieces];
                }
            }
            const std::optional<SecretHit> hit = secret_in_line(text);
            const std::string line_got = hit ? hit->rule + " " + hit->shown : "none";
            const std::string want = old_scan(text);
            if (line_got == want || (want == "none" && line_got.starts_with("generic-secret"))) continue;
            if (!differ++) first = text + "\n    expected " + want + "\n    got      " + line_got;
        }
        check("the same as the patterns", differ ? std::to_string(differ) + " differ, the first: " + first : "none differ", "none differ");
    }

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("secretscan: all passed\n");
    return failed ? 1 : 0;
}
