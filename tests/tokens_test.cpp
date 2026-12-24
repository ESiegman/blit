// The services' tokens (tokens.hpp), kept through a stand-in for
// secret-tool (tests/fake-secret-tool.sh, by $BLIT_SECRET_TOOL: never the
// person's own keychain): which a command needs, kept and forgotten, read
// from the keychain once, blit's own environment left to win, and handed
// to a program in its environment and not among its arguments. The
// secret never in the stand-in's log of its arguments.
#include <stdlib.h>
#include <unistd.h>

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "scratch.hpp"
#include "process.hpp"
#include "pty.hpp"
#include "secret.hpp"
#include "tokens.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static std::string read(const std::string& path) {
    std::ifstream f(path);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

static std::string named(const char* command) {
    std::string out;
    for (const TokenKind* t : tokens_named_in(command)) out += std::string(out.empty() ? "" : " ") + t->id;
    return out.empty() ? "none" : out;
}

static std::string joined(const std::vector<std::string>& v) {
    std::string out;
    for (const std::string& s : v) out += (out.empty() ? "" : " ") + s;
    return out.empty() ? "none" : out;
}

static size_t lookups(const std::string& log) {
    size_t n = 0;
    std::istringstream in(read(log));
    for (std::string l; std::getline(in, l);) n += l.starts_with("lookup ");
    return n;
}

int main() {
    std::string dir_name = scratch_name("blit-tokens-XXXXXX");
    char* const dir = dir_name.data();
    if (!mkdtemp(dir)) return std::printf("FAIL: no temporary folder\n"), 1;
    const std::string store = std::string(dir) + "/store", log = std::string(dir) + "/log";
    setenv("BLIT_SECRET_TOOL", BLIT_FAKE_SECRET_TOOL, 1);
    setenv("BLIT_SECRET_STORE", store.c_str(), 1);
    setenv("BLIT_SECRET_LOG", log.c_str(), 1);
    for (const char* v : {"GH_TOKEN", "GITLAB_TOKEN", "WOKWI_CLI_TOKEN", "BLIT_GH", "BLIT_GLAB", "BLIT_WOKWI"}) unsetenv(v);

    check("the stand-in is the program", secret_program(), BLIT_FAKE_SECRET_TOOL);
    std::string ids;
    for (const TokenKind& t : token_kinds()) ids += std::string(t.id) + ":" + t.env + "=" + token_key(t) + " ";
    check("the table", ids, "github:GH_TOKEN=token:github gitlab:GITLAB_TOKEN=token:gitlab wokwi:WOKWI_CLI_TOKEN=token:wokwi ");

    // Which a command needs.
    check("gh", named("gh pr list"), "github");
    check("gh by its path", named("/opt/homebrew/bin/gh api user"), "github");
    check("glab", named("glab ci view"), "gitlab");
    check("wokwi-cli in a line for sh", named("cd 'x' && wokwi-cli --timeout 0 ."), "wokwi");
    check("wokwi-cli as board debugging picks it", named("pick() { :; }; BLIT_SERVER=$(pick wokwi-cli) || missing 'wokwi-cli'"), "wokwi");
    check("not in a longer word", named("ghost high gh-pages ghc ./gh/x"), "none");
    check("git", named("git push"), "none");
    setenv("BLIT_GH", "/tmp/stand-in-for-gh.sh", 1);
    check("a test's stand-in", named("/tmp/stand-in-for-gh.sh pr list"), "github");
    unsetenv("BLIT_GH");

    // Kept, read once, given; blit's own environment wins; forgotten.
    const TokenKind& gh = *token_by_id("github");
    check("none kept: none given", joined(token_env("gh pr list")), "none");
    check("none kept: not available", token_available(gh) ? "yes" : "no", "no");
    std::string why;
    const std::string token = "ghp_testtokenTESTTOKEN0123456789abcdefgh";
    check("kept", token_keep(gh, token, &why) ? "yes" : why, "yes");
    check("(in the store)", read(store + "/token_github"), token);
    check("given", joined(token_env("gh pr list")), "GH_TOKEN=" + token);
    check("not to another program", joined(token_env("glab mr list")), "none");
    token_cache_clear();
    const size_t before = lookups(log);
    token_env("gh pr list");
    token_env("gh issue list");
    token_available(gh);
    check("the keychain read once a session", std::to_string(lookups(log) - before), "1");
    setenv("GH_TOKEN", "from-the-environment", 1);
    check("blit's own environment: left to win", joined(token_env("gh pr list")), "none");
    check("(and available)", token_available(gh) ? "yes" : "no", "yes");
    unsetenv("GH_TOKEN");

    // In the program's environment, not its arguments.
    {
        ProcessSpec spec;
        spec.argv = {"/bin/sh", "-c", "printf '%s|%s' \"$GH_TOKEN\" \"$*\"", "sh", "pr", "list"};
        const std::vector<std::string> add = token_env(spec.argv[0] + std::string(" gh"));
        const std::vector<std::string> whole = merged_env(nullptr, add);
        spec.env = &whole;
        std::string out;
        process_run(spec, &out);
        check("the program has it in its environment", out, token + "|pr list");
        bool in_argv = false;
        for (const std::string& a : spec.argv) in_argv |= a.find(token) != std::string::npos;
        check("and not among its arguments", in_argv ? "yes" : "no", "no");
    }

    check("forgotten", token_forget(gh, &why) ? "yes" : why, "yes");
    check("(not in the store)", access((store + "/token_github").c_str(), F_OK) == 0 ? "there" : "gone", "gone");
    check("forgotten: none given", joined(token_env("gh pr list")), "none");
    token_cache_clear();
    check("(nor after the session)", joined(token_env("gh pr list")), "none");

    // secret.hpp through the stand-in: set, get, delete.
    std::string got;
    check("secret_set", secret_set("token:wokwi", "w0kw1", &why) ? "yes" : why, "yes");
    check("secret_get", secret_get("token:wokwi", &got, &why) ? got : "none: " + why, "w0kw1");
    check("secret_delete", secret_delete("token:wokwi", &why) ? "yes" : why, "yes");
    check("secret_get: none", secret_get("token:wokwi", &got, &why) ? got : "none", "none");

    // A Gitea's or a Forgejo's: one for each server, by its address.
    check("a server's kept", server_token_keep("https://codeberg.org", token, &why) ? "yes" : why, "yes");
    token_cache_clear();
    check("read back, for that address", server_token("https://codeberg.org"), token);
    check("not for the same host unencrypted, nor another", server_token("http://codeberg.org") + server_token("https://codeberg.org.example"), "");
    check("a server's forgotten", server_token_forget("https://codeberg.org", &why) ? "yes" : why, "yes");
    check("(none then)", server_token("https://codeberg.org"), "");

    check("the secret never in the stand-in's arguments", read(log).find(token) == std::string::npos ? "never" : "there", "never");

    ProcessSpec rm;
    rm.argv = {"rm", "-rf", dir};
    std::string said;
    process_run(rm, &said);
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("tokens: all passed\n");
    return failed ? 1 : 0;
}
