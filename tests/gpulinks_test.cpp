// What GPUs sent each other, and over which link (src/editor/gpulinks.hpp):
// the links as nvidia-smi and amd-smi print them; the copies between GPUs
// out of an Nsight Systems export, a rocpd database and rocprofv3's CSV,
// all made here; their tracks, their sums, and the page.
//   gpulinks_test              the checks
//   gpulinks_test make DIR [HOST]
//                              what tests/drive/gpulinks.py opens:
//                              DIR/nvidia/run.sqlite (its links in
//                              gpu-links.txt beside it, if no HOST is given)
//                              and DIR/amd/run_results.db
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "gpulinks.hpp"
#include "sql.hpp"
#include "tracereaders.hpp"

using namespace blit;

namespace {

int failed = 0;
void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failed;
    std::printf("FAIL %s:\n  got  %s\n  want %s\n", what.c_str(), got.c_str(), want.c_str());
}
void check(const std::string& what, bool ok) { check(what, ok ? "yes" : "no", "yes"); }
void has(const std::string& what, const std::string& text, const std::string& part) {
    if (text.contains(part)) return;
    ++failed;
    std::printf("FAIL %s: no \"%s\" in\n%s\n", what.c_str(), part.c_str(), text.substr(0, 4000).c_str());
}

void spill(const std::string& path, const std::string& bytes) { std::ofstream(path, std::ios::binary) << bytes; }

// Four GPUs: 0 and 1, 2 and 3 joined by four links each, 0 and 2 by two, the rest through the CPUs.
const std::string kMatrix =
    "\t\x1b[4mGPU0\tGPU1\tGPU2\tGPU3\tNIC0\tCPU Affinity\tNUMA Affinity\tGPU NUMA ID\x1b[0m\n"
    "GPU0\t X \tNV4\tNV2\tSYS\tPXB\t0-31,64-95\t0\t\tN/A\n"
    "GPU1\tNV4\t X \tSYS\tSYS\tPXB\t0-31,64-95\t0\t\tN/A\n"
    "GPU2\tNV2\tSYS\t X \tNV4\tSYS\t32-63,96-127\t1\t\tN/A\n"
    "GPU3\tSYS\tSYS\tNV4\t X \tSYS\t32-63,96-127\t1\t\tN/A\n"
    "NIC0\tPXB\tPXB\tSYS\tSYS\t X \n\n"
    "Legend:\n\n  X    = Self\n  SYS  = Connection traversing PCIe as well as the SMP interconnect between NUMA nodes (e.g., QPI/UPI)\n\nNIC Legend:\n\n  NIC0: mlx5_0\n";
std::string nvlinks(int gpus, int each) {
    std::string s;
    for (int g = 0; g < gpus; ++g) {
        s += "GPU " + std::to_string(g) + ": NVIDIA A100-SXM4-80GB (UUID: GPU-00000000-0000-0000-0000-00000000000" + std::to_string(g) + ")\n";
        for (int l = 0; l < each; ++l) s += "\t Link " + std::to_string(l) + ": 25 GB/s\n";
        s += "\t Link " + std::to_string(each) + ": <inactive>\n";
    }
    return s;
}
const std::string kSlots = "0, 00000000:07:00.0, 4, 16\n1, 00000000:0B:00.0, 4, 16\n2, 00000000:48:00.0, 4, 16\n3, 00000000:4C:00.0, 4, 8\n";

std::string said(const GpuTraffic& t) {
    std::vector<std::string> lines;
    for (const GpuTraffic::Link& l : t.links) {
        char gbps[32];
        std::snprintf(gbps, sizeof gbps, "%.4g", l.gbps);
        lines.push_back(std::to_string(t.gpus[l.a].index) + "-" + std::to_string(t.gpus[l.b].index) + " " + l.text() + (l.gbps > 0 ? " " + std::string(gbps) : ""));
    }
    std::ranges::sort(lines);
    std::string out;
    for (const std::string& l : lines) out += (out.empty() ? "" : ", ") + l;
    return out;
}
GpuTraffic machine(const std::vector<u32>& numbers, const std::vector<std::string>& buses = {}) {
    GpuTraffic t;
    for (size_t k = 0; k < numbers.size(); ++k) {
        const u32 g = t.gpu("box", numbers[k]);
        if (k < buses.size()) t.gpus[g].bus = buses[k];
    }
    return t;
}

