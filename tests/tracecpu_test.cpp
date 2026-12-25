// The readers of a CPU's function traces (src/editor/tracecpu.hpp), for
// tests/drive/tracecpu.py:
//   tracecpu_test calls PATH     each call of the recording (a uftrace folder, a
//                                Fuchsia trace) as it nests: its depth, name, how
//                                long, its fields, its source; by track
//   tracecpu_test profile PATH A B   that range of it (in fractions) as a profile:
//                                each path's own time
//   tracecpu_test overlap 0      a track whose tasks overlap, as a profile
//   tracecpu_test speed PATH     how long it takes to read, find in and draw
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "fsio.hpp"
#include "profile.hpp"
#include "tracecpu.hpp"
#include "traceview.hpp"

using namespace blit;

namespace {

bool read(const std::string& path, TraceIndex* x, TraceAbout* about, const std::function<void(double)>& progress = {}) {
    std::string why;
    const std::string folder = uftrace_folder_of(path);
    const bool ok = folder.empty() ? read_fxt_file(path, {{}, progress}, x, about, &why) : read_uftrace_folder(folder, {{}, progress}, x, about, &why);
    if (!ok) std::printf("cannot read it: %s\n", why.empty() ? "no such trace" : why.c_str());
    return ok;
}

void calls(const TraceIndex& x, const TraceAbout& a) {
    std::printf("%s | %s | %llu calls, %llu skipped | %s\n", a.kind.c_str(), a.program.c_str(), static_cast<unsigned long long>(a.spans), static_cast<unsigned long long>(a.skipped), a.said.c_str());
    u32 last = ~0u;
    const auto track = [&](u32 t) {
        if (t != last) std::printf("track %s%s%s\n", x.tracks()[t].parent >= 0 ? (x.tracks()[static_cast<size_t>(x.tracks()[t].parent)].name + " / ").c_str() : "", x.tracks()[t].name.c_str(), x.tracks()[t].nested ? "" : " (not nested)");
        last = t;
    };
    for (const TraceSpan& s : x.spans()) {
        track(s.track);
        std::printf("%*s%s %llu+%llu", static_cast<int>(2 * s.row + 2), "", x.name_of(s.name).c_str(), static_cast<unsigned long long>(s.t0), static_cast<unsigned long long>(s.t1 - s.t0));
        if (s.cat) std::printf(" [%s]", x.name_of(s.cat).c_str());
        if (s.place) std::printf(" @%s", x.name_of(s.place).c_str());
        if (s.detail) std::printf(" {%s}", x.detail_of(s.detail).c_str());
        if (s.corr) std::printf(" ~%zu", x.flow(static_cast<u32>(&s - x.spans().data())).size());
        std::printf("\n");
    }
    for (u32 t = 0; t < x.tracks().size(); ++t) {
        for (const auto& [at, name] : x.instants(t)) track(t), std::printf("  * %s %llu\n", x.name_of(name).c_str(), static_cast<unsigned long long>(at));
        for (const auto& [at, v] : x.samples(t)) track(t), std::printf("  = %g %llu\n", v, static_cast<unsigned long long>(at));
    }
}

void profile(const TraceIndex& x, const TraceAbout& about, double a, double b) {
    const double end = static_cast<double>(x.length());
    const auto p = trace_profile(x, about, a * end, b * end, {});
    std::printf("%s, %llu\n", p->backend.c_str(), static_cast<unsigned long long>(p->weight));
    std::vector<std::string> out;
    for (size_t n = 1; n < p->nodes.size(); ++n) {
        const ProfileNode& node = p->nodes[n];
        if (!node.self) continue;
        std::string path;
        bool again = false;  // (in a thread's own tree: told in the whole one)
        for (u32 at = static_cast<u32>(n); at; at = p->nodes[at].parent) again |= p->thread_root(at), path = p->funcs[p->nodes[at].func].name + (path.empty() ? "" : ";" + path);
        if (!again) out.push_back(path + " " + std::to_string(node.self));
    }
    std::ranges::sort(out);
    for (const std::string& l : out) std::printf("%s\n", l.c_str());
}

double since(std::chrono::steady_clock::time_point* t) {
    const auto now = std::chrono::steady_clock::now();
    const double ms = std::chrono::duration<double, std::milli>(now - *t).count();
    *t = now;
    return ms;
}

void speed(const std::string& path) {
    auto at = std::chrono::steady_clock::now();
    TraceView v;
    auto x = std::make_shared<TraceIndex>();
    if (!read(path, x.get(), &v.about)) return;
    std::printf("read %.0f ms, %zu spans, %zu MB\n", since(&at), x->spans().size(), x->memory() >> 20);
    v.ix = x;
    v.init();
    std::printf("init %.1f ms\n", since(&at));
    TraceGrid grid;
    const auto draw = [&](const char* what, int times) {
        double most = 0, all = 0;
        for (int i = 0; i < times; ++i) {
            v.render(grid, 200, 60);
            const double ms = since(&at);
            most = std::max(most, ms), all += ms;
        }
        std::printf("%s %.2f ms, at most %.2f\n", what, all / times, most);
    };
    draw("first frame", 1);
    draw("frame, all of it", 20);
    for (int i = 0; i < 40; ++i) {
        v.zoom(0.7);
        v.render(grid, 200, 60);
        const double ms = since(&at);
        if (i % 8 == 0) std::printf("frame, zoomed %d times %.2f ms\n", i + 1, ms);
    }
    // (The name most of its spans have.)
    std::vector<u64> of;
    for (const TraceSpan& s : x->spans()) {
        if (s.name >= of.size()) of.resize(s.name + 1);
        ++of[s.name];
    }
    const std::string name = x->name_of(static_cast<u32>(std::ranges::max_element(of) - of.begin()));
    at = std::chrono::steady_clock::now();
    v.set_find(name);
    std::printf("find %s: %.2f ms, %llu\n", name.c_str(), since(&at), static_cast<unsigned long long>(v.hits));
    for (int i = 0; i < 100; ++i) (void)v.step_same(i % 3 != 2);
    std::printf("next %.3f ms\n", since(&at) / 100);
    v.fit();
    draw("frame, found", 20);
    const auto p = trace_profile(*x, v.about, 0, static_cast<double>(x->length()), {});
    std::printf("profile %.0f ms, %zu nodes, %zu samples\n", since(&at), p->nodes.size(), p->timeline.size());
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) return 2;
    if (!std::strcmp(argv[1], "speed")) return speed(argv[2]), 0;
    TraceIndex x;
    TraceAbout about;
    if (!std::strcmp(argv[1], "overlap")) {  // (a's last 5 ns and b's first; c inside b)
        const u32 q = x.track("queue", -1, TraceKind::kQueue);
        x.span(q, 0, 10, "a"), x.span(q, 5, 20, "b"), x.span(q, 7, 9, "c");
        x.finish();
        return profile(x, about, 0, 1), 0;
    }
    double told = 0;
    if (!read(argv[2], &x, &about, [&](double part) { told = part < told || part > 1 ? 2 : part; })) return 0;
    if (told > 1) std::printf("progress went back\n");
    if (!std::strcmp(argv[1], "calls")) calls(x, about);
    if (!std::strcmp(argv[1], "profile") && argc > 4) profile(x, about, std::atof(argv[3]), std::atof(argv[4]));
    return 0;
}
