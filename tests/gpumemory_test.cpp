// One program as each vendor's tools trace it: AMD's rocprofv3 as a rocpd
// database and as CSV files, NVIDIA's Nsight Systems, and PyTorch's
// profiler (tracereaders.hpp). What was in use, the holes, the leak
// (gpumemory.hpp) and the copies that could have run beside its kernels
// (gpucopies.hpp) are the same whoever traced it.
//
// The program: 64 MiB of weights and a 16 MiB buffer; then eight steps of
// 1 ms, each allocating 4 MiB that it never frees and 4 MiB that it does,
// right after one another, copying 16 MiB in (a call that waits), running
// a kernel for 400 us, copying 1 MiB out. The buffer is freed at the end.
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <unistd.h>

#include "amount.hpp"
#include "gpucopies.hpp"
#include "gpumemory.hpp"
#include "nsysexport.hpp"
#include "sql.hpp"
#include "tracereaders.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
static void has(const std::string& what, const std::string& got, const std::string& want) {
    if (got.find(want) != std::string::npos) return;
    std::printf("FAIL: %s\n    expected %s\n    in       %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

// ---------------------------------------------------------------- the program

constexpr u64 kMiB = 1 << 20, kWeights = 0x10000000, kBuffer = kWeights + 64 * kMiB, kSteps = kBuffer + 16 * kMiB;
constexpr u64 kStart = 5'000'000'000;

struct Call {
    std::string does;  // "alloc", "free", "in", "out", "launch"
    u64 t0, t1;        // us
    int corr;
    u64 address = 0, bytes = 0;
    u64 w0 = 0, w1 = 0;  // the GPU's work
};
struct Step {
    u64 t0, t1;
    std::string name;
};
static std::vector<Call> calls;
static std::vector<Step> steps;

static void program() {
    int corr = 0;
    calls.push_back({"alloc", 10, 15, ++corr, kWeights, 64 * kMiB});
    calls.push_back({"alloc", 20, 25, ++corr, kBuffer, 16 * kMiB});
    for (u64 i = 0; i < 8; ++i) {
        const u64 t = 100 + i * 1000, at = kSteps + i * 8 * kMiB;
        steps.push_back({t, t + 900, "step " + std::to_string(i)});
        calls.push_back({"alloc", t + 10, t + 12, ++corr, at, 4 * kMiB});
        calls.push_back({"alloc", t + 20, t + 22, ++corr, at + 4 * kMiB, 4 * kMiB});
        calls.push_back({"in", t + 30, t + 320, ++corr, 0, 16 * kMiB, t + 100, t + 300});
        calls.push_back({"launch", t + 330, t + 335, ++corr, 0, 0, t + 350, t + 750});
        calls.push_back({"out", t + 340, t + 345, ++corr, 0, kMiB, t + 750, t + 780});
        calls.push_back({"free", t + 790, t + 795, ++corr, at + 4 * kMiB, 4 * kMiB});
    }
    calls.push_back({"free", 8500, 8505, ++corr, kBuffer, 16 * kMiB});
}
static std::string ns(u64 us) { return std::to_string(kStart + us * 1000); }
static std::string num(u64 n) { return std::to_string(n); }
static std::string hip(const std::string& does) { return does == "alloc" ? "hipMalloc" : does == "free" ? "hipFree" : does == "in" ? "hipMemcpy" : does == "out" ? "hipMemcpyAsync" : "hipLaunchKernel"; }
static std::string cuda(const std::string& does) { return "cuda" + hip(does).substr(3); }

// ---------------------------------------------------------------- the traces

struct Trace {
    TraceIndex ix;
    TraceAbout about;
    GpuMemory memory;
    CopyReport copies;
};
static void done(Trace* t, bool read, const std::string& why, const char* what) {
    if (!read) std::printf("FAIL: %s not read: %s\n", what, why.c_str()), ++failed;
    t->memory = gpu_memory(t->ix, *t->about.use);
    t->copies = gpu_copies(t->ix, *t->about.use);
}

static std::unique_ptr<SqlDb> empty_db(const std::string& path, std::string* why) {
    std::filesystem::remove(path);
    std::ofstream(path).close();
    return SqlDb::open_file(path, why, true);
}
static void run(SqlDb& db, const std::string& sql) {
    SqlSaid s;
    db.ask(sql, 1, {}, "", true, &s);
    if (!s.why.empty()) std::printf("FAIL: %s in %s\n", s.why.c_str(), sql.c_str()), ++failed;
}

// rocpd's views, as tables of the columns they have (rocprofiler-sdk's data_views.sql).
// (full: an allocation more, which the GPU has no room for: at address 0, as rocprofv3 writes one that failed.)
static void rocpd(Trace* t, const std::string& path, bool full = false) {
    std::string why;
    const auto db = empty_db(path, &why);
    for (const char* q : {
             "CREATE TABLE rocpd_metadata (id INTEGER, tag TEXT, value TEXT)",
             "INSERT INTO rocpd_metadata VALUES (1, 'schema_version', '3')",
             "CREATE TABLE processes (pid INTEGER, command TEXT, hostname TEXT, start INTEGER)",
             "INSERT INTO processes VALUES (4242, '/work/train --steps 8', 'node', 0)",
             "CREATE TABLE rocpd_info_agent (absolute_index INTEGER, type TEXT, name TEXT, product_name TEXT)",
             "INSERT INTO rocpd_info_agent VALUES (0, 'GPU', 'gfx942', 'Test GPU')",
             "CREATE TABLE regions (category TEXT, name TEXT, pid INTEGER, tid INTEGER, start INTEGER, \"end\" INTEGER, stack_id INTEGER, line_info TEXT)",
             "CREATE TABLE kernels (name TEXT, agent_abs_index INTEGER, queue TEXT, queue_id INTEGER, start INTEGER, \"end\" INTEGER, stack_id INTEGER, grid_x, grid_y, grid_z, workgroup_x, workgroup_y, workgroup_z, lds_size, scratch_size, dispatch_id)",
             "CREATE TABLE memory_copies (name TEXT, start INTEGER, \"end\" INTEGER, stack_id INTEGER, size INTEGER, src_device TEXT, dst_device TEXT, src_agent_abs_index INTEGER, dst_agent_abs_index INTEGER)",
             "CREATE TABLE memory_allocations (pid INTEGER, start INTEGER, type TEXT, level TEXT, agent_abs_index INTEGER, agent_type TEXT, address INTEGER, size INTEGER, stack_id INTEGER)",
             "INSERT INTO memory_allocations VALUES (4242, 5000000001, 'ALLOC', 'SCRATCH', 0, 'GPU', 77, 1048576, 0)",
         })
        run(*db, q);
    for (const Step& s : steps) run(*db, "INSERT INTO regions VALUES ('MARKER_CORE_RANGE_API', '" + s.name + "', 4242, 4242, " + ns(s.t0) + ", " + ns(s.t1) + ", 0, '{}')");
    for (const Call& c : calls) {
        const std::string corr = num(static_cast<u64>(c.corr));
        run(*db, "INSERT INTO regions VALUES ('HIP_RUNTIME_API_EXT', '" + hip(c.does) + "', 4242, 4242, " + ns(c.t0) + ", " + ns(c.t1) + ", " + corr + ", '{}')");
        // (A free says neither its size nor its agent.)
        if (c.does == "alloc") run(*db, "INSERT INTO memory_allocations VALUES (4242, " + ns(c.t0 + 1) + ", 'ALLOC', 'REAL', 0, 'GPU', " + num(c.address) + ", " + num(c.bytes) + ", " + corr + ")");
        if (c.does == "free") run(*db, "INSERT INTO memory_allocations VALUES (4242, " + ns(c.t0 + 1) + ", 'FREE', 'REAL', NULL, NULL, " + num(c.address) + ", 0, " + corr + ")");
        if (c.does == "launch") run(*db, "INSERT INTO kernels VALUES ('forward', 0, 'Queue 1', 1, " + ns(c.w0) + ", " + ns(c.w1) + ", " + corr + ", 64, 1, 1, 64, 1, 1, 0, 0, 1)");
        if (c.does == "in" || c.does == "out")
            run(*db, std::string("INSERT INTO memory_copies VALUES ('MEMORY_COPY_") + (c.does == "in" ? "HOST_TO_DEVICE" : "DEVICE_TO_HOST") + "', " + ns(c.w0) + ", " + ns(c.w1) + ", " + corr + ", " + num(c.bytes) + ", 'a', 'b', " + (c.does == "in" ? "1, 0" : "0, 1") + ")");
    }
    if (full) {
        run(*db, "INSERT INTO regions VALUES ('HIP_RUNTIME_API_EXT', 'hipMalloc', 4242, 4242, " + ns(9000) + ", " + ns(9001) + ", 999, '{}')");
        run(*db, "INSERT INTO memory_allocations VALUES (4242, " + ns(9000) + ", 'ALLOC', 'REAL', 0, 'GPU', 0, 21474836480, 999)");
    }
    done(t, read_rocpd_trace(*db, {}, &t->ix, &t->about, &why), why, "rocpd");
}

static void csv(Trace* t, bool full = false) {
    std::string api = "\"Domain\",\"Function\",\"Process_Id\",\"Thread_Id\",\"Correlation_Id\",\"Start_Timestamp\",\"End_Timestamp\"\n", marks = api;
    std::string kernels = "\"Kind\",\"Agent_Id\",\"Queue_Id\",\"Kernel_Name\",\"Correlation_Id\",\"Start_Timestamp\",\"End_Timestamp\",\"Dispatch_Id\",\"Grid_Size_X\",\"Grid_Size_Y\",\"Grid_Size_Z\",\"Workgroup_Size_X\",\"Workgroup_Size_Y\",\"Workgroup_Size_Z\",\"LDS_Block_Size\",\"Scratch_Size\"\n";
    std::string copies = "\"Kind\",\"Direction\",\"Source_Agent_Id\",\"Destination_Agent_Id\",\"Correlation_Id\",\"Start_Timestamp\",\"End_Timestamp\"\n";
    std::string memory = "\"Kind\",\"Operation\",\"Agent_Id\",\"Allocation_Size\",\"Address\",\"Correlation_Id\",\"Start_Timestamp\",\"End_Timestamp\"\n";
    const auto row = [](std::initializer_list<std::string> cells) {
        std::string s;
        for (const std::string& c : cells) s += (s.empty() ? "\"" : ",\"") + c + "\"";
        return s + "\n";
    };
    // (1000: a ROCTx range's id, no call's.)
    for (const Step& s : steps) marks += row({"MARKER_CORE_RANGE_API", s.name, "4242", "4242", "1000", ns(s.t0), ns(s.t1)});
    // Some of the host's memory too: agent 1 is a CPU.
    memory += row({"MEMORY_ALLOCATION", "MEMORY_ALLOCATION_ALLOCATE", "Agent 1", "4096", "0x7000", "0", ns(11), ns(12)});
    for (const Call& c : calls) {
        const std::string corr = num(static_cast<u64>(c.corr));
        api += row({"HIP_RUNTIME_API", hip(c.does), "4242", "4242", corr, ns(c.t0), ns(c.t1)});
        if (c.does == "alloc") memory += row({"MEMORY_ALLOCATION", "MEMORY_ALLOCATION_ALLOCATE", "Agent 0", num(c.bytes), num(c.address), corr, ns(c.t0 + 1), ns(c.t1)});
        if (c.does == "free") memory += row({"MEMORY_ALLOCATION", "MEMORY_ALLOCATION_FREE", "", "0", num(c.address), corr, ns(c.t0 + 1), ns(c.t1)});
        if (c.does == "launch") kernels += row({"KERNEL_DISPATCH", "Agent 0", "1", "forward", corr, ns(c.w0), ns(c.w1), "1", "64", "1", "1", "64", "1", "1", "0", "0"});
        if (c.does == "in") copies += row({"MEMORY_COPY", "MEMORY_COPY_HOST_TO_DEVICE", "Agent 1", "Agent 0", corr, ns(c.w0), ns(c.w1)});
        if (c.does == "out") copies += row({"MEMORY_COPY", "MEMORY_COPY_DEVICE_TO_HOST", "Agent 0", "Agent 1", corr, ns(c.w0), ns(c.w1)});
    }
    if (full) {
        api += row({"HIP_RUNTIME_API", "hipMalloc", "4242", "4242", "999", ns(9000), ns(9001)});
        memory += row({"MEMORY_ALLOCATION", "MEMORY_ALLOCATION_ALLOCATE", "Agent 0", "21474836480", "0x0000000000000000", "999", ns(9000), ns(9001)});
    }
    const std::string agents = "\"Node_Id\",\"Logical_Node_Id\",\"Agent_Type\",\"Name\",\"Product_Name\"\n\"0\",\"0\",\"GPU\",\"gfx942\",\"Test GPU\"\n\"1\",\"1\",\"CPU\",\"a CPU\",\"a CPU\"\n", d = "/r/n/4242/4242_";
    std::string why;
    done(t, read_rocprof_csv({{d + "agent_info.csv", agents}, {d + "hip_api_trace.csv", api}, {d + "marker_api_trace.csv", marks}, {d + "kernel_trace.csv", kernels}, {d + "memory_copy_trace.csv", copies}, {d + "memory_allocation_trace.csv", memory}}, &t->ix, &t->about, &why), why, "CSV");
}

// (addresses: whether this Nsight Systems' table has them, as newer ones' do; pinned: the host's side of the copies.)
static void nsys(Trace* t, const std::string& path, bool addresses, bool pinned) {
    std::string why;
    const auto db = empty_db(path, &why);
    const u64 process = (1ull << 48) | (4242ull << 24), thread = process | 4242;
    const std::string g = num(thread), p = num(process);
    for (const std::string& q : std::initializer_list<std::string>{
             "CREATE TABLE StringIds (id INTEGER PRIMARY KEY, value TEXT NOT NULL)",
             "INSERT INTO StringIds VALUES (1, 'cudaMalloc_v3020'), (2, 'cudaFree_v3020'), (3, 'cudaMemcpy_v3020'), (4, 'cudaMemcpyAsync_v3020'), (5, 'cudaLaunchKernel_v7000'), (6, 'forward')",
             "CREATE TABLE TARGET_INFO_SYSTEM_ENV (name TEXT, value TEXT)",
             "CREATE TABLE PROCESSES (globalPid INTEGER, pid INTEGER, name TEXT)",
             "INSERT INTO PROCESSES VALUES (" + p + ", 4242, '/work/train')",
             "CREATE TABLE NVTX_EVENTS (start INTEGER, \"end\" INTEGER, eventType INTEGER, category INTEGER, text TEXT, globalTid INTEGER, textId INTEGER, domainId INTEGER)",
             "CREATE TABLE CUPTI_ACTIVITY_KIND_RUNTIME (start INTEGER, \"end\" INTEGER, globalTid INTEGER, correlationId INTEGER, nameId INTEGER, returnValue INTEGER)",
             "CREATE TABLE CUPTI_ACTIVITY_KIND_KERNEL (start INTEGER, \"end\" INTEGER, deviceId INTEGER, contextId INTEGER, streamId INTEGER, correlationId INTEGER, globalPid INTEGER, demangledName INTEGER, shortName INTEGER,"
             " gridX INTEGER, gridY INTEGER, gridZ INTEGER, blockX INTEGER, blockY INTEGER, blockZ INTEGER)",
             "CREATE TABLE CUPTI_ACTIVITY_KIND_MEMCPY (start INTEGER, \"end\" INTEGER, deviceId INTEGER, contextId INTEGER, streamId INTEGER, correlationId INTEGER, globalPid INTEGER, bytes INTEGER, copyKind INTEGER, srcKind INTEGER, dstKind INTEGER)",
             "CREATE TABLE ENUM_CUDA_MEMCPY_OPER (id INTEGER, name TEXT, label TEXT)",
             "INSERT INTO ENUM_CUDA_MEMCPY_OPER VALUES (1, 'HTOD', 'Host-to-Device'), (2, 'DTOH', 'Device-to-Host')",
             "CREATE TABLE ENUM_CUDA_MEM_KIND (id INTEGER, name TEXT, label TEXT)",
             "INSERT INTO ENUM_CUDA_MEM_KIND VALUES (0, 'G', 'Pageable'), (1, 'P', 'Pinned'), (2, 'D', 'Device')",
             "CREATE TABLE ENUM_CUDA_DEV_MEM_EVENT_OPER (id INTEGER, name TEXT, label TEXT)",
             "INSERT INTO ENUM_CUDA_DEV_MEM_EVENT_OPER VALUES (0, 'A', 'Allocation'), (1, 'D', 'Deallocation')",
             std::string("CREATE TABLE CUDA_GPU_MEMORY_USAGE_EVENTS (start INTEGER, globalPid INTEGER, deviceId INTEGER, bytes INTEGER, memKind INTEGER, memoryOperationType INTEGER") + (addresses ? ", address INTEGER, correlationId INTEGER, name INTEGER)" : ")"),
         })
        run(*db, q);
    for (const Step& s : steps) run(*db, "INSERT INTO NVTX_EVENTS VALUES (" + ns(s.t0) + ", " + ns(s.t1) + ", 59, NULL, '" + s.name + "', " + g + ", NULL, 0)");
    for (const Call& c : calls) {
        const std::string corr = num(static_cast<u64>(c.corr)), name = c.does == "alloc" ? "1" : c.does == "free" ? "2" : c.does == "in" ? "3" : c.does == "out" ? "4" : "5";
        run(*db, "INSERT INTO CUPTI_ACTIVITY_KIND_RUNTIME VALUES (" + ns(c.t0) + ", " + ns(c.t1) + ", " + g + ", " + corr + ", " + name + ", 0)");
        if (c.does == "alloc" || c.does == "free")
            run(*db, "INSERT INTO CUDA_GPU_MEMORY_USAGE_EVENTS VALUES (" + ns(c.t0 + 1) + ", " + p + ", 0, " + num(c.bytes) + ", 2, " + (c.does == "free" ? "1" : "0") + (addresses ? ", " + num(c.address) + ", " + corr + ", NULL)" : ")"));
        if (c.does == "launch") run(*db, "INSERT INTO CUPTI_ACTIVITY_KIND_KERNEL VALUES (" + ns(c.w0) + ", " + ns(c.w1) + ", 0, 1, 7, " + corr + ", " + p + ", 6, 6, 1, 1, 1, 64, 1, 1)");
        const std::string host = pinned ? "1" : "0";
        if (c.does == "in" || c.does == "out") run(*db, "INSERT INTO CUPTI_ACTIVITY_KIND_MEMCPY VALUES (" + ns(c.w0) + ", " + ns(c.w1) + ", 0, 1, 7, " + corr + ", " + p + ", " + num(c.bytes) + ", " + (c.does == "in" ? "1, " + host + ", 2" : "2, 2, " + host) + ")");
    }
    done(t, read_nsys_trace({{"train", db.get()}}, {}, &t->ix, &t->about, &why), why, "Nsight Systems");
}

// PyTorch's: its allocator's blocks as instants, no call's id in them.
static void torch(Trace* t) {
    std::string e;
    const auto us = [](u64 v) { return std::to_string(1'000'000 + v); };
    const auto add = [&](const std::string& s) { e += (e.empty() ? "" : ",\n") + s; };
    const auto span = [&](const std::string& cat, const std::string& name, const std::string& pid, const std::string& tid, u64 t0, u64 t1, const std::string& args) {
        add("{\"ph\":\"X\",\"cat\":\"" + cat + "\",\"name\":\"" + name + "\",\"pid\":" + pid + ",\"tid\":" + tid + ",\"ts\":" + us(t0) + ",\"dur\":" + num(t1 - t0) + ",\"args\":{" + args + "}}");
    };
    for (const Step& s : steps) span("user_annotation", "ProfilerStep#" + s.name.substr(5), "4242", "4242", s.t0, s.t1, "");
    for (const Call& c : calls) {
        const std::string corr = num(static_cast<u64>(c.corr));
        if (c.does == "alloc" || c.does == "free") {
            span("cpu_op", c.does == "alloc" ? "aten::empty" : "aten::del", "4242", "4242", c.t0, c.t1, "");
            add("{\"ph\":\"i\",\"cat\":\"cpu_instant_event\",\"s\":\"t\",\"name\":\"[memory]\",\"pid\":4242,\"tid\":4242,\"ts\":" + us(c.t0 + 1) + ",\"args\":{\"Total Reserved\":0,\"Total Allocated\":0,\"Bytes\":" + (c.does == "free" ? "-" : "") + num(c.bytes) + ",\"Addr\":" + num(c.address) + ",\"Device Id\":0,\"Device Type\":1}}");
            continue;
        }
        span("cuda_runtime", cuda(c.does), "4242", "4242", c.t0, c.t1, "\"correlation\":" + corr);
        const std::string at = "\"device\":0,\"stream\":7,\"correlation\":" + corr;
        if (c.does == "launch") span("kernel", "forward", "0", "7", c.w0, c.w1, at);
        else span("gpu_memcpy", c.does == "in" ? "Memcpy HtoD (Pinned -> Device)" : "Memcpy DtoH (Device -> Pinned)", "0", "7", c.w0, c.w1, at + ",\"bytes\":" + num(c.bytes));
        add("{\"ph\":\"s\",\"cat\":\"ac2g\",\"id\":" + corr + ",\"pid\":4242,\"tid\":4242,\"ts\":" + us(c.t0) + ",\"name\":\"ac2g\"}");
        add("{\"ph\":\"f\",\"bp\":\"e\",\"cat\":\"ac2g\",\"id\":" + corr + ",\"pid\":0,\"tid\":7,\"ts\":" + us(c.w0) + ",\"name\":\"ac2g\"}");
    }
    std::string why;
    done(t, read_chrome_trace("{\"traceEvents\":[" + e + "]}", &t->ix, &t->about, &why), why, "PyTorch's trace");
}

// ---------------------------------------------------------------- what they say

// CUDA's names as HIP's.
static std::string as_hip(std::string s) {
    for (size_t i = 0; (i = s.find("cuda", i)) != std::string::npos; i += 3)
        if (s.compare(i, 5, "cudaM") == 0 && s.compare(i, 15, "cudaMemcpyAsync") != 0) s.replace(i, 4, "hip");
    return s;
}
static u32 gpu_pool(const Trace& t) {
    for (u32 k = 0; k < t.about.use->pools.size(); ++k)
        if (t.about.use->pools[k].place == "GPU 0") return k;
    return 0;
}
static std::string all_of(const Trace& t) {
    const DiagramPage p = gpu_memory_page(t.ix, *t.about.use, t.memory, "x");
    std::string s = p.title + "\n" + p.heading + "\n";
    for (const DiagramPart& d : p.diagrams) {
        s += d.name + "\n" + d.about + "\n";
        for (const DiagramPlot& plot : *d.plots)
            for (const DiagramPlot::Line& l : plot.lines) {
                s += plot.title + ", " + l.name + ":";
                for (size_t i = 0; i < l.x.size(); ++i) s += " " + std::to_string(l.x[i]) + "=" + std::to_string(l.y[i]);
                s += "\n";
            }
    }
    return as_hip(s + p.details);
}
static std::string numbers(const Trace& t) {
    const GpuPoolStory& p = t.memory.pools[gpu_pool(t)];
    return num(p.allocations) + " allocated " + num(p.frees) + " freed, most " + gpu_bytes(p.peak) + " at " + gpu_time(p.peak_t) + ", left " + gpu_bytes(p.left) + " in " + num(p.blocks_left) + ", worst " + gpu_bytes(p.worst.free) + " in " + num(p.worst.count) + " largest " + gpu_bytes(p.worst.largest);
}
// The GPU's tracks, each under its group: how many spans, and the first one's name and words.
static std::string gpu_tracks(const Trace& t) {
    std::string s;
    for (u32 k = 0; k < t.ix.tracks().size(); ++k) {
        const TraceTrack& tr = t.ix.tracks()[k];
        if (tr.kind != TraceKind::kQueue && tr.kind != TraceKind::kCopy) continue;
        const TraceSpan* first = nullptr;
        u64 n = 0;
        for (const TraceSpan& p : t.ix.spans())
            if (p.track == k && !n++) first = &p;
        s += (tr.parent < 0 ? std::string() : t.ix.tracks()[static_cast<size_t>(tr.parent)].name + " / ") + tr.name + ": " + num(n) + ", " + (first ? t.ix.name_of(first->name) + " | " + t.ix.detail_of(first->detail) : std::string()) + "\n";
    }
    return s;
}

static std::string copies(const Trace& t) {
    const CopyDevice& d = (t.copies.devices.empty() ? CopyDevice{} : t.copies.devices[0]);
    std::string s = num(d.copies) + " copies " + gpu_time(d.time) + ", beside " + gpu_time(d.beside) + ", save " + gpu_time(d.saved) + ", nothing for " + num(d.nothing);
    for (const CopyGroup& g : t.copies.groups) s += "; " + copy_group_words(*t.about.use, g) + " (" + copy_why(g.why) + ")";
    return as_hip(s);
}

int main() {
    program();
    const std::string tmp = std::filesystem::temp_directory_path().string() + "/gpumemory_test_" + std::to_string(::getpid());
    Trace amd, files, nvidia, old, pageable, py;
    rocpd(&amd, tmp + ".db");
    csv(&files);
    nsys(&nvidia, tmp + ".sqlite", true, true);
    nsys(&old, tmp + ".old.sqlite", false, true);
    nsys(&pageable, tmp + ".pageable.sqlite", true, false);
    torch(&py);
    for (const char* e : {".db", ".sqlite", ".old.sqlite", ".pageable.sqlite"}) std::filesystem::remove(tmp + e);

    // 64 + 16 + 8 x 4 + 4 at most, in the last step; 64 + 8 x 4 left; the
    // buffer's 16 and seven steps' 4 between blocks still held.
    const std::string want = "18 allocated 9 freed, most 116.0 MiB at 7.11 ms, left 96.0 MiB in 9, worst 44.0 MiB in 8 largest 16.0 MiB";
    check("AMD's database: the numbers", numbers(amd), want);
    check("AMD's CSV: the numbers", numbers(files), want);
    check("NVIDIA's: the numbers", numbers(nvidia), want);
    check("the same page from AMD's and from NVIDIA's", all_of(nvidia), all_of(amd));
    const std::string page = all_of(amd);
    has("what keeps growing", page, "| `hipMalloc in step #` | 32.0 MiB | 8 | ");
    has("what was never freed", page, "Never freed (9, largest first):\n\n| Address | Size | Allocated by | At |\n|---|---|---|---|\n| `0x10000000` | 64.0 MiB | `hipMalloc` | 1.0 \xC2\xB5s |\n| `0x15000000` | 4.0 MiB | `hipMalloc in step #` | 101.0 \xC2\xB5s |\n");
    has("the holes", page, "The most in holes, at 8.49 ms: 44.0 MiB in 8 holes, the largest 16.0 MiB, with 96.0\nMiB in use.\n");
    check("the queues' scratch is no allocation", page.find("0x4d") == std::string::npos ? "left out" : page, "left out");
    // The CSV's agents: a CPU's memory is the host's.
    has("the host's memory apart", all_of(files), "| Host | 4.0 KiB | 1.0 \xC2\xB5s | 4.0 KiB | 1 | 0 |");
    // One that failed holds nothing: told apart, with who asked.
    Trace full, full_files;
    rocpd(&full, tmp + ".full.db", true);
    csv(&full_files, true);
    std::filesystem::remove(tmp + ".full.db");
    for (const Trace* t : {&full, &full_files}) {
        check("an allocation that failed: not in use", numbers(*t), want);
        has("and said", all_of(*t), "Allocations that failed (1):\n\n| Memory | Size | Asked by | At |\n|---|---|---|---|\n| GPU 0 | 20.00 GiB | `hipMalloc` | 8.99 ms |\n");
    }
    // PyTorch's allocator, by the operations around it.
    check("PyTorch's: the numbers", numbers(py), "18 allocated 9 freed, most 116.0 MiB at 7.11 ms, left 96.0 MiB in 9, worst 44.0 MiB in 8 largest 16.0 MiB");
    has("PyTorch's: by the operation and what it was in", all_of(py), "| `aten::empty in ProfilerStep#` | 32.0 MiB | 8 | ");
    // An older Nsight Systems: sums only.
    check("no addresses: the numbers there are", numbers(old), "18 allocated 9 freed, most 116.0 MiB at 7.11 ms, left 96.0 MiB in 0, worst 0 B in 0 largest 0 B");
    has("no addresses: said", all_of(old), "96.0 MiB was never freed. The trace does not say where each block is, so not which.\n");
    // AMD's two formats: the same tracks, names and words. (The files say no copy's size.)
    const std::string kernels = "GPU 0 \xC2\xB7 Test GPU (gfx942) / Queue 1: 8, forward | dispatch 1 \xC2\xB7 grid 64\xC3\x97" "1\xC3\x97" "1 \xC2\xB7 workgroup 64\xC3\x97" "1\xC3\x97" "1 \xC2\xB7 LDS 0 B \xC2\xB7 scratch 0 B\n";
    check("AMD's database: the GPU's tracks", gpu_tracks(amd), kernels + "Memory copies / Host to device: 8, Host to device 16 MB | a \xE2\x86\x92 b \xC2\xB7 16 MB\nMemory copies / Device to host: 8, Device to host 1 MB | a \xE2\x86\x92 b \xC2\xB7 1 MB\n");
    check("AMD's CSV: the same", gpu_tracks(files), kernels + "Memory copies / Host to device: 8, Host to device | Agent 1 \xE2\x86\x92 Agent 0\nMemory copies / Device to host: 8, Device to host | Agent 0 \xE2\x86\x92 Agent 1\n");
    check("and which GPU", files.about.gpu, amd.about.gpu);

    // The timeline's counter, by the same name in each.
    for (const Trace* t : {&amd, &files, &nvidia, &old, &py}) {
        std::string got = "no counter";
        for (u32 k = 0; k < t->ix.tracks().size(); ++k)
            if (t->ix.tracks()[k].name == "GPU 0 memory in use (MiB)") got = std::to_string(static_cast<int>(t->ix.samples(k).back().second));
        check(t->about.kind + ": the counter", got, "96");
    }

    // ---- the map
    HeapView v = gpu_heap_at(amd.ix, *amd.about.use, amd.memory, gpu_pool(amd), ~0ull);
    check("at the end: blocks, arenas, holes", num(v.blocks.size()) + " " + num(v.arenas.size()) + " " + num(v.arenas[0].holes) + " " + num(v.arenas[0].free / kMiB), "9 1 8 44");
    check("the map's own words", heap_lines(v)[2], "Fragmented: 44 MB free is in 8 holes, the largest 16 MB (64% of it elsewhere)");
    v = gpu_heap_at(amd.ix, *amd.about.use, amd.memory, gpu_pool(amd), 50'000);
    check("before the first step", num(v.blocks.size()) + " " + size_text(v.bytes), "2 80 MB");
    v = gpu_heap_at(amd.ix, *amd.about.use, amd.memory, gpu_pool(amd), 1'500'000);
    check("in the second step: who holds it", v.groups.at(2).place.name + " " + num(v.groups[2].count) + " made " + num(static_cast<u64>(v.groups[2].made)), "hipMalloc in step # 3 made 4");
    check("a block's words", heap_spot_words(v, heap_at(v, v.arenas.at(0), kSteps)), "0x15000000 \xC2\xB7 4 MB \xC2\xB7 held for 1.40 ms \xC2\xB7 hipMalloc in step #");

    // ---- the copies: 16 of them, 200 and 30 us a step, all alone. The first
    // in and the last out have no kernel to run beside; seven of each have.
    const std::string could = "16 copies 1.84 ms, beside 0.0 \xC2\xB5s, save 1.61 ms, nothing for 2; Host to GPU: hipMemcpy, 7 copies, up to 1.40 ms (the call waits for it); GPU to host: hipMemcpyAsync, 7 copies, up to 210.0 \xC2\xB5s (nothing was launched until it was over)";
    check("AMD's database: the copies", copies(amd), could);
    check("AMD's CSV: the copies", copies(files), could);
    std::string of_nvidia = copies(nvidia);
    if (const size_t at = of_nvidia.find("cudaMemcpyAsync"); at != std::string::npos) of_nvidia.replace(at, 4, "hip");
    check("NVIDIA's: the copies", of_nvidia, could);
    of_nvidia = copies(py);
    if (const size_t at = of_nvidia.find("cudaMemcpyAsync"); at != std::string::npos) of_nvidia.replace(at, 4, "hip");
    check("PyTorch's: the copies", of_nvidia, could);
    has("memory that is not pinned", copies(pageable), "up to 1.40 ms (the host's memory is not pinned)");
    const std::string report = gpu_copies_page(*amd.about.use, amd.copies, "train");
    has("the report: what could be saved", report, "**GPU 0**: 16 copies of 136.0 MiB in 1.84 ms, none of it beside kernels. Overlapping\nthe rest could save up to 1.61 ms of the 7.68 ms its work took (20%). 2 copies have\nno kernel to run beside: before the first one, or after the last.\n");
    has("the report: a reason, and what to do", report, "## The call waits for it\n\nThe program can do nothing until such a call returns.");
    has("the report: a place", report, "| Host to GPU | `hipMemcpy` in `step #` | 7 | 112.0 MiB | 1.40 ms | 1.40 ms |\n");
    check("NVIDIA's report names no process where there is one", gpu_copies_page(*nvidia.about.use, nvidia.copies, "train").find("**GPU 0**: 16 copies of 136.0 MiB") != std::string::npos ? "none" : "one", "none");
    const TraceSpan& longest = amd.ix.spans()[static_cast<size_t>(amd.copies.groups.at(0).longest)];
    check("the longest one's span", amd.ix.name_of(longest.name) + " " + num(longest.t1 - longest.t0), "Host to device 16 MB 200000");

    // Copies that do run beside kernels, and kernels queued behind one.
    {
        Trace t;
        const std::string text = R"J({"traceEvents":[
{"ph":"X","cat":"kernel","name":"a","pid":0,"tid":7,"ts":100,"dur":100,"args":{"device":0,"stream":7}},
{"ph":"X","cat":"gpu_memcpy","name":"Memcpy HtoD (Pinned -> Device)","pid":0,"tid":9,"ts":120,"dur":50,"args":{"device":0,"stream":9,"bytes":1024}},
{"ph":"X","cat":"cuda_runtime","name":"cudaMemcpyAsync","pid":1,"tid":1,"ts":10,"dur":5,"args":{}},
{"ph":"X","cat":"cuda_runtime","name":"cudaLaunchKernel","pid":1,"tid":1,"ts":20,"dur":5,"args":{}},
{"ph":"s","cat":"ac2g","id":1,"pid":1,"tid":1,"ts":10,"name":"ac2g"},{"ph":"f","cat":"ac2g","id":1,"pid":0,"tid":7,"ts":200,"name":"ac2g"},
{"ph":"s","cat":"ac2g","id":2,"pid":1,"tid":1,"ts":20,"name":"ac2g"},{"ph":"f","cat":"ac2g","id":2,"pid":0,"tid":7,"ts":260,"name":"ac2g"},
{"ph":"X","cat":"gpu_memcpy","name":"Memcpy HtoD (Pinned -> Device)","pid":0,"tid":7,"ts":200,"dur":60,"args":{"device":0,"stream":7,"bytes":1024}},
{"ph":"X","cat":"kernel","name":"b","pid":0,"tid":7,"ts":260,"dur":100,"args":{"device":0,"stream":7}}]})J";
        std::string why;
        done(&t, read_chrome_trace(text, &t.ix, &t.about, &why), why, "the small trace");
        check("a copy beside a kernel is fine, one in the kernels' stream holds them up", copies(t), "2 copies 110.0 \xC2\xB5s, beside 50.0 \xC2\xB5s, save 50.0 \xC2\xB5s, nothing for 0; Host to GPU: cudaMemcpyAsync, 1 copy, up to 50.0 \xC2\xB5s (the kernels are behind it in its stream)");
    }
    // What is no leak: a queue of four buffers, the oldest freed as each new
    // one comes; and what a trace that ends inside a step still holds.
    {
        Trace t;
        const u32 thread = t.ix.track("Thread 1", -1, TraceKind::kThread);
        GpuUse& use = *t.about.use;
        const u32 pool = use.pool("Process 1", "GPU 0", "", -1, 0);
        const auto block = [&](u64 at, u64 address, bool free) { use.events.push_back({at, address, 1000, 0, pool, static_cast<i32>(thread), 0, free, -1}); };
        t.ix.span(thread, 1, 1'000'000, "queue");
        for (u64 i = 0; i < 40; ++i) {
            block(1 + i * 25'000, 1 + i * 1000, false);
            if (i >= 4) block(2 + i * 25'000, 1 + (i - 4) * 1000, true);
        }
        t.ix.span(thread, 1'000'000, 1'100'000, "last step");
        for (u64 i = 0; i < 6; ++i) block(1'010'000 + i * 15'000, 1'000'001 + i * 1000, false);
        use.settle(&t.ix);
        t.ix.finish();
        t.memory = gpu_memory(t.ix, use);
        std::string got;
        for (const HeapGroup& g : t.memory.pools[0].groups) got += g.place.name + " " + num(g.count) + (g.growth.grows ? " grows; " : "; ");
        check("a queue and an unfinished step keep nothing growing", got, "queue, 1000 B each 4; last step, 1000 B each 6; ");
    }
    check("a name's own numbers", gpu_same_name("epoch 12 of conv2d, ProfilerStep#3, layer.4.fc1"), "epoch # of conv2d, ProfilerStep#, layer.4.fc1");

    if (!failed) std::printf("gpumemory: all right\n");
    return failed != 0;
}
