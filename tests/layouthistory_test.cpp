// Layout undo and redo (layouthistory.hpp): what is a step and what is not,
// and what going back does to the tabs open now. An arrangement is written
// as the driven tests print one, with the splits' names: H(A[a b*] | >B[c*])0.50.
#include <cstdio>
#include <set>
#include <string>

#include "layouthistory.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL %s\n  got:  %s\n  want: %s\n", what, got.c_str(), want.c_str());
    ++failed;
}

// A capital is a split, a small letter a file (/a), a digit a tab with no
// file, "_" before one a blank new file; "=" after a split: its size locked;
// "~" before one: the terminals'.
struct Reader {
    const char* p;
    LayoutShot out;
    int node() {
        const int at = static_cast<int>(out.nodes.size());
        out.nodes.emplace_back();
        if ((*p == 'H' || *p == 'V') && p[1] == '(') {
            out.nodes[static_cast<size_t>(at)].side_by_side = *p == 'H';
            p += 2;
            const int a = node();
            p += 3;  // " | " or " / "
            const int b = node();
            ++p;  // ")"
            char* end = nullptr;
            LayoutShot::Node& n = out.nodes[static_cast<size_t>(at)];
            n.a = a, n.b = b, n.share = std::strtof(p, &end);
            p = end;
            n.governed = false;
            for (const int half : {a, b})
                if (const int s = out.nodes[static_cast<size_t>(half)].split; s >= 0 && out.splits[static_cast<size_t>(s)].lock.any()) n.governed = true;
            return at;
        }
        LayoutShot::Split s;
        bool focused = false, dock = false;
        if (*p == '>') focused = true, ++p;
        if (*p == '~') dock = true, ++p;
        s.id = static_cast<u64>(*p++);
        if (*p == '=') s.lock.cols = 20, ++p;
        ++p;  // "["
        while (*p != ']') {
            LayoutShot::Tab t;
            if (*p == '_') t.blank = true, ++p;
            t.doc = static_cast<u64>(*p);
            if (*p >= 'a' && *p <= 'z' && !t.blank) t.path = std::string("/") + *p;
            ++p;
            if (*p == '*') s.front = t.doc, ++p;
            s.tabs.push_back(t);
            if (*p == ' ') ++p;
        }
        ++p;
        if (focused) out.focused = s.id;
        if (dock) out.dock = s.id;
        out.nodes[static_cast<size_t>(at)].split = static_cast<int>(out.splits.size());
        out.splits.push_back(s);
        return at;
    }
};

static LayoutShot shot(const char* text) {
    Reader r{text, {}};
    r.node();
    return r.out;
}

static std::string show(const LayoutPlan& p, int at = 0) {
    if (p.nodes.empty()) return "nothing";
    const LayoutShot::Node& n = p.nodes[static_cast<size_t>(at)];
    if (n.split < 0) {
        char share[16];
        std::snprintf(share, sizeof share, ")%.2f", static_cast<double>(n.share));
        return std::string(n.side_by_side ? "H(" : "V(") + show(p, n.a) + (n.side_by_side ? " | " : " / ") + show(p, n.b) + share;
    }
    const LayoutPlan::Split& s = p.splits[static_cast<size_t>(n.split)];
    std::string out = std::string(s.id == p.focused ? ">" : "") + static_cast<char>(s.id) + (s.lock.any() ? "=" : "") + "[";
    for (size_t i = 0; i < s.items.size(); ++i)  // (a file opened again: "+")
        out += (i ? " " : "") + (s.items[i].doc ? std::string(1, static_cast<char>(s.items[i].doc)) : "+" + s.items[i].open.substr(1)) + (i == s.front ? "*" : "");
    return out + "]";
}

static std::set<std::string> gone;  // (files no longer there)

static std::string plan(const char* want, const char* now, const std::vector<LayoutShot::Tab>& elsewhere = {}) {
    return show(layout_plan(shot(want), shot(now), elsewhere, [](const std::string& f) { return !gone.contains(f); }));
}

