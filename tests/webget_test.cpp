// What blit fetches for itself (webget.hpp), from file:// addresses: put
// in its place whole or not at all, nothing left of one that failed, each
// one in the network log.
#include <sys/stat.h>
#include <unistd.h>
#include <utime.h>

#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <functional>
#include <stop_token>
#include <string>

#include "fsio.hpp"
#include "netlog.hpp"
#include "webget.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    got:  %s\n    want: %s\n", what, got.c_str(), want.c_str());
    ++failed;
}

static std::string text_of(const std::string& path) {
    std::string t;
    return fs_read(path, &t, 1u << 20) ? t : "(none)";
}
static std::string names_in(const std::string& dir) {
    std::string out;
    for (const FsEntry& e : fs_list(dir)) out += (out.empty() ? "" : " ") + e.name;
    return out;
}

// Whether it was fetched, and why not (from the start, `most` letters of it).
static std::string got(const WebGet& get, const std::string& to, size_t most = 1000, const std::stop_token& stop = {}, const std::function<bool(const std::string&, std::string*)>& ok = {}) {
    std::string why;
    const bool done = web_get(get, to, &why, stop, ok);
    return done ? "yes" + why : "no: " + why.substr(0, most);
}

int main() {
    char base[] = "/tmp/blit-webget-XXXXXX";
    const char* made = std::getenv("TMPDIR");
    std::string dir = made && *made ? std::string(made) + "/blit-webget-XXXXXX" : base;
    if (!mkdtemp(dir.data())) return std::printf("no folder\n"), 1;
    std::string err, why;
    (void)fs_write(dir + "/from here.txt", "what it says\n", &err);
    const std::string into = dir + "/deep/er", to = into + "/file.txt";

    check("fetched, its folder made", got({.what = "a test", .url = dir + "/from here.txt"}, to), "yes");
    check("whole, and nothing beside it", text_of(to) + names_in(into), "what it says\nfile.txt");
    const std::vector<NetRequest> all = net_log_entries();
    check("in the network log, as it was sent", all.empty() ? "" : all.back().what + " " + std::to_string(all.back().where.ends_with("/from%20here.txt") && all.back().where.starts_with("file:///")), "a test 1");

    check("one that is not there", got({.what = "a test", .url = dir + "/none"}, to, 10), "no: curl: (37)");
    check("what was there stays, nothing beside it", text_of(to) + names_in(into), "what it says\nfile.txt");
    check("and it is in the log too", std::to_string(net_log_entries().size()), std::to_string(all.size() + 1));

    const auto refuse = [](const std::string& path, std::string* said) { return *said = text_of(path) + "refused", false; };
    check("refused by its check, which has the file", got({.what = "a test", .url = dir + "/from here.txt"}, into + "/other", 1000, {}, refuse), "no: what it says\nrefused");

    std::stop_source stop;
    stop.request_stop();
    check("stopped", got({.what = "a test", .url = dir + "/from here.txt"}, into + "/other", 1000, stop.get_token()), "no: it was stopped");

    check("not by a protocol it may not use", got({.what = "a test", .url = dir + "/from here.txt", .protocols = "=https"}, into + "/other", 0), "no: ");
    check("nothing left of those", names_in(into), "file.txt");

    // What a blit that was killed left, a day later.
    (void)fs_write(to + ".part12-1", "half", &err);
    (void)fs_write(to + ".part12-2", "half", &err);
    const utimbuf old{std::time(nullptr) - 2 * 24 * 3600, std::time(nullptr) - 2 * 24 * 3600};
    (void)::utime((to + ".part12-1").c_str(), &old);
    (void)web_get({.what = "a test", .url = dir + "/from here.txt"}, to, &why);
    check("old halves swept, another's of now left", names_in(into), "file.txt file.txt.part12-2");

    std::string text = "before";
    bool ok = web_text({.what = "a test", .url = dir + "/from here.txt"}, &text, &why);
    check("as text", std::to_string(ok) + text, "1what it says\n");
    ok = web_text({.what = "a test", .url = dir + "/none"}, &text, &why);
    check("none: empty", std::to_string(ok) + text, "0");

    ::setenv("PATH", "/nowhere", 1);
    ok = web_text({.what = "a test", .url = dir + "/from here.txt"}, &text, &why);
    check("no curl: said", std::to_string(ok) + why.substr(0, 25), "0curl is not installed on ");

    for (const char* f : {"/deep/er/file.txt", "/deep/er/file.txt.part12-2", "/deep/er", "/deep", "/from here.txt", ""}) (void)std::remove((dir + f).c_str());
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("webget: all passed\n");
    return failed ? 1 : 0;
}
