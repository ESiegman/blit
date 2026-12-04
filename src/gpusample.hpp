// The GPU's figures as amd-smi gives them (`amd-smi metric --json`, and
// `amd-smi process --json`; 27.x's shapes: {"gpu_data": [...]} once, a
// banner then an array a look with -w), or as the driver's own files give
// them (sysfs: busy and VRAM only, cheap enough to read every few seconds),
// for the status bar's GPU word and the Machine tab's GPU section.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct GpuStat {
    int gpu = 0;
    i64 timestamp = 0;        // amd-smi's, with -w (seconds); 0 if not said
    double busy = -1;         // gfx_activity, % (-1: not said, as an APU's "N/A")
    double mem_busy = -1;     // umc_activity, %
    double vram_used = -1;    // MB
    double vram_total = -1;   // MB
    double power = -1;        // socket_power, W
    double temp_edge = -1, temp_hotspot = -1, temp_mem = -1;  // C
    double gfx_clock = -1;    // MHz
};

struct GpuProc {
    int gpu = 0;
    i64 pid = 0;
    std::string name;
    double vram = 0;          // bytes
    int cu_occupancy = -1;
};

// amd-smi metric's JSON: one look (the last, with -w). False if none.
bool read_amd_smi_metric(std::string_view text, std::vector<GpuStat>* out);
// amd-smi process's JSON (a GPU with "No running processes detected": none).
bool read_amd_smi_process(std::string_view text, std::vector<GpuProc>* out);

// The script that reads the driver's own files: a line a GPU,
// "card busy% vram_used_bytes vram_total_bytes".
std::string gpu_sysfs_script();
std::vector<GpuStat> read_gpu_sysfs(std::string_view text);

// The status bar's word: "GPU 80% 1/20 GB" (the busiest GPU's busy, in steps
// of 5; their VRAM used and in all, in whole GB); "" when none is known.
std::string gpu_status_word(const std::vector<GpuStat>& gpus);

}  // namespace blit
