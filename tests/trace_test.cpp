// The trace index and its readers (src/traceindex.hpp, src/tracereaders.hpp),
// for tests/drive/trace.py:
//   trace_test chrome FILE COLUMNS   its tracks, rows and a window of each row
//   trace_test sysview FILE COLUMNS  a SystemView recording's tracks, as chrome's
//   trace_test brute N SEED          N random spans on rows: each window's
//                                    cells against a count made span by span
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <random>
#include <sstream>
#include <string>

#include "traceindex.hpp"
#include "sysview.hpp"
#include "tracereaders.hpp"

using namespace blit;

namespace {

std::string slurp(const char* path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

// A row's cells: a span's first letter (lower case where it does not fill
// the cell), or a busy one's shade (. : # by how busy), or a space.
std::string cells_text(const TraceIndex& x, const std::vector<TraceCell>& cells) {
    std::string out;
    for (const TraceCell& c : cells) {
        if (c.span >= 0) {
            const std::string& n = x.name_of(x.spans()[static_cast<size_t>(c.span)].name);
            char ch = n.empty() ? '?' : n[0];
            if (c.lead < 8 || c.tail < 8) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            out += ch;
        } else if (c.busy > 0) {
            out += c.busy < 0.34f ? '.' : c.busy < 0.67f ? ':' : '#';
        } else {
            out += ' ';
        }
    }
    return out;
}

void print_tracks(const TraceIndex& x, u32 columns) {
    for (u32 t = 0; t < x.tracks().size(); ++t) {
        const TraceTrack& k = x.tracks()[t];
        std::printf("track %u %s parent %d kind %d rows %u order %u\n", t, k.name.c_str(), k.parent, static_cast<int>(k.kind), k.rows, k.order);
        std::vector<TraceCell> cells;
        for (u32 r = 0; r < k.rows && r < 6; ++r) {
            x.window(t, r, 0, x.length(), columns, &cells);
            std::printf("  row %u |%s|\n", r, cells_text(x, cells).c_str());
        }
        if (!x.samples(t).empty()) {
            std::vector<double> m;
            double lo, hi;
            x.counter_window(t, 0, x.length() + 1, columns, &m, &lo, &hi);
            std::printf("  counter %zu samples, %g to %g\n", x.samples(t).size(), lo, hi);
        }
        if (!x.instants(t).empty()) std::printf("  instants %zu\n", x.instants(t).size());
    }
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    const std::string what = argv[1];
    if (what == "sysview") {  // (sysview FILE COLUMNS)
        TraceIndex x;
        TraceAbout about;
        std::string why;
        const std::string bytes = slurp(argv[2]);
        if (!read_sysview_trace(bytes, &x, &about, &why)) return std::printf("no: %s\n", why.c_str()), 1;
        SysviewDecoder dec;
        dec.feed(bytes);
        std::printf("%s\n%s %s: %zu spans, %llu ns\n", dec.summary().c_str(), about.kind.c_str(), about.program.c_str(), x.spans().size(), static_cast<unsigned long long>(x.length()));
        print_tracks(x, static_cast<u32>(std::atoi(argv[3])));
        return 0;
    }
    if (what == "chrome" || what == "perfetto") {  // (chrome|perfetto FILE ROWS [FIND])
        TraceIndex x;
        TraceAbout about;
        std::string why;
        const std::string bytes = slurp(argv[2]);
        if (!(what == "chrome" ? read_chrome_trace(bytes, &x, &about, &why) : read_perfetto_trace(bytes, &x, &about, &why))) return std::printf("no: %s\n", why.c_str()), 1;
        if (what == "perfetto") std::printf("%s: %llu API, %llu dispatches, %llu copies, %llu markers, %llu other\n", about.program.c_str(), static_cast<unsigned long long>(about.api), static_cast<unsigned long long>(about.dispatches),
                                            static_cast<unsigned long long>(about.copies), static_cast<unsigned long long>(about.markers), static_cast<unsigned long long>(about.spans));
        std::printf("%s: %zu spans, %llu ns\n", about.kind.c_str(), x.spans().size(), static_cast<unsigned long long>(x.length()));
        print_tracks(x, static_cast<u32>(std::atoi(argv[3])));
        if (argc > 4) {  // (find TEXT: how many, and the first's flow)
            const auto f = x.find(argv[4]);
            std::printf("find %s: %zu\n", argv[4], f.size());
            for (const u32 s : f) {
                const auto fl = x.flow(s);
                if (!fl.empty()) std::printf("flow from %s: %s\n", x.name_of(x.spans()[s].name).c_str(), x.name_of(x.spans()[fl[0]].name).c_str());
            }
        }
    } else if (what == "brute") {
        const int n = std::atoi(argv[2]);
        std::mt19937_64 rng(static_cast<u64>(std::atoll(argv[3])));
        TraceIndex x;
        const u32 tr = x.track("t", -1, TraceKind::kThread);
        for (int i = 0; i < n; ++i) {
            const u64 t0 = rng() % 1000000, len = 1 + rng() % (rng() % 4 == 0 ? 50000 : 500);
            x.span(tr, t0, t0 + len, i % 2 ? "a" : "b");
        }
        x.finish();
        // Each row's busy time per column, made span by span, against the index's.
        int bad = 0;
        for (u32 r = 0; r < x.tracks()[tr].rows; ++r) {
            for (const u32 cols : {1u, 7u, 100u, 3333u}) {
                const u64 a = rng() % 500000, b = a + 1 + rng() % 600000;
                std::vector<TraceCell> cells;
                x.window(tr, r, a, b, cols, &cells);
                const double w = static_cast<double>(b - a) / cols;
                for (u32 c = 0; c < cols; ++c) {
                    const u64 ca = a + static_cast<u64>(w * c), cb = c + 1 == cols ? b : a + static_cast<u64>(w * (c + 1));
                    if (cb <= ca) continue;
                    u64 busy = 0;
                    for (const u32 s : x.row(tr, r)) {
                        const TraceSpan& sp = x.spans()[s];
                        if (sp.t1 > ca && sp.t0 < cb) busy += std::min(sp.t1, cb) - std::max(sp.t0, ca);
                    }
                    const double want = std::min(1.0, static_cast<double>(busy) / static_cast<double>(cb - ca));
                    if (std::abs(want - cells[c].busy) > 1e-4) ++bad;
                }
            }
            // A row's spans do not overlap.
            u64 last = 0;
            for (const u32 s : x.row(tr, r)) {
                if (x.spans()[s].t0 < last) ++bad;
                last = x.spans()[s].t1;
            }
        }
        std::printf("rows %u, wrong %d\n", x.tracks()[tr].rows, bad);
        return bad ? 1 : 0;
    } else {
        return 2;
    }
    return 0;
}
