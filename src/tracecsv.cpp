// rocprofv3's CSV output (--output-format csv) as a trace: each process's
// HIP and RCCL calls and markers on its threads, its kernels on each GPU's
// queues, its copies, and its GPU memory in use over time (from
// --memory-allocation-trace); several processes' (the ranks of an MPI or
// RCCL job, each writing PID_*.csv in a folder of its own) on one
// timeline, with each one's RCCL collectives side by side. What was
// allocated and never freed is listed (TraceAbout::memory).
//
// The columns are found by their names in each file's header (rocprofv3's,
// ROCm 6.4 to 7.2): kernel_trace (Agent_Id, Queue_Id, Kernel_Name,
// Correlation_Id, Start_Timestamp, End_Timestamp, VGPR_Count...),
// hip_api_trace and rccl_api_trace and marker_api_trace (Domain, Function,
// Thread_Id, ...), memory_copy_trace (Direction, Source_Agent_Id,
// Destination_Agent_Id, ...), memory_allocation_trace (Operation,
// Agent_Id, Allocation_Size, Address, ...).
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>

#include "tracereaders.hpp"

namespace blit {

namespace {

// One CSV record's fields (quotes, doubled quotes, commas in quotes).
std::vector<std::string> csv_fields(std::string_view line) {
    std::vector<std::string> out;
    std::string f;
    bool q = false;
    for (size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (q) {
            if (c == '"' && i + 1 < line.size() && line[i + 1] == '"') f += '"', ++i;
            else if (c == '"') q = false;
            else f += c;
        } else if (c == '"') {
            q = true;
        } else if (c == ',') {
            out.push_back(std::move(f));
            f.clear();
        } else if (c != '\r') {
            f += c;
        }
    }
    out.push_back(std::move(f));
    return out;
}

struct Table {
    std::map<std::string, size_t> col;
    std::vector<std::vector<std::string>> rows;
    const std::string& at(const std::vector<std::string>& r, const char* name) const {
        static const std::string none;
        const auto it = col.find(name);
        return it != col.end() && it->second < r.size() ? r[it->second] : none;
    }
    bool has(const char* name) const { return col.contains(name); }
};

Table table_of(std::string_view text) {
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
            t.rows.push_back(std::move(f));
        }
    }
    return t;
}

u64 num(const std::string& s) { return std::strtoull(s.c_str(), nullptr, 0); }

// "Agent 2" or "2" -> 2.
u64 agent_of(const std::string& s) {
    const size_t d = s.find_first_of("0123456789");
    return d == std::string::npos ? 0 : std::strtoull(s.c_str() + d, nullptr, 10);
}

std::string leaf(const std::string& p) { return p.substr(p.find_last_of('/') + 1); }
std::string parent(const std::string& p) {
    const size_t s = p.find_last_of('/');
    return s == std::string::npos ? std::string() : p.substr(0, s);
}

std::string bytes_text(double b) {
    char buf[32];
    if (b >= 1024.0 * 1024 * 1024) std::snprintf(buf, sizeof buf, "%.2f GiB", b / (1024.0 * 1024 * 1024));
    else if (b >= 1024.0 * 1024) std::snprintf(buf, sizeof buf, "%.1f MiB", b / (1024.0 * 1024));
    else if (b >= 1024.0) std::snprintf(buf, sizeof buf, "%.1f KiB", b / 1024.0);
    else std::snprintf(buf, sizeof buf, "%.0f B", b);
    return buf;
}

}  // namespace

bool looks_like_rocprof_csv(const std::string& path) {
    const std::string l = leaf(path);
    for (const char* k : {"kernel_trace.csv", "hip_api_trace.csv", "rccl_api_trace.csv", "memory_allocation_trace.csv", "memory_copy_trace.csv", "marker_api_trace.csv"})
        if (l.ends_with(k)) return true;
    return false;
}

