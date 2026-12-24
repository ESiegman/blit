// The likeliest action first (actionrank.hpp): what is open against what was
// picked, the same order for the same state, menus in their groups, why each
// is where it is, and a fix's title without its names.
#include <cstdio>
#include <string>
#include <vector>

#include "actionrank.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static constexpr i64 kDay = 24ll * 3600 * 1000;
static constexpr i64 kNow = 1'800'000'000'000;

static std::vector<ActionSeen> commands() {
    return {{"Open"}, {"Commit"}, {"Flash", kFitMain + kFitProject, "the project has a board"}, {"Registers", kFitProject, "the project has a board"}, {"Wrap"}, {"Theme"}};
}

static std::string order(const std::vector<ActionSeen>& a, const CommandUses& u, const ActionCounts& how = kCountsSearch) {
    std::string out;
    for (const size_t i : action_order(action_places(a, u, how))) out += (out.empty() ? "" : ",") + a[i].key;
    return out;
}

static void test_open() {
    CommandUses u;
    check("nothing open, nothing used: as given", order({{"B"}, {"A"}, {"C"}}, u), "B,A,C");
    check("what the project is for, then the rest of its own", order(commands(), u), "Flash,Registers,Open,Commit,Wrap,Theme");
    u.note("Theme", RunBy::kSearch, kNow - 10);
    u.note("Wrap", RunBy::kSearch, kNow - 5);
    u.note("Wrap", RunBy::kSearch, kNow);
    check("above what has nothing to do with it, picked twice just now", order(commands(), u), "Flash,Wrap,Theme,Registers,Open,Commit");
    for (int i = 0; i < 20; ++i) u.note("Commit", RunBy::kSearch, kNow + 10 + i);
    check("and not above what is used all day", order(commands(), u), "Commit,Flash,Wrap,Theme,Registers,Open");
}

static void test_use() {
    const std::vector<ActionSeen> a = {{"P0"}, {"P1"}, {"P2"}, {"P3"}, {"P4"}, {"P5"}, {"Never"}};
    CommandUses u;
    for (int i = 0; i < 6; ++i) u.note("P" + std::to_string(i), RunBy::kSearch, kNow + i);
    check("the last picked first", order(a, u), "P5,P4,P3,P2,P1,P0,Never");
    const std::vector<ActionPlace> p = action_places(a, u, kCountsSearch);
    check("why: the last", p[5].why, "the last you picked \xC2\xB7 used once");
    check("why: lately", p[4].why, "picked lately \xC2\xB7 used once");
    check("why: before those", p[0].why, "used once");
    check("why: neither", p[6].why, "in blit's own order");
    check("why: what is open", action_places(commands(), u, kCountsSearch)[2].why, "the project has a board");
    // The same uses, all of them long ago: the same order and the same sums.
    CommandUses old;
    for (int i = 0; i < 6; ++i) old.note("P" + std::to_string(i), RunBy::kSearch, kNow - 400 * kDay + i);
    const std::vector<ActionPlace> q = action_places(a, old, kCountsSearch);
    bool same = true;
    for (size_t i = 0; i < p.size(); ++i) same = same && p[i].points == q[i].points;
    check("how long ago is from the last use, not the clock", same ? "same" : "other", "same");
}

static void test_menu() {
    const std::vector<ActionSeen> a = {{"Cut"}, {"Copy"}, {"Rename"}, {"Fixes"}, {"Delete", 0, "", true}};
    const std::vector<size_t> group = {0, 0, 1, 1, 2};
    CommandUses u;
    auto said = [&](const std::vector<ActionSeen>& items) {
        std::string out;
        for (const size_t i : action_order(action_places(items, u, kCountsMenu), group)) out += (out.empty() ? "" : ",") + items[i].key;
        return out;
    };
    for (int i = 0; i < 2; ++i) u.note("Fixes", RunBy::kMenu, kNow);
    for (int i = 0; i < 9; ++i) u.note("Delete", RunBy::kMenu, kNow);
    check("picked twice: a menu stays as it is, and what loses something never goes up", said(a), "Cut,Copy,Rename,Fixes,Delete");
    u.note("Fixes", RunBy::kMenu, kNow);
    check("three times: up, its group with it", said(a), "Fixes,Rename,Cut,Copy,Delete");
    std::vector<ActionSeen> b = a;
    b[1].fit = 3 * kFitHere;
    check("what the cursor is on", said(b), "Copy,Cut,Fixes,Rename,Delete");
    b[1].fit = kFitNever;
    check("what cannot be done: last of its group", said(b), "Fixes,Rename,Cut,Copy,Delete");
}

static void test_loses() {
    for (const char* t : {"Move to Trash", "Git: Revert the change at the cursor", "Delete"}) check(t, action_loses(t) ? "loses" : "", "loses");
    for (const char* t : {"Add or remove a breakpoint", "Rename", "Cut"}) check(t, action_loses(t) ? "loses" : "", "");
}

static void test_shapes() {
    const std::pair<const char*, const char*> kSaid[] = {
        {"Change 'cuont' to 'count'", "Change \u2026 to \u2026"},
        {"Import `std::collections::HashMap`", "Import \u2026"},
        {"Include <vector>", "Include \u2026"},
        {"Include \"my file.hpp\"", "Include \u2026"},
        {"Add #include for std::vector", "Add #include for \u2026"},
        {"Extract function", "Extract function"},
        {"Don't warn about this", "Don't warn about this"},
        {"Suppress E501 on line 12.", "Suppress \u2026 on line \u2026"},
        {"Implement missingMember, now", "Implement \u2026 now"},
        {"Add a library for wire.h to the project\u2026", "Add a library for \u2026 to the project\u2026"},
        {"Insert ';'", "Insert \u2026"},
        {"An unclosed 'quote", "An unclosed 'quote"},
        {"", ""},
    };
    for (const auto& [title, shape] : kSaid) check(title, fix_shape(title), shape);
}

int main() {
    test_open();
    test_use();
    test_menu();
    test_loses();
    test_shapes();
    if (!failed) std::printf("actionrank: ok\n");
    return failed ? 1 : 0;
}
