// The calls between a trace's modules as a sequence diagram
// (tracecalls.hpp): which module a name says it is of; a call seen through
// what is not chosen; what repeats made loops; threads and the calls that
// go from one to another; the same diagram out of a Chrome trace and a
// Perfetto one; a million calls on a page; and each arrow its call.
#include <algorithm>
#include <cstdio>
#include <functional>
#include <map>
#include <string>

#include "diagramtab.hpp"
#include "tracecalls.hpp"
#include "tracereaders.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    got:  %s\n    want: %s\n", what, got.c_str(), want.c_str());
    ++failed;
}

static void yes(const char* what, bool ok, const std::string& got = {}) {
    if (ok) return;
    std::printf("FAIL: %s\n    got:  %s\n", what, got.c_str());
    ++failed;
}

// A recorded run, to be written in either format.
struct Rec {
    u64 t0 = 0, t1 = 0;  // µs
    int thread = 1;
    std::string name, cat, file;
    int line = 0;
    int flow_out = 0, flow_in = 0;
};

static std::string chrome(const std::vector<Rec>& recs) {
    std::string s = "{\"traceEvents\":[{\"ph\":\"M\",\"pid\":1,\"tid\":1,\"name\":\"thread_name\",\"args\":{\"name\":\"main\"}},{\"ph\":\"M\",\"pid\":1,\"tid\":2,\"name\":\"thread_name\",\"args\":{\"name\":\"worker\"}}";
    for (const Rec& r : recs) {
        const std::string on = ",\"pid\":1,\"tid\":" + std::to_string(r.thread), at = on + ",\"cat\":\"" + r.cat + "\"", flow = on + ",\"cat\":\"sent\"}";
        s += ",{\"ph\":\"X\",\"ts\":" + std::to_string(r.t0) + ",\"dur\":" + std::to_string(r.t1 - r.t0) + at + ",\"name\":\"" + r.name + "\"";
        if (!r.file.empty()) s += ",\"args\":{\"src_file\":\"" + r.file + "\",\"src_line\":" + std::to_string(r.line) + "}";
        s += "}";
        if (r.flow_out) s += ",{\"ph\":\"s\",\"name\":\"f\",\"id\":" + std::to_string(r.flow_out) + ",\"ts\":" + std::to_string(r.t0) + flow;
        if (r.flow_in) s += ",{\"ph\":\"f\",\"name\":\"f\",\"id\":" + std::to_string(r.flow_in) + ",\"ts\":" + std::to_string(r.t0) + flow;
    }
    return s + "]}";
}

static std::string var(u64 v) {
    std::string s;
    for (; v >= 0x80; v >>= 7) s += static_cast<char>(v | 0x80);
    return s + static_cast<char>(v);
}
static std::string num(u32 field, u64 v) { return var(field << 3) + var(v); }
static std::string sub(u32 field, const std::string& b) { return var(field << 3 | 2) + var(b.size()) + b; }

static std::string perfetto(const std::vector<Rec>& recs) {
    auto packet = [](const std::string& b) { return sub(1, b + num(10, 7)); };
    std::string s = packet(num(13, 1) + sub(60, num(1, 1) + sub(3, num(1, 1))));
    for (int t = 1; t <= 2; ++t) s += packet(sub(60, num(1, static_cast<u64>(10 + t)) + num(5, 1) + sub(4, num(1, 1) + num(2, static_cast<u64>(t)) + sub(5, t == 1 ? "main" : "worker"))));
    // (Each thread's begins and ends, nested as the spans are.)
    struct Ev {
        u64 t;
        int order;
        std::string bytes;
    };
    std::vector<Ev> evs;
    std::map<std::string, u64> places;
    int n = 0;
    for (const Rec& r : recs) {
        const std::string track = num(11, static_cast<u64>(10 + r.thread));
        std::string b = num(9, 1) + track + sub(23, r.name) + sub(22, r.cat), interned;
        const u64 flow = static_cast<u64>(r.flow_out ? r.flow_out : r.flow_in);
        if (flow) {
            b += var(47 << 3 | 1);
            for (int k = 0; k < 8; ++k) b += static_cast<char>(flow >> (8 * k));
        }
        if (!r.file.empty()) {  // (interned the first time, then by its number)
            const auto [it, fresh] = places.try_emplace(r.file + ":" + std::to_string(r.line), places.size() + 1);
            b += num(34, it->second);
            if (fresh) interned = sub(12, sub(4, num(1, it->second) + sub(2, r.file) + num(4, static_cast<u64>(r.line))));
        }
        evs.push_back({r.t0 * 1000, ++n, num(8, r.t0 * 1000) + interned + sub(11, b)});
        evs.push_back({r.t1 * 1000, -n, num(8, r.t1 * 1000) + sub(11, num(9, 2) + track)});
    }
    std::ranges::stable_sort(evs, [](const Ev& a, const Ev& b) { return a.t != b.t ? a.t < b.t : a.order < b.order; });
    for (const Ev& e : evs) s += packet(e.bytes);
    return s;
}

