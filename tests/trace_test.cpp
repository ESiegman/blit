// The trace index and its readers (src/editor/traceindex.hpp, src/editor/tracereaders.hpp),
// for tests/drive/trace.py:
//   trace_test chrome FILE COLUMNS   its tracks, rows and a window of each row
//   trace_test sysview FILE COLUMNS  a SystemView recording's tracks, as chrome's
//   trace_test brute N SEED          N random spans on rows: each window's
//                                    cells against a count made span by span;
//                                    the next and the last found, as well
//   trace_test flows N               a Chrome trace of N nested spans each with
//                                    a flow: each flow on the deepest span that
//                                    holds it (against a search span by span),
//                                    and async spans (b/e) on a track of theirs
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <random>
#include <sstream>
#include <string>

#include "strutil.hpp"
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
            std::printf("find %s: %llu\n", argv[4], static_cast<unsigned long long>(x.count(f)));
            if (const i64 s = x.next_found(f, -1, -1); s >= 0) {
                const auto fl = x.flow(static_cast<u32>(s));
                if (!fl.empty()) std::printf("flow from %s: %s\n", x.name_of(x.spans()[static_cast<size_t>(s)].name).c_str(), x.name_of(x.spans()[fl[0]].name).c_str());
            }
        }
    } else if (what == "flows") {
        // Spans three deep (a, b in it, c in that), one after another, and a
        // flow at a time in each: a PyTorch trace's shape, many of them.
        const int n = std::atoi(argv[2]);
        std::string json = "{\"traceEvents\":[";
        struct Want {
            u64 t;
            std::string name;
        };
        std::vector<Want> wants;
        for (int i = 0; i < n; ++i) {
            const u64 at = static_cast<u64>(i) * 100;
            json += "{\"ph\":\"X\",\"pid\":1,\"tid\":1,\"ts\":" + std::to_string(at) + ",\"dur\":90,\"name\":\"a" + std::to_string(i) + "\"},";
            json += "{\"ph\":\"X\",\"pid\":1,\"tid\":1,\"ts\":" + std::to_string(at + 10) + ",\"dur\":50,\"name\":\"b" + std::to_string(i) + "\"},";
            json += "{\"ph\":\"X\",\"pid\":1,\"tid\":1,\"ts\":" + std::to_string(at + 20) + ",\"dur\":10,\"name\":\"c" + std::to_string(i) + "\"},";
            // (In c, in b after c, in a after b: each its deepest.)
            const u64 t = at + (i % 3 == 0 ? 25 : i % 3 == 1 ? 45 : 70);
            json += "{\"ph\":\"s\",\"pid\":1,\"tid\":1,\"ts\":" + std::to_string(t) + ",\"id\":" + std::to_string(i) + ",\"cat\":\"f\",\"name\":\"f\"},";
            wants.push_back({t * 1000, std::string(i % 3 == 0 ? "c" : i % 3 == 1 ? "b" : "a") + std::to_string(i)});
        }
        // Async spans: two that overlap (two rows), one never ended, and an object's snapshot.
        json += R"({"ph":"b","pid":1,"tid":1,"ts":5,"id":"0x1","cat":"net","name":"request"},)";
        json += R"({"ph":"b","pid":1,"tid":1,"ts":15,"id":"0x2","cat":"net","name":"request"},)";
        json += R"({"ph":"e","pid":1,"tid":1,"ts":40,"id":"0x1","cat":"net","name":"request"},)";
        json += R"({"ph":"e","pid":1,"tid":1,"ts":60,"id":"0x2","cat":"net","name":"request"},)";
        json += R"({"ph":"b","pid":1,"tid":1,"ts":70,"id":"0x3","cat":"net","name":"lost"},)";
        json += R"({"ph":"O","pid":1,"tid":1,"ts":80,"id":"0x4","name":"snapshot"}]})";
        TraceIndex x;
        TraceAbout about;
        std::string why;
        if (!read_chrome_trace(std::move(json), &x, &about, &why)) return std::printf("no: %s\n", why.c_str()), 1;
        // Which span each flow went to: the one whose correlation is it.
        int bad = 0;
        std::vector<u32> by_time;
        for (u32 s = 0; s < x.spans().size(); ++s)
            if (x.spans()[s].corr) by_time.push_back(s);
        if (by_time.size() != static_cast<size_t>(n)) ++bad;
        for (const u32 s : by_time) {
            const u64 id = x.spans()[s].corr & ~(1ull << 62);
            if (id == 0 || id > wants.size() || x.name_of(x.spans()[s].name) != wants[id - 1].name) ++bad;
        }
        u32 async_rows = 0;
        for (const TraceTrack& k : x.tracks())
            if (k.name == "net (async)") async_rows = k.rows;
        std::printf("flows %zu, wrong %d, async rows %u, not shown %llu\n", by_time.size(), bad, async_rows, static_cast<unsigned long long>(about.skipped));
        return bad ? 1 : 0;
    } else if (what == "brute") {
        const int n = std::atoi(argv[2]);
        std::mt19937_64 rng(static_cast<u64>(std::atoll(argv[3])));
        TraceIndex x;
        const u32 tr = x.track("t", -1, TraceKind::kThread);
        for (int i = 0; i < n; ++i) {
            const u64 t0 = rng() % 1000000, len = 1 + rng() % (rng() % 4 == 0 ? 50000 : 500);
            x.span(tr, t0, t0 + len, i % 2 ? "a" : i % 3 ? "b" : "ab");
        }
        // (On a second track, spans of the same names: a find's steps go over both.)
        const u32 other = x.track("u", -1, TraceKind::kThread);
        for (int i = 0; i < n / 4; ++i) {
            const u64 a = rng() % 1000000, b = rng() % 1000000;
            x.span(other, a, b, i % 2 ? "b" : "c", 0, i % 3 ? "size=" + std::to_string(i % 5) : "", i % 7 ? "" : i % 2 ? "main.c:7" : "main.c:9");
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
        // The next and the last found, from every kind of place, against a look at each span: by name, by a field, by the source, and by all three.
        const auto place = [&](i64 s) { return std::pair(static_cast<i64>(x.spans()[static_cast<size_t>(s)].t0), s); };
        for (const std::string text : {"A", "Size=3", "MAIN.c:7", "c"}) {
            std::vector<i64> found;
            for (size_t i = 0; i < x.spans().size(); ++i) {
                const TraceSpan& s = x.spans()[i];
                if (str_lower(x.name_of(s.name) + "\n" + x.detail_of(s.detail) + "\n" + x.name_of(s.place)).find(str_lower(text)) != std::string::npos) found.push_back(static_cast<i64>(i));
            }
            std::ranges::sort(found, {}, place);
            const TraceFound got = x.find(text);
            if (found.empty() || x.count(got) != found.size()) {
                ++bad;
                continue;
            }
            for (int i = 0; i < 2000; ++i) {
                const i64 span = found[rng() % found.size()], t = i % 2 ? static_cast<i64>(rng() % 1000000) : place(span).first, at = i % 2 ? -1 : span;
                const auto next = std::ranges::upper_bound(found, std::pair(t, at), {}, place), here = std::ranges::lower_bound(found, std::pair(t, at), {}, place);
                if (x.next_found(got, t, at) != (next == found.end() ? -1 : *next)) ++bad;
                if (x.prev_found(got, t, at) != (here == found.begin() ? -1 : *(here - 1))) ++bad;
            }
        }
        if (x.count(x.find("no such")) || x.count(x.find(""))) ++bad;
        std::printf("rows %u, wrong %d\n", x.tracks()[tr].rows, bad);
        return bad ? 1 : 0;
    } else {
        return 2;
    }
    return 0;
}
