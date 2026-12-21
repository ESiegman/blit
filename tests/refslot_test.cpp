// The reference slot's list (refslot.hpp): pinning, the one on show, cycling,
// unpinning, the cap, and a session's lines written and read back.
#include <cstdio>
#include <string>

#include "refslot.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL %s\n  got:  %s\n  want: %s\n", what, got.c_str(), want.c_str());
    ++failed;
}

// The list as "a *b c": the one on show starred.
static std::string shown(const RefSlot& s) {
    std::string out;
    for (size_t i = 0; i < s.list.size(); ++i) out += (i ? " " : "") + std::string(i == s.front ? "*" : "") + (s.list[i].kind == RefEntry::kTool ? "@" : "") + s.list[i].name;
    return out;
}

static RefEntry file(const char* p) { return {RefEntry::kFile, p}; }
static RefEntry tool(const char* p) { return {RefEntry::kTool, p}; }

int main() {
    RefSlot s;
    check("nothing pinned: nothing on show", s.shown() ? "some" : "none", "none");
    check("nothing pinned: no lines", s.text(), "");
    s.pin(file("/a"));
    s.pin(tool("Git"));
    check("each pinned goes after the one on show, and is on show", shown(s), "/a *@Git");
    s.front = 0;
    s.pin(file("/c"));
    check("after the one on show", shown(s), "/a */c @Git");
    s.pin(tool("Git"));
    check("one pinned already comes on show where it is", shown(s), "/a /c *@Git");
    check("a file and a tool of the same name are two", s.find(file("Git")) == s.list.size() ? "apart" : "same", "apart");
    check("an empty name is refused", s.pin(file("")) ? "taken" : "refused", "refused");
    check("a name with a line end is refused", s.pin(file("/x\ny")) ? "taken" : "refused", "refused");

    s.cycle(1);
    check("the next, round the end", shown(s), "*/a /c @Git");
    s.cycle(-1);
    check("the one before, round the start", shown(s), "/a /c *@Git");
    s.cycle(-4);
    check("by more than there are", shown(s), "/a */c @Git");

    s.unpin(1);
    check("unpinned: the one after it on show", shown(s), "/a *@Git");
    s.unpin(1);
    check("the last unpinned: the one before on show", shown(s), "*/a");
    check("none there to unpin", s.unpin(5) ? "yes" : "no", "no");
    s.front = 0;
    s.pin(file("/b"));
    s.front = 1;
    s.unpin(0);
    check("one before the one on show unpinned: the same one on show", shown(s), "*/b");
    s.unpin(0);
    check("all unpinned", shown(s) + (s.empty() ? "(empty)" : ""), "(empty)");

    RefSlot cap;
    for (int i = 0; i < 9; ++i) cap.pin(file(("/" + std::to_string(i)).c_str()));
    check("past the cap the first goes", shown(cap), "/1 /2 /3 /4 /5 /6 /7 */8");
    cap.front = 0;
    cap.pin(file("/9"));
    check("past the cap, pinned second: the first goes all the same", shown(cap), "*/9 /2 /3 /4 /5 /6 /7 /8");

    RefSlot w;
    w.pin(file("/src/main.c"));
    w.pin(tool("Debug"));
    w.pin(file("/src/a b.c"));
    w.front = 1;
    const std::string text = w.text();
    check("as a session's lines", text, "ref\tfile\t/src/main.c\nref\ttool\tDebug\nref\tfile\t/src/a b.c\nreffront\t1\n");
    RefSlot r;
    size_t taken = 0;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = text.find('\n', at);
        taken += r.line(std::string_view(text).substr(at, nl - at));
        at = nl + 1;
    }
    check("read back: every line taken", std::to_string(taken), "4");
    check("read back: the same", shown(r), shown(w));
    check("a line not its own", r.line("pin\t/x") ? "taken" : "left", "left");
    check("a kind not known", r.line("ref\tother\t/x") ? "taken" : "left", "left");
    check("one there already", r.line("ref\tfile\t/src/main.c") ? "taken" : "left", "left");
    check("a front that is not a number", r.line("reffront\tx") ? "taken" : "left", "left");

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("refslot: all passed\n");
    return failed ? 1 : 0;
}
