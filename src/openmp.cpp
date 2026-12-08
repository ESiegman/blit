#include "openmp.hpp"

#include <algorithm>
#include <cstdio>
#include <map>

namespace blit {

namespace {


std::string_view base_name(std::string_view path) {
    const size_t slash = path.find_last_of('/');
    return slash == std::string_view::npos ? path : path.substr(slash + 1);
}

// The OpenMP runtime a module is ("" none): libgomp.so.1, libomp.so(.5),
// libiomp5.so; a Mac's libomp.dylib.
std::string runtime_of(std::string_view module) {
    const std::string_view b = base_name(module);
    if (b.starts_with("libgomp")) return "libgomp";
    if (b.starts_with("libiomp")) return "libiomp5";
    if (b.starts_with("libomp.") || b == "libomp") return "libomp";
    return {};
}

// A runtime function by its name, where the module is not known.
bool runtime_name(std::string_view n) {
    return n.starts_with("gomp_") || n.starts_with("GOMP_") || n.starts_with("__kmp") || n.starts_with("__kmpc") || n.starts_with("kmp_") || n.starts_with("omp_") ||
           n.starts_with("_INTERNAL") /* (libomp's file-local functions) */;
}

// The kernel, libc's waiting (futex, sched_yield): under the runtime, its.
bool below_runtime(const ProfileFunc& f) {
    const std::string_view m = base_name(f.module);
    return m.starts_with("[kernel") || m.starts_with("libc.") || m.starts_with("libc-") || m.starts_with("libpthread") || f.name == "sched_yield" || f.name == "syscall" ||
           f.name.starts_with("__futex") || f.name.starts_with("futex_");
}

// A parallel region's outlined function: GCC's NAME._omp_fn.N, Clang's
// .omp_outlined. (NAME.omp_outlined, __omp_outlined__N, with _debug__).
bool outlined(std::string_view n) {
    return n.find("._omp_fn.") != std::string_view::npos || n.find(".omp_outlined") != std::string_view::npos || n.find("__omp_outlined__") != std::string_view::npos ||
           n.find("omp_outlined_debug") != std::string_view::npos;
}

std::string amount(u64 w, const std::string& unit) {
    char b[48];
    if (w == 0) return "0";
    if (unit == "ns") {
        const double s = static_cast<double>(w) / 1e9;
        if (s >= 1) std::snprintf(b, sizeof b, "%.2f s", s);
        else if (s >= 1e-3) std::snprintf(b, sizeof b, "%.1f ms", s * 1e3);
        else std::snprintf(b, sizeof b, "%.0f us", s * 1e6);
        return b;
    }
    std::snprintf(b, sizeof b, "%llu %s", static_cast<unsigned long long>(w), unit.empty() ? "samples" : unit.c_str());
    return b;
}

std::string pct(u64 part, u64 whole) {
    char b[16];
    std::snprintf(b, sizeof b, "%.0f%%", whole ? 100.0 * static_cast<double>(part) / static_cast<double>(whole) : 0.0);
    return b;
}

std::string bar(u64 w, u64 most, int width, const char* ch) {
    const int n = most ? static_cast<int>((static_cast<double>(w) * width + most / 2) / static_cast<double>(most)) : 0;
    std::string out;
    for (int i = 0; i < n; ++i) out += ch;
    if (n == 0 && w) out += "\xE2\x96\x8F";  // (a sliver: some, too little for a cell)
    return out;
}

std::string pad(std::string s, size_t n) {
    // (Display width: the bars' characters are three bytes, one cell.)
    size_t cells = 0;
    for (unsigned char c : s) cells += (c & 0xC0) != 0x80;
    while (cells++ < n) s += ' ';
    return s;
}

}  // namespace

double OmpRegion::imbalance() const {
    if (threads.size() < 2) return 0;
    u64 most = 0, sum = 0;
    for (const OmpThread& t : threads) most = std::max(most, t.work), sum += t.work;
    if (!most) return 0;
    const double mean = static_cast<double>(sum) / static_cast<double>(threads.size());
    return (static_cast<double>(most) - mean) / static_cast<double>(most);
}

OmpReport openmp_report(const Profile& p) {
    OmpReport r;
    // (Each function: a runtime's, an outlined region's, neither.)
    std::vector<u8> kind(p.funcs.size(), 0);  // 1 runtime, 2 region, 3 below the runtime
    std::map<std::string, u64> runtimes;
    bool regions = false;
    for (size_t i = 0; i < p.funcs.size(); ++i) {
        const ProfileFunc& f = p.funcs[i];
        const std::string rt = runtime_of(f.module);
        if (outlined(f.name)) kind[i] = 2, regions = true;
        else if (!rt.empty() || (f.module.empty() && runtime_name(f.name))) kind[i] = 1, runtimes[rt.empty() ? "libgomp" : rt] += f.self + 1;
        else if (below_runtime(f)) kind[i] = 3;
    }
    if (runtimes.empty() && !regions) return r;
    r.runtime = runtimes.empty() ? std::string("OpenMP")
                                 : std::max_element(runtimes.begin(), runtimes.end(), [](const auto& a, const auto& b) { return a.second < b.second; })->first;

    std::map<u32, size_t> region_of_func;  // funcs' index -> regions
    std::map<u64, size_t> thread_at;       // a thread's number -> threads
    std::map<u64, i64> last_region;        // a thread's number -> the region it was last in
    std::vector<std::map<u64, OmpThread>> per;  // each region's threads
    auto thread = [&](u64 id) -> OmpThread& {
        auto [it, fresh] = thread_at.try_emplace(id, r.threads.size());
        if (fresh) {
            OmpThread t;
            t.id = id;
            for (const ProfileThread& pt : p.by_thread)
                if (pt.id == id) t.name = pt.name;
            r.threads.push_back(t);
        }
        return r.threads[it->second];
    };
    auto region = [&](u32 func) -> size_t {
        auto [it, fresh] = region_of_func.try_emplace(func, r.regions.size());
        if (fresh) {
            OmpRegion g;
            g.name = p.funcs[func].name;
            g.file = p.funcs[func].file;
            g.line = p.funcs[func].line;
            r.regions.push_back(g);
            per.emplace_back();
        }
        return it->second;
    };

    for (const Profile::Sample& s : p.timeline) {
        r.total += s.w;
        // (From the innermost frame out: where the sample was, then the
        // innermost region above it.)
        bool in_runtime = false, decided = false;
        i64 reg = -1;
        for (u32 n = s.leaf; n != 0; n = p.nodes[n].parent) {
            const u8 k = kind[p.nodes[n].func];
            if (!decided) {
                if (k == 3) continue;  // (the kernel, futex: what's above says whose)
                in_runtime = k == 1;
                decided = true;
            }
            if (k == 2) {
                reg = static_cast<i64>(region(p.nodes[n].func));
                break;
            }
        }
        OmpThread& t = thread(s.thread);
        if (reg >= 0) last_region[s.thread] = reg;
        else if (in_runtime) {
            const auto l = last_region.find(s.thread);
            if (l != last_region.end()) reg = l->second;
        }
        if (reg < 0) {
            if (in_runtime) r.pool_wait += s.w, t.wait += s.w;
            else r.serial += s.w;
            continue;
        }
        OmpRegion& g = r.regions[static_cast<size_t>(reg)];
        OmpThread& rt = per[static_cast<size_t>(reg)].try_emplace(s.thread, OmpThread{s.thread, t.name, 0, 0}).first->second;
        if (in_runtime) g.wait += s.w, rt.wait += s.w, t.wait += s.w;
        else g.work += s.w, rt.work += s.w, t.work += s.w;
    }
    for (size_t i = 0; i < r.regions.size(); ++i)
        for (auto& [id, t] : per[i]) r.regions[i].threads.push_back(t);
    std::ranges::stable_sort(r.regions, [](const OmpRegion& a, const OmpRegion& b) { return a.work + a.wait > b.work + b.wait; });
    std::ranges::sort(r.threads, [](const OmpThread& a, const OmpThread& b) { return a.id < b.id; });
    return r;
}

std::string openmp_summary(const OmpReport& r) {
    if (r.runtime.empty()) return "No OpenMP in this profile";
    std::string out = std::to_string(r.regions.size()) + (r.regions.size() == 1 ? " OpenMP region" : " OpenMP regions") + " on " + std::to_string(r.threads.size()) +
                      (r.threads.size() == 1 ? " thread" : " threads");
    if (!r.regions.empty()) {
        const OmpRegion& g = r.regions[0];
        char b[64];
        std::snprintf(b, sizeof b, "%.0f%% imbalanced, ", g.imbalance() * 100);
        out += "; " + g.name + " " + b + pct(g.wait, g.work + g.wait) + " waiting";
    }
    return out;
}

std::string openmp_text(const OmpReport& r, const Profile& p) {
    if (r.runtime.empty()) return "No OpenMP in this profile: no parallel region's function (GCC's NAME._omp_fn.N, Clang's .omp_outlined.) and no OpenMP runtime.\n";
    const std::string& u = p.unit;
    std::string out = std::string(base_name(p.program)) + ": OpenMP (" + r.runtime + "), " + std::to_string(r.threads.size()) + " threads, " + std::to_string(r.regions.size()) +
                      (r.regions.size() == 1 ? " parallel region" : " parallel regions") + (p.backend.empty() ? std::string() : " (" + p.backend + ")") + "\n\n";
    out += pad("Region", 34) + pad("time", 11) + pad("work", 11) + pad("waiting", 15) + pad("imbalance", 11) + "threads\n";
    for (const OmpRegion& g : r.regions) {
        char imb[16];
        std::snprintf(imb, sizeof imb, "%.0f%%", g.imbalance() * 100);
        std::string where = g.file.empty() ? std::string() : "  " + std::string(base_name(g.file)) + (g.line ? ":" + std::to_string(g.line) : std::string());
        out += pad(g.name, 34) + pad(amount(g.work + g.wait, u), 11) + pad(amount(g.work, u), 11) + pad(amount(g.wait, u) + " " + pct(g.wait, g.work + g.wait), 15) + pad(imb, 11) +
               std::to_string(g.threads.size()) + where + "\n";
    }
    out += "\nOutside the regions: " + amount(r.serial, u) + " (" + pct(r.serial, r.total) + " of the profile), the serial part";
    if (r.pool_wait) out += "; " + amount(r.pool_wait, u) + " in the runtime before a thread's first region";
    out += "\n";
    for (const OmpRegion& g : r.regions) {
        u64 most = 0;
        for (const OmpThread& t : g.threads) most = std::max(most, t.work + t.wait);
        out += "\n" + g.name + ": each thread's work (\xE2\x96\x88) and waiting (\xE2\x96\x91)\n";
        for (const OmpThread& t : g.threads) {
            const std::string label = std::to_string(t.id) + (t.name.empty() ? std::string() : " " + t.name);
            out += "  " + pad(label.substr(0, 22), 23) + pad(bar(t.work, most, 40, "\xE2\x96\x88") + bar(t.wait, most, 40, "\xE2\x96\x91"), 42) + amount(t.work, u) + " + " +
                   amount(t.wait, u) + "\n";
        }
    }
    out += "\nWork: samples in the region's own code and what it called. Waiting: samples in the OpenMP runtime, spinning at a barrier\n"
           "or a lock, or its own work, counted to the region the thread was last in. A CPU profile sees a thread only while it\n"
           "runs: one asleep at a barrier (OMP_WAIT_POLICY=passive, or once its spin has run out) is not counted. Imbalance:\n"
           "(most - mean) / most of the threads' work; 0% is an even share.\n";
    return out;
}

}  // namespace blit
