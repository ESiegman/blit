// The answers kept for blit's questions (askhistory.hpp): which question is
// which, what is never kept, the walk Up and Down make, and the rows in a
// state.db of its own under /tmp.
#include <unistd.h>

#include <cstdlib>
#include <filesystem>
#include <cstdio>
#include <string>
#include <vector>

#include "scratch.hpp"
#include "askanswer.hpp"
#include "askhistory.hpp"
#include "blitstate.hpp"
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

static void test_keys() {
    check("the same question", ask_key("Rename \"foo\" to (3 uses)") == ask_key("Rename \"bar\" to (17 uses)"));
    check("another question", ask_key("Address") != ask_key("Branch name"));
}

static void test_secrets() {
    for (const char* s : {"https://me:hunter2@host/x", "http://h:8888/?token=abc123", "ghp_0123456789abcdefghijABCDEFGHIJ012345", "Authorization: Bearer abc.def", "tool --password hunter2"})
        check(s, ask_secret(s));
    for (const char* s : {"0x20000000", "feature/tokens", "https://host/x", "make -j8", "ssh://me@host/~/x"}) check(s, !ask_secret(s));
    AskHistory h;
    check("not kept", !h.add("Address", "Connect", "https://me:hunter2@host/x"));
    check("nothing is not kept", !h.add("Address", "Connect", ""));
    check("nor what is too long", !h.add("Address", "Connect", std::string(kAskLongest + 1, 'x')));
    check("none", h.size() == 0);
}

static void test_list() {
    AskHistory h;
    h.add("Address", "Read memory", "0x10");
    h.add("Address", "Read memory", "0x20");
    h.add("Address", "Read memory", "0x10");
    h.add("Branch", "New branch", "b1");
    check("the latest first, each once", join(h.list("Address", "Read memory")), "0x10,0x20");
    check("another's are not offered", join(h.list("Branch", "New branch")), "b1");
}

// What the find box's fields looked for: a short list for each.
static void test_most() {
    AskHistory h;
    h.add("Address", "Read memory", "0x10");
    for (const char* s : {"a", "b", "c", "b"}) h.add("Find: files", "", s, 2);
    check("no more than asked for, the latest", join(h.list("Find: files", "")), "b,c");
    check("another question's are left", join(h.list("Address", "Read memory")), "0x10");
}

static void test_walk() {
    AskWalk w;
    w.start({"new", "old"});
    std::string out;
    check("up", w.step(1, "typing", &out) && out == "new");
    check("up again", w.step(1, "new", &out) && out == "old");
    check("no older", !w.step(1, "old", &out));
    check("down", w.step(-1, "old", &out) && out == "new");
    check("back to what was typed", w.step(-1, "new", &out) && out == "typing");
    check("no newer", !w.step(-1, "typing", &out));
}

static void test_forget() {
    AskHistory h;
    h.add("Rename foo to", "Rename", "bar");
    h.add("Rename baz to", "Rename", "bar");
    h.add("Rename baz to", "Rename", "qux");
    h.add("Address", "Read memory", "bar");
    check("each it was offered from", h.forget("Rename x to", "Rename", "bar").size() == 2);
    check("the others stay", join(h.list("Rename x to", "Rename")), "qux");
    check("and another question's", join(h.list("Address", "Read memory")), "bar");
    AskWalk w;
    w.start({"new", "mid", "old"});
    std::string out;
    check("none shown yet", !w.shown(""));
    w.step(1, "typing", &out), w.step(1, out, &out);
    check("shown", w.shown("mid") && !w.shown("mid, changed"));
    check("the next older in its place", w.forget(), "old");
    check("with none older, the newer", w.forget(), "new");
    check("then what was typed", w.forget(), "typing");
    check("none left", !w.shown("typing") && !w.step(1, "typing", &out));
}

static void test_kept(const std::string& dir) {
    std::string why;
    std::unique_ptr<StateDb> db = StateDb::open(dir + "/state.db", blit_state_schema(""), &why);
    if (!db) return check("opens", false);
    i64 now = 1000;
    for (const char* t : {"a", "b", "a"}) check("kept", ask_history_keep(*db, {ask_key("Address"), "Read memory", t}, ++now, &why));
    AskHistory h;
    ask_history_load(*db, &h);
    check("read back", join(h.list("Address", "Read memory")), "a,b");
    for (const char* t : {"a", "b", "c"}) check("kept", ask_history_keep(*db, {ask_key("Find: files"), "", t}, ++now, &why, 2));
    AskHistory few;
    ask_history_load(*db, &few);
    check("no more than asked for, in the file too", join(few.list("Find: files", "")), "c,b");
    check("and all of the others", join(few.list("Address", "Read memory")), "a,b");
    check("one dropped", ask_history_drop(*db, {ask_key("Address"), "Read memory", "a"}, &why));
    AskHistory less;
    ask_history_load(*db, &less);
    check("the others are in the file", join(less.list("Address", "Read memory")) + " " + join(less.list("Find: files", "")), "b c,b");
    check("forgotten", ask_history_forget(*db));
    AskHistory none;
    ask_history_load(*db, &none);
    check("none left", none.size() == 0);
}

// What a question does with its answer (askanswer.hpp).
static void test_answers_refused() {
    std::string got;
    const AskTake any = [&got](const std::string& s) { got = s; };
    check("one that returns nothing refuses none", any("x"), "");
    check("and was given it", got, "x");
    const AskTake number = [](const std::string& s) -> std::string { return s == "1" ? std::string() : "Not a number: " + s; };
    check("taken", number("1"), "");
    check("refused, and why", number("one"), "Not a number: one");
    const AskTakeOf<int&> of_a_tab = [](int& tab, const std::string& s) { return ++tab, s.empty() ? std::string("nothing typed") : std::string(); };
    int tab = 0;
    check("one of a tab's", of_a_tab(tab, ""), "nothing typed");
    check("is given the tab itself", tab == 1);
    check("none, an empty function and nullptr are all none", !AskTake() && !AskTake(nullptr) && !AskTake(std::function<void(const std::string&)>()) && number);
}

int main() {
    std::string dir_name = scratch_name("blit-askhistory-XXXXXX");
    char* const dir = dir_name.data();
    if (!mkdtemp(dir)) return 1;
    test_answers_refused();
    test_keys();
    test_secrets();
    test_list();
    test_most();
    test_walk();
    test_forget();
    test_kept(dir);
    std::filesystem::remove_all(dir);
    if (!failed) std::printf("askhistory: ok\n");
    return failed ? 1 : 0;
}