static TraceIndex from_chrome(const std::vector<Rec>& recs) {
    TraceIndex x;
    TraceAbout about;
    std::string why;
    yes("the Chrome trace is read", read_chrome_trace(chrome(recs), &x, &about, &why), why);
    return x;
}

static std::string body(const CallsDrawn& c) { return c.mermaid.substr(c.mermaid.find('\n') + 1); }

static CallsDrawn drawn(const TraceIndex& x, std::vector<std::string> modules, CallsBy by = CallsBy::kName, size_t rows = 36, u64 t0 = 0, u64 t1 = ~0ull) {
    CallsAsk a;
    a.by = by, a.modules = std::move(modules), a.rows = rows, a.t0 = t0, a.t1 = t1, a.tab = 5;
    return trace_calls(x, a);
}

// Laid out, each node of the page found where its arrow is.
static void placed(const char* what, const CallsDrawn& c) {
    DiagramFont font;
    DiagramStyle st;
    st.font = &font, st.size = 13, st.room = 1e6f;
    DiagramPage p;
    p.diagrams.push_back({"", c.mermaid, {}, {}});
    p.nodes = c.nodes;
    Drawing d;
    std::vector<DiagramPlaced> at;
    std::string err;
    yes(what, diagram_tab_draw(p, 0, c.nodes.empty() ? -1 : 0, st, &d, &at, &err), err + "\n" + c.mermaid);
    check("each arrow is a node with a place", std::to_string(at.size()), std::to_string(c.nodes.size()));
    size_t arrows = 0;
    for (size_t i = 0; i < c.mermaid.size(); ++i) arrows += c.mermaid.compare(i, 2, ">>") == 0 || c.mermaid.compare(i, 2, "-)") == 0;
    check("and each arrow has one", std::to_string(c.nodes.size()), std::to_string(arrows));
}

static void names() {
    static const struct {
        const char *name, *module, *rest;
    } kNames[] = {
        {"net::Http::get", "net::Http", "get"},
        {"void net::send<std::vector<int>>(int, char)", "net", "send<std::vector<int>>"},
        {"std::map<a::b, int>::find", "std::map<a::b, int>", "find"},
        {"json.decoder.decode", "json.decoder", "decode"},
        {"github.com/x/kit.Serve", "github.com/x/kit", "Serve"},
        {"encoder/conv", "encoder", "conv"},
        {"libz.so.1!inflate", "libz.so.1", "inflate"},
        {"/usr/lib/libz.so.1!inflate", "libz.so.1", "inflate"},
        {"uart.c:send", "uart", "send"},
        {"run (/w/app.py:12)", "app", "run"},
        {"nn/mod.py(12): forward", "mod", "forward"},
        {"parse.part.0", "", "parse"},
        {"main", "", "main"},
        {"GET /index.html", "", "GET /index.html"},
        {"/usr/bin/ls", "", "/usr/bin/ls"},
        {"a::operator!=", "a", "operator!="},
        {"", "", ""},
        {"::", "", "::"},
    };
    for (const auto& n : kNames) {
        std::string rest;
        const std::string m = call_module(n.name, &rest);
        check(n.name, m + " | " + rest, std::string(n.module) + " | " + n.rest);
    }
}

