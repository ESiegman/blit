// Secrets hidden on screen (redact.hpp): which bytes of a line of a .env
// file, a config file or any text are drawn masked. Each case shows the
// line with those bytes as '*'. Also: every token-shaped match in a line
// (secretscan.hpp's secret_spans), which keys name a secret, what a file
// is by its name, lines read once until the text changes, and long lines
// looked at in time linear in their length.
#include <chrono>
#include <cstdio>
#include <string>
#include <vector>

#include "redact.hpp"
#include "secretscan.hpp"
#include "slowdown.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static std::string masked(const std::string& line, RedactKind kind) {
    std::string out = line;
    for (const SecretSpan& s : redact_line(line, kind))
        for (u32 i = s.begin; i < s.end && i < out.size(); ++i) out[i] = '*';
    return out;
}

static void env(const std::string& line, const std::string& want) { check(".env: " + line, masked(line, RedactKind::kEnv), want); }
static void conf(const std::string& line, const std::string& want) { check("config: " + line, masked(line, RedactKind::kConfig), want); }
static void text(const std::string& line, const std::string& want) { check("text: " + line, masked(line, RedactKind::kText), want); }

int main() {
    const std::string gh = "ghp_abcdefghijklmnopqrstuvwxyz0123456789AB";
    const std::string gh_stars(gh.size(), '*');
    const std::string aws = "AKIAIOSFODNN7EXAMPLE";

    // .env: every value of a key that names a secret, as typed.
    env("API_KEY=abc123", "API_KEY=******");
    env("export DB_PASSWORD=\"hunter2\" # the old one", "export DB_PASSWORD=\"*******\" # the old one");
    env("SECRET='single quoted'", "SECRET='*************'");
    env("PASS=two words # a comment", "PASS=********* # a comment");
    env("TOKEN=abc#not-a-comment", "TOKEN=*****************");
    env("  STRIPE_SECRET_KEY = sk_test_123  ", "  STRIPE_SECRET_KEY = ***********  ");
    env("db_password=lower case key", "db_password=**************");
    env("TOKEN=", "TOKEN=");
    env("TOKEN=\"\"", "TOKEN=\"\"");
    env("NAME=ordinary", "NAME=ordinary");
    env("# SECRET=in a comment", "# SECRET=in a comment");
    env("", "");
    env("AUTH_URL=https://example.com/auth", "AUTH_URL=https://example.com/auth");
    env("PASSWORD=p\xC3\xA4sswort", "PASSWORD=*********");  // (UTF-8: the bytes of each character)
    env("GITHUB=" + gh, "GITHUB=" + gh_stars);  // (a token's shape, whatever its key)
    env("DATABASE_URL=postgres://app:s3cret@db:5432/app", "DATABASE_URL=postgres://app:******@db:5432/app");
    env("SECRET=${OTHER}", "SECRET=********");

    // Config files: KEY=VALUE, KEY: VALUE, "key": "value".
    conf("  password: hunter2", "  password: *******");
    conf("- api_key: \"abc\"", "- api_key: \"***\"");
    conf("author: Ada", "author: Ada");
    conf("max_tokens: 100", "max_tokens: 100");
    conf("tokenizer: bert", "tokenizer: bert");
    conf("password: ${DB_PASS}", "password: ${DB_PASS}");
    conf("password: $DB_PASS", "password: $DB_PASS");
    conf("auth: true", "auth: true");
    conf("credentials:", "credentials:");
    conf("secret_key = \"abc\" # rotated", "secret_key = \"***\" # rotated");
    conf("client_secret=abc", "client_secret=***");
    conf("  \"apiKey\": \"xyz\",", "  \"apiKey\": \"***\",");
    conf("{\"user\": \"ada\", \"password\": \"p@ss\", \"token\": \"t0k\"}", "{\"user\": \"ada\", \"password\": \"****\", \"token\": \"***\"}");
    conf("\"pin\": 1234,", "\"pin\": 1234,");
    conf("\"password\": 1234,", "\"password\": ****,");
    conf("//registry.npmjs.org/:_authToken=npm_abc", "//registry.npmjs.org/:_authToken=*******");
    conf("machine github.com login ada password hunter2", "machine github.com login ada password *******");
    conf("  password hunter2", "  password *******");
    conf("# change the password here", "# change the password here");
    conf("https://ada:" + gh + "@github.com", "https://ada:" + gh_stars + "@github.com");
    conf("[section]", "[section]");
    conf("aws_secret_access_key = wJalrXUtnFEMI/K7MDENG", "aws_secret_access_key = *********************");
    conf("token_url: https://x/token", "token_url: https://x/token");

    // Any text (a source file, a terminal's output): shapes and URLs' passwords.
    text("git clone https://ada:pa55@host/x.git", "git clone https://ada:****@host/x.git");
    text("git clone https://ada:p@55@host/x.git", "git clone https://ada:****@host/x.git");
    text("https://ada@lab:pa55@host/", "https://ada@lab:****@host/");
    text("ssh://git@host:22/x", "ssh://git@host:22/x");
    text("https://host/a:b@c", "https://host/a:b@c");
    text("password=hunter2", "password=hunter2");
    text("ids " + aws + " and " + gh + " both", "ids " + std::string(aws.size(), '*') + " and " + gh_stars + " both");
    text("const k = \"" + gh + "\";", "const k = \"" + gh_stars + "\";");
    text("api_key = \"q8Zr2Lx9TfW3kPm7vB1nYc4H\"", "api_key = \"************************\"");
    text("-----BEGIN OPENSSH PRIVATE KEY-----", "***********************************");
    text("plain words, nothing secret", "plain words, nothing secret");

    // secret_spans: every match of every rule, overlaps joined.
    {
        const std::string ant = std::string("sk-") + "ant-" + "abcdefghijklmnopqrstuvwxyz0123456789ABCD";  // (in pieces: no key shape in the source for a scanner to stop)
        const std::vector<SecretSpan> s = secret_spans("a " + ant + " b");
        check("an Anthropic key (OpenAI's shape too): one span", std::to_string(s.size()) + " " + (s.empty() ? "" : std::to_string(s[0].begin) + "-" + std::to_string(s[0].end)),
              "1 2-" + std::to_string(2 + ant.size()));
        const std::vector<SecretSpan> two = secret_spans(gh + " " + gh);
        check("the same rule twice in a line", std::to_string(two.size()), "2");
        std::optional<SecretHit> h = secret_in_line("x " + gh);
        check("secret_in_line still the first", h ? h->rule + " " + h->shown : "none", "github-token ghp_\xE2\x80\xA6");
    }

    // Keys.
    for (const char* k : {"PASSWORD", "db_password", "apiKey", "APIKey", "api-key", "ACCESS_KEY", "private_key", "GITHUB_TOKEN", "authToken", "_authToken", "Auth", "client_secret",
                          "CREDENTIALS", "pwd", "SENTRY_DSN", "passphrase", "x-api-key"})
        check(std::string("a secret's key: ") + k, redact_secret_key(k) ? "yes" : "no", "yes");
    for (const char* k : {"author", "max_tokens", "tokenizer", "TOKEN_URL", "PASSWORD_FILE", "SECRET_NAME", "auth_method", "passthrough", "bypass", "compass", "keyboard", "key", "name", ""})
        check(std::string("not a secret's key: ") + k, redact_secret_key(k) ? "yes" : "no", "no");

    // Files.
    auto kind = [](const char* p) {
        const RedactKind k = redact_kind(p);
        return std::string(k == RedactKind::kEnv ? "env" : k == RedactKind::kConfig ? "config" : "text");
    };
    check(".env", kind("/p/.env"), "env");
    check(".env.local", kind("/p/.env.local"), "env");
    check("prod.env", kind("prod.env"), "env");
    check(".npmrc", kind("/home/ada/.npmrc"), "config");
    check(".netrc", kind("/home/ada/.netrc"), "config");
    check(".git-credentials", kind("/home/ada/.git-credentials"), "config");
    check("credentials", kind("/home/ada/.aws/credentials"), "config");
    check("config.YAML", kind("/p/config.YAML"), "config");
    check("app.properties", kind("app.properties"), "config");
    check("main.c", kind("/p/main.c"), "text");
    check("no name", kind(""), "text");

    // Lines read once until the text changes.
    {
        RedactLines lines;
        int reads = 0;
        auto line = [&] {
            ++reads;
            return std::string("TOKEN=abc");
        };
        lines.of(1, 5, RedactKind::kEnv, 3, line);
        const std::vector<SecretSpan>& again = lines.of(1, 5, RedactKind::kEnv, 3, line);
        check("read once", std::to_string(reads) + " " + std::to_string(again.size()), "1 1");
        lines.of(1, 6, RedactKind::kEnv, 3, line);
        check("read again once the text has changed", std::to_string(reads), "2");
        lines.of(2, 6, RedactKind::kEnv, 3, line);
        lines.of(2, 6, RedactKind::kText, 3, line);
        check("and for another text, or another kind", std::to_string(reads), "4");
        check("looked_at", std::to_string(lines.looked_at()), "4");
    }

    // A long line: read again after a change elsewhere, looked at again only
    // when it is another; a secret far along it found.
    {
        RedactLines lines;
        std::string text = std::string(RedactLines::kLong * 4, 'x') + " " + gh;
        auto line = [&] { return text; };
        const std::vector<SecretSpan> first = lines.of(1, 5, RedactKind::kText, 0, line);
        check("far along a long line", first.size() == 1 ? std::to_string(first[0].begin) : "none", std::to_string(text.size() - gh.size()));
        check("kept over a change elsewhere", std::to_string(lines.of(1, 6, RedactKind::kText, 1, line).size()) + " " + std::to_string(lines.looked_at()), "1 1");
        text[0] = 'y';
        lines.of(1, 7, RedactKind::kText, 1, line);
        check("a change on it: looked at again", std::to_string(lines.looked_at()), "2");
    }

    // Long lines: linear time.
    {
        std::string big;
        for (int i = 0; i < 40000; ++i) big += "\"password\":\"x\",https://a:b@c ";
        std::string run(1 << 20, 'a');
        run = "TOKEN=" + run;
        const auto t0 = std::chrono::steady_clock::now();
        const size_t n = redact_line(big, RedactKind::kConfig).size();
        redact_line(run, RedactKind::kEnv);
        redact_line(std::string(1 << 20, ':'), RedactKind::kConfig);
        redact_line(std::string(1 << 20, '"'), RedactKind::kConfig);
        const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        check("every pair in a long line", std::to_string(n), "80000");
        check("long lines looked at quickly", s < 2.0 * kSlowdown ? "quick" : std::to_string(s) + " s", "quick");
    }

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("redact: all passed\n");
    return failed ? 1 : 0;
}