const std::string kXgmi = R"([
    {"gpu": 0, "bdf": "0000:01:00.0", "links": [
        {"gpu": 0, "bdf": "0000:01:00.0", "weight": 0, "link_status": "ENABLED", "link_type": "SELF", "num_hops": 0, "bandwidth": "N/A"},
        {"gpu": 1, "bdf": "0001:01:00.0", "weight": 15, "link_status": "ENABLED", "link_type": "XGMI", "num_hops": 1, "bandwidth": "2000-128000"},
        {"gpu": 2, "bdf": "0002:01:00.0", "weight": 55, "link_status": "ENABLED", "link_type": "PCIE", "num_hops": 2, "bandwidth": "N/A"}]},
    {"gpu": 1, "bdf": "0001:01:00.0", "links": [
        {"gpu": 0, "bdf": "0000:01:00.0", "weight": 15, "link_status": "ENABLED", "link_type": "XGMI", "num_hops": 1, "bandwidth": "2000-128000"}]},
    {"gpu": 2, "bdf": "0002:01:00.0", "links": []}
]
)";

const std::string kDesktop = R"([
    {"gpu": 0, "bdf": "0000:03:00.0", "links": [
        {"gpu": 0, "bdf": "0000:03:00.0", "weight": 0, "link_status": "ENABLED", "link_type": "SELF", "num_hops": 0, "bandwidth": "N/A", "coherent": "SELF", "atomics": "SELF", "dma": "SELF", "bi_dir": "SELF"},
        {"gpu": 1, "bdf": "0000:0e:00.0", "weight": 40, "link_status": "ENABLED", "link_type": "PCIE", "num_hops": 2, "bandwidth": "N/A", "coherent": "NC", "atomics": "64,32", "dma": "T", "bi_dir": "F"}]},
    {"gpu": 1, "bdf": "0000:0e:00.0", "links": [
        {"gpu": 0, "bdf": "0000:03:00.0", "weight": 40, "link_status": "ENABLED", "link_type": "PCIE", "num_hops": 2, "bandwidth": "N/A", "coherent": "NC", "atomics": "64,32", "dma": "T", "bi_dir": "F"},
        {"gpu": 1, "bdf": "0000:0e:00.0", "weight": 0, "link_status": "ENABLED", "link_type": "SELF", "num_hops": 0, "bandwidth": "N/A", "coherent": "SELF", "atomics": "SELF", "dma": "SELF", "bi_dir": "SELF"}]}
]
)";

void tools() {
    check("a PCI address", gpu_bus("00000000:0B:00.0") + " " + gpu_bus("0001:01:00.0") + " " + gpu_bus("0000:01:00.0") + "|" + gpu_bus("N/A"), "0:0b:00.0 1:01:00.0 0:01:00.0|");
    GpuTraffic t = machine({0, 1, 2, 3});
    check("nvidia-smi's pairs taken", gpu_links_read(kSlots + kMatrix + nvlinks(4, 6), "box", &t) > 0);
    check("nvidia-smi's links", said(t), "0-1 NVLink \xC3\x97""4 100, 0-2 NVLink \xC3\x97""2 50, 0-3 PCIe between CPU sockets 15.75, 1-2 PCIe between CPU sockets 31.5, 1-3 PCIe between CPU sockets 15.75, 2-3 NVLink \xC3\x97""4 100");
    t = machine({0, 1});
    gpu_links_read(kMatrix, "box", &t);
    check("the matrix alone, of the GPUs that are in the trace", said(t), "0-1 NVLink \xC3\x97""4");
    t = machine({0, 1});
    check("another machine's are not", gpu_links_read(kMatrix, "elsewhere", &t) == 0);
    // Eight GPUs on a switch: twelve links each, and twelve to every other.
    std::string all = "        GPU0 GPU1 GPU2 CPU Affinity\n";
    for (int g = 0; g < 3; ++g) {
        all += "GPU" + std::to_string(g);
        for (int o = 0; o < 3; ++o) all += o == g ? "  X " : " NV12";
        all += " 0-15\n";
    }
    t = machine({0, 1, 2});
    gpu_links_read(all + nvlinks(3, 12), "box", &t);
    check("through a switch", said(t), "0-1 NVLink \xC3\x97""12 through a switch 300, 0-2 NVLink \xC3\x97""12 through a switch 300, 1-2 NVLink \xC3\x97""12 through a switch 300");
    // The trace's numbers are not the tool's: joined by where each is on the bus.
    t = machine({0, 1}, {"0:4c:00.0", "0:48:00.0"});
    gpu_links_read(kSlots + kMatrix, "box", &t);
    check("by their addresses", said(t), "0-1 NVLink \xC3\x97""4");

    t = machine({4, 5, 6});
    gpu_links_read("amd-smi says:\n" + kXgmi, "box", &t);
    check("amd-smi's, in order", said(t), "4-5 XGMI 128, 4-6 PCIe");
    // (amd-smi 26's own on a desktop: an RX 7900 XT, and the processor's graphics.)
    t = machine({0, 1});
    gpu_links_read(kDesktop, "box", &t);
    check("a card and the processor's graphics", said(t), "0-1 PCIe");
    t = machine({4, 5});
    gpu_links_read(kXgmi, "box", &t);
    check("not guessed where there are fewer", said(t), "");
    t = machine({4, 5}, {"0:01:00.0", "1:01:00.0"});
    gpu_links_read(kXgmi, "box", &t);
    check("but by their addresses", said(t), "4-5 XGMI 128");
    t = machine({0, 1});
    for (const char* bad : {"", "[", "{\"links\"", "[{\"links\": 3}]", "GPU0", "GPU0 GPU1\nGPU0", "GPU 0:\nLink 0:", "Unable to determine the device handle\n"}) check(std::string("nothing in ") + bad, gpu_links_read(bad, "box", &t) == 0);
    // Whatever is in the file: read or not, never a crash, never a link of a GPU to itself.
    u32 seed = 12345;
    auto dice = [&](size_t n) { return static_cast<size_t>((seed = seed * 1103515245u + 12345u) >> 8) % n; };
    const std::string whole[] = {kSlots + kMatrix + nvlinks(4, 6), kXgmi};
    for (int round = 0; round < 4000; ++round) {
        std::string s = whole[round % 2];
        for (size_t k = 0, n = 1 + dice(6); k < n && !s.empty(); ++k) {
            const size_t at = dice(s.size());
            if (dice(3) == 0) s.erase(at, 1 + dice(40));
            else if (dice(2)) s.insert(at, s.substr(dice(s.size()), dice(30)));
            else s[at] = "\t\n 09X[]{}\",:\x1b"[dice(15)];
        }
        t = machine({0, 1, 2, 3});
        gpu_links_read(s, "box", &t);
        for (const GpuTraffic::Link& l : t.links) check("a link of two GPUs", l.a < 4 && l.b < 4 && l.a != l.b && std::isfinite(l.gbps) && l.gbps >= 0);
    }
    has("the script asks only the trace's machine", gpu_links_script("it's"), "h='it'\\''s'\nn=$(uname -n)\n[ \"${n%%.*}\" = \"${h%%.*}\" ] || exit 0");
}

