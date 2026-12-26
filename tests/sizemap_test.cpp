// The size view's reader (sizemap.hpp): the maps in tests/sizemap (one
// small Cortex-M firmware linked by GNU ld and by lld, and an earlier build
// of it by GNU ld) read into the tree of memory region, output section,
// object, input section and symbol; the first compared with the earlier
// build; its treemap. (tests/drive/sizes.py: the view itself.)
//   blit_sizemap_test FOLDER
#include <cstdio>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>

#include "sizemap.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static SizeTree read(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    SizeTree t;
    std::string why;
    if (!size_from_map(s.str(), nullptr, &t, &why)) std::printf("FAIL: %s: %s\n", path.c_str(), why.c_str()), ++failed;
    return t;
}

// A node a line, set in by its depth: kind, name, size (and the size before).
static std::string shown(const SizeTree& t, bool compared) {
    static const char* kKinds[] = {"root", "region", "section", "object", "input", "symbol", "fill", "discarded", "load"};
    std::string out = "\n";
    std::function<void(u32, int)> show = [&](u32 n, int depth) {
        const SizeNode& x = t.nodes[n];
        out += std::string(static_cast<size_t>(depth) * 2, ' ') + kKinds[x.kind] + " " + x.name + " " + std::to_string(x.size) + (compared ? " (was " + std::to_string(x.before) + ")" : "") + "\n";
        for (const u32 k : x.kids) show(k, depth + 1);
    };
    show(0, 0);
    return out;
}

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "tests/sizemap";
    SizeTree gnu = read(dir + "/gnu.map"), lld = read(dir + "/lld.map");
    if (failed) return 1;
    size_sort(&gnu, false, false), size_sort(&lld, false, false);
    check("GNU ld's map", shown(gnu, false), R"(
root all 304
  region RAM 260
    section .bss 256
      object a.o 256
        input .bss.buf 256
    section .data 4
      object a.o 4
        input .data.counter 4
  region FLASH 44
    section .text 40
      object a.o 36
        input .text.startup.main 32
        input .text.Reset_Handler 4
      object libhelp.a(b.o) 4
        input .text.helper 4
    load .data (its load copy) 4
  discarded Discarded input sections 1006
    object a.o 1000
      input .rodata.table 1000
    object libhelp.a(b.o) 6
      input .text.unused 6
)");
    check("lld's map", shown(lld, false), R"(
root all 304
  region 0x20000000 260
    section .bss 256
      object a.o 256
        input .bss.buf 256
    section .data 4
      object a.o 4
        input .data.counter 4
  region 0x08000000 44
    section .text 40
      object a.o 36
        input .text.startup.main 32
        input .text.Reset_Handler 4
      object libhelp.a(b.o) 4
        input .text.helper 4
    load .data (its load copy) 4
)");
    std::string regions;
    for (const SizeRegion& r : gnu.regions) regions += r.name + " " + std::to_string(r.used) + " of " + std::to_string(r.length) + "; ";
    check("the memory's regions", regions, "FLASH 44 of 524288; RAM 260 of 131072; ");
    std::string pulled;
    for (const SizeNode& n : gnu.nodes)
        if (!n.why.empty()) pulled += n.name + ": " + n.why + "; ";
    check("why an archive's member is in, said beside its name", pulled.substr(0, pulled.find(';')), "libhelp.a(b.o): a.o (helper)");
    std::string boxes;
    for (const SizeBox& b : size_treemap(gnu, 0, 400, 100, 1)) {
        char at[96];
        std::snprintf(at, sizeof at, " %.0f,%.0f %.0fx%.0f; ", static_cast<double>(b.x), static_cast<double>(b.y), static_cast<double>(b.w), static_cast<double>(b.h));
        boxes += gnu.nodes[b.node].name + at;
    }
    check("the treemap", boxes, "RAM 0,0 342x100; FLASH 342,0 58x100; ");
    size_compare(&gnu, read(dir + "/before.map"));
    size_sort(&gnu, false, true);
    check("against the build before, the most grown first", shown(gnu, true), R"(
root all 304 (was 118)
  region RAM 260 (was 68)
    section .bss 256 (was 64)
      object a.o 256 (was 64)
        input .bss.buf 256 (was 64)
    section .data 4 (was 4)
      object a.o 4 (was 4)
        input .data.counter 4 (was 4)
  region FLASH 44 (was 50)
    section .text 40 (was 46)
      object libhelp.a(b.o) 4 (was 10)
        input .text.helper 4 (was 10)
      object a.o 36 (was 36)
        input .text.startup.main 32 (was 32)
        input .text.Reset_Handler 4 (was 4)
    load .data (its load copy) 4 (was 4)
  discarded Discarded input sections 1006 (was 1038)
    object libhelp.a(b.o) 6 (was 38)
      input .data.extra 0 (was 32)
      input .text.unused 6 (was 6)
    object a.o 1000 (was 1000)
      input .rodata.table 1000 (was 1000)
)");
    if (!failed) std::puts("sizemap: all passed");
    return failed ? 1 : 0;
}
