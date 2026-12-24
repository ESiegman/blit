// Which memory node allocations land on (src/editor/memplace.hpp): what the
// sampler writes of a machine of two nodes read, by the line that allocated;
// moves; the page; a machine of one node; and where the kernel does not say.
// (What writes it, with a kernel's answers made up: tests/alloc_places.c.)
#include "memplace.hpp"

#include <cerrno>
#include <cstdio>
#include <string>

#include "profile.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, bool ok, const std::string& got = {}) {
    if (ok) return;
    std::printf("FAIL: %s\n    got %s\n", what.c_str(), got.c_str());
    ++failed;
}
static bool has(const std::string& s, const std::string& p) { return s.find(p) != std::string::npos; }

static const std::string kMachine = "blit: node 1 1048576 8-15 ; 21 10\nblit: node 0 1048576 0-7 ; 10 21\nblit: balancing 1\nblit: status 0\n";

int main() {
    // Two blocks of one line, of 64 pages looked at each: the first all on
    // node 0, where its thread ran, and half of it moved later; the second
    // touched half, by a thread of node 0, on node 1. And a string's, whose
    // allocator's frames are not where it is from.
    const std::string log =
        "blit-alloc 1\nrate 65536\ntotal 3221225472 12\n"
        "s 1048576 1048576 1 10 20\n"
        "s 1048576 1048576 0 10 20\n"
        "s 65536 100 0 30 40\n"
        "a 10 0 /p/app\t_Znwm\na 20 0 /p/app\t\na 30 0 /usr/lib/libstdc++.so.6\t_ZNSs\na 40 0 /p/app\t\n"
        "place 4096 20 1500 0\n"
        "n 0 0 64 0 0 0:64\n"
        "n 1 0 64 32 0 1:32\n"
        "n 2 1 1 0 0 1:1\n"
        "m 0 700 0 1 20\nm 0 710 0 1 12\nm 0 1200 1 0 8\n";
    const std::unordered_map<u64, AllocName> names = {
        {0x10, {"operator new(unsigned long)", "app", "", 0}},
        {0x20, {"load(int)", "app", "/p/load.cpp", 12}},
        {0x30, {"std::string::_M_create(unsigned long&)", "libstdc++.so.6", "/usr/include/c++/16/bits/basic_string.tcc", 144}},
        {0x40, {"name_of()", "app", "/p/names.cpp", 7}},
    };
    const MemPlaces m = mem_places(kMachine + log, names);
    check("read", m.error.empty() && m.sites.size() == 2 && m.blocks.size() == 3 && m.seconds == 1.5 && m.balancing, m.error);
    if (m.sites.size() == 2) {
        const MemPlaceSite& s = m.sites[0];
        check("the line that allocated it, outside the allocator", s.function == "load(int)" && s.file == "/p/load.cpp" && s.line == 12 && s.blocks == 2, s.function);
        check("where it landed", s.landed.size() == 2 && s.landed.at(0) == 1048576 && s.landed.at(1) == 524288 && s.untouched == 524288, std::to_string(s.untouched));
        check("not where its thread was", s.away == 524288);
        check("the program's own line, past a library's", m.sites[1].file == "/p/names.cpp", m.sites[1].file);
    }
    check("moves of a site at one time are one", m.moves.size() == 2 && m.moves[0].at == 0.7 && m.moves[0].bytes == 524288 && m.moves[1].to == 0, std::to_string(m.moves.size()));
    check("where it was at the end", m.blocks[0].now.at(0) == 40 && m.blocks[0].now.at(1) == 24 && m.blocks[0].held && !m.blocks[1].held);
    const std::string said = mem_place_said(m);
    check("in a line", has(said, "1.56 MB landed: 64% on node 0, 36% on node 1") || has(said, "1.56 MB landed: 64% node 0, 36% node 1"), said);
    const std::string md = mem_place_markdown(m, "app");
    check("the page: the machine's nodes in order", has(md, "| 0 | 0-7 | 1 GB | 10 21 | 1 MB |\n| 1 | 8-15 | 1 GB | 21 10 | 576 KB |"), md);
    check("the page: by the line", has(md, "| `load(int)` [load\\.cpp:12](/p/load.cpp#L12) | 2 | 2 MB | 67% node 0, 33% node 1 | 33% | 25% |"), md);
    check("the page: the moves", has(md, "| 0.7 s | `load(int)` [load\\.cpp:12](/p/load.cpp#L12) | 0 | 1 | 512 KB |") && has(md, "`kernel.numa_balancing` is on"), md);
    check("the page: the largest blocks", has(md, "| 1 MB | `load(int)` [load\\.cpp:12](/p/load.cpp#L12) | 0 | node 0 | 62% node 0, 38% node 1 |"), md);

    const MemPlaces one = mem_places("blit: node 0 1048576 0-3 ; 10\nblit: balancing \nblit: status 0\nblit-alloc 1\nrate 1\ntotal 5000 1\ns 5000 5000 1 20\nplace 4096 20 10 0\nn 0 0 2 0 0 0:2\n", names);
    check("a machine of one node", has(mem_place_said(one), "(the machine has only that one)") && has(mem_place_markdown(one, "app"), "No page was seen on another node"), mem_place_said(one));

    check("a kernel without nodes", has(mem_places(kMachine + "blit-alloc 1\nrate 1\ntotal 1 1\ns 1 1 1 20\nplace 4096 20 10 38\n", names).error, ENOSYS == 38 ? "without memory nodes" : "node"));
    check("a refusal", has(mem_places(kMachine + "blit-alloc 1\nrate 1\ntotal 1 1\ns 1 1 1 20\nplace 4096 20 10 1\n", names).error, "move_pages: error 1"));
    check("a sampler that cannot ask", has(mem_places("blit-alloc 1\nrate 1\ntotal 1 1\ns 1 1 1 20\n", names).error, "does not say which node"));
    check("nothing written", has(mem_places("blit: status 127\nblit: err app: not found\n", {}).error, "app: not found"));
    const std::string s = mem_place_script("/tmp/a b.so", "'./my app'", "--n 5", {"A=b c"}, 20);
    check("the script", has(s, "env 'A=b c' 'LD_PRELOAD=/tmp/a b.so' \"BLIT_ALLOC_OUT=$f\" BLIT_ALLOC_PLACE_MS=20 './my app' --n 5 >/dev/null"), s);
    if (!failed) std::printf("memplace: ok\n");
    return failed ? 1 : 0;
}
