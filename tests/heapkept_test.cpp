// A heap's map kept as a file and read again, whole, cut short, damaged or a
// newer blit's; and two maps compared by holder (src/editor/heapkept.hpp).
#include <cstddef>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "heapkept.hpp"
#include "heapmap.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

struct Holder {
    std::string name;
    u32 line = 0;
    u64 blocks = 0, size = 0;
    bool grows = false;
};

// A heap in which these hold blocks, one after another from 0x10000 on.
static HeapView heap(const std::vector<Holder>& holders) {
    HeapView v;
    v.title = "leaky (process 12)", v.allocator = "glibc malloc", v.now = 4000, v.made = 90, v.freed = 7, v.ended = true;
    u64 at = 0x10000;
    for (const Holder& h : holders) {
        HeapGroup g;
        g.place = {h.name, h.line ? "/w/leaky.c" : "", h.line};
        g.key = h.name + "\n" + g.place.file + ":" + std::to_string(h.line);
        g.stack = {g.place, {"main", "/w/leaky.c", 90}};
        g.stacks = 1, g.made = static_cast<i64>(h.blocks) + 1, g.freed = 1, g.trend = "\xE2\x96\x81\xE2\x96\x88";
        g.growth = {h.grows, h.grows ? static_cast<i64>(h.blocks * h.size) : -8, h.grows ? static_cast<i64>(h.blocks) : -1, 3000};
        for (u64 i = 0; i < h.blocks; ++i, at += h.size + 32) v.blocks.push_back({.at = at, .size = h.size + 8, .asked = h.size, .group = static_cast<u32>(v.groups.size()), .born = i});
        v.groups.push_back(std::move(g));
    }
    v.arenas.push_back({.name = "Main heap", .lo = 0x10000, .hi = at + 4096, .gap = 24, .head = 4096});
    v.blocks.push_back({.at = 0x7f0000000010, .size = 200000, .group = 0});  // (one with memory of its own)
    heap_arrange(&v);
    return v;
}

// All a view says.
static std::string told(const HeapView& v) {
    std::string s = heap_kept_log(v, 100);
    for (const HeapArena& a : v.arenas) s += heap_arena_words(a) + "\n";
    for (const HeapBlock& b : v.blocks) s += std::to_string(b.at) + "+" + std::to_string(b.size) + " " + std::to_string(b.asked) + " " + std::to_string(b.group) + " " + std::to_string(b.born) + "\n";
    for (const HeapGroup& g : v.groups) {
        s += g.key + " " + std::to_string(g.stacks) + " " + std::to_string(g.growth.grows) + " " + std::to_string(g.growth.bytes) + " " + std::to_string(g.growth.count) + " " + std::to_string(g.growth.ms);
        for (const HeapPlace& p : g.stack) s += " " + p.name + " " + p.file + ":" + std::to_string(p.line);
        s += "\n";
    }
    return s + std::to_string(v.now) + " " + std::to_string(v.per_ms) + " " + std::to_string(v.most) + " " + std::to_string(v.least_free) + " " + std::to_string(v.ended) + std::to_string(v.broken) + "\n";
}

static std::string read_as(const std::string& text) {
    HeapKeptMap m;
    std::string why;
    return heap_kept_read(text, &m, &why) ? "read" : why;
}

