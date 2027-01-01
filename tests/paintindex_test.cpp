// What a frame drew and where a click in it goes (paintindex.hpp), made by
// hand here: the thing seen at a pixel and the region a click there is for,
// told apart where controls overlap, each with its source line and what of
// it shows; a box's words by the line that wrote them; what is aligned, drawn
// over, covered, or there with nothing drawn; what changed between frames;
// and source names made short.
#include <cstdio>
#include <cstring>
#include <source_location>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "grid.hpp"
#include "paintindex.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, std::string_view got, std::string_view want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected [%.*s]\n    got      [%.*s]\n", what, static_cast<int>(want.size()), want.data(), static_cast<int>(got.size()), got.data());
    ++failed;
}
static void check(const char* what, i64 got, i64 want) { check(what, std::to_string(got), std::to_string(want)); }
static void has(const char* what, std::string_view in, std::string_view part) {
    if (in.find(part) != std::string_view::npos) return;
    std::printf("FAIL: %s\n    wanted   [%.*s]\n    in       [%.*s]\n", what, static_cast<int>(part.size()), part.data(), static_cast<int>(in.size()), in.data());
    ++failed;
}

static std::string rect(const PaintRect& r) { return std::to_string(r.x0) + "," + std::to_string(r.y0) + "," + std::to_string(r.x1) + "," + std::to_string(r.y1); }
static std::string line(const std::source_location& at) { return std::to_string(at.line()); }

static int fill(PaintIndex& p, PaintRect r, u32 layer, PaintRect clip = {0, 0, 1000, 1000}, std::source_location at = std::source_location::current()) {
    PaintOp o;
    o.kind = PaintKind::kFill;
    o.bounds = r, o.clip = clip, o.layer = layer, o.at = at, o.solid = true;
    o.ink[3] = 1;
    const int i = p.add(std::move(o));
    if (!p.ops()[static_cast<size_t>(i)].shown.empty()) p.drawn(i, "solid fill", p.ops()[static_cast<size_t>(i)].shown);
    return i;
}
static int label(PaintIndex& p, std::string text, PaintRect r, u32 layer, std::source_location at = std::source_location::current()) {
    PaintOp o;
    o.kind = PaintKind::kLabel;
    o.bounds = r, o.clip = {0, 0, 1000, 1000}, o.layer = layer, o.at = at, o.text = std::move(text);
    o.ink[3] = 1;
    const int i = p.add(std::move(o));
    p.drawn(i, "picture", p.ops()[static_cast<size_t>(i)].shown);
    return i;
}
static void hit(PaintIndex& p, PaintPart part, PaintRect r, std::string name, bool area = false, PaintRect shown = {}, std::source_location at = std::source_location::current()) {
    PaintHit h;
    h.part = part, h.bounds = r, h.shown = shown, h.name = std::move(name), h.area = area, h.at = at;
    p.hit(std::move(h));
}

// A tooltip over a toolbar's button, the button over the toolbar: what is
// seen is the tooltip, and a click goes to the button below it.
static void overlapping() {
    PaintIndex p;
    p.begin(400, 300);
    const int bar = fill(p, {0, 0, 400, 40}, 0);
    const int button = fill(p, {300, 5, 380, 35}, 0);
    const int words = label(p, "Build", {320, 10, 360, 30}, 0);
    const int tip = fill(p, {340, 20, 460, 60}, 1);
    hit(p, PaintPart::kFrame, {0, 0, 400, 40}, "toolbar", true);
    hit(p, PaintPart::kFrame, {300, 5, 380, 35}, "button");
    const unsigned at_button = __LINE__ - 1;
    hit(p, PaintPart::kText, {0, 0, 400, 300}, "text");
    p.end(nullptr);
    check("seen under the tooltip's middle", p.visible(350, 25), tip);
    check("  and the click there", p.hits()[static_cast<size_t>(p.click(350, 25))].name, "button");
    check("  from its own line", line(p.hits()[static_cast<size_t>(p.click(350, 25))].at), std::to_string(at_button));
    check("seen on the words", p.visible(330, 15), words);
    check("seen on the button", p.visible(305, 8), button);
    check("seen on the bar", p.visible(10, 10), bar);
    check("a click on the bar", p.hits()[static_cast<size_t>(p.click(10, 10))].name, "toolbar");
    check("a click below it", p.hits()[static_cast<size_t>(p.click(10, 100))].name, "text");
    check("nothing drawn below", p.visible(10, 100), -1);
    check("nothing outside", p.click(500, 10), -1);
    std::string all;
    for (const int i : p.stack(350, 25)) all += std::to_string(i) + " ";
    check("all that is drawn there, the topmost first", all, std::to_string(tip) + " " + std::to_string(words) + " " + std::to_string(button) + " " + std::to_string(bar) + " ");
    const PaintOp& t = p.ops()[static_cast<size_t>(tip)];
    check("the tooltip's bounds", rect(t.bounds), "340,20,460,60");
    check("  cut to the window", rect(t.shown), "340,20,400,60");
    check("the words are in the button", p.container(words), button);
    check("the button is in the bar", p.container(button), bar);
    const std::string say = p.say(350, 25, {});
    has("both are said: what is drawn", say, "drawn: fill  tests/paintindex_test.cpp:" + line(t.at) + " overlapping\n  bounds 340,20 120x40, shown 340,20 60x40\n");
    has("  and the click", say, "click: window frame: button  tests/paintindex_test.cpp:" + std::to_string(at_button) + " overlapping\n  bounds 300,5 80x30, shown whole\n");
    has("  and what is under", say, "under: label \"Build\"  tests/paintindex_test.cpp:");
    has("  and how often the pixel is drawn", say, "draws here: 4\n");
}

