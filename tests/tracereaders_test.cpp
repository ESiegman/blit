// What the trace readers (tracereaders.hpp, sysview.hpp) make of cut, odd and
// unfinished traces, and how the Trace tab draws them (traceview.hpp).
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "sql.hpp"
#include "sysview.hpp"
#include "traceindex.hpp"
#include "tracereaders.hpp"
#include "traceview.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

// "name@start+length (detail)" of each span, ns.
static std::string spans(const TraceIndex& x, bool details = false) {
    std::string s;
    for (const TraceSpan& p : x.spans()) s += (s.empty() ? "" : " ") + x.name_of(p.name) + "@" + std::to_string(p.t0) + "+" + std::to_string(p.t1 - p.t0) + (details && p.detail ? " (" + x.detail_of(p.detail) + ")" : "");
    return s;
}

struct Read {
    std::shared_ptr<TraceIndex> x = std::make_shared<TraceIndex>();
    TraceAbout about;
    std::string why;
    bool ok = false;
};

static Read chrome(const std::string& json) {
    Read r;
    r.ok = read_chrome_trace(std::string_view(json), r.x.get(), &r.about, &r.why);
    return r;
}

static TraceView view_of(const Read& r) {
    TraceView v;
    v.ix = r.x, v.about = r.about;
    v.init();
    return v;
}

// Protobuf's wire format, written.
static std::string varint(u64 v) {
    std::string s;
    for (; v >= 0x80; v >>= 7) s += static_cast<char>(v | 0x80);
    return s + static_cast<char>(v);
}
static std::string field(u32 num, u64 v) { return varint(num << 3) + varint(v); }
static std::string field(u32 num, const std::string& b) { return varint(num << 3 | 2) + varint(b.size()) + b; }

static void perfetto() {
    // A sequence on an incremental clock (64), from its snapshot at 1000; its
    // packets a delta each, one of them with no event in it.
    const auto packet = [](const std::string& body) { return field(1, field(10, u64{1}) + body); };
    const auto event = [&](u64 delta, u32 type, const std::string& name) { return packet(field(8, delta) + field(58, u64{64}) + field(11, field(9, u64{type}) + field(11, u64{7}) + (name.empty() ? "" : field(23, name)))); };
    const std::string snapshot = packet(field(6, field(1, field(1, u64{6}) + field(2, u64{1000})) + field(1, field(1, u64{64}) + field(2, u64{1000}) + field(3, u64{1}))));
    const std::string bytes = snapshot + event(0, 1, "outer") + event(100, 1, "a") + packet(field(8, u64{50}) + field(58, u64{64}) + field(12, std::string())) + event(100, 2, "") + event(50, 1, "hung") +
                              event(100, 3, "last") + field(1, field(10, u64{1}) + field(8, u64{0}) + field(58, u64{64}) + field(11, field(9, u64{2}) + field(11, u64{8})));
    Read r;
    r.ok = read_perfetto_trace(bytes, r.x.get(), &r.about, &r.why);
    check("Perfetto: a packet with no event moves its clock on; calls never ended go to the trace's end", r.ok ? spans(*r.x, true) : r.why, "outer@0+400 (never ended) a@100+150 hung@300+100 (never ended)");
    check("Perfetto: an end with no begin counted", std::to_string(r.about.skipped), "1");
    const std::string large = field(1, field(12, std::string(9000, 'x')));
    check("Perfetto known by its first packet, over 4 KB", looks_like_perfetto(large.substr(0, 4096)) ? "yes" : "no", "yes");
    check("text is no Perfetto trace", looks_like_perfetto("\nfoo") || looks_like_perfetto("\n") || looks_like_perfetto("") || looks_like_perfetto("{\"a\": 1}") ? "yes" : "no", "no");
}

static void chrome_traces() {
    const std::string head = "{\"otherData\":{\"note\":\"" + std::string(9000, 'x') + "\"},\"traceEvents\":[";
    check("a Chrome trace with 9 KB of metadata first", looks_like_chrome_trace(head + "]}") ? "yes" : "no", "yes");
    check("JSON that is none", looks_like_chrome_trace("{\"a\":[1]}") ? "yes" : "no", "no");
    const Read r = chrome(R"({"traceEvents":[{"ph":"B","pid":1,"tid":1,"ts":1,"name":"main"},{"ph":"B","pid":1,"tid":1,"ts":2,"name":"wait","args":{"n":1}},{"ph":"X","pid":1,"tid":2,"ts":3,"dur":7,"name":"work"},{"ph":"E","pid":1,"tid":3,"ts":4}]})");
    check("calls never ended, to the trace's end", spans(*r.x, true), "main@0+9000 (never ended) wait@1000+8000 ({\"n\":1} \xC2\xB7 never ended) work@2000+7000");
    check("an end with no begin counted", std::to_string(r.about.skipped), "1");
}

