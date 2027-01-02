// The builds kept of a program (keptbuilds.hpp): one a commit and the last
// ten of none, under a limit; the same bytes kept once; a build made before
// its commit told to be of it; the maps a blit before kept; and a record or
// a folder that is damaged, cut short or a later blit's.
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stop_token>
#include <string>
#include <system_error>
#include <vector>

#include "fsio.hpp"
#include "keptbuilds.hpp"
#include "process.hpp"
#include "sourcegit.hpp"
#include "trust.hpp"

using namespace blit;
namespace fs = std::filesystem;

static int failed = 0;
constexpr i64 kDay = 86'400, kNow = 1'798'000'000;
constexpr u64 kRoom = u64{1} << 30;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
static void yes(const std::string& what, bool ok, const std::string& more = {}) { check(what, ok ? "yes" : "no" + (more.empty() ? more : ": " + more), "yes"); }

static std::string slurp(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}
static void put(const std::string& path, const std::string& text) {
    fs::create_directories(fs::path(path).parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

static std::string base;

static KeptBuild of(const std::string& program, const std::string& commit, bool clean, i64 at) {
    KeptBuild b;
    b.program = program, b.commit = commit, b.short_commit = commit.substr(0, 7), b.subject = commit.empty() ? "" : "Change " + commit.substr(0, 1), b.branch = commit.empty() ? "" : "main", b.clean = clean, b.at = at;
    return b;
}

// A build of `text` kept; its commit, "" why not.
static KeptBuild add(const std::string& dir, KeptBuild b, const std::string& text, const std::string& map = {}, u64 limit = kRoom, std::string* why = nullptr) {
    const std::string file = base + "/p/" + b.program, beside = base + "/p/odd.map";
    put(file, text);
    if (!map.empty()) put(beside, map);
    KeptBuild kept;
    std::string no;
    const bool ok = kept_build_add(dir, std::move(b), file, map.empty() ? std::string() : beside, limit, {}, &kept, &no);
    if (why) *why = ok ? "" : no;
    else yes("kept", ok, no);
    return kept;
}

static std::string listed(const std::string& dir) {
    std::string s;
    for (const KeptBuild& b : kept_builds(dir)) s += (s.empty() ? "" : " | ") + b.program + " " + kept_build_when(b) + " " + slurp(b.file);
    return s;
}

static std::string commit_of(char c) { return std::string(40, c); }

static void by_commit() {
    const std::string dir = base + "/commits";
    const KeptBuild one = add(dir, of("out/fw.elf", commit_of('a'), true, kNow - 9 * kDay), "one", "its map");
    check("the program and its map, by its name", one.file.substr(dir.size()) + " " + one.map.substr(dir.size()) + " " + slurp(one.map), "/" + one.id + "/fw.elf /" + one.id + "/fw.map its map");
    add(dir, of("out/fw.elf", commit_of('b'), true, kNow - 5 * kDay), "two");
    add(dir, of("out/fw.elf", commit_of('b'), true, kNow - 4 * kDay), "two again");
    add(dir, of("out/app", commit_of('b'), true, kNow - 3 * kDay), "app");
    check("one of each commit, the last built", listed(dir), "out/app bbbbbbb app | out/fw.elf bbbbbbb two again | out/fw.elf aaaaaaa one");
    add(dir, of("out/fw.elf", commit_of('c'), true, kNow - 2 * kDay), "two again");
    check("a commit that changed nothing in it has its own", listed(dir), "out/fw.elf ccccccc two again | out/app bbbbbbb app | out/fw.elf bbbbbbb two again | out/fw.elf aaaaaaa one");
    const std::vector<KeptBuild> all = kept_builds(dir);
    const KeptBuild* const last_week = kept_build_at(all, "out/fw.elf", commit_of('a'));
    check("last week's found", last_week ? slurp(last_week->file) : "none", "one");
    yes("not another program's", !kept_build_at(all, "out/app", commit_of('a')));
    check("its row", last_week ? kept_build_row(*last_week, "out/fw.elf", kNow) : "", "aaaaaaa  Change a  \xC2\xB7 kept 9 days ago, main, 10 B");
    add(dir, of("debug/fw.elf", commit_of('a'), true, kNow - kDay), "debug");
    std::string offered;
    for (const KeptBuild& b : kept_builds_of(kept_builds(dir), "out/fw.elf")) offered += slurp(b.file) + ", ";
    check("its own builds first, then another folder's", offered, "two again, two again, one, debug, ");
}

static void uncommitted() {
    const std::string dir = base + "/loose";
    add(dir, of("app", commit_of('a'), true, kNow - 9 * kDay), "committed");
    for (int i = 0; i < 12; ++i) add(dir, of("app", commit_of('a'), false, kNow + i), "change " + std::to_string(i));
    const std::vector<KeptBuild> all = kept_builds(dir);
    yes("the last ten with changes, and the commit's", all.size() == 11 && all.back().clean, std::to_string(all.size()));
    check("the newest first", slurp(all.front().file) + " " + kept_build_when(all.front()), "change 11 aaaaaaa and changes");
    check("its row", kept_build_row(all.front(), "app", kNow + 11), "aaaaaaa and changes after  Change a  \xC2\xB7 kept just now, main, 9 B");
    add(dir, of("app", commit_of('a'), false, kNow + 50), "change 11");
    add(dir, of("app", commit_of('a'), false, kNow + 51), "committed");
    yes("the same again is not kept twice", kept_builds(dir).size() == 11, listed(dir));
    add(dir, of("app", commit_of('b'), true, kNow + 60), "change 11");
    const std::vector<KeptBuild> now = kept_builds(dir);
    const KeptBuild* const b = kept_build_at(now, "app", commit_of('b'));
    yes("built again once committed: of that commit", b && slurp(b->file) == "change 11" && now.size() == 11, listed(dir));
    const std::string none = base + "/nogit";
    add(none, of("app", "", false, kNow), "x");
    yes("outside git: by its time", kept_build_when(kept_builds(none).front()).starts_with("20"), listed(none));
}

static void limit() {
    const std::string dir = base + "/limit", kb(1000, 'x');
    std::string why;
    for (const char c : {'a', 'b', 'c'}) add(dir, of("app", commit_of(c), true, kNow - 9 * kDay + c), kb + c, {}, 4100);
    add(dir, of("app", commit_of('c'), false, kNow), kb + "d", {}, 4100);
    check("up to the limit", std::to_string(kept_builds(dir).size()), "4");
    add(dir, of("app", commit_of('d'), true, kNow + 1), kb + "e", {}, 4100);
    std::string left;
    for (const KeptBuild& b : kept_builds(dir)) left += slurp(b.file).back();
    check("over it: one with changes goes before any commit's", left, "ecba");
    add(dir, of("app", commit_of('e'), true, kNow + 2), kb + "f", {}, 4100);
    left.clear();
    for (const KeptBuild& b : kept_builds(dir)) left += slurp(b.file).back();
    check("then the oldest commit's", left, "fecb");
    add(dir, of("app", commit_of('f'), true, kNow + 3), std::string(5000, 'y'), {}, 4100, &why);
    check("one larger than all of it is not kept", why, "it is 4.9 KB, and the limit is 4.0 KB (build.kept_mb)");
    yes("and nothing is let go for it", kept_builds(dir).size() == 4, listed(dir));
    add(dir, of("app", commit_of('f'), true, kNow + 3), "z", {}, 0, &why);
    check("none are kept at 0", why, "the limit is 0 (build.kept_mb)");
}

static void damaged() {
    const std::string dir = base + "/damaged";
    const KeptBuild a = add(dir, of("app", commit_of('a'), true, kNow), "a");
    const KeptBuild b = add(dir, of("app", commit_of('b'), true, kNow + 1), "b");
    const KeptBuild c = add(dir, of("app", commit_of('c'), true, kNow + 2), "c");
    put(dir + "/" + a.id + "/build.json", "{ \"version\": 1, \"prog");
    std::string later = slurp(dir + "/" + b.id + "/build.json");
    later.replace(later.find("\"version\":1"), 11, "\"version\":2");
    put(dir + "/" + b.id + "/build.json", later);
    put(dir + "/.making-1-20270101-120000/app", "half");
    fs::last_write_time(dir + "/.making-1-20270101-120000", fs::file_time_type::clock::now() - std::chrono::hours(48));
    put(dir + "/.making-2-20270101-120000/app", "half");
    check("a damaged record, a later blit's and one being made are not listed", listed(dir), "app ccccccc c");
    add(dir, of("app", commit_of('d'), true, kNow + 3), "d", {}, 2);
    yes("a later blit's is not let go either", fs::exists(dir + "/" + b.id + "/app"));
    yes("what was cut short long ago goes, what may be going on stays", !fs::exists(dir + "/.making-1-20270101-120000") && fs::exists(dir + "/.making-2-20270101-120000"));
    // Stopped: nothing of it stays.
    std::stop_source stop;
    stop.request_stop();
    KeptBuild kept;
    std::string why;
    yes("stopped", !kept_build_add(dir, of("app", commit_of('e'), true, kNow + 4), base + "/p/app", {}, kRoom, stop.get_token(), &kept, &why) && why == "stopped", why);
    yes("one that is not there", !kept_build_add(dir, of("gone", commit_of('e'), true, kNow + 4), base + "/p/gone", {}, kRoom, {}, &kept, &why) && why == "there is no such file", why);
    check("both leave those there as they were", listed(dir), "app ddddddd d | app ccccccc c");
}

static void maps_before() {
    const std::string dir = base + "/sizes/fw";
    put(dir + "/20261203-142233-01.map", "first"), put(dir + "/20261203-142233-02.map", "second"), put(dir + "/20261204-090000-01.map", "third"), put(dir + "/notes.map", "none of them"), put(dir + "/20261205-090000-01.txt", "nor this");
    std::string s;
    for (const KeptBuild& b : kept_maps(dir)) s += kept_build_when(b) + " " + slurp(b.map) + (b.file.empty() ? "" : " with a program") + " | ";
    check("a blit before's maps, the newest first", s, "2026-12-04 09:00:00 third | 2026-12-03 14:22:33 second | 2026-12-03 14:22:33 first | ");
    yes("their rows say what they are", kept_build_row(kept_maps(dir).front(), "fw.elf", kNow).starts_with("2026-12-04 09:00:00  \xC2\xB7 its map alone, "), kept_build_row(kept_maps(dir).front(), "fw.elf", kNow));
}

static std::string git(const std::string& dir, std::vector<std::string> args) {
    args.insert(args.begin(), {"git", "-C", dir, "-c", "user.name=Ann", "-c", "user.email=ann@example.com", "-c", "maintenance.auto=false", "-c", "gc.auto=0"});
    ProcessSpec spec;
    spec.argv = args;
    std::string out, err;
    spec.err = Stdio::kPipe;
    const int code = process_run(spec, &out, 60000, {}, {}, &err);
    if (code != 0) std::printf("FAIL: git %s: %s\n", args[9].c_str(), err.c_str()), ++failed;
    while (!out.empty() && out.back() == '\n') out.pop_back();
    return out;
}

// Built, then committed: the build is found to be of that commit.
static void settled() {
    const std::string top = base + "/repo", dir = base + "/settled";
    fs::create_directories(top);
    git(top, {"init", "-q", "-b", "main"});
    put(top + "/main.c", "one\n"), git(top, {"add", "-A"}), git(top, {"commit", "-q", "-m", "One"});
    put(top + "/main.c", "two\n");
    KeptBuild b = of("app", git(top, {"rev-parse", "HEAD"}), false, kNow);
    b.sources = source_state_read(top, git_of(top));
    yes("what was changed is known", b.sources.known && !b.sources.clean());
    add(dir, b, "two");
    std::vector<KeptBuild> all = kept_builds(dir);
    kept_builds_settle(dir, git_of(top), &all);
    yes("not committed yet", all.size() == 1 && !all[0].clean, listed(dir));
    git(top, {"commit", "-q", "-a", "-m", "Two"});
    kept_builds_settle(dir, git_of(top), &all);
    const std::string two = git(top, {"rev-parse", "HEAD"});
    yes("committed since: of that commit", all[0].clean && all[0].commit == two && all[0].subject == "Two");
    all = kept_builds(dir);
    yes("and kept so", all.size() == 1 && kept_build_at(all, "app", two) != nullptr, listed(dir));
}

int main() {
    const char* const tmp = std::getenv("TMPDIR");
    base = full_path(std::string(tmp && *tmp ? tmp : "/tmp") + "/blit-keptbuilds-" + std::to_string(::getpid()));
    fs::create_directories(base);
    ::setenv("BLIT_STATE_DIR", (base + "/state").c_str(), 1);
    by_commit();
    uncommitted();
    limit();
    damaged();
    maps_before();
    settled();
    std::error_code ec;
    fs::remove_all(base, ec);
    if (!failed) std::printf("keptbuilds: ok\n");
    return failed ? 1 : 0;
}