// The parts of the window take a click in their own order, whatever is laid
// out last, and a list that is looked through from its first takes the first.
static void orders() {
    PaintIndex p;
    p.begin(100, 100);
    hit(p, PaintPart::kMenu, {0, 0, 50, 50}, "menu row");
    hit(p, PaintPart::kPanel, {0, 0, 100, 100}, "panel");
    hit(p, PaintPart::kRight, {60, 60, 90, 90}, "first");
    hit(p, PaintPart::kRight, {60, 60, 90, 90}, "second");
    hit(p, PaintPart::kFrame, {0, 90, 100, 100}, "earlier");
    hit(p, PaintPart::kFrame, {0, 90, 100, 100}, "later");
    hit(p, PaintPart::kFrame, {0, 90, 100, 100}, "ground", true);
    hit(p, PaintPart::kFrame, {10, 10, 10, 50}, "empty");
    auto at = [&](int x, int y) { return p.hits()[static_cast<size_t>(p.click(x, y))].name; };
    check("the menu before the panel under it", at(10, 10), "menu row");
    check("the panel beside it", at(55, 10), "panel");
    check("the first of two in the right strip", at(70, 70), "first");
    check("the last of two in the frame, not its ground", at(50, 95), "later");
    check("a region without room is none", static_cast<i64>(p.hits().size()), 7);
}

static constexpr u32 cell(char c, u32 ink = 0) { return static_cast<u32>(static_cast<u8>(c)) | (ink << kCellInkShift); }
static u32 shows(u32 c) { return c & 127; }

// A box's cells as words: each run in one ink from one line of the source.
static void words() {
    PaintIndex p;
    p.begin(400, 300);
    const char* const text[] = {" ab  cd e ", "          ", "xyz       "};
    std::vector<u32> cells;
    std::vector<std::source_location> from;
    const auto one = std::source_location::current();
    const auto two = std::source_location::current();
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 10; ++c) {
            cells.push_back(cell(text[r][c], r == 2 && c == 2 ? kInkMuted : 0));
            from.push_back(r == 2 ? two : c == 8 ? std::source_location() : one);
        }
    PaintOp o;
    o.kind = PaintKind::kBox;
    o.at = std::source_location::current();
    o.bounds = {100, 50, 190, 120}, o.clip = {0, 0, 400, 80};
    o.cols = 10, o.rows = 3, o.cell_w = 8, o.cell_h = 20, o.grid_x = 105, o.grid_y = 55, o.pad_x = 5, o.pad_y = 5;
    o.solid = true;
    const int box = p.add(std::move(o));
    float inks[32 * 4] = {};
    inks[kInkMuted * 4] = 1, inks[kInkMuted * 4 + 3] = 1;
    p.cells(box, cells.data(), from.data(), inks, shows);
    p.drawn(box, "popup", p.ops()[static_cast<size_t>(box)].shown);
    p.end(nullptr);
    std::string got;
    for (const PaintOp& w : p.ops())
        if (w.kind == PaintKind::kWords) got += w.text + "@" + rect(w.bounds) + "/" + (w.shown.empty() ? "-" : rect(w.shown)) + ":" + std::to_string(w.ink_slot) + (w.at.line() == one.line() ? "one" : w.at.line() == two.line() ? "two" : "box") + " ";
    check("the words", got,
          "ab@113,55,129,75/113,55,129,75:0one cd@145,55,161,75/145,55,161,75:0one e@169,55,177,75/169,55,177,75:0box "
          "xy@105,95,121,115/-:0two z@121,95,129,115/-:28two ");
    const int on_ab = p.visible(120, 60);
    check("the words over their box", p.ops()[static_cast<size_t>(on_ab)].text, "ab");
    check("the box between them", p.visible(135, 60), box);
    u32 col = 0, row = 0;
    const PaintCell* const c = p.cell_at(p.ops()[static_cast<size_t>(box)], 122, 60, &col, &row);
    check("the cell at a pixel", c ? static_cast<char>(c->shows) : '?', 'b');
    check("  its column", col, 2);
    check("the margin has none", p.cell_at(p.ops()[static_cast<size_t>(box)], 102, 60) == nullptr, 1);
    has("what is said of it", p.say(122, 60, {}), "  cell row 0, column 2: slot 98 'b' U+0062, ink 0 (text)\n");
    has("  and where it is in its box", p.say(122, 60, {}), "  in a box of tests/paintindex_test.cpp:");
    has("  and the box's own margin", p.say_op(box, 102, 60, {}), "  padding 5 across, 5 down\n");
    // A run goes on over one blank from the same line.
    PaintIndex q;
    q.begin(400, 300);
    PaintOp b;
    b.kind = PaintKind::kBox;
    b.at = one;
    b.bounds = {0, 0, 80, 20}, b.clip = {0, 0, 400, 300};
    b.cols = 10, b.rows = 1, b.cell_w = 8, b.cell_h = 20;
    const int qb = q.add(std::move(b));
    for (u32 i = 0; i < 10; ++i) cells[i] = cell("Run tests "[i]);
    q.cells(qb, cells.data(), nullptr, inks, shows);
    check("words with one blank between are one run", q.ops().back().text, "Run tests");
}

