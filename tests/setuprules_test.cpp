// Who covers whom among what scripts register (scriptsetup.hpp), and the
// same for keys (keymap.hpp): a setup's over the user's own, a private one's
// over a project's; each there again, where it was, once what covered it
// goes, in whatever order; and every function let go of once.
#include <cstdio>
#include <map>
#include <string>
#include <utility>

#include "keymap.hpp"
#include "scriptsetup.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

struct Item {
    std::string name;
    int fn = 0;
    std::string owner{};
    bool same(const Item& o) const { return name == o.name; }
    template <class F>
    void refs(F f) { f(fn); }
};

static std::map<int, int> gone;  // a function, and how often it was let go of
static int copies = 100;

static int rank_of(std::string_view o) { return o == "A" ? kRankProject : o == "mine" ? kRankPrivate : o == "now" ? kRankSession : o == "here" ? kRankMachine : kRankOwn; }

static SetupWho who(const std::string& owner, std::string via = {}, bool typed = false) {
    return {owner, rank_of(owner), typed, std::move(via), rank_of, [](int& r) { ++gone[r]; }, [](int& r) { r += copies; }};
}

static std::string said(const Layered<Item>& l) {
    std::string out;
    for (const Item& i : l) out += (out.empty() ? "" : " ") + i.name + "=" + i.owner + ":" + std::to_string(i.fn);
    for (const auto& u : l.under) out += " (" + u.item.name + "=" + u.item.owner + ":" + std::to_string(u.item.fn) + " under " + u.by + ")";
    return out;
}

static std::string let_go() {
    std::string out;
    for (const auto& [fn, n] : std::exchange(gone, {})) out += (out.empty() ? "" : " ") + std::to_string(fn) + (n == 1 ? "" : "x" + std::to_string(n));
    return out;
}

static void lists() {
    Layered<Item> l;
    const auto put = [&](const char* owner, const char* name, int fn) { setups::put(l, who(owner), Item{name, fn}); };
    const auto named = [](const char* n) { return [n](const Item& i) { return i.name == n; }; };
    put("", "a", 1), put("", "b", 2), put("p", "c", 3);
    const std::string own = said(l);
    check("the user's and a plugin's", own, "a=:1 b=:2 c=p:3");
    put("A", "b", 4), put("A", "d", 5);
    check("a project's covers, where that was", said(l), "a=:1 b=A:4 c=p:3 d=A:5 (b=:2 under A)");
    put("mine", "b", 6);
    check("a private one's over it", said(l), "a=:1 b=mine:6 c=p:3 d=A:5 (b=:2 under A) (b=A:4 under mine)");
    put("A", "b", 7);
    check("the project's made again stays under", said(l).find("b=mine:6") != std::string::npos && said(l).find("(b=A:7 under mine)") != std::string::npos ? "yes" : said(l), "yes");
    check("its old function let go of", let_go(), "4");
    setups::drop_owner(l, who("A"));
    check("the project gone first: the private one's stays, over the user's", said(l), "a=:1 b=mine:6 c=p:3 (b=:2 under mine)");
    setups::drop_owner(l, who("mine"));
    check("both gone: as it was", said(l), own);
    check("each let go of once", let_go(), "5 6 7");

    setups::take_out(l, who("A"), named("a"), true);
    check("taken away by a project: under it", said(l), "b=:2 c=p:3 (a=:1 under A)");
    setups::drop_owner(l, who("A"));
    check("there again, in its place", said(l) + " " + let_go(), own + " ");

    put("A", "a", 8), put("", "a", 9);
    check("the user's made again meanwhile goes under", said(l), "a=A:8 b=:2 c=p:3 (a=:9 under A)");
    setups::put(l, who("", {}, true), Item{"a", 10});
    check("one typed is over everything", said(l).substr(0, 5), "a=:10");
    setups::drop_owner(l, who("A"));
    check("and stays", said(l).substr(0, 5), "a=:10");
    (void)let_go();

    Item* mine = setups::edit(l, who("A"), named("c"));
    check("changed by a project: a copy of its own", mine ? mine->owner + std::to_string(mine->fn) : "none", "A103");
    setups::drop_owner(l, who("A"));
    check("the copy's function let go of, the plugin's own kept", said(l).substr(said(l).find("c=")) + " " + let_go(), "c=p:3 103");
    setups::put(l, who("A", "p"), Item{"c", 11});
    check("a plugin's own, made again by its function for a project: the plugin's", said(l).substr(said(l).find("c=")) + " " + let_go(), "c=p:11 3");
}

static void keys() {
    Keymaps km;
    const auto lhs = [](const char* s) {
        std::vector<MapKey> k;
        parse_keys(s, "\\", &k);
        return k;
    };
    const auto by = [](const char* owner) { return Keymaps::Who{owner, rank_of(owner), false, {}, rank_of}; };
    const auto map = [&](const char* owner, const char* keys, u8 modes, int fn) {
        Keymaps::Map m;
        m.lhs = lhs(keys), m.modes = modes, m.fn = fn, m.owner = owner;
        const Keymaps::Who w = by(owner);
        for (int r : km.set(std::move(m), &w)) ++gone[r];
    };
    const auto hit = [&](const char* keys, u8 mode) {
        const Keymaps::Map* m = nullptr;
        km.match(mode, lhs(keys), &m);
        return m ? m->owner + ":" + std::to_string(m->fn) : std::string("none");
    };
    map("", "gx", Keymaps::kNormal | Keymaps::kVisual, 1);
    map("A", "gx", Keymaps::kNormal, 2);
    map("A", "ga", Keymaps::kNormal, 3);
    check("covered in one mode alone", hit("gx", Keymaps::kNormal) + " " + hit("gx", Keymaps::kVisual), "A:2 :1");
    map("mine", "gx", Keymaps::kNormal | Keymaps::kVisual, 4);
    check("a private one's in both", hit("gx", Keymaps::kNormal) + " " + hit("gx", Keymaps::kVisual), "mine:4 mine:4");
    for (int r : km.clear_owned("mine", rank_of)) ++gone[r];
    check("gone: the project's and the user's", hit("gx", Keymaps::kNormal) + " " + hit("gx", Keymaps::kVisual), "A:2 :1");
    for (int r : km.clear_owned("A", rank_of)) ++gone[r];
    check("gone too: the user's, in both", hit("gx", Keymaps::kNormal) + " " + hit("gx", Keymaps::kVisual) + " " + hit("ga", Keymaps::kNormal), ":1 :1 none");
    check("nothing left under", std::to_string(km.covered().size()), "0");
    check("each let go of once, the user's kept", let_go(), "2 3 4");
    const Keymaps::Who a = by("A");
    for (int r : km.remove(Keymaps::kNormal, lhs("gx"), 0, {}, &a)) ++gone[r];
    check("taken away by a project", hit("gx", Keymaps::kNormal) + " " + hit("gx", Keymaps::kVisual), "none :1");
    for (int r : km.clear_owned("A", rank_of)) ++gone[r];
    check("there again", hit("gx", Keymaps::kNormal) + " " + let_go(), ":1 ");
}

int main() {
    lists();
    keys();
    if (failed) return 1;
    std::printf("ok\n");
    return 0;
}
