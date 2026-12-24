// The live heap map's file read (heapfile.hpp).
#include "heapfile.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <utility>

namespace blit {

namespace {

// `n` records from `at` (fewer when the file is shorter).
template <class T>
bool table(int fd, u64 at, size_t n, std::vector<T>* out) {
    out->resize(n);
    size_t have = 0;
    const size_t want = n * sizeof(T);
    while (have < want) {
        const ssize_t k = ::pread(fd, reinterpret_cast<char*>(out->data()) + have, want - have, static_cast<off_t>(at + have));
        if (k <= 0) break;
        have += static_cast<size_t>(k);
    }
    out->resize(have / sizeof(T));
    return have == want;
}

template <size_t N>
std::string text_of(const char (&s)[N]) {
    return std::string(s, strnlen(s, N));
}

bool system_path(std::string_view p) {
    return p.starts_with("/usr/lib") || p.starts_with("/lib") || p.starts_with("/System") || p.starts_with("/usr/include") || p.find("/include/c++/") != std::string_view::npos ||
           p.find("/c++/v1/") != std::string_view::npos || p.find(".sdk/usr/include") != std::string_view::npos || p.find("/libstdc++-v3/") != std::string_view::npos;
}

// glibc: the first arena is the "[heap]" the program break ends; another
// thread's is at a multiple of 64 MB (malloc.c's HEAP_MAX_SIZE), its
// bookkeeping first; a large block has a mapping of its own, and the system
// joins mappings side by side.
constexpr u64 kThreadHeap = 64ull << 20;
constexpr u64 kMainGrew = 1ull << 30;           // (how far past its known end the main heap is looked for: mappings are much further up)
constexpr u32 kGlibcGap = 24, kGlibcHead = 4096;  // (a chunk's own words; the bookkeeping before the first)
// macOS's zones hand out from regions of megabytes that lie side by side,
// most of a new one not used yet, and the nano zone from pieces of 16 KB over
// a reserved 512 MB: an arena is what is in use of them, whole pieces, with
// no further than this from one block to the next.
constexpr u64 kZonePiece = 16384, kNanoApart = 16384, kZoneApart = 256 << 10;

void arenas_of(const HeapRaw& raw, HeapView* v) {
    using Placed = std::pair<u64, u64>;  // (a block's address and size)
    std::vector<Placed> at;
    at.reserve(raw.blocks.size());
    for (const HeapShareBlock& b : raw.blocks) at.emplace_back(b.addr, b.size + b.spare);
    std::ranges::sort(at);
    const auto in = [&](u64 lo, u64 hi) { return std::pair(std::ranges::lower_bound(at, lo, {}, &Placed::first), std::ranges::lower_bound(at, hi, {}, &Placed::first)); };
    int threads = 0;
    for (HeapShareRegion r : raw.regions) {
        if (r.hi <= r.lo) continue;
        const std::string name = text_of(r.name);
        if (name == "[heap]") {  // (it grew since it was last looked at: up to the last block before what comes next)
            u64 next = r.hi + kMainGrew;
            for (const HeapShareRegion& o : raw.regions)
                if (o.lo >= r.hi) next = std::min<u64>(next, o.lo);
            const auto [a, b] = in(r.hi, next);
            if (a != b) r.hi = ((b - 1)->first + (b - 1)->second + kGlibcGap + 4095) / 4096 * 4096;
        }
        const auto [from, to] = in(r.lo, r.hi);
        if (from == to) continue;
        const auto zone = [&, first = from, last = to](const std::string& called, u64 apart) {
            for (auto i = first; i != last;) {
                const u64 lo = i->first / kZonePiece * kZonePiece;
                u64 hi = lo;
                for (; i != last && i->first < hi + apart; ++i) hi = std::max(hi, (i->first + i->second + kZonePiece - 1) / kZonePiece * kZonePiece);
                v->arenas.push_back({.name = called, .lo = std::max<u64>(lo, r.lo), .hi = std::min<u64>(hi, r.hi), .gap = 15});
            }
        };
        if (name == "[heap]") {
            v->arenas.push_back({.name = "Main heap", .lo = r.lo, .hi = r.hi, .gap = kGlibcGap, .head = kGlibcHead});
        } else if (name.starts_with("MALLOC_NANO")) {
            zone("Nano zone", kNanoApart);
        } else if (name.starts_with("MALLOC_LARGE") || name.starts_with("MALLOC_HUGE")) {
            continue;  // (each a block's own)
        } else if (name.starts_with("MALLOC")) {
            const std::string kind = name.size() > 7 ? name.substr(7) : "malloc";
            if (kind == "MEDIUM") v->arenas.push_back({.name = "Medium zone", .lo = r.lo, .hi = r.hi, .gap = 15});  // (its blocks are of up to megabytes themselves)
            else zone(kind == "TINY" ? "Tiny zone" : kind == "SMALL" ? "Small zone" : kind, kZoneApart);
        } else {
            for (u64 lo = (r.lo + kThreadHeap - 1) / kThreadHeap * kThreadHeap; lo < r.hi; lo += kThreadHeap) {
                const u64 hi = std::min<u64>(r.hi, lo + kThreadHeap);
                const auto [a, b] = in(lo, hi);
                // (A thread's first block comes soon after its bookkeeping; a large block's, at the 16 bytes of its header.)
                if (a == b || a->first - lo > kGlibcHead || a->first - lo <= 16) continue;
                v->arenas.push_back({.name = "Thread arena " + std::to_string(++threads), .lo = lo, .hi = hi, .gap = kGlibcGap, .head = kGlibcHead});
            }
        }
    }
}

}  // namespace

namespace {

struct File {
    int fd;
    ~File() {
        if (fd >= 0) ::close(fd);
    }
};
bool head_of(int fd, HeapShareHead* out, std::string* why) {
    std::vector<HeapShareHead> head;
    if (fd < 0) return *why = "there is no such file", false;
    if (!table(fd, 0, 1, &head) || head[0].magic != HEAPSHARE_MAGIC) return *why = "it is not a heap map's file, or has not begun", false;
    *out = head[0];
    return true;
}

}  // namespace

bool heap_file_head(const std::string& path, HeapShareHead* out, std::string* why) {
    const File f{::open(path.c_str(), O_RDONLY | O_CLOEXEC)};
    return head_of(f.fd, out, why);
}

bool heap_file_read(const std::string& path, HeapRaw* out, std::string* why) {
    const File f{::open(path.c_str(), O_RDONLY | O_CLOEXEC)};
    const int fd = f.fd;
    HeapShareHead& h = out->head;
    if (!head_of(fd, &h, why)) return false;
    std::vector<HeapShareHead> head;
    const auto cap = [](u32 n, u32 most) { return std::min(n, most); };
    // (The blocks first: their sites, and those's frames, are there by then.)
    std::vector<HeapShareBlock> all;
    (void)table(fd, HEAPSHARE_AT_BLOCKS, cap(h.blocks, HEAPSHARE_BLOCKS), &all);
    std::erase_if(all, [](const HeapShareBlock& b) { return !b.addr || b.check != heapshare_check(b.addr, b.size, b.spare, b.site, b.born); });
    out->blocks = std::move(all);
    if (table(fd, 0, 1, &head)) h = head[0];
    (void)table(fd, HEAPSHARE_AT_SITES, cap(h.sites, HEAPSHARE_SITES), &out->sites);
    if (table(fd, 0, 1, &head)) h = head[0];
    (void)table(fd, HEAPSHARE_AT_FRAMES, cap(h.frames, HEAPSHARE_FRAMES), &out->frames);
    (void)table(fd, HEAPSHARE_AT_IMAGES, cap(h.images, HEAPSHARE_IMAGES), &out->images);
    for (int tries = 0; tries < 8; ++tries) {  // (the regions are written over as they are)
        const u32 turn = h.regions_turn;
        (void)table(fd, HEAPSHARE_AT_REGIONS, cap(h.regions, HEAPSHARE_REGIONS), &out->regions);
        if (!table(fd, 0, 1, &head)) break;
        h = head[0];
        if (turn % 2 == 0 && h.regions_turn == turn) break;
    }
    return true;
}

std::vector<std::string> heap_files(const std::string& dir) {
    std::vector<std::string> out;
    std::error_code ec;
    for (std::filesystem::directory_iterator i(dir, ec), end; !ec && i != end; i.increment(ec))
        if (i->path().extension() == ".heap") out.push_back(i->path().string());
    std::ranges::sort(out);
    return out;
}

std::string heap_frames_text(const HeapRaw& raw, size_t from) {
    std::string out;
    char at[64];
    for (size_t i = from; i < raw.frames.size(); ++i) {
        const HeapShareFrame& f = raw.frames[i];
        if (f.image >= raw.images.size()) continue;
        const HeapShareImage& m = raw.images[f.image];
        std::snprintf(at, sizeof at, "a %llx %llx ", static_cast<unsigned long long>(f.addr), static_cast<unsigned long long>(m.base));
        out += at + text_of(m.path) + "\t" + text_of(f.name) + "\n";
    }
    return out;
}

size_t heap_holder(const std::vector<HeapPlace>& stack, const std::vector<bool>& system) {
    size_t inner = 0;
    while (inner + 1 < stack.size() && allocator_frame(stack[inner].name)) ++inner;
    for (size_t i = inner; i < stack.size(); ++i)
        if (!system[i] && !stack[i].file.empty()) return i;
    for (size_t i = inner; i < stack.size(); ++i)
        if (!system[i]) return i;
    return inner;
}

HeapView heap_file_view(const HeapRaw& raw, const HeapNames& names) {
    HeapView v;
    const HeapShareHead& h = raw.head;
    v.title = text_of(h.program) + " (process " + std::to_string(h.pid) + ")";
    v.allocator = text_of(h.allocator);
    v.now = h.now, v.most = h.most, v.ended = h.ended != 0;
    v.made = static_cast<i64>(h.made), v.freed = static_cast<i64>(h.freed);
    arenas_of(raw, &v);

    // Each stack's holder: the stacks of one line of the program are one group.
    std::map<std::string, u32, std::less<>> by_key;
    std::vector<u32> group_of(raw.sites.size(), 0);
    std::vector<u64> largest;
    for (size_t s = 0; s < raw.sites.size(); ++s) {
        const HeapShareSite& site = raw.sites[s];
        if (!site.made) continue;
        std::vector<HeapPlace> stack;
        std::vector<bool> system;
        for (u32 d = 0; d < std::min<u32>(site.depth, HEAPSHARE_DEPTH); ++d) {
            if (site.frame[d] >= raw.frames.size()) continue;
            const HeapShareFrame& f = raw.frames[site.frame[d]];
            const bool of_system = f.image < raw.images.size() && system_path(text_of(raw.images[f.image].path));
            if (const auto n = names.find(f.addr); n != names.end() && !n->second.empty()) {
                for (const AllocName& a : n->second) stack.push_back({a.name, a.file, a.line}), system.push_back(of_system || system_path(a.file));
                continue;
            }
            std::string name = text_of(f.name);
            if (name.empty()) {
                char at[64];
                const HeapShareImage* m = f.image < raw.images.size() ? &raw.images[f.image] : nullptr;
                const std::string path = m ? text_of(m->path) : std::string();
                std::snprintf(at, sizeof at, "0x%llx", static_cast<unsigned long long>(m ? f.addr - m->base : f.addr));
                name = (m ? path.substr(path.find_last_of('/') + 1) + "+" : "") + at;
            }
            stack.push_back({std::move(name), {}, 0}), system.push_back(of_system);
        }
        HeapPlace holder;
        holder.name = s == HEAPSHARE_EARLY ? "allocated before the program began (the loader, the libraries)" : s ? "a stack not read yet" : "stacks past the most that are kept";
        if (!stack.empty()) {
            const size_t at = heap_holder(stack, system);
            holder = stack[at];
            // (The program's own frames, past the allocator's.)
            size_t inner = 0;
            while (inner < at && allocator_frame(stack[inner].name)) ++inner;
            stack.erase(stack.begin(), stack.begin() + static_cast<std::ptrdiff_t>(inner));
        }
        const std::string key = holder.name + "\n" + holder.file + ":" + std::to_string(holder.line);
        const auto [i, fresh] = by_key.try_emplace(key, static_cast<u32>(v.groups.size()));
        if (fresh) {
            HeapGroup& made = v.groups.emplace_back();
            made.key = key, made.place = std::move(holder), made.made = made.freed = 0;
            largest.push_back(0);
        }
        HeapGroup& g = v.groups[i->second];
        group_of[s] = i->second;
        g.made += static_cast<i64>(site.made), g.freed += static_cast<i64>(site.freed), ++g.stacks;
        if (g.stack.empty() || site.bytes > largest[i->second]) g.stack = std::move(stack), largest[i->second] = site.bytes;
    }
    v.blocks.reserve(raw.blocks.size());
    for (const HeapShareBlock& b : raw.blocks) v.blocks.push_back({.at = b.addr, .size = b.size + b.spare, .asked = b.size, .group = b.site < group_of.size() ? group_of[b.site] : 0, .born = b.born});
    heap_arrange(&v);
    if (h.missed) v.note = std::to_string(h.missed) + " blocks past the " + std::to_string(HEAPSHARE_BLOCKS) + " kept are not on the map";
    return v;
}

}  // namespace blit