static void plans() {
    check("a split made, undone: its new file goes with it", plan(">A[a*]", "H(A[a*] | >B[_1*])0.50"), ">A[a*]");
    check("a split made and a file opened in it: the file stays open", plan(">A[a*]", "H(A[a*] | >B[b*])0.50"), ">A[a* b]");
    check("a split closed, its tabs with the one beside it", plan("H(A[a*] | >B[b c*])0.50", ">A[a b c*]"), "H(A[a*] | >B[b c*])0.50");
    check("and one of its files closed since: open again", plan("H(A[a*] | >B[b c*])0.50", ">A[a b*]"), "H(A[a*] | >B[b +c*])0.50");
    check("a file closed since in a split that stayed: not given back", plan("H(A[a d*] | >B[b*])0.50", ">A[a b*]"), "H(A[a*] | >B[b*])0.50");
    check("a split whose last file was closed comes back with it", plan("H(A[a*] | >B[b*])0.50", ">A[a*]"), "H(A[a*] | >B[+b*])0.50");
    gone = {"/b"};
    check("but not when the file is gone: no split for it", plan("H(A[a*] | >B[b*])0.50", ">A[a*]"), ">A[a*]");
    check("nor one of its two", plan("H(A[a*] | >B[b* c])0.50", ">A[a*]"), "H(A[a*] | >B[+c*])0.50");
    gone.clear();
    check("a tab with no file, closed since: its split cannot come back", plan("H(A[a*] | >B[1*])0.50", ">A[a*]"), ">A[a*]");
    check("nothing of it left", plan(">B[1*]", ">A[a*]"), "nothing");
    check("a tab opened since stays in its split", plan("H(A[a*] | >B[b*])0.30", "H(A[a e*] | >B[b*])0.50"), "H(A[a e*] | >B[b*])0.30");
    check("one opened since in a split that goes: to the keyboard's", plan("H(>A[a*] | B[b*])0.50", "H(A[a*] | V(B[b*] / >C[e*])0.50)0.50"), "H(>A[a* e] | B[b*])0.50");
    check("a tab moved: back, and in front as it was", plan("H(>A[a b*] | B[c*])0.50", "H(A[a*] | >B[c b*])0.50"), "H(A[a b*] | >B[c*])0.50");
    check("a split's text file opened again since: that tab", plan("H(A[a*] | >B[b*])0.50", ">A[a* b]"), "H(A[a*] | >B[b*])0.50");
    check("one file in two splits, one closed: both show it", plan("H(A[a*] | >B[a*])0.50", ">A[a*]"), "H(A[a*] | >B[a*])0.50");
    check("a second view of a file, undone: one", plan(">A[a*]", "H(A[a*] | >B[a*])0.50"), ">A[a*]");
    check("a second view opened since in a split that stays: it stays", plan("H(A[a*] | >B[b*])0.30", "H(A[a b*] | >B[b*])0.50"), "H(A[a b*] | >B[b*])0.30");
    check("a divider moved: the keyboard stays where it is", plan("H(>A[a*] | B[b*])0.30", "H(A[a*] | >B[b*])0.50"), "H(A[a*] | >B[b*])0.30");
    check("every split gone but one, back in a tree of three", plan("H(A[a*] | V(>B[b*] / C[c*])0.40)0.30", ">B[b* a c]"), "H(A[a*] | V(>B[b*] / C[c*])0.40)0.30");
    check("the middle of three has nothing left: its neighbour has its room", plan("H(A[a*] | V(>B[1*] / C[c*])0.40)0.30", ">A[a* c]"), "H(>A[a*] | C[c*])0.30");
    check("a tab in another window comes back from there", plan("H(A[a*] | >B[b*])0.50", ">A[a*]", {{'b', "/b", false}}), "H(A[a*] | >B[b*])0.50");
    check("a lock comes back with its split", plan("H(A[a*] | >B=[b*])0.50", ">A[a b*]"), "H(A[a*] | >B=[b*])0.50");
    check("what was open in the terminals' split goes among the files, not the terminals", plan("V(A[a*] / >~T[1*])0.70", "V(A[a*] / H(~T[1*] | >B[b*])0.50)0.70"), "V(A[a* b] / >T[1*])0.70");
}

static std::string same(const char* a, const char* b, bool sizes = true) { return layout_same(shot(a), shot(b), sizes) ? "same" : "a step"; }

