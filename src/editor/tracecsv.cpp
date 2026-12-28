// rocprofv3's CSV output (--output-format csv) as a trace: each process's
// HIP and RCCL calls and markers on its threads, its kernels on each GPU's
// queues, its copies, and its GPU memory in use over time (from
// --memory-allocation-trace); several processes' (the ranks of an MPI or
// RCCL job, each writing PID_*.csv in a folder of its own) on one
// timeline, with each one's RCCL collectives side by side. The kernels and
// the copies are put there as the database's are (gputimeline.hpp); the
// allocations and the copies are kept too (TraceAbout::use).
//
// The columns are found by their names in each file's header (rocprofv3's,
// ROCm 6.4 to 7.2): kernel_trace (Agent_Id, Queue_Id, Kernel_Name,
// Correlation_Id, Start_Timestamp, End_Timestamp, VGPR_Count...),
// hip_api_trace and rccl_api_trace and marker_api_trace (Domain, Function,
// Thread_Id, ...), memory_copy_trace (Direction, Source_Agent_Id,
// Destination_Agent_Id, ...), memory_allocation_trace (Operation,
// Agent_Id, Allocation_Size, Address, ...), agent_info (Logical_Node_Id,
// Agent_Type, Product_Name: which agents are the host's, what a GPU is).
#include <algorithm>
#include <cstdlib>
#include <map>
#include <set>

#include "gpulinks.hpp"
#include "gputimeline.hpp"
#include "tracereaders.hpp"
#include "strutil.hpp"
#include "csv.hpp"

namespace blit {

namespace {

using Row = std::vector<std::string>;

// A column, looked up by its name once for all of a file's rows: a row's cell
// in it ("" where the file has no such column, or the row ends before it).
struct Column {
    size_t at = static_cast<size_t>(-1);
    const std::string& operator()(const Row& r) const {
        static const std::string none;
        return at < r.size() ? r[at] : none;
    }
    explicit operator bool() const { return at != static_cast<size_t>(-1); }
};

struct Table {
    std::map<std::string, size_t> col;
    std::vector<Row> rows;
    Column operator[](const char* name) const {
        const auto it = col.find(name);
        return it != col.end() ? Column{it->second} : Column{};
    }
};

Table table_of(std::string_view text, const std::stop_token& stop) {
    Table t;
    bool head = true;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string_view line = text.substr(at, nl - at);
        at = nl + 1;
        if (line.empty() || line == "\r") continue;
        std::vector<std::string> f = csv_fields(line);
        if (head) {
            for (size_t i = 0; i < f.size(); ++i) t.col[f[i]] = i;
            head = false;
        } else {
            if (t.rows.size() % 1024 == 1023 && stop.stop_requested()) return t;
            t.rows.push_back(std::move(f));
        }
    }
    return t;
}

u64 num(const std::string& s) { return std::strtoull(s.c_str(), nullptr, 0); }

// When each of a file's rows began and ended. One cut off as it was written
// (it has no end, so its start may be cut too) has no times: skipped, and
// counted.
struct Times {
    Column start, end;
    u64* skipped;
    Times(const Table& t, u64* skip) : start(t["Start_Timestamp"]), end(t["End_Timestamp"]), skipped(skip) {}
    bool operator()(const Row& r, u64* t0, u64* t1) const {
        *t0 = num(start(r)), *t1 = std::max(*t0, num(end(r)));
        if (!start(r).empty() && (!end || !end(r).empty())) return true;
        ++*skipped;
        return false;
    }
};

// "Agent 2" or "2" -> 2.
u64 agent_of(const std::string& s) {
    const size_t d = s.find_first_of("0123456789");
    return d == std::string::npos ? 0 : std::strtoull(s.c_str() + d, nullptr, 10);
}

std::string leaf(const std::string& p) { return std::string(path_base(p)); }
std::string parent(const std::string& p) { return std::string(path_dir(p)); }

}  // namespace

