// How often commands are run (commanduse.hpp): what a run by each way counts
// as, the order the search lists them in, the report, which are repeated;
// and kept in a state.db of its own under /tmp, the file of commands run
// lately moved into it.
#include <sys/stat.h>
#include <unistd.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <cstdio>
#include <string>
#include <vector>

#include "scratch.hpp"
#include "blitstate.hpp"
#include "commanduse.hpp"
#include "statedb.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void check(const char* what, bool got) { check(what, got ? "true" : "false", "true"); }

static std::string join(const std::vector<std::string>& v) {
    std::string s;
    for (const std::string& x : v) s += (s.empty() ? "" : ",") + x;
    return s;
}

static constexpr i64 kDay = 24ll * 3600 * 1000;
static constexpr i64 kNow = 1'800'000'000'000;

static void test_counts() {
    CommandUses u;
    u.note("A", RunBy::kKey, kNow - 10);
    u.note("A", RunBy::kSearch, kNow - 9);
    u.note("A", RunBy::kScript, kNow - 1);
    const CommandUse* a = u.find("A");
    check("counted", a && a->runs == 3 && a->by_key == 1 && a->by_search == 1 && a->last == kNow - 1 && a->picked == kNow - 9);
    check("none", u.find("B") == nullptr);
    u.note("", RunBy::kKey, kNow);
    check("a title is needed", u.size() == 1);
}

static void test_order() {
    CommandUses u;
    // Six picked, one after the other: the last five first, then the most used.
    for (int i = 0; i < 6; ++i) u.note(std::string("P") + static_cast<char>('0' + i), RunBy::kSearch, kNow - 100 + i);
    for (int i = 0; i < 50; ++i) u.note("Keyed", RunBy::kKey, kNow);
    for (int i = 0; i < 3; ++i) u.put({"Old", 40, 0, 40, kNow - 200 * kDay, kNow - 200 * kDay});
    check("order", join(u.order(kNow)), "P5,P4,P3,P2,P1,Keyed,P0,Old");
    check("long ago counts less", command_use_score({"x", 10, 0, 10, kNow - 14 * kDay, 0}, kNow) == 5.0);
    check("its key counts a quarter", command_use_score({"x", 8, 8, 0, kNow, 0}, kNow) == 2.0);
    check("none used", join(CommandUses().order(kNow)), "");
}

static void test_report() {
    CommandUses u;
    auto keys = [](const std::string& t) { return t == "Keyed" ? std::string("<C-k>") : std::string(); };
    check("empty", command_use_report(u, keys, kNow).find("No command has been counted yet.") != std::string::npos);
    for (int i = 0; i < 4; ++i) u.note("Keyed", RunBy::kSearch, kNow - 2 * 3600 * 1000);
    for (int i = 0; i < 3; ++i) u.note("Bare", RunBy::kMenu, kNow);
    const std::string r = command_use_report(u, keys, kNow);
    check("most used", r.find("     4  Keyed  (<C-k>)  2 hours ago\n") != std::string::npos);
    check("has a key", r.find("  Keyed: <C-k>  (4 times from the search, 0 times by its key)\n") != std::string::npos);
    check("no key", r.find("  Bare: 3 times, it has no key") != std::string::npos);
    check("how to stop it", r.find("blit.opt.history.commands = false") != std::string::npos);
}

static void test_repeats() {
    check("a build", command_repeats("Build the project"));
    for (const char* t : {"Repeat the last command", "Command search", "Go to definition", "Save", "Why did this open?"}) check(t, !command_repeats(t));
    for (const char* t : {"Flash the board", "Git: Delete a branch\xE2\x80\xA6", "Rewrite 3 matches?"}) check(t, command_careful(t));
    for (const char* t : {"Build the project", "Open a man page\xE2\x80\xA6", "Show the programs"}) check(t, !command_careful(t));
}

static void test_kept(const std::string& dir) {
    const std::string old = dir + "/commands", path = dir + "/state.db";
    std::ofstream(old) << "Newest\nRenamed before\nOldest\n";
    std::string why;
    auto now_name = [](const std::string& t) { return t == "Renamed before" ? std::string("Renamed") : t; };
    {
        std::unique_ptr<StateDb> db = StateDb::open(path, blit_state_schema("", old), &why);
        check("opens", db != nullptr);
        if (!db) return;
        CommandUses u;
        command_uses_load(*db, now_name, &u);
        check("the file moved in", join(u.order(kNow)), "Newest,Renamed,Oldest");
        check("and taken away", !std::filesystem::exists(old));
        check("a run kept", command_use_keep(*db, "Oldest", RunBy::kSearch, kNow * 2, &why));
        check("by key", command_use_keep(*db, "Oldest", RunBy::kKey, kNow * 2 + 1, &why));
        check("the name now too", command_use_keep(*db, "Renamed", RunBy::kKey, kNow * 2, &why));
    }
    std::unique_ptr<StateDb> db = StateDb::open(path, blit_state_schema("", old), &why);
    if (!db) return check("opens again", false);
    CommandUses u;
    command_uses_load(*db, now_name, &u);
    const CommandUse* o = u.find("Oldest");
    check("across runs", o && o->runs == 3 && o->by_key == 1 && o->by_search == 2 && o->picked == kNow * 2 && o->last == kNow * 2 + 1);
    const CommandUse* r = u.find("Renamed");
    check("both names as one", r && r->runs == 2 && u.size() == 3);
    check("forgotten", command_uses_forget(*db));
    CommandUses none;
    command_uses_load(*db, now_name, &none);
    check("none left", none.size() == 0);
}

int main() {
    std::string dir_name = scratch_name("blit-commandcounts-XXXXXX");
    char* const dir = dir_name.data();
    if (!mkdtemp(dir)) return 1;
    test_counts();
    test_order();
    test_report();
    test_repeats();
    test_kept(dir);
    std::filesystem::remove_all(dir);
    if (!failed) std::printf("commandcounts: ok\n");
    return failed ? 1 : 0;
}
