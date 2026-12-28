#pragma once
// What a trace says of a GPU's memory, one record whoever wrote the trace:
// each allocation and each free, each copy between a GPU and the host, and
// which tracks a GPU's work is on. The readers (tracereaders.hpp: AMD's
// rocprofv3 as CSV files and as a database, NVIDIA's Nsight Systems,
// PyTorch's profiler on either) fill it in; what is made of it
// (gpumemory.hpp: peaks, holes and leaks; gpucopies.hpp: copies that could
// overlap with work) asks nothing about where it came from.
//
// Times are as the reader gave them to the index: TraceIndex::start() is
// taken from them once it is finished. Header only.
#include <algorithm>
#include <map>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "traceindex.hpp"

namespace blit {

struct GpuUse {
    // Memory of one kind in one place, held by one process.
    struct Pool {
        std::string process;     // "Process 4242", as the timeline names it
        std::string place;       // "GPU 0", "Host"
        std::string kind;        // "Device", "Pinned", ... ("": the trace does not say)
        bool addressed = false;  // its events say where each block is
        i32 parent = -1;         // its counter's track goes under this one,
        u32 order = 0;           // in this place
        std::string words() const { return place + (kind.empty() || kind == "Device" ? std::string() : " " + kind); }
    };
    struct Event {
        u64 t = 0, address = 0, bytes = 0;
        u64 corr = 0;      // the call's that made it, as the index has it (0: not known)
        u32 pool = 0;
        i32 track = -1;    // the thread it was on, where that is what is known
        u32 name = 0;      // a name the trace gives it (the index's), 0 none
        bool free = false;
        i64 pair = -1;     // an allocation's free, a free's allocation (settle(); -1: none)
        bool nowhere = false;  // an allocation the trace says is at address 0: one that failed, where it says others' addresses
    };
    enum class Way : u8 { kIn, kOut };  // to the GPU, from it
    struct Copy {
        u64 t0 = 0, t1 = 0, bytes = 0, corr = 0;
        u32 device = 0, track = 0;
        Way way = Way::kIn;
        bool pageable = false;  // the host's side of it is memory the driver has to copy first
        i64 queue = -1;         // the stream it was put in, -1 not known
    };
    // A track of a GPU's kernels. (cat: only its spans of this category are kernels, 0 all.)
    struct Queue {
        u32 track = 0, device = 0, cat = 0;
        i64 queue = -1;  // the stream, as Copy::queue
    };

    std::vector<Pool> pools;
    std::vector<Event> events;  // by time, once settled
    std::vector<std::string> devices;  // "GPU 0", its process before it where there are several
    std::vector<Copy> copies;
    std::vector<Queue> queues;
    std::map<u32, u32> markers;  // a thread's track: that of its markers (ROCTx, NVTX), where they have one
    u64 unknown_frees = 0;       // of what was allocated before the trace began
    std::vector<Event> failed;   // allocations that got no memory, by time, once settled

    u32 pool(const std::string& process, const std::string& place, const std::string& kind, i32 parent, u32 order) {
        const auto [it, first] = pool_ids_.try_emplace({process, place, kind}, static_cast<u32>(pools.size()));
        if (first) pools.push_back({process, place, kind, false, parent, order});
        return it->second;
    }
    u32 device(const std::string& name) {
        const auto [it, first] = device_ids_.try_emplace(name, static_cast<u32>(devices.size()));
        if (first) devices.push_back(name);
        return it->second;
    }
    void queue(u32 track, u32 device, u32 cat = 0, i64 number = -1) {
        if (queue_ids_.try_emplace(track, 0).second) queues.push_back({track, device, cat, number});
    }

    // The events by time, each free joined to what it frees: the block at its
    // address in its process, whatever pool the free itself was said to be of
    // (AMD's say none). A block that a later one took the place of was freed
    // unseen, then. What each pool held after each event goes on a counter
    // track of its own, in MiB.
    void settle(TraceIndex* out) {
        std::ranges::stable_sort(events, {}, &Event::t);
        std::map<std::pair<std::string_view, u64>, size_t> live;
        std::vector<Event> kept;
        kept.reserve(events.size());
        const bool addresses = std::ranges::any_of(events, [](const Event& e) { return e.address != 0; });
        for (Event e : events) {
            if (e.nowhere && addresses) {
                failed.push_back(e);
                continue;
            }
            const std::pair key{std::string_view(pools[e.pool].process), e.address};
            if (!e.address) {  // (all that is known is how much)
                if (e.bytes) kept.push_back(e);
                continue;
            }
            const auto it = live.find(key);
            if (e.free) {
                if (it == live.end()) {
                    ++unknown_frees;
                    continue;
                }
                Event& of = kept[it->second];
                e.pool = of.pool, e.bytes = of.bytes, e.pair = static_cast<i64>(it->second);
                of.pair = static_cast<i64>(kept.size());
                live.erase(it);
            } else {
                if (it != live.end()) {
                    Event& of = kept[it->second];
                    of.pair = static_cast<i64>(kept.size());
                    kept.push_back({e.t, of.address, of.bytes, 0, of.pool, -1, 0, true, static_cast<i64>(it->second)});
                }
                pools[e.pool].addressed = true;
                live[key] = kept.size();
            }
            kept.push_back(e);
        }
        events = std::move(kept);
        std::vector<i64> held(pools.size()), lane(pools.size(), -1);
        for (const Event& e : events) {
            const Pool& p = pools[e.pool];
            if (lane[e.pool] < 0) lane[e.pool] = out->track(p.words() + " memory in use (MiB)", p.parent, TraceKind::kCounter, p.order);
            held[e.pool] = std::max<i64>(0, held[e.pool] + (e.free ? -static_cast<i64>(e.bytes) : static_cast<i64>(e.bytes)));
            out->counter(static_cast<u32>(lane[e.pool]), e.t, static_cast<double>(held[e.pool]) / 1048576.0);
        }
    }

    // A copy's direction, from what the trace calls it
    // ("MEMORY_COPY_HOST_TO_DEVICE", "Host-to-Device", "Memcpy HtoD (Pageable
    // -> Device)"); false: not one between a GPU and the host.
    static bool way_of(std::string_view name, Way* way) {
        std::string s;
        for (const char c : name) {
            const char low = c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
            if (low >= 'a' && low <= 'z') s += low;
        }
        for (const char* const w : {"hosttodevice", "htod"})
            if (s.find(w) != std::string::npos) return *way = Way::kIn, true;
        for (const char* const w : {"devicetohost", "dtoh"})
            if (s.find(w) != std::string::npos) return *way = Way::kOut, true;
        return false;
    }

private:
    std::map<std::tuple<std::string, std::string, std::string>, u32> pool_ids_;
    std::map<std::string, u32> device_ids_;
    std::map<u32, u32> queue_ids_;
};

}  // namespace blit