static void sysview() {
    const auto packet = [](std::initializer_list<u32> bytes) { std::string s; for (const u32 b : bytes) s += static_cast<char>(b); return s; };
    // Task 5 runs 100 to 110; recording starts again: it runs 10 to 30 on, named after.
    const std::string sync(10, '\0');
    const std::string bytes = sync + packet({4, 5, 100}) + packet({5, 10}) + sync + packet({4, 5, 10}) + packet({5, 20}) + packet({9, 5, 1, 4, 'b', 'l', 'n', 'k', 0});
    Read r;
    r.ok = read_sysview_trace(bytes, r.x.get(), &r.about, &r.why);
    check("SystemView: started again, its times go on", r.ok ? spans(*r.x) : r.why, "blnk@0+10000 blnk@20000+20000");
    size_t told = 0;
    SysviewDecoder dec(false);
    dec.each([&](const SysviewEvent&) { ++told; });
    dec.feed(bytes);
    check("SystemView: events told, not kept", std::to_string(told) + " " + std::to_string(dec.count()) + " " + std::to_string(dec.events().size()), "5 5 0");
}

static void csv() {
    const std::string api = "Domain,Function,Process_Id,Thread_Id,Correlation_Id,Start_Timestamp,End_Timestamp\n";
    const std::string kernels = "Kind,Agent_Id,Queue_Id,Kernel_Name,Correlation_Id,Start_Timestamp,End_Timestamp\n";
    std::vector<std::pair<std::string, std::string>> files;
    for (const std::string rank : {"rank0", "rank1"}) {
        const std::string at = rank == "rank0" ? "1000000" : "2000000", end = rank == "rank0" ? "1000100" : "2000100";
        files.emplace_back("/r/" + rank + "/hip_api_trace.csv", api + "HIP,launch_" + rank + ",1,1,7," + at + "," + end + "\nHIP,cut,1,1,8,10");
        files.emplace_back("/r/" + rank + "/kernel_trace.csv", kernels + "KERNEL,1,1,kernel_" + rank + ",7," + at + "," + end + "\nKERNEL,1,1,cut");
    }
    Read r;
    r.ok = read_rocprof_csv(files, r.x.get(), &r.about, &r.why);
    check("rocprof's CSV: rows cut off left out, and counted", r.ok ? std::to_string(r.x->length()) + " ns, " + std::to_string(r.x->spans().size()) + " spans, " + std::to_string(r.about.skipped) + " cut" : r.why, "1000100 ns, 4 spans, 4 cut");
    std::string joined;
    for (u32 s = 0; s < r.x->spans().size(); ++s)
        for (const u32 o : r.x->flow(s)) joined += r.x->name_of(r.x->spans()[s].name) + ">" + r.x->name_of(r.x->spans()[o].name) + " ";
    check("each rank's call joined to its own kernel", joined, "launch_rank0>kernel_rank0 launch_rank1>kernel_rank1 kernel_rank0>launch_rank0 kernel_rank1>launch_rank1 ");

    // Several processes' GPUs and copies apart, each under its own; what a kernel took.
    files.clear();
    for (const std::string pid : {"11", "12"}) {
        files.emplace_back("/r/n/" + pid + "_kernel_trace.csv", "Agent_Id,Queue_Id,Kernel_Name,Correlation_Id,Start_Timestamp,End_Timestamp,VGPR_Count,Accum_VGPR_Count,SGPR_Count,LDS_Block_Size\nAgent 4,2,step,1,10,20,64,8,32,2048\n");
        files.emplace_back("/r/n/" + pid + "_memory_copy_trace.csv", "Direction,Source_Agent_Id,Destination_Agent_Id,Correlation_Id,Start_Timestamp,End_Timestamp\nMEMORY_COPY_HOST_TO_DEVICE,Agent 0,Agent 4,2,1,5\nMEMORY_COPY_DEVICE_TO_HOST,Agent 4,Agent 0,3,30,35\n");
    }
    Read two;
    two.ok = read_rocprof_csv(files, two.x.get(), &two.about, &two.why);
    std::string tree;
    for (const TraceTrack& t : two.x->tracks()) tree += (t.parent < 0 ? "" : two.x->tracks()[static_cast<size_t>(t.parent)].name + "/") + t.name + " ";
    const auto of = [](const std::string& p) { return p + "/GPU 4 GPU 4/Queue 2 " + p + "/Memory copies Memory copies/Host to device Memory copies/Device to host "; };
    check("two processes' GPUs and copies, each under its own", two.ok ? tree : two.why, "Process 11 Process 12 " + of("Process 11") + of("Process 12"));
    std::string devices;
    for (const std::string& d : two.about.use->devices) devices += d + "; ";
    check("their GPUs told apart", devices, "Process 11, GPU 4; Process 12, GPU 4; ");
    std::string took;
    for (const TraceSpan& p : two.x->spans())
        if (two.x->name_of(p.name) == "step" && took.empty()) took = two.x->detail_of(p.detail);
    check("a kernel's registers and LDS", took, "VGPRs 64 (+8 AGPRs), SGPRs 32 \xC2\xB7 LDS 2 KB");
}

