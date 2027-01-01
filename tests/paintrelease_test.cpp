// What a Release build has of the inspector of blit's own interface: nothing
// (paintsite.hpp, paintnote.hpp). This is built as a Release build is, with
// BLIT_DEV 0, in the Debug build that has the tests: the painters' extra
// argument is empty, the frame's lists are plain arrays, the frame and the
// renderer have no place for an index, and telling of a click region takes
// no memory.
#undef BLIT_DEV
#define BLIT_DEV 0
#include <cstdio>
#include <cstdlib>
#include <new>
#include <type_traits>
#include <vector>

#include "paintnote.hpp"
#include "render.hpp"
#include "textbox.hpp"

namespace {
size_t g_taken = 0;  // (allocations so far)
}  // namespace

void* operator new(size_t n) {
    ++g_taken;
    if (void* p = std::malloc(n ? n : 1)) return p;
    std::abort();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, size_t) noexcept { std::free(p); }

namespace blit {
namespace {

static_assert(std::is_empty_v<PaintSite>);
static_assert(std::is_empty_v<PaintSites>);
static_assert(std::is_same_v<decltype(FrameDesc::views), TextView[kMaxViews]>);
static_assert(std::is_same_v<decltype(FrameDesc::popups), Popup[kMaxPopups]>);
static_assert(std::is_same_v<decltype(FrameDesc::pictures), PictureDraw[kMaxPictures]>);

// A box of cells is its cells, as it was before there was an inspector.
struct PlainBox {
    u32 cols = 0, rows = 0;
    std::vector<u32> cells;
    std::vector<u16> code_from;
};
static_assert(sizeof(TextBox) == sizeof(PlainBox));

template <class T>
concept HasSites = requires(T t) { t.sites; };
template <class T>
concept HasNoting = requires(T t) { t.noting; };
template <class T>
concept KeepsPaint = requires(T t) { t.keep_paint(nullptr); };
static_assert(!HasSites<Popup>);
static_assert(!HasNoting<FrameDesc>);
static_assert(!KeepsPaint<Renderer>);

int run() {
    static FrameDesc fd;  // (large)
    static u32 cells[40] = {};
    TextBox box;
    box.resize(20, 2);
    const size_t before = g_taken;
    for (int i = 0; i < 1000; ++i) {
        Popup& p = paint_slot(fd.popups, 0, PaintSite::current());
        p.cols = 20, p.rows = 2, p.cells = cells;
        paint_sites(p, box);
        box.sites.assign(40), box.sites.set(3, PaintSite::current());
        paint_ground(fd, PaintPart::kTabBar, {0, 0, 200, 40}, "a name too long to be kept in a string of its own");
        paint_hit(fd, PaintPart::kTabBar, {0, 0, 20, 20}, "a name too long to be kept in a string of its own", "and its detail, as long as the name is or longer");
        paint_rows(fd, PaintPart::kPanel, p, 20, "row");
        paint_forget(fd.popups, 1);
    }
    if (g_taken != before) {
        std::fprintf(stderr, "paintrelease: %zu allocations for the inspector in a Release build, not 0\n", g_taken - before);
        return 1;
    }
    std::puts("paintrelease: ok");
    return 0;
}

}  // namespace
}  // namespace blit

int main() { return blit::run(); }
