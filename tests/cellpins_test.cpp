// What a cell gave, pinned: the file they are kept in, which cell each is of
// after changes, and the page that holds one against the cell now
// (src/editor/cellpins.cpp).
#include <cstdio>
#include <string>

#include "cellpins.hpp"

using namespace blit;

static int failed = 0;
static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failed;
    std::printf("FAILED %s\n  got  [%s]\n  want [%s]\n", what, got.c_str(), want.c_str());
}
static void has(const char* what, const std::string& page, const std::string& want) {
    if (page.find(want) != std::string::npos) return;
    ++failed;
    std::printf("FAILED %s\n  no   [%s]\n  in   [%s]\n", what, want.c_str(), page.c_str());
}

static NoteSaid text(const std::string& s) { return {NoteSaid::kText, s, 0, 0, 0}; }
static NoteSaid picture(const std::string& s, u32 width = 0) { return {NoteSaid::kPicture, s, width, 0, 0}; }

static std::vector<PinnedCell> cells(const std::vector<std::string>& codes) {
    std::vector<PinnedCell> out;
    for (const std::string& c : codes) out.push_back({"python", c, static_cast<u32>(out.size() + 1), 0, 0, 0});
    return out;
}
static CellPin pin(const std::string& code, u32 nth) {
    CellPin p;
    p.kind = "python", p.code = p.seen = code, p.nth = nth;
    return p;
}
static std::string placed(const std::vector<CellPin>& pins, const std::vector<std::string>& codes) {
    std::string out;
    for (const int c : cell_pins_placed(pins, cells(codes))) out += (out.empty() ? "" : " ") + std::to_string(c);
    return out;
}

int main() {
    // Kept, and read again.
    CellPins all;
    all.path = "/home/me/Orbits \"2\".ipynb";
    CellPin p = pin("n = 5\nplot(n)", 2);
    p.seen = "n = 6\nplot(n)", p.when = 1766600000;
    p.said = {text("5\n\"h\xC3\xA9\""), {NoteSaid::kError, "no", 0, 0, 0}, {NoteSaid::kMarkdown, "$$\nx^2\n$$", 0, 0, 0}, picture("cell-9f3a01c2-51d0e7aa.png", 320)};
    all.pins = {p, pin("x", 1)};
    CellPins again;
    check("read", cell_pins_read(cell_pins_write(all), &again) ? "yes" : "no", "yes");
    check("as written", cell_pins_write(again), cell_pins_write(all));
    check("its path", again.path, all.path);
    check("its picture", again.pins.at(0).said.at(3).text + " " + std::to_string(again.pins[0].said[3].width), "cell-9f3a01c2-51d0e7aa.png 320");
    check("not JSON", cell_pins_read("no", &again) ? "yes" : "no", "no");
    check("other JSON", cell_pins_read("[1]", &again) ? "yes" : "no", "no");
    check("a path for a picture", cell_pins_read(R"({"path":"a","pins":[{"said":[{"picture":"../../x.png"}]}]})", &again) ? std::to_string(again.pins.at(0).said.size()) : "no", "0");

    // Its cell.
    check("where it was", placed({pin("b", 2)}, {"a", "b", "c"}), "1");
    check("moved", placed({pin("b", 2)}, {"a", "c", "d", "b"}), "3");
    check("changed", placed({pin("b", 2)}, {"a", "bb", "c"}), "1");
    check("gone", placed({pin("c", 3)}, {"a", "b"}), "-1");
    check("the nearest of two", placed({pin("b", 3)}, {"b", "a", "x", "b"}), "3");
    check("not another pin's", placed({pin("a", 1), pin("b", 1)}, {"a", "c"}), "0 -1");
    check("two of one cell", placed({pin("a", 1), pin("a", 1)}, {"a"}), "0 0");
    check("another language", std::to_string(cell_pins_placed({pin("a", 1)}, {{"bash", "a", 1, 0, 0, 0}})[0]), "-1");

    // The same, or not.
    const auto same = [](const NoteSaid& a, const NoteSaid& b) { return std::string(cell_said_same({a}, {b}) ? "same" : "not"); };
    check("text", same(text("a"), text("a")), "same");
    check("other text", same(text("a"), text("b")), "not");
    check("a picture of another run", same(picture("cell-00000000-51d0e7aa.png"), picture("cell-9f3a01c2-51d0e7aa.png")), "same");
    check("another picture", same(picture("cell-9f3a01c2-00000000.png"), picture("cell-9f3a01c2-51d0e7aa.png")), "not");

    // The page.
    PinPage page;
    const CellPin was = [] {
        CellPin q = pin("n = 5", 1);
        q.said = {text("one\ntwo\nthree\nfour\nfive\nsix\nseven\neight\nnine"), picture("a.png")};
        return q;
    }();
    PinnedCell cell{"python", "n = 5", 1, 0, 0, 0};
    std::vector<NoteSaid> now = was.said;
    page.file = "my_plots.py", page.pin = &was, page.when = "today, 7:14 PM", page.cell = &cell, page.now = &now;
    page.picture = [](const std::string& name, bool pinned) { return (pinned ? "/p/" : "/n/") + name; };
    has("the same", cell_pin_page(page), "**The same** as pinned today, 7:14 PM.");
    has("its file", cell_pin_page(page), "# Cell 1 of my\\_plots\\.py\n");
    now[0] = text("one\ntwo\nthree\nfour\nfive\nsix\nseven\nate\nnine");
    now[1] = picture("b.png");
    has("the lines", cell_pin_page(page), "```diff\n@@ line 5 @@\n five\n six\n seven\n-eight\n+ate\n nine\n```");
    has("the pictures", cell_pin_page(page), "![now](</n/b.png>) ![pinned](</p/a.png>)");
    now = {text("one\ntwo\nthree\nfour\nfive\nsix\nseven\neight\nnine\nten"), {NoteSaid::kError, "```no", 0, 0, 0}};
    has("a line more", cell_pin_page(page), "@@ line 7 @@\n seven\n eight\n nine\n+ten\n```");
    has("only now", cell_pin_page(page), "## Only now\n\n````output error\n```no\n````");
    has("only pinned", cell_pin_page(page), "## Only pinned\n\n![pinned](</p/a.png>)");
    cell.code = "n = 8";
    has("the code", cell_pin_page(page), "## Its code since\n\n```diff\n-n = 5\n+n = 8\n```");
    page.now = nullptr;
    has("nothing yet", cell_pin_page(page), "It has given nothing since it was opened.");
    page.count = 3, page.which = 1;
    has("which", cell_pin_page(page), "Pin 2 of 3");
    page.cell = nullptr;
    has("deleted", cell_pin_page(page), "# A cell since deleted of");
    if (!failed) std::printf("cellpins: all passed\n");
    return failed != 0;
}