// Regions nothing is drawn for, covered ones, cut off ones.
static void unseen() {
    PaintIndex p;
    p.begin(400, 300);
    fill(p, {0, 0, 400, 300}, 0);                       // the ground: nobody's mark
    label(p, "Save", {20, 20, 60, 40}, 0);
    label(p, "Close", {120, 20, 160, 40}, 0);
    fill(p, {100, 0, 300, 200}, 1);                      // a box over Close
    fill(p, {210, 20, 250, 40}, 2);                      // a button on that box
    hit(p, PaintPart::kFrame, {15, 15, 65, 45}, "save");
    hit(p, PaintPart::kFrame, {115, 15, 165, 45}, "close");
    hit(p, PaintPart::kFrame, {210, 20, 250, 40}, "filled");
    hit(p, PaintPart::kFrame, {15, 200, 65, 230}, "nothing");
    hit(p, PaintPart::kFrame, {15, 310, 65, 330}, "below");
    hit(p, PaintPart::kFrame, {0, 0, 400, 300}, "ground", true);
    hit(p, PaintPart::kFrame, {15, 250, 65, 270}, "scrolled", false, {0, 100, 400, 200});
    p.end(nullptr);
    std::string got;
    for (const PaintHit& h : p.hits()) got += h.name + ": " + hit_state_name(p.state(h)) + "; ";
    check("each region's state", got,
          "save: seen; close: covered; filled: seen; nothing: nothing drawn there; below: outside the window; ground: area; scrolled: outside the window; ");
    has("said with the region", p.say_hit(3), ", nothing drawn there\n");
}

// A menu opened over a tab: the menu's words lie where the tab is, and are
// not the tab's, as its box came after the tab was told of.
static void later_box() {
    for (const u32 told : {0u, 1u}) {  // (the region told of before the menu's box, and after it)
        PaintIndex p;
        p.begin(400, 300);
        fill(p, {0, 0, 400, 300}, 0);
        label(p, "notes.txt", {20, 20, 90, 40}, 0);
        PaintOp menu;
        menu.kind = PaintKind::kBox;
        menu.bounds = {0, 0, 300, 200}, menu.clip = {0, 0, 400, 300}, menu.layer = 0, menu.solid = true;
        const int i = p.add(std::move(menu));
        p.drawn(i, "box", {0, 0, 300, 200});
        label(p, "Open a file", {20, 20, 90, 40}, 1);
        PaintHit h;
        h.bounds = {15, 15, 95, 45}, h.name = "region", h.layer = told;
        p.hit(std::move(h));
        p.end(nullptr);
        check(told ? "a menu's row: its words are seen" : "a tab under a menu: covered, whatever the menu has there", hit_state_name(p.state(p.hits()[0])), told ? "seen" : "covered");
    }
}