struct Db {
    std::unique_ptr<SqlDb> db;
    explicit Db(const std::string& path) {
        spill(path, "");
        std::string why;
        db = SqlDb::open_file(path, &why, true);
        check("a database made", why, "");
    }
    void run(const std::string& sql) {
        SqlSaid s;
        if (db) db->ask(sql, 1, {}, "", true, &s);
        check(sql.substr(0, 200), s.why, "");
    }
};

// Two processes on one machine, the second seeing its GPU 1 as its 0: GPU 0
// sends to 1 and back, then to 2; unified memory moves a page; and a copy
// from the host, which is none of these.
void nsys(const std::string& path, const std::string& host) {
    Db d(path);
    for (const char* q : {
             "CREATE TABLE StringIds (id INTEGER PRIMARY KEY, value TEXT NOT NULL)",
             "INSERT INTO StringIds VALUES (1, 'cudaMemcpyPeerAsync_v4000')",
             "CREATE TABLE META_DATA_CAPTURE (name TEXT, value TEXT)",
             "CREATE TABLE TARGET_INFO_SYSTEM_ENV (globalVid INTEGER, devStateName TEXT, name TEXT, nameEnum INTEGER, value TEXT)",
             "CREATE TABLE PROCESSES (globalPid INTEGER, pid INTEGER, name TEXT)",
             "CREATE TABLE TARGET_INFO_GPU (vmId INTEGER, id INTEGER, name TEXT, busLocation TEXT)",
             "INSERT INTO TARGET_INFO_GPU VALUES (0, 0, 'NVIDIA A100-SXM4-80GB', '0000:07:00.0'), (0, 1, 'NVIDIA A100-SXM4-80GB', '0000:0b:00.0'), (0, 2, 'NVIDIA A100-SXM4-80GB', '0000:48:00.0'), (0, 3, 'NVIDIA A100-SXM4-80GB', '0000:4c:00.0')",
             "CREATE TABLE TARGET_INFO_CUDA_DEVICE (gpuId INTEGER, cudaId INTEGER NOT NULL, pid INTEGER NOT NULL, uuid TEXT, numMultiprocessors INTEGER)",
             "INSERT INTO TARGET_INFO_CUDA_DEVICE VALUES (0, 0, 100, '', 1), (1, 1, 100, '', 1), (2, 2, 100, '', 1), (1, 0, 200, '', 1), (0, 1, 200, '', 1)",
             "CREATE TABLE ENUM_CUDA_MEMCPY_OPER (id INTEGER, name TEXT, label TEXT)",
             "INSERT INTO ENUM_CUDA_MEMCPY_OPER VALUES (1, 'HTOD', 'Host-to-Device'), (8, 'DTOD', 'Device-to-Device'), (10, 'PTOP', 'Peer-to-Peer'), (13, 'UVM', 'Unified Device-to-Device')",
             "CREATE TABLE ENUM_CUDA_MEM_KIND (id INTEGER, name TEXT, label TEXT)",
             "INSERT INTO ENUM_CUDA_MEM_KIND VALUES (1, 'P', 'Pinned'), (2, 'D', 'Device')",
             "CREATE TABLE CUPTI_ACTIVITY_KIND_RUNTIME (start INTEGER, \"end\" INTEGER, globalTid INTEGER, correlationId INTEGER, nameId INTEGER, returnValue INTEGER)",
             "CREATE TABLE CUPTI_ACTIVITY_KIND_MEMCPY (start INTEGER, \"end\" INTEGER, deviceId INTEGER, contextId INTEGER, streamId INTEGER, correlationId INTEGER, globalPid INTEGER, bytes INTEGER, copyKind INTEGER, srcKind INTEGER, dstKind INTEGER,"
             " srcDeviceId INTEGER, dstDeviceId INTEGER)",
             "CREATE TABLE TARGET_INFO_GPU_METRICS (typeId INTEGER, sourceId INTEGER, typeName TEXT, metricId INTEGER, metricName TEXT)",
             "INSERT INTO TARGET_INFO_GPU_METRICS VALUES (256, 1, 'General', 9, 'NVLink TX Bandwidth [Throughput %]')",
             "CREATE TABLE GPU_METRICS (rawTimestamp INTEGER, timestamp INTEGER, typeId INTEGER, metricId INTEGER, value INTEGER)",
             "INSERT INTO GPU_METRICS VALUES (0, 1000000, 256, 9, 40), (0, 2000000, 256, 9, 80)",
         })
        d.run(q);
    d.run("INSERT INTO TARGET_INFO_SYSTEM_ENV VALUES (0, '', 'Hostname', 0, '" + host + "')");
    auto process = [](i64 pid) { return (1ll << 48) | (pid << 24); };
    for (const i64 pid : {100, 200}) d.run("INSERT INTO PROCESSES VALUES (" + std::to_string(process(pid)) + ", " + std::to_string(pid) + ", '/work/train')");
    d.run("INSERT INTO CUPTI_ACTIVITY_KIND_RUNTIME VALUES (900000, 990000, " + std::to_string(process(100) | 100) + ", 1, 1, 0)");
    int corr = 0;
    auto copy = [&](i64 pid, i64 t0, i64 t1, i64 bytes, int kind, const std::string& from, const std::string& to) {
        d.run("INSERT INTO CUPTI_ACTIVITY_KIND_MEMCPY VALUES (" + std::to_string(t0) + ", " + std::to_string(t1) + ", 0, 1, 7, " + std::to_string(++corr) + ", " + std::to_string(process(pid)) + ", " + std::to_string(bytes) + ", " + std::to_string(kind) + ", " + (kind == 1 ? "1" : "2") + ", 2, " +
              from + ", " + to + ")");
    };
    copy(100, 1'000'000, 2'000'000, 90'000'000, 10, "0", "1");   // 90 GB/s
    copy(100, 1'500'000, 2'500'000, 5'000'000, 8, "0", "1");     // and 5 more beside it
    copy(100, 3'000'000, 4'000'000, 20'000'000, 10, "0", "2");   // 20 GB/s
    copy(200, 2'000'000, 4'000'000, 100'000'000, 10, "0", "1");  // (its GPU 1 to 0)
    copy(200, 4'000'000, 4'500'000, 2'097'152, 13, "0", "1");
    copy(100, 0, 500'000, 8'000'000, 1, "NULL", "0");
}

// ROCm's: three GPUs numbered after the processors, the first two joined by
// XGMI, which the database says; a copy each way, one to the third; and
// rocprof-sys's count of what a link has carried.
void rocpd(const std::string& path, const std::string& host) {
    Db d(path);
    for (const char* q : {
             "CREATE TABLE rocpd_metadata (id INTEGER PRIMARY KEY, tag TEXT, value TEXT)",
             "INSERT INTO rocpd_metadata VALUES (1, 'schema_version', '3.0.4')",
             "CREATE TABLE processes (pid INTEGER, command TEXT, hostname TEXT, start INTEGER)",
             "CREATE TABLE rocpd_info_agent (id INTEGER, guid TEXT, type TEXT, absolute_index INTEGER, name TEXT, product_name TEXT, extdata TEXT)",
             "INSERT INTO rocpd_info_agent VALUES (1, 'g', 'CPU', 0, 'EPYC', 'EPYC', '{}')",
             R"(INSERT INTO rocpd_info_agent VALUES (2, 'g', 'GPU', 1, 'gfx942', 'AMD Instinct MI300X', '{"node_id":1,"location_id":256,"domain":0,"io_links":[{"type":2,"node_from":1,"node_to":0,"max_bandwidth":64000},{"type":11,"node_from":1,"node_to":2,"max_bandwidth":64000}]}'))",
             R"(INSERT INTO rocpd_info_agent VALUES (3, 'g', 'GPU', 2, 'gfx942', 'AMD Instinct MI300X', '{"node_id":2,"location_id":256,"domain":1,"io_links":[{"type":11,"node_from":2,"node_to":1,"max_bandwidth":64000}]}'))",
             R"(INSERT INTO rocpd_info_agent VALUES (4, 'g', 'GPU', 3, 'gfx942', 'AMD Instinct MI300X', '{"node_id":3,"location_id":256,"domain":2,"io_links":[]}'))",
             "CREATE TABLE regions (category TEXT, name TEXT, pid INTEGER, tid INTEGER, start INTEGER, \"end\" INTEGER, stack_id INTEGER, corr_id INTEGER, line_info TEXT)",
             "INSERT INTO regions VALUES ('HIP_RUNTIME_API_EXT', 'hipMemcpyPeerAsync', 100, 100, 5000900000, 5000990000, 1, 0, '{}')",
             "CREATE TABLE memory_copies (name TEXT, start INTEGER, \"end\" INTEGER, stack_id INTEGER, corr_id INTEGER, size INTEGER, src_device TEXT, dst_device TEXT, src_agent_type TEXT, src_agent_abs_index INTEGER, dst_agent_type TEXT, dst_agent_abs_index INTEGER)",
             "INSERT INTO memory_copies VALUES ('MEMORY_COPY_DEVICE_TO_DEVICE', 5001000000, 5002000000, 1, 0, 48000000, 'gfx942', 'gfx942', 'GPU', 1, 'GPU', 2), "
             "('MEMORY_COPY_DEVICE_TO_DEVICE', 5002000000, 5003000000, 2, 0, 16000000, 'gfx942', 'gfx942', 'GPU', 2, 'GPU', 1), "
             "('MEMORY_COPY_DEVICE_TO_DEVICE', 5003000000, 5004000000, 3, 0, 8000000, 'gfx942', 'gfx942', 'GPU', 1, 'GPU', 3), "
             "('MEMORY_COPY_DEVICE_TO_DEVICE', 5003000000, 5004000000, 4, 0, 8000000, 'gfx942', 'gfx942', 'GPU', 1, 'GPU', 1), "
             "('MEMORY_COPY_HOST_TO_DEVICE', 5000000000, 5000500000, 5, 0, 1000000, 'EPYC', 'gfx942', 'CPU', 0, 'GPU', 1)",
             "CREATE TABLE rocpd_info_process (id INTEGER, guid TEXT, pid INTEGER)",
             "INSERT INTO rocpd_info_process VALUES (1, 'g', 100)",
             "CREATE TABLE rocpd_info_pmc (id INTEGER, guid TEXT, pid INTEGER, agent_id INTEGER, name TEXT)",
             "INSERT INTO rocpd_info_pmc VALUES (1, 'g', 1, 2, 'device_xgmi_read_data_link0'), (2, 'g', 1, 2, 'device_temp')",
             "CREATE TABLE rocpd_sample (id INTEGER, guid TEXT, event_id INTEGER, timestamp INTEGER)",
             "INSERT INTO rocpd_sample VALUES (1, 'g', 1, 5001000000), (2, 'g', 2, 5002000000), (3, 'g', 3, 5003000000), (4, 'g', 4, 5003000000)",
             "CREATE TABLE rocpd_pmc_event (id INTEGER, guid TEXT, event_id INTEGER, pmc_id INTEGER, value REAL)",
             "INSERT INTO rocpd_pmc_event VALUES (1, 'g', 1, 1, 1000000), (2, 'g', 2, 1, 1015625), (3, 'g', 3, 1, 1046875), (4, 'g', 4, 2, 45)",
         })
        d.run(q);
    d.run("INSERT INTO processes VALUES (100, '/work/train', '" + host + "', 1)");
}

// The tracks of what the GPUs sent: each its spans, or its samples.
std::string tracks(const TraceIndex& x) {
    std::string out;
    i32 group = -1;
    for (u32 t = 0; t < x.tracks().size(); ++t)
        if (x.tracks()[t].name == "GPU links") group = static_cast<i32>(t);
    for (u32 t = 0; t < x.tracks().size(); ++t) {
        if (group < 0 || x.tracks()[t].parent != group) continue;
        out += x.tracks()[t].name + ":";
        for (const TraceSpan& s : x.spans())
            if (s.track == t) out += " [" + std::to_string(s.t0 / 1000) + "-" + std::to_string(s.t1 / 1000) + " " + x.name_of(s.name) + " | " + x.detail_of(s.detail) + "]";
        if (x.tracks()[t].kind == TraceKind::kCounter)
            for (const auto& [at, v] : x.samples(t)) {
                char b[64];
                std::snprintf(b, sizeof b, " %llu=%.4g", static_cast<unsigned long long>(at / 1000), v);
                out += b;
            }
        out += "\n";
    }
    return out;
}

struct Read {
    TraceIndex ix;
    TraceAbout about;
    explicit Read(const std::string& path) {
        std::string why;
        check("reading " + path.substr(path.rfind('/') + 1), read_trace_file(path, {}, &ix, &about, &why));
        check("without a word", why + about.broken, "");
    }
    DiagramPage page(double a = 0, double b = 1e18) { return gpu_traffic_page(ix, *about.traffic, 9, "run", a, std::min(b, static_cast<double>(ix.length()))); }
};

void nvidia(const std::string& dir) {
    nsys(dir + "/run.sqlite", "gpubox");
    spill(dir + "/gpu-links.txt", kSlots + kMatrix + nvlinks(4, 6));
    Read r(dir + "/run.sqlite");
    check("Nsight Systems' tracks", tracks(r.ix),
          "0 \xE2\x86\x92 1 \xC2\xB7 NVLink \xC3\x97""4: [1000-2000 Copy of 85.8 MB to GPU 1 | GPU 0 \xE2\x86\x92 GPU 1 \xC2\xB7 85.8 MB \xC2\xB7 90 GB/s \xC2\xB7 NVLink \xC3\x97""4, 90% of its 100 GB/s one way]"
          " [1500-2500 Copy of 4.77 MB to GPU 1 | GPU 0 \xE2\x86\x92 GPU 1 \xC2\xB7 4.77 MB \xC2\xB7 5 GB/s \xC2\xB7 NVLink \xC3\x97""4, 5% of its 100 GB/s one way]\n"
          "0 \xE2\x86\x92 1 (GB/s): 1000=90 1500=95 2000=5 2500=0\n"
          "0 \xE2\x86\x92 2 \xC2\xB7 NVLink \xC3\x97""2: [3000-4000 Copy of 19.1 MB to GPU 2 | GPU 0 \xE2\x86\x92 GPU 2 \xC2\xB7 19.1 MB \xC2\xB7 20 GB/s \xC2\xB7 NVLink \xC3\x97""2, 40% of its 50 GB/s one way]\n"
          "0 \xE2\x86\x92 2 (GB/s): 3000=20 4000=0\n"
          "1 \xE2\x86\x92 0 \xC2\xB7 NVLink \xC3\x97""4: [2000-4000 Copy of 95.4 MB to GPU 0 | GPU 1 \xE2\x86\x92 GPU 0 \xC2\xB7 95.4 MB \xC2\xB7 50 GB/s \xC2\xB7 NVLink \xC3\x97""4, 50% of its 100 GB/s one way]"
          " [4000-4500 Page migration of 2 MB to GPU 0 | GPU 1 \xE2\x86\x92 GPU 0 \xC2\xB7 2 MB \xC2\xB7 4.19 GB/s \xC2\xB7 NVLink \xC3\x97""4, 4% of its 100 GB/s one way]\n"
          "1 \xE2\x86\x92 0 (GB/s): 2000=50 4000=4.194 4500=0\n");
    // A copy's call leads to its span on the link, too.
    for (u32 s = 0; s < r.ix.spans().size(); ++s)
        if (r.ix.name_of(r.ix.spans()[s].name) == "cudaMemcpyPeerAsync") check("a call's copy and its link", std::to_string(r.ix.flow(s).size()), "2");

    const std::vector<GpuPairSent> f = gpu_flows(*r.about.traffic, r.ix.start(), 0, 1e18);
    std::string s;
    for (const GpuPairSent& x : f) {
        char b[160];
        std::snprintf(b, sizeof b, "%u>%u %llu in %zu, busy %.0f us, mean %.3g, peak %.3g; ", x.from, x.to, static_cast<unsigned long long>(x.bytes), x.copies, x.busy / 1000, x.mean(), x.peak);
        s += b;
    }
    check("the sums", s, "1>0 102097152 in 2, busy 2500 us, mean 40.8, peak 50; 0>1 95000000 in 2, busy 1500 us, mean 63.3, peak 95; 0>2 20000000 in 1, busy 1000 us, mean 20, peak 20; ");

    DiagramPage p = r.page();
    check("the page's title", p.title, "GPU links: run");
    const std::string& m = p.diagrams[0].source;
    has("a GPU's box", m, "[\"GPU 0<br>NVIDIA A100-SXM4-80GB\"]:::gpu");
    has("a pair's box", m, "([\"NVLink \xC3\x97""4, 100 GB/s one way<br>GPU 0 \xE2\x86\x92 GPU 1: 90.6 MB at 63.3 GB/s (63%)<br>GPU 1 \xE2\x86\x92 GPU 0: 97.4 MB at 40.8 GB/s (41%)\"])");
    has("both ways", m, "<--> p0\n    p0 <--> ");
    has("one way", m, " --> p1\n    p1 --> ");
    has("what is under it", p.diagrams[0].about, "207 MB in 2 pairs of GPUs. Percent: of what the link carries one way, while a copy was under way; red from 80%.");
    const auto pair = std::ranges::find(p.nodes, std::string("p0"), &DiagramNode::id);
    check("a pair leads to its largest copy", pair != p.nodes.end() && pair->lines.size() == 1 && pair->lines[0].tab == 9 && r.ix.name_of(r.ix.spans()[static_cast<size_t>(pair->lines[0].span)].name) == "Copy of 95.4 MB to GPU 0");
    has("a pair's words", pair->about, "in 2 copies, busy 56% of the time");
    has("the table", p.details, "| GPU 0 | GPU 2 | NVLink \xC3\x97""2 | 50 GB/s | 19.1 MB | 1 | 22% | 20 GB/s (40%) | 20 GB/s (40%) | 19.1 MB |");
    has("where the links are known from", p.details, "The links are from gpu-links.txt.");
    has("the links' counters", p.details, "| GPU 0 | NVLink TX Bandwidth \\[Throughput %\\] | 60 | 80 |");
    // A part of the trace: only what was sent in it.
    p = r.page(1'000'000, 1'500'000);
    has("half of a copy", p.diagrams[0].source, "GPU 0 \xE2\x86\x92 GPU 1: 42.9 MB at 90 GB/s (90%)\"]):::full");
    has("which part", p.diagrams[0].about, "42.9 MB in 1 pair of GPUs, 1 ms to 1.5 ms.");
    p = r.page(0, 400'000);
    has("none in it", p.diagrams[0].why, "No copy from one GPU to another in this part");

    // Without the file: said, with how to tell blit; and the machine is not this one.
    std::filesystem::remove(dir + "/gpu-links.txt");
    Read bare(dir + "/run.sqlite");
    p = bare.page();
    has("a link not known", p.diagrams[0].source, "([\"link not known<br>GPU 0 \xE2\x86\x92 GPU 1: 90.6 MB at 63.3 GB/s<br>");
    has("what to do", p.details, "save what `nvidia-smi topo -m` and `nvidia-smi nvlink -s`, or `amd-smi topology --json`, print on the machine it ran on as `gpu-links.txt` beside the trace");
}

void amd(const std::string& dir) {
    rocpd(dir + "/run_results.db", "gpubox");
    Read r(dir + "/run_results.db");
    check("rocpd's tracks", tracks(r.ix),
          "GPU 0 \xC2\xB7 XGMI link 0 read (GB/s): 1000=16 2000=32\n"
          "0 \xE2\x86\x92 1 \xC2\xB7 XGMI: [1000-2000 Copy of 45.8 MB to GPU 1 | GPU 0 \xE2\x86\x92 GPU 1 \xC2\xB7 45.8 MB \xC2\xB7 48 GB/s \xC2\xB7 XGMI, 75% of its 64 GB/s one way]\n"
          "0 \xE2\x86\x92 1 (GB/s): 1000=48 2000=0\n"
          "0 \xE2\x86\x92 2: [3000-4000 Copy of 7.63 MB to GPU 2 | GPU 0 \xE2\x86\x92 GPU 2 \xC2\xB7 7.63 MB \xC2\xB7 8 GB/s]\n"
          "0 \xE2\x86\x92 2 (GB/s): 3000=8 4000=0\n"
          "1 \xE2\x86\x92 0 \xC2\xB7 XGMI: [2000-3000 Copy of 15.3 MB to GPU 0 | GPU 1 \xE2\x86\x92 GPU 0 \xC2\xB7 15.3 MB \xC2\xB7 16 GB/s \xC2\xB7 XGMI, 25% of its 64 GB/s one way]\n"
          "1 \xE2\x86\x92 0 (GB/s): 2000=16 3000=0\n");
    bool other = false;
    for (const TraceTrack& t : r.ix.tracks()) other = other || (t.name == "device_temp" && t.kind == TraceKind::kCounter);
    check("another counter as it was", other);
    const DiagramPage p = r.page();
    has("a pair", p.diagrams[0].source, "([\"XGMI, 64 GB/s one way<br>GPU 0 \xE2\x86\x92 GPU 1: 45.8 MB at 48 GB/s (75%)<br>GPU 1 \xE2\x86\x92 GPU 0: 15.3 MB at 16 GB/s (25%)\"])");
    has("one the trace does not say", p.details, "The links are from the trace. Which link joins some of them is not known");
    has("a link's counter", p.details, "| GPU 0 | XGMI link 0 read (GB/s) | 24 | 32 |");

    // rocprofv3's CSV has no sizes: when, how often and over what.
    spill(dir + "/7_memory_copy_trace.csv",
          "\"Kind\",\"Direction\",\"Stream_Id\",\"Source_Agent_Id\",\"Destination_Agent_Id\",\"Correlation_Id\",\"Start_Timestamp\",\"End_Timestamp\"\n"
          "\"MEMORY_COPY\",\"MEMORY_COPY_DEVICE_TO_DEVICE\",1,\"Agent 4\",\"Agent 5\",1,1000000,2000000\n"
          "\"MEMORY_COPY\",\"MEMORY_COPY_DEVICE_TO_DEVICE\",1,\"Agent 4\",\"Agent 6\",2,2000000,2500000\n"
          "\"MEMORY_COPY\",\"MEMORY_COPY_HOST_TO_DEVICE\",1,\"Agent 0\",\"Agent 4\",3,0,500000\n");
    // (Its table of the agents says which are the processors': the GPUs are numbered as ROCm does, from 0.)
    std::string agents = "\"Node_Id\",\"Logical_Node_Id\",\"Agent_Type\",\"Name\",\"Product_Name\"\n";
    for (int n = 0; n < 7; ++n) agents += std::to_string(n) + "," + std::to_string(n) + (n < 4 ? ",\"CPU\",\"EPYC\",\"EPYC\"\n" : ",\"GPU\",\"gfx942\",\"AMD Instinct MI300A\"\n");
    spill(dir + "/7_agent_info.csv", agents);
    spill(dir + "/gpu-links.txt", kXgmi);
    Read csv(dir + "/7_memory_copy_trace.csv");
    check("the CSV's tracks", tracks(csv.ix),
          "0 \xE2\x86\x92 1 \xC2\xB7 XGMI: [1000-2000 Copy to GPU 1 | GPU 0 \xE2\x86\x92 GPU 1 \xC2\xB7 XGMI]\n"
          "0 \xE2\x86\x92 2 \xC2\xB7 PCIe: [2000-2500 Copy to GPU 2 | GPU 0 \xE2\x86\x92 GPU 2 \xC2\xB7 PCIe]\n");
    const DiagramPage c = csv.page();
    has("counted", c.diagrams[0].source, "GPU 0 \xE2\x86\x92 GPU 1: 1 copy\"])");
    has("and said", c.diagrams[0].about, "This trace does not say how large its copies were.");
}

}  // namespace

int main(int argc, char** argv) {
    if (argc > 2 && std::string(argv[1]) == "make") {
        const std::string dir = argv[2], host = argc > 3 ? argv[3] : "";
        std::filesystem::create_directories(dir + "/nvidia"), std::filesystem::create_directories(dir + "/amd");
        nsys(dir + "/nvidia/run.sqlite", host.empty() ? "gpubox" : host);
        if (host.empty()) spill(dir + "/nvidia/gpu-links.txt", kSlots + kMatrix + nvlinks(4, 6));
        rocpd(dir + "/amd/run_results.db", "gpubox");
        return failed;
    }
    tools();
    std::string dir = std::filesystem::temp_directory_path().string() + "/blit-gpulinks-XXXXXX";  // ($TMPDIR)
    if (!::mkdtemp(dir.data())) return std::printf("no folder: %s\n", dir.c_str()), 1;
    std::filesystem::create_directories(dir + "/nvidia"), std::filesystem::create_directories(dir + "/amd");
    nvidia(dir + "/nvidia");
    amd(dir + "/amd");
    std::filesystem::remove_all(dir);
    if (failed) std::printf("%d failed\n", failed);
    return failed ? 1 : 0;
}