static void rocpd() {
    const char* tmp = std::getenv("TMPDIR");
    const std::string path = std::string(tmp ? tmp : "/tmp") + "/tracereaders_test.db";
    const auto read = [&](const std::string& last) {
        std::remove(path.c_str());
        std::ofstream(path).close();
        Read r;
        const auto db = SqlDb::open_file(path, &r.why, true);
        if (!db) return r;
        for (const std::string& q : {std::string("CREATE TABLE rocpd_metadata (id INTEGER PRIMARY KEY, tag TEXT, value TEXT)"),
                                     std::string("CREATE VIEW regions AS SELECT 'HIP_API' category, 'hipInit' name, 1 pid, 1 tid, 10 start, 20 \"end\", 1 stack_id, '{}' line_info"), last}) {
            SqlSaid said;
            if (!q.empty() && !db->ask(q, 0, {}, {}, true, &said)) return r.why = q + ": " + said.why, r;
        }
        r.ok = read_rocpd_trace(*db, {}, r.x.get(), &r.about, &r.why);
        return r;
    };
    const Read old = read("");
    check("rocpd: an older database's missing views left out", old.ok ? spans(*old.x) : old.why, "hipInit@0+10");
    const Read bad = read("CREATE VIEW kernels AS SELECT json('{') name, 1 agent_abs_index, 'q' queue, 1 queue_id, 10 start, 20 \"end\", 1 stack_id, 1 grid_x, 1 grid_y, 1 grid_z, 1 workgroup_x, 1 workgroup_y, 1 workgroup_z, 0 lds_size, 0 scratch_size, 1 dispatch_id");
    check("rocpd: a query that fails, fails the read", bad.ok ? "read" : bad.why, "not all of it could be read: malformed JSON");
    std::remove(path.c_str());
}

static void drawn() {
    {  // An instant of the whole process, on its heading.
        const Read r = chrome(R"({"traceEvents":[{"ph":"X","pid":1,"tid":1,"ts":0,"dur":10,"name":"a"},{"ph":"i","s":"p","pid":1,"tid":1,"ts":5,"name":"mark"}]})");
        TraceView v = view_of(r);
        TraceGrid g;
        v.render(g, 100, 20);
        check("a process's instant on its heading", g.text(v.lane_row).find("\xE2\x97\x86") != std::string::npos ? "drawn" : g.text(v.lane_row), "drawn");
    }
    {  // 100 threads, the last alone busy in the second half.
        Read r;
        const u32 group = r.x->track("p", -1, TraceKind::kGroup);
        for (u32 i = 0; i < 100; ++i) r.x->span(r.x->track("t" + std::to_string(i), static_cast<i32>(group), TraceKind::kThread, i), i < 99 ? 0 : 500'000, i < 99 ? 100'000 : 1'000'000, "s");
        r.x->finish();
        TraceView v = view_of(r);
        TraceGrid g;
        const auto far = [&](u32 row) { return g.at(row, v.lane_col + v.lanes * 3 / 4).ch; };
        v.render(g, 100, 20);
        check("the 100th track in the minimap and its group's bar", far(v.mini_row) + far(v.lane_row), "\xE2\x96\x88\xE2\x96\x88");
        v.t0 = 0, v.t1 = 90'000;  // (another window: the bar made again)
        v.render(g, 100, 20);
        check("the group's bar follows the window", far(v.lane_row), "\xE2\x96\x88");
        v.t0 = 200'000, v.t1 = 400'000;
        v.render(g, 100, 20);
        check("and is empty where nothing ran", far(v.lane_row), " ");
    }
    {  // Characters two cells wide.
        TraceGrid g;
        g.cols = 8, g.rows = 1, g.cells.assign(8, {});
        check("a wide character takes two cells", std::to_string(g.put(0, 0, "\xE6\x97\xA5\xE6\x9C\xAC!")) + g.at(0, 2).ch + g.at(0, 3).ch + g.at(0, 4).ch, "5\xE6\x9C\xAC!");
        check("half of one is not written", std::to_string(g.put(0, 5, "\xE6\x97\xA5\xE6\x97\xA5")), "7");
        g.mark(0, 1, "x", 0);
        check("half of one written over: the other half blank", g.text(0), " x\xE6\x9C\xAC!\xE6\x97\xA5");
        g.cells.assign(8, {});
        check("a mark goes over what it marks", std::to_string(g.put(0, 0, "e\xCC\x81z")) + g.at(0, 0).ch + g.at(0, 1).ch, "2e\xCC\x81z");
    }
    check("an operator's own brackets are no template's", trace_short_name("std::ostream& std::operator<< <char>(std::ostream&, char const*)") + " " + trace_short_name("bool geo::operator<(geo::P, geo::P)"), "std::operator<< <char> geo::operator<");
}

int main() {
    perfetto();
    chrome_traces();
    sysview();
    csv();
    rocpd();
    drawn();
    std::printf(failed ? "tracereaders: %d failed\n" : "tracereaders: all passed\n", failed);
    return failed ? 1 : 0;
}