int main() {
    names();

    // app::main calls net (through a wrapper of a module not chosen), net calls
    // json three times; a worker runs what net sent it; twice over.
    std::vector<Rec> recs{{0, 1000, 1, "app::main", "app", "/w/app.cpp", 3}};
    for (u64 k = 0; k < 2; ++k) {
        const u64 t = 100 + k * 400;
        recs.push_back({t, t + 300, 1, "util::retry", "util", "/w/util.cpp", 9});
        recs.push_back({t + 10, t + 200, 1, "net::fetch", "net", "/w/net.cpp", 20, static_cast<int>(k) + 1});
        for (u64 j = 0; j < 3; ++j) recs.push_back({t + 20 + j * 20, t + 30 + j * 20, 1, "json::parse", "json", "/w/json.cpp", 7});
        recs.push_back({t + 150, t + 350, 2, "disk::write", "disk", "/w/disk.cpp", 40, 0, static_cast<int>(k) + 1});
    }
    const TraceIndex c = from_chrome(recs);
    TraceIndex p;
    {
        TraceAbout about;
        std::string why;
        // Tracks that a file puts under each other, in a ring or under
        // themselves: read, each once.
        {
            auto packet = [](const std::string& b) { return sub(1, b + num(10, 7)); };
            auto under = [&](u64 uuid, u64 parent, const std::string& name) { return packet(sub(60, num(1, uuid) + num(5, parent) + sub(2, name))); };
            std::string ring = under(1, 2, "one") + under(2, 3, "two") + under(3, 1, "three") + under(4, 4, "own") + under(5, 1, "below");
            for (const u64 track : {1, 2, 3, 4, 5}) ring += packet(num(8, 1000 * track) + sub(11, num(9, 3) + num(11, track) + sub(23, "tick")));
            TraceIndex r;
            TraceAbout ring_about;
            std::string ring_why;
            const bool read = read_perfetto_trace(ring, &r, &ring_about, &ring_why);
            yes("tracks under each other in a ring are read", read, ring_why);
            check("each once, one of them at the top", std::to_string(r.tracks().size()), "5");
            // And two hundred thousand, each under the next.
            constexpr u64 kDeep = 200'000;
            std::string deep;
            for (u64 k = 1; k <= kDeep; ++k) deep += under(k, k < kDeep ? k + 1 : 0, "t");
            deep += packet(num(8, 1000) + sub(11, num(9, 3) + num(11, 1) + sub(23, "tick")));
            TraceIndex far;
            yes("tracks as deep as a file makes them are read", read_perfetto_trace(deep, &far, &ring_about, &ring_why), ring_why);
        }
        yes("the Perfetto trace is read", read_perfetto_trace(perfetto(recs), &p, &about, &why), why);
    }
    const std::vector<std::string> all{"app", "net", "json", "disk"};
    const CallsDrawn one = drawn(c, all);
    check("the diagram", body(one),
          "    participant p0 as app\n    participant p1 as net\n    participant p2 as json\n    participant p3 as disk\n"
          "    loop 2 times\n        p0->>+p1: fetch\n        p1->>p2: parse \xC3\x97" "3\n        p1-)p3: write\n        p1-->>-p0: 190 \xC2\xB5s on average\n    end\n");
    for (const CallsBy by : {CallsBy::kName, CallsBy::kFile, CallsBy::kCategory}) {
        const CallsDrawn a = drawn(c, all, by), b = drawn(p, all, by);
        check(calls_by_word(by), b.mermaid, a.mermaid);
        check("and what is said over it", b.about, a.about);
        yes("not empty", a.calls == 10, std::to_string(a.calls));
    }
    placed("drawn", one);
    if (!one.nodes.empty()) {
        const DiagramNode& n = one.nodes.front();
        check("an arrow's call: its source", n.file + ":" + std::to_string(n.line), "/w/net.cpp:20");
        check("its span in the trace's tab", std::to_string(n.lines.at(0).tab) + " " + c.name_of(c.spans().at(static_cast<size_t>(n.lines[0].span)).name) + " " + std::to_string(c.spans()[static_cast<size_t>(n.lines[0].span)].t0), "5 net::fetch 110000");
        check("what is said of it", n.about, "app \xE2\x86\x92 net: fetch \xC2\xB7 2 calls, 190 \xC2\xB5s on average \xC2\xB7 the first at 110 \xC2\xB5s on main");
    }
    check("a stretch: the calls that start in it, from who called them", body(drawn(c, {"app", "net", "json"}, CallsBy::kName, 36, 130'000, 170'000)),
          "    participant p0 as net\n    participant p1 as json\n    p0->>p1: parse \xC3\x97" "2\n");
    check("none", std::to_string(drawn(c, {"app", "nobody"}).calls), "0");

    const CallModules m = trace_modules(c, CallsBy::kName, 0, ~0ull);
    std::string list;
    for (const CallModule& x : m.modules) list += x.name + " " + std::to_string(x.in) + "/" + std::to_string(x.out) + ", ";
    check("the modules, by how many calls", list, "net 2/8, json 6/0, util 2/2, app 0/2, disk 2/0, ");
    check("what tells them apart best", calls_by_word(calls_by_best(c)), "namespace, class or library");
    check("one, and those it calls", std::to_string(calls_round(m, 1).size()) + calls_round(m, 1).at(1), "2net");

    // Runs in runs, how often each differing: one loop.
    {
        TraceIndex x;
        const u32 tr = x.track("t", -1, TraceKind::kThread);
        u64 t = 1;
        for (int i = 0; i < 50; ++i) {
            x.span(tr, t, t + 1, "b::start"), t += 2;
            for (int j = 0; j < 1 + i % 4; ++j) x.span(tr, t, t + 1, "b::read"), x.span(tr, t + 2, t + 3, "c::check"), t += 4;
        }
        x.span(tr, 0, t, "a::main");
        x.finish();
        const CallsDrawn d = drawn(x, {"a", "b", "c"});
        check("loops in loops", body(d),
              "    participant p0 as a\n    participant p1 as b\n    participant p2 as c\n    loop 50 times\n        p0->>p1: start\n        loop 1 to 4 times\n"
              "            p0->>p1: read\n            p0->>p2: check\n        end\n    end\n");
        placed("loops drawn", d);
    }

    // What is there only now and then between rounds: the shortest loop, not
    // the same one said twice over.
    {
        TraceIndex x;
        const u32 tr = x.track("t", -1, TraceKind::kThread);
        u64 t = 1;
        auto call = [&](const char* name) { x.span(tr, t, t + 1, name), t += 2; };
        for (int i = 0; i < 60; ++i) {
            call("b::read"), call("c::check"), call("b::done");
            for (int j = 0; j < i % 4; ++j) call("c::more");
        }
        x.span(tr, 0, t, "a::main");
        x.finish();
        check("the shortest loop", body(drawn(x, {"a", "b", "c"})),
              "    participant p0 as a\n    participant p1 as b\n    participant p2 as c\n    loop 45 times\n        loop 1 to 2 times\n"
              "            p0->>p1: read\n            p0->>p2: check\n            p0->>p1: done\n        end\n        p0->>p2: more \xC3\x97" "1 to 3\n    end\n");
    }

    // Calls that differ in what they call, only when there is no room for each.
    {
        TraceIndex x;
        const u32 tr = x.track("t", -1, TraceKind::kThread);
        for (u64 i = 0; i < 6; ++i) {
            x.span(tr, 10 + i * 10, 19 + i * 10, "b::run");
            if (i % 2) x.span(tr, 11 + i * 10, 12 + i * 10, "c::" + std::string(1, static_cast<char>('p' + i)));
            x.span(tr, 13 + i * 10, 14 + i * 10, "c::x");
        }
        x.span(tr, 0, 100, "a::main");
        x.finish();
        yes("each as it was, where it fits", drawn(x, {"a", "b", "c"}).rows > 12);
        const CallsDrawn d = drawn(x, {"a", "b", "c"}, CallsBy::kName, 8);
        check("one, what only some call said so", body(d),
              "    participant p0 as a\n    participant p1 as b\n    participant p2 as c\n    loop 6 times\n        p0->>+p1: run\n        p1->>p2: u (sometimes)\n        p1->>p2: s (sometimes)\n"
              "        p1->>p2: q (sometimes)\n        p1->>p2: x\n        p1-->>-p0: 9 ns on average\n    end\n");
    }

    // Threads at once; those that did the same are one.
    {
        TraceIndex x;
        for (int k = 0; k < 6; ++k) {
            const u32 tr = x.track("worker " + std::to_string(k), -1, TraceKind::kThread);
            x.span(tr, 0, 100, "pool::run");
            for (u64 i = 0; i < 4; ++i) x.span(tr, 10 * i + 1, 10 * i + 5, k == 5 ? "log::flush" : "job::step");
        }
        x.finish();
        const CallsDrawn d = drawn(x, {"pool", "job", "log"});
        check("threads", body(d),
              "    participant p0 as pool\n    participant p1 as job\n    participant p2 as log\n    par worker 0, worker 1 and 3 more\n        p0->>p1: step \xC3\x97" "4\n"
              "    and worker 5\n        p0->>p2: flush \xC3\x97" "4\n    end\n");
        placed("threads drawn", d);
    }

    // A million calls, in an order with no pattern, eight modules, sixty
    // functions, ten deep, on four threads: a page, whatever it takes; and
    // none lost count of.
    for (const size_t rows : {size_t{36}, size_t{4}}) {
        TraceIndex x;
        u32 seed = 12345;
        auto next = [&](u32 n) {
            seed = seed * 1664525u + 1013904223u;
            return (seed >> 8) % n;
        };
        u64 made = 0;
        for (int k = 0; k < 4; ++k) {
            const u32 tr = x.track("thread " + std::to_string(k), -1, TraceKind::kThread);
            u64 t = 0;
            std::function<void(int)> call = [&](int depth) {
                const u64 from = ++t;
                ++made;
                const u32 f = next(60);
                for (u32 n = depth < 10 ? next(4) : 0; n-- && made < 250'000u * static_cast<u32>(k + 1);) call(depth + 1);
                x.span(tr, from, ++t, "m" + std::to_string(f % 8) + "::f" + std::to_string(f));
            };
            while (made < 250'000u * static_cast<u32>(k + 1)) call(0);
        }
        x.finish();
        const CallsDrawn d = drawn(x, {"m0", "m1", "m2", "m3", "m4", "m5", "m6", "m7"}, CallsBy::kName, rows);
        const size_t lines = static_cast<size_t>(std::ranges::count(d.mermaid, '\n'));
        yes("a million calls fit", d.rows <= rows && lines <= 3 * rows + 12 && d.calls > 400'000, std::to_string(d.rows) + " rows, " + std::to_string(lines) + " lines, " + std::to_string(d.calls) + " calls\n" + d.mermaid);
        placed("and are drawn", d);
    }
    // A million of the same few, over and over: said in full.
    {
        TraceIndex x;
        const u32 tr = x.track("t", -1, TraceKind::kThread);
        for (u64 i = 0; i < 250'000; ++i) {
            const u64 t = 1 + i * 10;
            x.span(tr, t, t + 8, "net::poll"), x.span(tr, t + 1, t + 2, "os::read"), x.span(tr, t + 3, t + 6, "json::parse"), x.span(tr, t + 4, t + 5, "log::line");
        }
        x.span(tr, 0, 3'000'000, "app::main");
        x.finish();
        check("a million calls in a loop", body(drawn(x, {"app", "net", "os", "json", "log"})),
              "    participant p0 as app\n    participant p1 as net\n    participant p2 as os\n    participant p3 as json\n    participant p4 as log\n    loop 250,000 times\n        p0->>+p1: poll\n"
              "        p1->>p2: read\n        p1->>+p3: parse\n        p3->>p4: line\n        p3-->>-p1: 3 ns on average\n        p1-->>-p0: 8 ns on average\n    end\n");
    }
    // Calls back and forth, deeper than is kept: counted.
    {
        TraceIndex x;
        const u32 tr = x.track("t", -1, TraceKind::kThread);
        for (u64 i = 0; i < 5000; ++i) x.span(tr, i, 20'000 - i, i % 2 ? "a::f" : "b::g");
        x.finish();
        const CallsDrawn d = drawn(x, {"a", "b"});
        yes("deep recursion fits, the rest counted", d.rows <= 36 && d.calls == 4999 && d.mermaid.find("more, not shown") != std::string::npos, d.mermaid);
        placed("and is drawn", d);
    }
    // No spans, and marks in names.
    {
        TraceIndex none;
        none.finish();
        check("an empty trace", std::to_string(drawn(none, {"a"}).calls) + std::to_string(trace_modules(none, CallsBy::kName, 0, ~0ull).modules.size()) + std::to_string(calls_start({}).size()), "000");
        TraceIndex x;
        const u32 tr = x.track("t", -1, TraceKind::kThread);
        x.span(tr, 0, 9, "a;b::f"), x.span(tr, 1, 2, "c#d::g<h>: end"), x.finish();
        const CallsDrawn d = drawn(x, {"a;b", "c#d"});
        yes("odd names", d.calls == 1, d.mermaid);
        placed("odd names drawn", d);
    }
    std::printf(failed ? "%d failed\n" : "ok\n", failed);
    return failed != 0;
}
