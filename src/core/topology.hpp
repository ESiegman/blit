// A machine's CPUs as lstopo draws them: packages, the groups of cores that
// share a last-level cache (an AMD CCD, an Intel or Apple cluster), each
// core and its hardware threads, every cache's size, the NUMA nodes; and,
// from a CPU profile that recorded where each sample was taken, where each
// thread ran in it.
#pragma once

#include <map>
#include <string>
#include <vector>

#include "common.hpp"

namespace blit {

struct Profile;

struct TopoCache {
    u32 level = 0;
    std::string type;  // "Data", "Instruction", "Unified"
    u64 bytes = 0;
    std::vector<u32> cpus;  // the CPUs that share it
};

struct TopoCpu {
    u32 id = 0;
    u32 package = 0, die = 0, core = 0, node = 0;
};

struct Topology {
    std::string model;  // "AMD Ryzen 9 9950X3D 16-Core Processor"
    std::vector<TopoCpu> cpus;  // by number
    std::vector<TopoCache> caches;  // each one once, the outermost first
    std::map<u32, std::vector<u32>> nodes;  // each NUMA node's CPUs, by its number (one of memory alone is not there)
    // A Mac's: its kinds of core (sysctl's perflevels: "Performance",
    // "Efficiency"), each with its count and caches, when it has no /sys.
    struct Level {
        std::string name;
        u32 cores = 0, threads = 0;
        u64 l1d = 0, l1i = 0, l2 = 0, l3 = 0;
        u32 per_l2 = 0;
    };
    std::vector<Level> levels;
};

// What topology_command() printed, read: Linux's /sys/devices/system/cpu
// and node files as `grep -r .` prints them ("cpu3/topology/core_id:3"),
// and /proc/cpuinfo's model name; or a Mac's sysctl lines.
bool topology_read(std::string_view text, Topology* out, std::string* why);
// The shell command that prints them (Linux's, else a Mac's), one run.
std::string topology_command();

// The last-level cache groups: each one's CPUs (an AMD CCD's 8 cores and
// their threads), the largest cache's sharing; with the cache's bytes.
struct TopoGroup {
    std::vector<u32> cpus;
    u64 bytes = 0;
    u32 level = 0;
};
std::vector<TopoGroup> topology_groups(const Topology& t);

// As text for a tab: the machine, its groups and cores with their caches,
// the NUMA nodes; then, with a profile that knows its threads' CPUs, each
// thread's share in each group and on its busiest CPUs.
std::string topology_text(const Topology& t, const Profile* p);
// "16 cores, 32 threads; 2 L3 groups (96 MB, 32 MB); 1 NUMA node"
std::string topology_summary(const Topology& t);

}  // namespace blit
