#pragma once
// What GPUs sent each other in a trace, and over which link: the copies
// between two GPUs, as any reader finds them (tracensys.cpp, tracerocpd.cpp,
// tracecsv.cpp), a track for each pair and direction with its GB/s; the
// links that join them, from the trace where it says, else from what
// nvidia-smi and amd-smi print; and a page of who sent whom how much, with
// how much of its link that took. Another vendor's tool is another reader
// of gpu_links_read's text.
#include <functional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "diagrampage.hpp"
#include "traceindex.hpp"

namespace blit {

struct GpuTraffic {
    struct Gpu {
        std::string host;
        u32 index = 0;     // as the trace numbers it
        std::string name;  // "NVIDIA A100-SXM4-80GB"
        std::string bus;   // "0:07:00.0" (gpu_bus's; "": not known)
        std::string label;  // "GPU 0"
    };
    struct Copy {
        u64 t0 = 0, t1 = 0;  // (the reader's times: the index's start() taken off after finish())
        u64 bytes = 0;       // (0: the trace does not say)
        u64 corr = 0;
        u32 from = 0, to = 0;  // GPUs
        std::string what;      // ("" a copy, "Page migration")
    };
    struct Link {
        u32 a = 0, b = 0;    // GPUs, a < b
        std::string kind;    // "NVLink", "XGMI", "PCIe between CPU sockets"
        u32 count = 0;       // how many of them (0: not known)
        double gbps = 0;     // what all of them carry one way, 10^9 bytes a second (0: not known)
        bool shared = false;  // (through a switch: the same links lead to other GPUs too)
        std::string text() const;  // "NVLink x12"
    };
    // A counter of a GPU's links that the trace has (its bytes on NVLink):
    // what kernels send themselves, which is in no copy, shows only there.
    struct Counter {
        u32 gpu = 0;
        std::string name;
        u32 track = 0;
    };
    std::vector<Gpu> gpus;
    std::vector<Copy> copies;
    std::vector<Link> links;
    std::vector<Counter> counters;
    std::string links_from;  // where they are known from, in words ("": they are not)
    i32 group = -1;          // the tracks' group, once there is one

    u32 gpu(const std::string& host, u32 index);  // (made, if there is none)
    const Link* link(u32 a, u32 b) const;         // null: none known
    void add_link(Link l);                        // (either way round; a pair's first stays)
};

// A PCI address as blit compares them: "00000000:07:00.0" and "0000:07:00.0" are both "0:07:00.0".
std::string gpu_bus(std::string_view address);

// The links of a machine's GPUs, as its tools print them: `nvidia-smi topo
// -m`, `nvidia-smi nvlink -s`, `nvidia-smi --query-gpu=index,pci.bus_id,
// pcie.link.gen.max,pcie.link.width.max --format=csv,noheader`, `amd-smi
// topology --json`, any of them one after another. How many were taken.
size_t gpu_links_read(std::string_view text, const std::string& host, GpuTraffic* t);
// A script for sh that prints them, if this machine is called $1.
std::string gpu_links_script(const std::string& host);

// Of a trace whose reader has found its copies, before its finish(): the
// links asked for where the trace had none (`ask`: a machine's tools' text,
// and where it is from), and the tracks made.
using GpuLinksAsk = std::function<std::string(const std::string& host, std::string* from)>;
void gpu_traffic_tracks(GpuTraffic* t, const GpuLinksAsk& ask, TraceIndex* out);

// One direction of a pair over a time.
struct GpuPairSent {
    u32 from = 0, to = 0;
    u64 bytes = 0;
    size_t copies = 0;
    double busy = 0;   // ns with any copy under way
    double peak = 0;   // GB/s, all under way together
    size_t largest = 0;  // its largest copy, in GpuTraffic::copies
    double mean() const { return busy > 0 ? static_cast<double>(bytes) / busy : 0; }  // GB/s while busy
};
// Each direction that has any, in [a, b) of the index's times, most first.
std::vector<GpuPairSent> gpu_flows(const GpuTraffic& t, u64 start, double a, double b);

// The page (`tab` the trace's; [a, b) the part of it that is counted).
DiagramPage gpu_traffic_page(const TraceIndex& ix, const GpuTraffic& t, u64 tab, const std::string& name, double a, double b);

}  // namespace blit
