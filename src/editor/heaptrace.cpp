// ESP-IDF's heap tracing, read (heaptrace.hpp).

#include "heaptrace.hpp"

#include <algorithm>
#include <cstdlib>
#include <map>

namespace blit {

namespace {

// The "0x...:0x..." addresses after `at` (to the line's end).
std::vector<u64> addrs(std::string_view l) {
    std::vector<u64> out;
    for (size_t i = 0; i + 2 < l.size();) {
        const size_t x = l.find("0x", i);
        if (x == std::string_view::npos) break;
        char* end = nullptr;
        const std::string s(l.substr(x, 20));
        const u64 v = std::strtoull(s.c_str(), &end, 16);
        if (v) out.push_back(v);
        i = x + static_cast<size_t>(end - s.c_str());
        if (i == x) i = x + 2;
    }
    return out;
}

u64 number_after(std::string_view l, std::string_view key) {
    const size_t at = l.find(key);
    if (at == std::string_view::npos) return 0;
    return std::strtoull(std::string(l.substr(at + key.size(), 24)).c_str(), nullptr, 0);
}

}  // namespace

HeapTrace heap_trace_read(std::string_view text) {
    HeapTrace t;
    const size_t start = text.rfind("====== Heap Trace:");
    if (start == std::string_view::npos) return t;
    t.found = true;
    std::string_view rest = text.substr(start);
    bool summary = false;
    for (size_t at = 0; at < rest.size();) {
        size_t nl = rest.find('\n', at);
        if (nl == std::string_view::npos) nl = rest.size();
        std::string_view l = rest.substr(at, nl - at);
        at = nl + 1;
        while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.remove_suffix(1);
        size_t s = 0;
        while (s < l.size() && l[s] == ' ') ++s;
        const std::string_view w = l.substr(s);
        if (w.starts_with("====== Heap Trace:")) {
            t.records = static_cast<u32>(std::strtoul(std::string(w.substr(18)).c_str(), nullptr, 10));
            t.capacity = static_cast<u32>(number_after(w, "records ("));
        } else if (w.starts_with("====== Heap Trace Summary")) {
            summary = true;
        } else if (w.starts_with("=====")) {
            if (summary) break;
        } else if (summary) {
            if (w.starts_with("Mode: ")) t.mode = std::string(w.substr(6));
            else if (w.find("bytes 'leaked'") != std::string_view::npos) {
                t.leaked_bytes = std::strtoull(std::string(w).c_str(), nullptr, 10);
                t.leaked_allocs = number_after(w, "trace (");
            } else if (w.starts_with("records:")) {
                t.high_water = number_after(w, "capacity, ");
            } else if (w.starts_with("total allocations:")) {
                t.total_allocs = number_after(w, "allocations: ");
            } else if (w.starts_with("total frees:")) {
                t.total_frees = number_after(w, "frees: ");
            } else if (w.find("overflow") != std::string_view::npos || w.find("lost") != std::string_view::npos) {
                t.overflowed = true;
            }
        } else if (w.find(" bytes (@ ") != std::string_view::npos && w.find("allocated") != std::string_view::npos) {
            HeapRecord r;
            r.bytes = std::strtoull(std::string(w).c_str(), nullptr, 10);
            const size_t a = w.find("(@ ");
            r.addr = std::strtoull(std::string(w.substr(a + 3, 20)).c_str(), nullptr, 16);
            if (const size_t comma = w.find(", ", a); comma != std::string_view::npos && comma < w.find(')', a)) r.caps = std::string(w.substr(comma + 2, w.find(')', a) - comma - 2));
            r.cpu = static_cast<int>(number_after(w, "CPU "));
            r.ccount = static_cast<u32>(number_after(w, "ccount "));
            if (const size_t c = w.find("caller "); c != std::string_view::npos) r.callers = addrs(w.substr(c + 7));
            t.list.push_back(std::move(r));
        } else if (w.starts_with("freed by ") && !t.list.empty()) {
            t.list.back().freed = true;
            t.list.back().freed_by = addrs(w.substr(9));
        }
    }
    if (t.capacity && t.records >= t.capacity) t.overflowed = true;
    return t;
}

std::vector<HeapSite> heap_sites(const HeapTrace& t, const std::function<std::string(u64)>& site, const std::function<bool(u64)>& skip) {
    std::map<u64, HeapSite> by;
    for (const HeapRecord& r : t.list) {
        size_t i = 0;
        while (i + 1 < r.callers.size() && skip && skip(r.callers[i])) ++i;
        const u64 a = i < r.callers.size() ? r.callers[i] : 0;
        HeapSite& s = by[a];
        if (!s.allocs) {
            s.addr = a;
            s.where = site ? site(a) : std::string();
            s.chain.assign(r.callers.begin() + static_cast<std::ptrdiff_t>(std::min(i, r.callers.size())), r.callers.end());
        }
        ++s.allocs, s.bytes += r.bytes;
        // (In leaks mode a record is a leak: freed ones are taken out of the
        // list. In all mode, those not marked freed.)
        if (!r.freed) ++s.live, s.live_bytes += r.bytes;
    }
    std::vector<HeapSite> out;
    for (auto& [a, s] : by) out.push_back(std::move(s));
    std::stable_sort(out.begin(), out.end(), [](const HeapSite& x, const HeapSite& y) { return x.live_bytes != y.live_bytes ? x.live_bytes > y.live_bytes : x.bytes > y.bytes; });
    return out;
}

}  // namespace blit
