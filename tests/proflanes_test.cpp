// The Profile tab's lanes and rows (proflanes.hpp): each thread's weight by
// column and the heap over time, read from the samples only for another
// profile or width; and the pane's rows, which end within it however short.
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "proflanes.hpp"
#include "profile.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string joined(const std::vector<u64>& v) {
    std::string out;
    for (const u64 n : v) out += (out.empty() ? "" : " ") + std::to_string(n);
    return out;
}

int main() {
    auto p = std::make_shared<Profile>();
    const Profile::Frame f{"f", "m", {}, 0};
    p->add(std::span(&f, 1), 5, 1, "one", 0.0);
    p->add(std::span(&f, 1), 10, 1, "one", 1.0);
    p->add(std::span(&f, 1), 20, 2, "two", 1.0);
    p->add(std::span(&f, 1), 30, 2, "two", 4.0);
    p->heap = {{0.0, 100}, {2.0, 300}, {4.0, 50}};
    p->finish();
    ProfLanes l;
    check("read the first time", l.update(p, 4) ? "yes" : "no", "yes");
    check("the threads, the heaviest first", joined(l.ids), "2 1");
    check("its weight by column", joined(l.lanes[0]) + " | " + joined(l.lanes[1]), "0 20 0 30 | 5 10 0 0");
    check("each lane's most", joined(l.most), "30 10");
    check("the heap, held until its next point", joined(l.heap) + " of " + std::to_string(l.heap_peak), "100 100 300 300 of 300");
    check("the same again: the samples are not read", l.update(p, 4) ? "yes" : "no", "no");
    check("another width: they are", l.update(p, 2) ? joined(l.lanes[0]) : "no", "20 30");
    auto q = std::make_shared<Profile>();
    q->add(std::span(&f, 1), 5, 1, "one");
    q->finish();
    const std::string read = l.update(q, 2) ? "read " : "no ";
    check("another profile, without times: no lanes", read + std::to_string(l.ids.size() + l.lanes.size() + l.heap.size()), "read 0");

    // Any pane, any number of threads: every row a part has is the pane's.
    std::string past, squeezed;
    for (u32 rows = 0; rows <= 60; ++rows)
        for (u32 above = 3; above <= 4; ++above)
            for (u32 lanes = 0; lanes <= 6; ++lanes)
                for (const bool heap : {false, true}) {
                    const ProfRows r = prof_rows(rows, above, lanes, heap);
                    const std::string at = std::to_string(rows) + "/" + std::to_string(above) + "/" + std::to_string(lanes) + (heap ? "h " : " ");
                    if (r.flame + r.room > std::max(rows, r.flame) || (rows >= 8 && r.crumb >= rows)) past += at;
                    if (rows >= 8 && r.room < 3) squeezed += at;
                }
    check("no part goes past the pane's end", past, "");
    check("the flame graph has three rows or more in the shortest", squeezed, "");
    const ProfRows tall = prof_rows(50, 3, 6, true);
    check("a tall pane: every lane, the heap's, the list's eight rows", std::to_string(tall.lanes) + (tall.heap ? " heap " : " ") + std::to_string(tall.crumb) + " " + std::to_string(tall.flame) + "+" + std::to_string(tall.room), "6 heap 9 10+29");
    const ProfRows shortest = prof_rows(8, 3, 6, false);
    check("a short one: the lanes give up rows to the graph", std::to_string(shortest.lanes) + " " + std::to_string(shortest.flame) + "+" + std::to_string(shortest.room), "1 4+3");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("proflanes: all passed\n");
    return failed ? 1 : 0;
}
