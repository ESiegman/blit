// The services' tokens (tokens.hpp), kept through a stand-in for
// secret-tool (tests/fake-secret-tool.sh, by $BLIT_SECRET_TOOL: never the
// person's own keychain): which a command needs, kept and forgotten, read
// from the keychain once, blit's own environment left to win, and handed
// to a program in its environment and not among its arguments. The
// secret never in the stand-in's log of its arguments.
#include <stdlib.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <stop_token>
#include <string>
#include <thread>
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

    // A keychain that cannot be read (none running, one left locked) is not
    // one with none: said, and asked again after a while.
    auto flag = [&](const char* which, bool on) {
        const std::string f = store + which;
        if (on) std::ofstream(f) << "";
        else unlink(f.c_str());
    };
    check("kept again", token_keep(gh, token, &why) ? "yes" : why, "yes");
    for (const auto& [which, says] : {std::pair{".broken", "secret-tool: Cannot autolaunch D-Bus without X11 $DISPLAY"}, std::pair{".locked", "the keyring is locked"}}) {
        token_cache_clear();
        flag(which, true);
        why.clear();
        check((std::string("not given") + which).c_str(), joined(token_env("gh pr list", &why)), "none");
        check((std::string("and why") + which).c_str(), why, std::string("GH_TOKEN could not be read, and gh runs without it: ") + says);
        const size_t asked = lookups(log);
        why.clear();
        check((std::string("nor available") + which).c_str(), token_available(gh, &why) ? "yes" : why, says);
        check((std::string("not asked at each command") + which).c_str(), std::to_string(lookups(log) - asked), "0");
        flag(which, false);
        token_ask_again_after(0);
        check((std::string("asked again, and given") + which).c_str(), joined(token_env("gh pr list")), "GH_TOKEN=" + token);
        token_ask_again_after(300'000);
    }
    // One that waits for the person: the main thread goes on after a few
    // seconds, and has the answer the next time; a worker waits, until stopped.
    {
        token_cache_clear();
        flag(".slow", true);
        why.clear();
        const auto t0 = std::chrono::steady_clock::now();
        check("waiting: not given", joined(token_env("gh pr list", &why)), "none");
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        check("waiting: a few seconds", ms >= kSecretSoonMs - 100 ? "yes" : std::to_string(ms), "yes");
        check("waiting: said", why.find("has not answered yet") != std::string::npos ? "yes" : why, "yes");
        std::stop_source stop;
        std::vector<std::string> worker;
        std::jthread waits([&] {
            const std::stop_token token_of = stop.get_token();
            worker = token_env("gh pr list", nullptr, &token_of);
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        stop.request_stop();
        waits.join();
        check("a worker stopped: none", joined(worker), "none");
        // (Two workers that want the same one: the keychain is asked once.)
        const size_t asked = lookups(log);
        std::vector<std::string> both[2];
        std::jthread pair[2];
        const std::stop_token never;
        for (int i = 0; i < 2; ++i) pair[i] = std::jthread([&, i] { both[i] = token_env("gh pr list", nullptr, &never); });
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        flag(".slow", false);
        for (std::jthread& j : pair) j.join();
        check("two workers: both given, asked once", joined(both[0]) + " " + joined(both[1]) + " " + std::to_string(lookups(log) - asked), "GH_TOKEN=" + token + " GH_TOKEN=" + token + " 1");
        token_cache_clear();
        for (int i = 0; i < 200 && joined(token_env("gh pr list")) == "none"; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
        check("answered: given", joined(token_env("gh pr list")), "GH_TOKEN=" + token);
    }
    check("forgotten again", token_forget(gh, &why) ? "yes" : why, "yes");

    // secret.hpp through the stand-in: set, get, delete.
    std::string got;
    check("secret_set", secret_set("token:wokwi", "w0kw1", &why) ? "yes" : why, "yes");
    check("secret_get", secret_get("token:wokwi", &got, &why) ? got : "none: " + why, "w0kw1");
    check("secret_delete", secret_delete("token:wokwi", &why) ? "yes" : why, "yes");
    check("secret_get: none", secret_get("token:wokwi", &got, &why) ? got : "none", "none");

    // Keeping one and taking it out, as the keychain asks the person: the main
    // thread waits a few seconds at most, and the change is made once the
    // keychain has answered, in the order asked for.
    {
        const auto timed = [](auto&& f) {
            const auto t0 = std::chrono::steady_clock::now();
            f();
            return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        };
        const auto over = [&](const char* key) {
            for (int i = 0; i < 400 && secret_changing(key); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(25));
            return !secret_changing(key);
        };
        const TokenKind& wokwi = *token_by_id("wokwi");
        flag(".slow", true);
        bool made = true;
        why.clear();
        auto ms = timed([&] { made = token_keep(wokwi, "one", &why); });
        check("keeping, waiting: not said to be kept", made ? "kept" : "no", "no");
        check("keeping, waiting: a few seconds", ms >= kSecretSoonMs - 100 && ms < kSecretSoonMs + 5000 ? "yes" : std::to_string(ms), "yes");
        check("keeping, waiting: said", why.find("has not answered yet") != std::string::npos ? "yes" : why, "yes");
        ms = timed([&] { made = token_keep(wokwi, "one", &why); });
        check("asked for again: the same one, not waited for anew", made ? "kept" : ms < 1000 ? "at once" : std::to_string(ms), "at once");
        check("(still going on)", secret_changing("token:wokwi") ? "yes" : "no", "yes");
        std::stop_source stop;
        stop.request_stop();
        check("a worker's, stopped", secret_set("token:wokwi", "never", &why, stop.get_token()) ? "kept" : why, "it was stopped");
        flag(".slow", false);
        check("answered: over", over("token:wokwi") ? "yes" : "no", "yes");
        check("answered: kept", secret_get("token:wokwi", &got, &why) ? got : "none: " + why, "one");
        check("answered: the token given", joined(token_env("wokwi-cli .")), "WOKWI_CLI_TOKEN=one");

        flag(".slow", true);
        check("forgetting, waiting", token_forget(wokwi, &why) ? "forgotten" : why.find("has not answered yet") != std::string::npos ? "not yet" : why, "not yet");
        std::jthread later([&] {
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            flag(".slow", false);
        });
        check("kept anew behind it", token_keep(wokwi, "two", &why) ? "yes" : why, "yes");
        later.join();
        check("the last asked for is what stays", secret_get("token:wokwi", &got, &why) ? got : "none: " + why, "two");
        check("taken out", token_forget(wokwi, &why) ? "yes" : why, "yes");
    }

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
