// The size view's reader (sizemap.hpp), for tests/drive/sizes.py: a map
// (and its ELF) read, the tree printed a node a line, indented by its
// depth: kind, name, size (and its size before, compared with a second map).
//   blit_sizemap_test MAP [ELF] [--before MAP2] [--treemap W H]
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <sstream>

#include "elf.hpp"
#include "sizemap.hpp"

using namespace blit;

static std::string slurp(const char* p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

static bool read(const char* map, const char* elf_path, SizeTree* t) {
    std::string why;
    std::shared_ptr<const Elf> elf;
    if (elf_path) elf = Elf::read_file(elf_path, &why);
    const bool ok = map[0] ? size_from_map(slurp(map), elf.get(), t, &why) : elf && size_from_elf(*elf, t, &why);
    if (!ok) std::printf("no: %s\n", why.c_str());
    return ok;
}

int main(int argc, char** argv) {
    const char* map = argc > 1 ? argv[1] : "";
    const char* elf = nullptr;
    const char* before = nullptr;
    int tw = 0, th = 0;
    for (int i = 2; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--before") && i + 1 < argc) before = argv[++i];
        else if (!std::strcmp(argv[i], "--treemap") && i + 2 < argc) tw = std::atoi(argv[++i]), th = std::atoi(argv[++i]);
        else elf = argv[i];
    }
    SizeTree t;
    if (!read(map, elf, &t)) return 1;
    if (before) {
        SizeTree b;
        if (!read(before, nullptr, &b)) return 1;
        size_compare(&t, b);
    }
    size_sort(&t, false, before != nullptr);
    static const char* kKinds[] = {"root", "region", "section", "object", "input", "symbol", "fill", "discarded", "load"};
    std::printf("from %s\n", t.from.c_str());
    for (const SizeRegion& r : t.regions) std::printf("region %s 0x%llx 0x%llx used %llu\n", r.name.c_str(), (unsigned long long)r.origin, (unsigned long long)r.length, (unsigned long long)r.used);
    std::function<void(u32, int)> show = [&](u32 n, int depth) {
        const SizeNode& x = t.nodes[n];
        std::printf("%*s%s %s %llu", depth * 2, "", kKinds[x.kind], x.name.c_str(), (unsigned long long)x.size);
        if (before) std::printf(" (was %lld)", (long long)x.before);
        if (!x.why.empty()) std::printf(" [%s]", x.why.c_str());
        std::printf("\n");
        for (const u32 k : x.kids) show(k, depth + 1);
    };
    show(0, 0);
    if (tw > 0) {
        for (const SizeBox& b : size_treemap(t, 0, static_cast<float>(tw), static_cast<float>(th), 2))
            std::printf("box %d %s %.0f %.0f %.0f %.0f\n", b.level, t.nodes[b.node].name.c_str(), b.x, b.y, b.w, b.h);
    }
}
