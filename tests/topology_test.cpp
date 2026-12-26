// A machine's CPUs (topology.hpp): Linux's /sys files as the command prints
// them, laid out here as Linux numbers a Ryzen 9 9950X3D's (16 cores in two
// CCDs of 8, CPUs 0-15 their first threads and 16-31 their second; the
// first CCD's L3 96 MB with its stacked cache, the second's 32 MB; L2 1 MB
// and L1d 48 KB a core); a Mac's sysctl lines (an M2 Pro's, as sysctl
// prints them); and where a profile's threads ran.
#include <cstdio>
#include <string>
#include <vector>

#include "profile.hpp"
#include "topology.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string zen5x3d() {
    std::string s;
    for (int c = 0; c < 32; ++c) {
        const int core = c % 16;
        const std::string cpu = "cpu" + std::to_string(c);
        s += cpu + "/topology/core_id:" + std::to_string(core) + "\n";
        s += cpu + "/topology/physical_package_id:0\n" + cpu + "/topology/die_id:0\n";
        const std::string pair = std::to_string(core) + "," + std::to_string(core + 16);
        const char* l3 = core < 8 ? "96M" : "32M";
        const char* l3cpus = core < 8 ? "0-7,16-23" : "8-15,24-31";
        const struct {
            int level;
            const char* type;
            std::string size, shared;
        } idx[] = {{1, "Data", "48K", pair}, {1, "Instruction", "32K", pair}, {2, "Unified", "1024K", pair}, {3, "Unified", l3, l3cpus}};
        for (int i = 0; i < 4; ++i) {
            const std::string at = cpu + "/cache/index" + std::to_string(i);
            s += at + "/level:" + std::to_string(idx[i].level) + "\n" + at + "/type:" + idx[i].type + "\n" + at + "/size:" + idx[i].size + "\n" + at + "/shared_cpu_list:" + idx[i].shared + "\n";
        }
    }
    return s + "node/node0/cpulist:0-31\nmodel name\t: AMD Ryzen 9 9950X3D 16-Core Processor\n";
}

int main() {
    Topology t;
    std::string why;
    check("read", topology_read(zen5x3d(), &t, &why) ? "ok" : why, "ok");
    check("summary", topology_summary(t), "16 cores, 32 threads; 2 L3 groups (96 MB, 32 MB); 1 NUMA node");
    const std::string text = topology_text(t, nullptr);
    check("the first group, its first core",
          text.substr(0, text.find("  core 1 ")),
          "AMD Ryzen 9 9950X3D 16-Core Processor: 16 cores, 32 threads; 2 L3 groups (96 MB, 32 MB); 1 NUMA node\n\n"
          "L3 group 1: 96 MB L3, 8 cores, CPUs 0-7,16-23   (the largest L3)\n"
          "  core 0    CPUs 0 16       L2 1 MB   L1d 48 KB   L1i 32 KB\n");
    check("the second group", text.substr(text.find("L3 group 2"), text.find('\n', text.find("L3 group 2")) - text.find("L3 group 2")), "L3 group 2: 32 MB L3, 8 cores, CPUs 8-15,24-31");
    check("the advice", text.substr(text.find("The L3 groups differ")),
          "The L3 groups differ: the largest has 96 MB, 3 times the smallest's 32 MB. A program whose data fits in the larger but not the smaller runs faster there, "
          "and the scheduler may put it on either: taskset -c 0-7,16-23 PROGRAM keeps it on the larger.\n");

    // Where a profile's threads ran: one on CPU 3 and its sibling (group 1), one moved between 9 and 2.
    Profile p;
    p.program = "/home/u/solve";
    Profile::Frame f;
    f.name = "main", f.module = "/home/u/solve";
    const std::vector<Profile::Frame> fr{f};
    for (int i = 0; i < 9; ++i) p.add(fr, 1, 10, "solve", i * 0.001, 3);
    p.add(fr, 1, 10, "solve", 0.01, 19);
    for (int i = 0; i < 3; ++i) p.add(fr, 1, 11, "worker", i * 0.001, 9);
    p.add(fr, 1, 11, "worker", 0.004, 2);
    p.finish();
    const std::string with = topology_text(t, &p);
    check("where each thread ran", with.substr(with.find("Where each thread ran")),
          "Where each thread ran (solve's profile)\n"
          "  thread                group 1   group 2   CPUs it ran on most\n"
          "  10 solve              100%      0%        3 (90%), 19 (10%)\n"
          "  11 worker             25%       75%       9 (75%), 2 (25%)\n");
    // (Kept in the profile's file, and read back.)
    Profile back;
    check("kept in the profile's file", Profile::from_json(p.to_json(), &back, &why) ? std::to_string(back.cpus[11][9]) + " " + std::to_string(back.cpus[10][19]) : why, "3 1");

    // (A node of memory alone has no line; node10 comes before node2. The read cut off: two caches with no CPUs.)
    Topology many;
    check("nodes by their own numbers",
          topology_read("cpu0/topology/core_id:0\ncpu1/topology/core_id:1\ncpu2/topology/core_id:2\ncpu0/cache/index0/level:1\ncpu0/cache/index0/type:Data\ncpu0/cache/index1/level:1\n"
                        "cpu0/cache/index1/type:Instruction\nnode/node0/cpulist:0\nnode/node10/cpulist:2\nnode/node2/cpulist:1\n",
                        &many, &why)
              ? std::to_string(many.cpus[1].node) + " " + std::to_string(many.cpus[2].node) + " " + std::to_string(many.caches.size()) + topology_text(many, nullptr).substr(topology_text(many, nullptr).find("\nNUMA nodes:"))
              : why,
          "2 10 0\nNUMA nodes: 0 (CPUs 0) 2 (CPUs 1) 10 (CPUs 2)\n");

    Topology mac;
    check("a Mac",
          topology_read("machdep.cpu.brand_string: Apple M2 Pro\nhw.packages: 1\nhw.physicalcpu: 10\nhw.logicalcpu: 10\nhw.nperflevels: 2\n"
                        "hw.perflevel0.physicalcpu: 6\nhw.perflevel0.logicalcpu: 6\nhw.perflevel0.l1icachesize: 196608\nhw.perflevel0.l1dcachesize: 131072\n"
                        "hw.perflevel0.l2cachesize: 16777216\nhw.perflevel0.cpusperl2: 6\nhw.perflevel0.name: Performance\n"
                        "hw.perflevel1.physicalcpu: 4\nhw.perflevel1.logicalcpu: 4\nhw.perflevel1.l1icachesize: 131072\nhw.perflevel1.l1dcachesize: 65536\n"
                        "hw.perflevel1.l2cachesize: 4194304\nhw.perflevel1.cpusperl2: 4\nhw.perflevel1.name: Efficiency\n",
                        &mac, &why)
              ? topology_text(mac, nullptr)
              : why,
          "Apple M2 Pro: 6 Performance cores, 4 Efficiency cores\n\n"
          "Performance: 6 cores, L1d 128 KB, L1i 192 KB, L2 16 MB shared by 6 cores\n"
          "Efficiency: 4 cores, L1d 64 KB, L1i 128 KB, L2 4 MB shared by 4 cores\n\n"
          "macOS places threads itself (by their quality of service), and names no CPU to pin one to.\n");
    std::printf(failed ? "topology: %d failed\n" : "topology: all passed\n", failed);
    return failed ? 1 : 0;
}