bool read_rocprof_csv(const std::vector<std::pair<std::string, std::string>>& files, TraceIndex* out, TraceAbout* about, std::string* why) {
    // (Each file's process: its name's PID_ prefix, else its folder's name.)
    struct Proc {
        std::string name;
        i32 group = -1, gpus = -1;
        u32 copies = 0;
        bool have_copies = false;
        std::map<u64, u32> threads, rccl_track, memory;  // tid -> track; ...; agent -> counter track
        std::map<std::pair<u64, u64>, u32> queues;        // (agent, queue) -> track
        std::map<u64, std::string> api_by_corr;            // (for what made an allocation)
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
    for (const auto& [path, text] : files) {
        File f;
        f.proc = proc_of(path);
        const std::string l = leaf(path);
        for (const char* k : {"kernel_trace", "hip_api_trace", "hsa_api_trace", "rccl_api_trace", "memory_allocation_trace", "memory_copy_trace", "marker_api_trace"})
            if (l.find(k) != std::string::npos) f.kind = k;
        if (f.kind.empty()) continue;
        f.t = table_of(text);
        procs[f.proc].name = f.proc;
        tables.push_back(std::move(f));
    }
    if (tables.empty()) return *why = "no rocprofv3 CSV traces (kernel_trace.csv, hip_api_trace.csv, ...)", false;

    // The tracks: a group per process; RCCL's collectives side by side, first, when there are any.
    i32 rccl_group = -1;
    for (const File& f : tables)
        if (f.kind == "rccl_api_trace" && !f.t.rows.empty() && rccl_group < 0) rccl_group = static_cast<i32>(out->track("RCCL collectives", -1, TraceKind::kGroup, 0));
    u32 order = 1;
    for (auto& [key, p] : procs) p.group = static_cast<i32>(out->track(procs.size() > 1 ? "Process " + key : "Process " + key, -1, TraceKind::kGroup, order++));
    auto pkey = [&](const std::string& proc, u64 corr) -> u64 { return corr ? (std::strtoull(proc.c_str(), nullptr, 10) << 40) ^ corr : 0; };

    // API calls first (their names, for what made an allocation).
    for (const File& f : tables) {
        if (f.kind != "hip_api_trace" && f.kind != "hsa_api_trace" && f.kind != "rccl_api_trace" && f.kind != "marker_api_trace") continue;
        Proc& p = procs[f.proc];
        for (const auto& r : f.t.rows) {
            const u64 tid = num(f.t.at(r, "Thread_Id"));
            auto it = p.threads.find(tid);
            if (it == p.threads.end()) it = p.threads.emplace(tid, out->track("Thread " + std::to_string(tid), p.group, TraceKind::kThread, 10 + static_cast<u32>(p.threads.size()))).first;
            const std::string& fn = f.t.at(r, "Function");
            const u64 corr = num(f.t.at(r, "Correlation_Id"));
            const u64 t0 = num(f.t.at(r, "Start_Timestamp")), t1 = std::max(t0, num(f.t.at(r, "End_Timestamp")));
            out->span(it->second, t0, t1, fn, pkey(f.proc, corr), f.t.at(r, "Domain"));
            if (f.kind == "marker_api_trace") ++about->markers;
            else ++about->api;
            if (corr) p.api_by_corr[corr] = fn;
            if (f.kind == "rccl_api_trace" && rccl_group >= 0) {
                auto rt = p.rccl_track.find(0);
                if (rt == p.rccl_track.end()) rt = p.rccl_track.emplace(0, out->track("Process " + f.proc, rccl_group, TraceKind::kThread, static_cast<u32>(std::distance(procs.begin(), procs.find(f.proc))))).first;
                out->span(rt->second, t0, t1, fn, pkey(f.proc, corr), "RCCL_API");
            }
        }
    }
    for (const File& f : tables) {
        Proc& p = procs[f.proc];
        if (f.kind == "kernel_trace") {
            for (const auto& r : f.t.rows) {
                const u64 agent = agent_of(f.t.at(r, "Agent_Id")), queue = num(f.t.at(r, "Queue_Id"));
                if (p.gpus < 0) p.gpus = static_cast<i32>(out->track("GPUs", p.group, TraceKind::kGroup, 1));
                auto it = p.queues.find({agent, queue});
                if (it == p.queues.end()) it = p.queues.emplace(std::pair{agent, queue}, out->track("GPU " + std::to_string(agent) + " queue " + std::to_string(queue), p.gpus, TraceKind::kQueue, static_cast<u32>(p.queues.size()))).first;
                std::string detail;
                if (f.t.has("VGPR_Count")) {
                    detail = "VGPRs " + f.t.at(r, "VGPR_Count");
                    if (num(f.t.at(r, "Accum_VGPR_Count"))) detail += " (+" + f.t.at(r, "Accum_VGPR_Count") + " AGPRs)";
                    detail += ", SGPRs " + f.t.at(r, "SGPR_Count") + ", LDS " + f.t.at(r, "LDS_Block_Size") + " B";
                    if (num(f.t.at(r, "Scratch_Size"))) detail += ", scratch " + f.t.at(r, "Scratch_Size") + " B";
                    detail += ", workgroup " + f.t.at(r, "Workgroup_Size_X") + "x" + f.t.at(r, "Workgroup_Size_Y") + "x" + f.t.at(r, "Workgroup_Size_Z") + ", grid " + f.t.at(r, "Grid_Size_X") + "x" + f.t.at(r, "Grid_Size_Y") + "x" + f.t.at(r, "Grid_Size_Z");
                }
                const u64 t0 = num(f.t.at(r, "Start_Timestamp")), t1 = std::max(t0, num(f.t.at(r, "End_Timestamp")));
                out->span(it->second, t0, t1, f.t.at(r, "Kernel_Name"), pkey(f.proc, num(f.t.at(r, "Correlation_Id"))), detail);
                ++about->dispatches;
            }
        } else if (f.kind == "memory_copy_trace") {
            if (!p.have_copies) p.copies = out->track("Copies", p.group, TraceKind::kCopy, 2), p.have_copies = true;
            for (const auto& r : f.t.rows) {
                const u64 t0 = num(f.t.at(r, "Start_Timestamp")), t1 = std::max(t0, num(f.t.at(r, "End_Timestamp")));
                std::string name = f.t.at(r, "Direction");
                if (name.starts_with("MEMORY_COPY_")) name = name.substr(12);
                out->span(p.copies, t0, t1, name, pkey(f.proc, num(f.t.at(r, "Correlation_Id"))), f.t.at(r, "Source_Agent_Id") + " to " + f.t.at(r, "Destination_Agent_Id"));
                ++about->copies;
            }
        }
    }

    // GPU memory in use: each allocation by its address, a free taking away what was there.
    std::string report;
    for (const File& f : tables) {
        if (f.kind != "memory_allocation_trace") continue;
        Proc& p = procs[f.proc];
        struct Live {
            u64 size, agent, t, corr;
        };
        std::map<u64, Live> live;
        std::map<u64, double> in_use, peak;
        std::map<u64, u64> peak_t;
        u64 allocs = 0, frees = 0, unknown = 0;
        std::vector<std::vector<std::string>> rows = f.t.rows;
        std::ranges::stable_sort(rows, [&](const auto& a, const auto& b) { return num(f.t.at(a, "Start_Timestamp")) < num(f.t.at(b, "Start_Timestamp")); });
        auto counter = [&](u64 agent) {
            auto it = p.memory.find(agent);
            if (it == p.memory.end()) it = p.memory.emplace(agent, out->track("GPU " + std::to_string(agent) + " memory in use (MiB)", p.group, TraceKind::kCounter, 3 + static_cast<u32>(p.memory.size()))).first;
            return it->second;
        };
        for (const auto& r : rows) {
            const std::string& op = f.t.at(r, "Operation");
            const u64 t = num(f.t.at(r, "Start_Timestamp")), addr = num(f.t.at(r, "Address"));
            if (op.find("FREE") != std::string::npos) {
                const auto it = live.find(addr);
                if (it == live.end()) {
                    ++unknown;
                    continue;
                }
                ++frees;
                in_use[it->second.agent] -= static_cast<double>(it->second.size);
                out->counter(counter(it->second.agent), t, in_use[it->second.agent] / (1024.0 * 1024.0));
                live.erase(it);
            } else if (op.find("ALLOCATE") != std::string::npos || op.find("ALLOC") != std::string::npos) {
                const u64 agent = agent_of(f.t.at(r, "Agent_Id")), size = num(f.t.at(r, "Allocation_Size"));
                ++allocs;
                live[addr] = {size, agent, t, num(f.t.at(r, "Correlation_Id"))};
                in_use[agent] += static_cast<double>(size);
                if (in_use[agent] > peak[agent]) peak[agent] = in_use[agent], peak_t[agent] = t;
                out->counter(counter(agent), t, in_use[agent] / (1024.0 * 1024.0));
            }
        }
        report += "## Process " + f.proc + "\n\n" + std::to_string(allocs) + " allocations, " + std::to_string(frees) + " frees";
        if (unknown) report += " (" + std::to_string(unknown) + " frees of memory allocated before the trace began)";
        report += ".\n\n| GPU | Peak in use | Left at exit |\n|---|---|---|\n";
        for (const auto& [agent, pk] : peak) report += "| " + std::to_string(agent) + " | " + bytes_text(pk) + " | " + bytes_text(std::max(0.0, in_use[agent])) + " |\n";
        report += "\n";
        if (!live.empty()) {
            std::vector<std::pair<u64, Live>> left(live.begin(), live.end());
            std::ranges::stable_sort(left, [](const auto& a, const auto& b) { return a.second.size > b.second.size; });
            report += "Never freed (" + std::to_string(left.size()) + ", largest first):\n\n| Address | Size | GPU | Allocated by | Correlation |\n|---|---|---|---|---|\n";
            for (size_t i = 0; i < left.size() && i < 50; ++i) {
                char a[24];
                std::snprintf(a, sizeof a, "0x%llx", static_cast<unsigned long long>(left[i].first));
                const auto by = p.api_by_corr.find(left[i].second.corr);
                report += std::string("| `") + a + "` | " + bytes_text(static_cast<double>(left[i].second.size)) + " | " + std::to_string(left[i].second.agent) + " | " + (by == p.api_by_corr.end() ? std::string("?") : "`" + by->second + "`") + " | " + std::to_string(left[i].second.corr) + " |\n";
            }
            if (left.size() > 50) report += "\n(and " + std::to_string(left.size() - 50) + " more)\n";
            report += "\n";
        } else {
            report += "Everything allocated was freed.\n\n";
        }
    }
    if (!report.empty()) about->memory = "# GPU memory\n\n" + report;
    about->kind = "rocprofv3 CSV";
    if (procs.size() > 1) about->program = std::to_string(procs.size()) + " processes";
    out->finish();
    if (!about->api && !about->dispatches && !about->copies && !about->markers && about->memory.empty()) return *why = "nothing in the CSV files (traced without --kernel-trace, --hip-trace or --memory-allocation-trace?)", false;
    return true;
}

}  // namespace blit