static void steps() {
    check("a tab opened is no step", same(">A[a*]", ">A[a b*]"), "same");
    check("nor one brought to the front", same(">A[a* b]", ">A[a b*]"), "same");
    check("nor the keyboard in another split", same("H(>A[a*] | B[b*])0.50", "H(A[a*] | >B[b*])0.50"), "same");
    check("nor another view of a file", same("H(>A[a*] | B[b*])0.50", "H(>A[a b*] | B[b*])0.50"), "same");
    check("nor a split made anew where one was, with its tab", same("H(>A[a*] | B[b*])0.50", "H(>C[a*] | D[b c*])0.50"), "same");
    check("but with none of its tabs it is", same("H(>A[a*] | B[b*])0.50", "H(>A[a*] | D[c*])0.50"), "a step");
    check("and so are the two changed about", same("H(>A[a*] | B[b*])0.50", "H(>C[b*] | D[a*])0.50"), "a step");
    check("the terminals' split with the text's tabs in it", same("V(>A[a*] / ~T[1*])0.70", ">T[1 a*]"), "a step");
    check("a split is", same(">A[a*]", "H(A[a*] | >B[_1*])0.50"), "a step");
    check("a tab moved is", same("H(>A[a b*] | B[c*])0.50", "H(>A[a*] | B[c b*])0.50"), "a step");
    check("a size is", same("H(>A[a*] | B[b*])0.50", "H(>A[a*] | B[b*])0.55"), "a step");
    check("not when only the splits count", same("H(>A[a*] | B[b*])0.50", "H(>A[a*] | B[b*])0.55", false), "same");
    check("nor the share a lock moved, the window made wider", same("H(>A=[a*] | B[b*])0.50", "H(>A=[a*] | B[b*])0.40"), "same");
    check("a lock is", same("H(>A[a*] | B[b*])0.50", "H(>A=[a*] | B[b*])0.50"), "a step");
    check("the splits turned the other way are", same("H(>A[a*] | B[b*])0.50", "V(>A[a*] / B[b*])0.50"), "a step");
    check("the terminals shown are not", same("H(>A[a*] | B[b*])0.50", "V(H(A[a*] | B[b*])0.50 / >~T[1*])0.70"), "same");
    check("nor hidden", same("V(>A[a*] / ~T[1*])0.70", ">A[a*]"), "same");
    check("but their height is", same("V(>A[a*] / ~T[1*])0.70", "V(>A[a*] / ~T[1*])0.50"), "a step");
}

static std::string counts(const LayoutHistory& h) { return std::to_string(h.undos()) + " " + std::to_string(h.redos()); }

static void history() {
    LayoutHistory h;
    LayoutShot to;
    const LayoutShot one = shot(">A[a*]"), two = shot("H(A[a*] | >B[b*])0.50"), wide = shot("H(A[a*] | >B[b*])0.45"), wider = shot("H(A[a*] | >B[b*])0.40");
    check("nothing to undo", h.undo(one, &to) ? "yes" : "no", "no");
    h.note(one);
    h.note(one);
    check("the first picture is no step", counts(h), "0 0");
    h.note(two);
    check("a split is one", counts(h), "1 0");
    h.note(wide, 7), h.note(wider, 7);
    check("a run of the same resize is one step", counts(h), "2 0");
    check("undone: to before the run", h.undo(wider, &to) && layout_same(to, two) ? "yes" : "no", "yes");
    h.settle(two);
    check("and it can be redone", counts(h), "1 1");
    check("redone: to its end", h.redo(two, &to) && layout_same(to, wider) ? "yes" : "no", "yes");
    h.settle(wider);
    check("back on the list", counts(h), "2 0");
    h.note(wide, 7);
    check("a run does not go on across an undo", counts(h), "3 0");
    h.undo(wide, &to);
    h.settle(to);
    h.note(one);
    check("a new step ends what could be redone", counts(h), "3 0");
    for (int i = 0; i < 300; ++i) h.note(i % 2 ? one : two);
    check("a hundred at most", counts(h), "100 0");
    h.clear();
    h.note(two);
    check("cleared: the next picture is where it starts", counts(h), "0 0");
}

int main() {
    plans();
    steps();
    history();
    if (failed) std::printf("layouthistory: %d failed\n", failed);
    else std::printf("layouthistory: all passed\n");
    return failed != 0;
}