static void kept() {
    HeapKeptMap m{.view = heap({{"open_session", 13, 40, 88, true}, {"load_message", 9, 20, 1000}, {"leaky+0x1234", 0, 1, 16}}), .command = "./leaky 'a b'", .dir = "/w", .started = 1767225600, .how = "exit status 3"};
    m.view.note = "2 blocks past the most kept are not on the map";
    const std::string text = heap_kept_text(m);
    HeapKeptMap back;
    std::string why;
    check("read again", std::to_string(heap_kept_read(text, &back, &why)) + why, "1");
    check("the same map", told(back.view), told(m.view));
    check("and the run it is of", back.command + "|" + back.dir + "|" + std::to_string(back.started) + "|" + back.how, "./leaky 'a b'|/w|1767225600|exit status 3");
    HeapKeptMap none;
    check("one of nothing", std::to_string(heap_kept_read(heap_kept_text({}), &none, &why)) + " " + std::to_string(none.view.blocks.size()), "1 0");

    check("no such file's text", read_as("hello\n"), "it is not a heap map blit kept");
    check("nor an empty one's", read_as(""), "it is not a heap map blit kept");
    std::string newer = text;
    newer[14] = '9';
    check("a later form", read_as(newer), "a newer blit wrote it (its form is 9, this blit reads up to 1)");
    size_t bad = 0;
    for (size_t n = 0; n < text.size(); ++n) bad += read_as(text.substr(0, n)) != "read";
    check("cut short anywhere", std::to_string(bad), std::to_string(text.size()));
    check("with its middle gone", read_as(text.substr(0, text.size() / 2) + "end\n"), "it is damaged");
    // (Any byte wrong: refused, or a map that is sound all the same. The sanitizers' runs say if it is not.)
    for (size_t n = 16; n < text.size(); ++n)
        for (const char c : {'\0', '\x7f', '\xff'}) {
            std::string t = text;
            t[n] = c;
            HeapKeptMap x;
            if (!heap_kept_read(t, &x, &why)) continue;
            size_t held = 0;
            for (const HeapArena& a : x.view.arenas) held += a.first + a.count <= x.view.blocks.size() && a.hi > a.lo ? a.count : 0;
            if (held != x.view.blocks.size()) check("byte " + std::to_string(n) + " wrong: every block in an arena", std::to_string(held), std::to_string(x.view.blocks.size()));
        }
}

static std::string rows(const HeapDiff& d) {
    std::string s;
    for (const HeapChange& c : d.rows) s += (s.empty() ? "" : " | ") + c.place.name + " " + std::to_string(c.bytes_was) + ">" + std::to_string(c.bytes) + " " + std::to_string(c.count_was) + ">" + std::to_string(c.count) + (number_changed(c.verdict) ? c.verdict == NumberVerdict::kWorse ? " more" : " less" : "");
    return s;
}

static void compared() {
    const HeapView small = heap({{"load_message", 9, 20, 1000}, {"open_session", 13, 10, 88}, {"parse", 30, 5, 100}});
    const HeapView leaks = heap({{"load_message", 9, 20, 1000}, {"open_session", 13, 400, 88}, {"parse", 30, 2, 100}});
    check("the leak's holder first", rows(heap_diff(small, leaks)), "open_session 880>35200 10>400 more | parse 500>200 5>2 less | load_message 220000>220000 21>21");
    check("and where it was fixed", rows(heap_diff(leaks, small)), "open_session 35200>880 400>10 less | parse 200>500 2>5 more | load_message 220000>220000 21>21");
    check("what it came to", heap_diff_sum(heap_diff(small, leaks)) + " / " + heap_diff_sum(heap_diff(leaks, small)) + " / " + heap_diff_sum(heap_diff(small, small)),
          "In all: +33.2 KB, +387 blocks / In all: -33.2 KB, -387 blocks / In all: as much, 216.2 KB in 36 blocks");
    // One that leaks is first also where another has more by more, or both runs leaked as much.
    const HeapView loads = heap({{"load_message", 9, 90, 1000}, {"open_session", 13, 400, 88, true}, {"parse", 30, 5, 100}});
    check("one that keeps growing is before a larger one that does not", rows(heap_diff(small, loads)).substr(0, 27), "open_session 880>35200 10>4");
    check("in both runs", rows(heap_diff(loads, loads)).substr(0, 24), "open_session 35200>35200");
    // Who is in one alone; and a function whose line moved.
    const HeapView other = heap({{"load_message", 9, 20, 1000}, {"open_session", 15, 12, 88}, {"index", 50, 1, 64}});
    const HeapDiff d = heap_diff(small, other);
    check("new, gone and moved", rows(d), "parse 500>0 5>0 less | open_session 880>1056 10>12 more | index 0>64 0>1 more | load_message 220000>220000 21>21");
    check("its line before", heap_diff_words(d.rows[1]), "      +176 B     880 B    1.0 KB         +2        10        12   open_session  leaky.c:15 (line 13 before)");
    check("under its columns", heap_diff_columns(), "       bytes    before       now     blocks    before       now   held by");
}

int main() {
    kept();
    compared();
    if (failed) std::printf("%d failed\n", failed);
    return failed ? 1 : 0;
}