bool looks_like_rocprof_csv(const std::string& path) {
    const std::string l = leaf(path);
    for (const char* k : {"kernel_trace.csv", "hip_api_trace.csv", "hsa_api_trace.csv", "rccl_api_trace.csv", "memory_allocation_trace.csv", "memory_copy_trace.csv", "marker_api_trace.csv"})
        if (l.ends_with(k)) return true;
    return false;
}

bool read_rocprof_csv(const std::vector<std::pair<std::string, std::string>>& files, TraceIndex* out, TraceAbout* about, std::string* why, std::stop_token stop) {
    // (Each file's process: its name's PID_ prefix, else its folder's name.)
    struct Proc {
        std::string name;
        i32 group = -1;
        u64 nth = 0;                             // among the run's processes, from 0
        GpuTimeline::Of gpus;                    // whose its GPUs are: its own, where there are several processes
        std::map<u64, u32> threads, rccl_track;  // tid -> track
        std::set<u64> hosts;                     // the agents that are no GPU
        GpuNumbers number;                       // and those that are, by ROCm's numbers
        u32 first_pool = 0, pools = 0;           // its GpuUse::pools
    };
    std::map<std::string, Proc> procs;
    auto proc_of = [&](const std::string& path) -> std::string {
        const std::string l = leaf(path);
        const size_t u = l.find('_');
        if (u != std::string::npos && u > 0 && std::all_of(l.begin(), l.begin() + static_cast<long>(u), [](char c) { return c >= '0' && c <= '9'; })) return l.substr(0, u);
        const std::string p = leaf(parent(path));
        return p.empty() ? std::string("process") : p;
    };
    struct File {
        std::string proc, kind;
        Table t;
    };
    std::vector<File> tables;
    bool any = false;
    for (const auto& [path, text] : files) {
        File f;
        f.proc = proc_of(path);
        const std::string l = leaf(path);
        for (const char* k : {"kernel_trace", "hip_api_trace", "hsa_api_trace", "rccl_api_trace", "memory_allocation_trace", "memory_copy_trace", "marker_api_trace", "agent_info"})
            if (l.find(k) != std::string::npos) f.kind = k;
        if (f.kind.empty()) continue;
        f.t = table_of(text, stop);
        if (stop.stop_requested()) return *why = "Stopped", false;
        if (f.kind != "agent_info") procs[f.proc].name = f.proc, any = true;
        tables.push_back(std::move(f));
    }
    if (!any) return *why = "no rocprofv3 CSV traces (kernel_trace.csv, hip_api_trace.csv, ...)", false;

    // The tracks: a group per process; RCCL's collectives side by side, first, when there are any.
    i32 rccl_group = -1;
    for (const File& f : tables)
        if (f.kind == "rccl_api_trace" && !f.t.rows.empty() && rccl_group < 0) rccl_group = static_cast<i32>(out->track("RCCL collectives", -1, TraceKind::kGroup, 0));
    u32 order = 1;
    for (u64 nth = 0; auto& [key, p] : procs) p.nth = nth++, p.group = static_cast<i32>(out->track("Process " + key, -1, TraceKind::kGroup, order++));
    if (procs.size() > 1)
        for (auto& [key, p] : procs) p.gpus = {p.group, "Process " + key};
    // (Each process counts its calls from 1: its own number apart from the others'.)
    auto pkey = [](const Proc& p, u64 corr) -> u64 { return corr ? (p.nth << 40) ^ corr : 0; };

    // "Agent 4", "GPU 0", "CPU 0": where memory is, as the timeline says it.
    GpuUse& use = *about->use;
    GpuTimeline gpus(out, about);
    for (const File& f : tables) {
        if (f.kind != "agent_info" || !procs.contains(f.proc)) continue;
        Proc& p = procs[f.proc];
        GpuNumbers& number = p.number;
        const Column type = f.t["Agent_Type"], logical = f.t["Logical_Node_Id"], node = logical ? logical : f.t["Node_Id"], product = f.t["Product_Name"], name = f.t["Name"];
        for (const auto& r : f.t.rows)
            if (type(r) == "GPU") number.add(num(node(r)));
        for (const auto& r : f.t.rows) {
            if (type(r) == "CPU") p.hosts.insert(num(node(r)));
            else if (type(r) == "GPU" && !product(r).empty()) gpus.name_gpu(p.gpus, number(num(node(r))), product(r) + " (" + name(r) + ")");
            else if (type(r) == "GPU" && !name(r).empty()) gpus.name_gpu(p.gpus, number(num(node(r))), name(r));
        }
    }
    auto on_host = [](const Proc& p, const std::string& agent) { return agent.starts_with("CPU") || (!agent.starts_with("GPU") && p.hosts.contains(agent_of(agent))); };
    // (rocprofv3 --agent-index type-relative says "GPU 0" itself.)
    auto gpu_of = [](const Proc& p, const std::string& agent) { return agent.starts_with("GPU") ? agent_of(agent) : p.number(agent_of(agent)); };
    auto place_of = [&](const Proc& p, const std::string& agent) { return on_host(p, agent) ? std::string("Host") : "GPU " + std::to_string(gpu_of(p, agent)); };

    // API calls first.
    for (const File& f : tables) {
        if (stop.stop_requested()) return *why = "Stopped", false;
        if (f.kind != "hip_api_trace" && f.kind != "hsa_api_trace" && f.kind != "rccl_api_trace" && f.kind != "marker_api_trace") continue;
        Proc& p = procs[f.proc];
        const Times times(f.t, &about->skipped);
        const Column thread = f.t["Thread_Id"], function = f.t["Function"], correlation = f.t["Correlation_Id"], domain = f.t["Domain"];
        for (const auto& r : f.t.rows) {
            u64 t0 = 0, t1 = 0;
            if (!times(r, &t0, &t1)) continue;
            const u64 tid = num(thread(r));
            auto it = p.threads.find(tid);
            if (it == p.threads.end()) it = p.threads.emplace(tid, out->track("Thread " + std::to_string(tid), p.group, TraceKind::kThread, 10000 + static_cast<u32>(p.threads.size()))).first;
            const std::string& fn = function(r);
            const u64 corr = pkey(p, num(correlation(r)));
            out->span(it->second, t0, t1, fn, corr, domain(r));
            if (f.kind == "marker_api_trace") ++about->markers;
            else ++about->api;
            if (f.kind == "rccl_api_trace" && rccl_group >= 0) {
                auto rt = p.rccl_track.find(0);
                if (rt == p.rccl_track.end()) rt = p.rccl_track.emplace(0, out->track("Process " + f.proc, rccl_group, TraceKind::kThread, static_cast<u32>(std::distance(procs.begin(), procs.find(f.proc))))).first;
                out->span(rt->second, t0, t1, fn, corr, "RCCL_API");
            }
        }
    }
    for (const File& f : tables) {
        if (stop.stop_requested()) return *why = "Stopped", false;
        Proc& p = procs[f.proc];
        if (f.kind == "kernel_trace") {
            const Times times(f.t, &about->skipped);
            const Column agent_id = f.t["Agent_Id"], queue_id = f.t["Queue_Id"], kernel = f.t["Kernel_Name"], correlation = f.t["Correlation_Id"], vgprs = f.t["VGPR_Count"], agprs = f.t["Accum_VGPR_Count"],
                         sgprs = f.t["SGPR_Count"], lds = f.t["LDS_Block_Size"], scratch = f.t["Scratch_Size"], dispatch = f.t["Dispatch_Id"];
            const Column group[] = {f.t["Workgroup_Size_X"], f.t["Workgroup_Size_Y"], f.t["Workgroup_Size_Z"]}, grid[] = {f.t["Grid_Size_X"], f.t["Grid_Size_Y"], f.t["Grid_Size_Z"]};
            const auto three = [](const Column (&of)[3], const Row& r) { return of[0](r) + "\xC3\x97" + of[1](r) + "\xC3\x97" + of[2](r); };
            for (const auto& r : f.t.rows) {
                u64 t0 = 0, t1 = 0;
                if (!times(r, &t0, &t1)) continue;
                GpuTimeline::Kernel k{.gpu = gpu_of(p, agent_id(r)), .queue = "Queue " + std::to_string(num(queue_id(r))), .name = kernel(r), .t0 = t0, .t1 = t1, .corr = pkey(p, num(correlation(r))), .id = dispatch(r), .registers = {}, .grid = {}, .workgroup = {}, .lds = {}, .scratch = {}};
                if (vgprs) k.registers = "VGPRs " + vgprs(r) + (num(agprs(r)) ? " (+" + agprs(r) + " AGPRs)" : "") + ", SGPRs " + sgprs(r);
                if (grid[0]) k.grid = three(grid, r);
                if (group[0]) k.workgroup = three(group, r);
                if (lds) k.lds = num(lds(r));
                if (scratch) k.scratch = num(scratch(r));
                gpus.kernel(p.gpus, k);
            }
        } else if (f.kind == "memory_copy_trace") {
            const Times times(f.t, &about->skipped);
            const Column direction = f.t["Direction"], correlation = f.t["Correlation_Id"], source = f.t["Source_Agent_Id"], destination = f.t["Destination_Agent_Id"];
            for (const auto& r : f.t.rows) {
                u64 t0 = 0, t1 = 0;
                if (!times(r, &t0, &t1)) continue;
                // (No size: rocprofv3's CSV has none.)
                gpus.copy(p.gpus, {.name = direction(r), .t0 = t0, .t1 = t1, .corr = pkey(p, num(correlation(r))), .bytes = {}, .from = source(r), .to = destination(r), .from_agent = gpu_of(p, source(r)), .to_agent = gpu_of(p, destination(r)), .between = direction(r) == "MEMORY_COPY_DEVICE_TO_DEVICE"});
            }
        }
    }

    // GPU memory: each allocation by its address, on the process it is of. (A free says no agent, or the first.)
    for (const File& f : tables) {
        if (stop.stop_requested()) return *why = "Stopped", false;
        if (f.kind != "memory_allocation_trace") continue;
        Proc& p = procs[f.proc];
        const Times times(f.t, &about->skipped);
        const Column operation = f.t["Operation"], agent = f.t["Agent_Id"], address = f.t["Address"], size = f.t["Allocation_Size"], correlation = f.t["Correlation_Id"];
        for (const auto& r : f.t.rows) {
            u64 t0 = 0, t1 = 0;
            if (!times(r, &t0, &t1)) continue;
            const std::string& op = operation(r);
            const bool frees = op.find("FREE") != std::string::npos;
            if (!frees && op.find("ALLOC") == std::string::npos) continue;
            const std::string place = place_of(p, agent(r));
            // (A free's is found by its address: any pool of its process's will do.)
            if (frees && !p.pools) continue;
            const u32 pool = frees ? p.first_pool : use.pool("Process " + f.proc, place, "", p.group, 3000 + p.pools);
            if (!frees && !p.pools) p.first_pool = pool;
            if (!frees && pool >= p.first_pool + p.pools) p.pools = pool - p.first_pool + 1;
            use.events.push_back({t0, num(address(r)), num(size(r)), pkey(p, num(correlation(r))), pool, -1, 0, frees, -1, !frees && !address(r).empty() && !num(address(r))});
        }
    }
    use.settle(out);
    about->no_source = "rocprofv3 keeps an API call's place only with its call stacks";
    about->kind = "rocprofv3 CSV";
    if (procs.size() > 1) about->program = std::to_string(procs.size()) + " processes";
    if (GpuTraffic& traffic = gpus.traffic; !traffic.copies.empty()) {
        gpu_traffic_tracks(&traffic, about->links_of, out);
        about->traffic = std::make_shared<GpuTraffic>(std::move(traffic));
    }
    if (!out->finish(stop)) return *why = "Stopped", false;
    if (!about->api && !about->dispatches && !about->copies && !about->markers && use.events.empty()) return *why = "nothing in the CSV files (traced without --kernel-trace, --hip-trace or --memory-allocation-trace?)", false;
    return true;
}

}  // namespace blit
