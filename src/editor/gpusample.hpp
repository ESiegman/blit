// The GPUs' figures, for the status bar's GPU word and the Machine tab's GPU
// section, whoever made them. Each maker is a row of gpusample.cpp's
// table: the shell lines that ask a machine of its GPUs, and what reads the
// answer into one record. AMD: amd-smi (`amd-smi metric --json`, and
// `amd-smi process --json`; 27.x's shapes: {"gpu_data": [...]} once, a banner
// then an array a look with -w), or the driver's own files (sysfs: busy and
// VRAM only, cheap enough to read every few seconds). NVIDIA: nvidia-smi's
// CSV, found by its columns' names.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct GpuStat {
    std::string maker = "amd";  // its maker's row in the table ("amd", "nvidia")
    std::string name;         // what it is ("NVIDIA H100 PCIe"), where that is said
    int gpu = 0;              // its number among its maker's
    bool numbered = true;     // (and the one ROCm or CUDA knows it by: false for a card ROCm does not see)
    i64 timestamp = 0;        // amd-smi's, with -w (seconds); 0 if not said
    double busy = -1;         // % of the time (gfx_activity, utilization.gpu) (-1: not said, as an APU's "N/A")
    double mem_busy = -1;     // its memory's, % (umc_activity, utilization.memory)
    double vram_used = -1;    // MB
    double vram_total = -1;   // MB
    double power = -1;        // W
    double temp_edge = -1, temp_hotspot = -1, temp_mem = -1;  // C
    double gfx_clock = -1;    // MHz
};

struct GpuProc {
    std::string maker = "amd";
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
// "card busy% vram_used_bytes vram_total_bytes pci_address", then a line a
// node ROCm has, "kfd node gfx_version pci_location pci_domain". The GPUs are
// numbered as ROCm numbers them, which the cards' own order may not be.
std::string gpu_sysfs_script();
std::vector<GpuStat> read_gpu_sysfs(std::string_view text);

// nvidia-smi's CSV (its header kept): --query-gpu's, and --query-compute-apps'
// after it, whose GPUs are named by their uuid. False if no GPU is in it.
bool read_nvidia_smi(std::string_view text, std::vector<GpuStat>* gpus, std::vector<GpuProc>* procs);

// Every maker's GPUs on a machine: the script to run there (brief: only what
// the status bar's word takes, every two seconds; `drm`: a folder in
// /sys/class/drm's place, the tests', its kfd/ the nodes'), and what it printed read. from: what
// was asked, "amd-smi", "sysfs", "nvidia-smi".
struct GpuLook {
    std::vector<GpuStat> gpus;
    std::vector<GpuProc> procs;
    std::vector<std::string> from;
};
std::string gpu_look_script(bool brief, const char* drm = nullptr);
GpuLook read_gpu_look(std::string_view text);

// The status bar's word: "GPU 80% 1/20 GB" (the busiest GPU's busy, in steps
// of 5; their VRAM used and in all, in whole GB); "" when none is known.
std::string gpu_status_word(const std::vector<GpuStat>& gpus);

}  // namespace blit