static void aligned() {
    PaintIndex p;
    p.begin(400, 300);
    fill(p, {0, 0, 200, 100}, 0);
    const int a = label(p, "a", {10, 10, 50, 30}, 0);
    label(p, "b", {10, 40, 70, 60}, 0);
    label(p, "c", {12, 70, 50, 90}, 0);
    label(p, "elsewhere", {10, 150, 50, 170}, 0);  // (not in the same box)
    p.end(nullptr);
    std::string got;
    for (const PaintGuide& g : p.guides(a, 3)) got += std::string(g.down ? "x" : "y") + std::to_string(g.at) + (g.off ? " off " + std::to_string(g.off) : "") + " " + std::to_string(g.from) + "-" + std::to_string(g.to) + " " + std::to_string(g.count) + "; ";
    check("edges shared and nearly shared", got, "x10 10-60 1; x12 off 2 10-90 1; x50 10-90 1; ");
}

static void drawn_over() {
    PaintIndex p;
    p.begin(64, 32);
    fill(p, {0, 0, 64, 32}, 0);
    fill(p, {16, 0, 48, 32}, 0);
    fill(p, {16, 0, 32, 16}, 0);
    p.end(nullptr);
    check("draws at a pixel", p.overdraw(20, 4), 3);
    check("  beside", p.overdraw(4, 4), 1);
    std::string got;
    for (const PaintTile& t : p.overdraw_tiles(8)) got += rect(t.at) + "=" + std::to_string(t.count) + " ";
    check("the tiles drawn more than once, alike ones as one", got, "16,0,32,16=3 32,0,48,16=2 16,16,48,32=2 ");
}

// Two frames: what is as it was, what changed, and how often.
static void redrawn() {
    PaintLog log;
    auto frame = [&](const std::string& clock, bool more) {
        PaintIndex& p = log.building();
        p.begin(400, 300);
        label(p, "still", {10, 10, 50, 30}, 0);
        label(p, clock, {60, 10, 100, 30}, 0);
        if (more) label(p, "new", {110, 10, 150, 30}, 0);
        log.finish();
    };
    frame("10:00", false);
    check("nothing to compare the first frame with", static_cast<i64>(log.changed().size()), 0);
    const u64 was = log.last().signature();
    frame("10:00", false);
    check("the same frame again", log.last().signature() == was, 1);
    check("  nothing changed", static_cast<i64>(log.changed().size()), 0);
    frame("10:01", false);
    check("one thing changed", static_cast<i64>(log.changed().size()), 1);
    check("  the clock", rect(log.changed()[0].at), "60,10,100,30");
    frame("10:02", true);
    std::string got;
    for (const PaintLog::Change& c : log.changed()) got += rect(c.at) + " " + std::to_string(c.times) + "; ";
    check("the clock again, and a new one", got, "60,10,100,30 2; 110,10,150,30 1; ");
    frame("10:02", true);
    check("the last changes are kept while nothing changes", static_cast<i64>(log.changed().size()), 2);
    check("frames counted", static_cast<i64>(log.frames()), 5);
}

static void named() {
    check("a path from the repository's root", paint_file("/home/someone/src/blit/src/app/appstudio.cpp"), "src/app/appstudio.cpp");
    check("  already short", paint_file("src/view/grid.cpp"), "src/view/grid.cpp");
    check("  a test", paint_file("/x/tests/paintindex_test.cpp"), "tests/paintindex_test.cpp");
    check("a method", paint_function("void blit::App::perf_layout(blit::FrameDesc&, int)"), "App::perf_layout");
    check("a pointer's", paint_function("const std::vector<int> *blit::Thing<int>::get() const"), "Thing::get");
    check("a local one's", paint_function("void blit::(anonymous namespace)::paint(FrameDesc &)"), "paint");
    check("GCC's lambda", paint_function("blit::StudioFeature::studio_layout(FrameDesc&)::<lambda(int)>"), "StudioFeature::studio_layout (a lambda)");
    check("no name", paint_from(std::source_location()), "?");
    check("an ink", paint_ink_name(kInkMuted), "muted");
    check("  the syntax's", paint_ink_name(3), "syntax 3");
    const PaintRole roles[] = {{"accent", {1, 0, 0, 1}}, {"line", {0, 0, 1, 1}}};
    const float blue[4] = {0, 0, 1, 1}, grey[4] = {0.5f, 0.5f, 0.5f, 1};
    check("a colour's role", paint_role(roles, blue), "line");
    check("  none", paint_role(roles, grey), "");
}

int main() {
    overlapping();
    orders();
    words();
    unseen();
    later_box();
    aligned();
    drawn_over();
    redrawn();
    named();
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("paint index: all passed\n");
    return failed != 0;
}
