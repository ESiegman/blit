// Keys and tokens in a diff's added lines (secretscan.hpp), at their
// lines, cut short; placeholders and low-entropy words left; gitleaks'
// report read.
#include <cstdio>
#include <string>

#include "secretscan.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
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
    const auto g = secret_gitleaks(R"([{"File":"src/k.py","StartLine":3,"RuleID":"generic-api-key","Secret":"abcd1234efgh","Match":"key=abcd1234efgh"}])");
    check("gitleaks", g.size() == 1 ? g[0].path + ":" + std::to_string(g[0].line) + " " + g[0].rule + " " + g[0].shown : "none", "src/k.py:3 generic-api-key abcd\xE2\x80\xA6");
    check("gitleaks, nothing", std::to_string(secret_gitleaks("[]").size() + secret_gitleaks("").size()), "0");
    std::string kept;
    for (const char* f : {"/p/.env", "/p/.env.local", "/p/.env.example", "/p/prod.env", "/p/certs/server.PEM", "/p/tls.key", "/h/.ssh/id_ed25519", "/h/.ssh/id_ed25519.pub",
                          "/h/.netrc", "/p/credentials.json", "/p/main.c", "/p/keyboard.c", "/p/environment.py"})
        kept += std::string(secret_file(f) ? "S " : "- ");
    check("secret files", kept, "S S - S S S S - S S - - - ");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("secretscan: all passed\n");
    return failed ? 1 : 0;
}
