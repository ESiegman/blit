#pragma once
// What the GPU's smaller tools work out, without drawing anything
// (appgpukit.cpp draws them; tests/isa_test.cpp checks them):
//
// - an AMDGPU instruction's family said in plain words, for the ISA tab's
//   side note and K;
// - an ISA's text with each kernel's registers numbered afresh, so that
//   two builds (or two kernels) compare by what they do, not by which
//   registers the allocator happened to pick;
// - the occupancy a kernel's registers, LDS and work-group size allow on a
//   GPU architecture, from the limits AMD documents for each (and LLVM's
//   AMDGPU backend uses), and a spec sheet of the architectures;
// - rocminfo's agents, the ROCm installs on a machine, the variables that
//   pin one, and those that choose the GPUs a run sees;
// - a compilation database whose HIP commands clangd reads as the host's
//   compile or as one GPU's;
// - the CUDA-isms hipify leaves (a warp of 32 assumed), as problems;
// - a parameter sweep's grid, its commands and its metric.
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

struct GpuRegisters;  // (gpucode.hpp)

// ---------------------------------------------------------------- instructions

// What an instruction does, for its family (s_waitcnt, v_mfma_*, ds_read*,
// global_load_*...): a sentence or two, "" when no family has it. A _dpp
// or _sdwa form says that too.
std::string insn_doc(std::string_view mnemonic);
// The table's families, "prefix\ttext" a line (the tests', and the manual's list).
std::string insn_doc_table();

// ---------------------------------------------------------------- ISA compared

// An ISA's text (the ISA tab's, as made) with each function's registers
// (as its vendor writes them) numbered in the order they first appear in it
// (v12 -> v0, s[4:5] -> s[0:1]), its local labels likewise (.LBB0_3 -> .L0), a
// branch's offset and every comment left out: two builds of a kernel
// differ only where their instructions do.
std::string isa_normalized(std::string_view text, const GpuRegisters& written);
// The functions (kernels) of an ISA text: its labels at the start of a
// line that are not local (.L..., $L..., %5), in order.
std::vector<std::string> isa_functions(std::string_view text);
// One function's lines (from its label to the next function's), "" if none.
std::string isa_function_text(std::string_view text, std::string_view name);

// ---------------------------------------------------------------- occupancy

// An architecture's limits, and what is known of its products. 0: not known (or no limit).
struct GpuArch {
    const char* name;      // "gfx90a"
    const char* family;    // "CDNA 2"
    const char* products;  // "Instinct MI210 (104 CUs), MI250X (220 CUs)"
    int cus;               // the first product's compute units
    int mhz;               // its peak engine clock
    int wave;              // the wavefront's size HIP compiles for (RDNA: 32; 64 too)
    const char* unit;      // where a work-group runs: "CU", or on RDNA (in WGP mode) "WGP"
    int simds;             // SIMDs in that unit
    int max_waves;         // waves a SIMD holds at most
    int vgprs;             // a SIMD's VGPRs a lane (gfx90a on: VGPRs and AGPRs together), at `wave`
    int vgpr_granule;      // a wave's VGPRs are given in steps of this
    int max_vgprs;         // a wave's most (gfx90a on: VGPRs and AGPRs together)
    int agprs;             // AGPRs a lane, a file of their own (gfx908); 0: none, or with the VGPRs
    int sgprs;             // a SIMD's SGPRs (GCN and CDNA); 0: they do not limit waves (RDNA)
    int sgpr_granule;
    int lds_kb;            // LDS in the unit
    int lds_wg_kb;         // a work-group's most
};
const std::vector<GpuArch>& gpu_archs();
// By its gfx name ("gfx90a:sramecc+:xnack-" as gfx90a); nullptr if not one of them.
const GpuArch* gpu_arch(std::string_view name);

struct Occupancy {
    bool fits = true;
    std::string why;            // (when it does not: what is over)
    int waves_per_group = 0;
    int groups = 0;             // work-groups in a unit at once
    int waves_unit = 0;         // waves in a unit at once
    double waves_simd = 0;      // and a SIMD's share of them
    int by_vgpr = 0, by_sgpr = 0, by_lds = 0, by_waves = 0;  // work-groups each allows (-1: no limit)
    std::string limit;          // "VGPRs", "SGPRs", "LDS", "waves" (the one that allows fewest)
    int vgpr_alloc = 0, sgpr_alloc = 0, lds_alloc = 0;
};
// vgprs: the kernel's VGPRs (with agprs: its AGPRs, apart); sgprs; lds:
// bytes a work-group; group: work-items a work-group; wave: 32 or 64 (0:
// the architecture's own).
Occupancy occupancy(const GpuArch& a, int vgprs, int agprs, int sgprs, int lds, int group, int wave);
// The calculator's text: the inputs, the waves and what limits them, then
// what-if rows (the VGPRs and the LDS that would allow each count of waves).
std::string occupancy_text(const GpuArch& a, int vgprs, int agprs, int sgprs, int lds, int group, int wave);
// "gfx90a vgpr=128 sgpr=40 lds=16384 group=256" read (any order, "64k" and
// "16 KB" for LDS); false and why when it names no architecture known.
struct OccupancyAsk {
    std::string arch;
    int vgprs = 0, agprs = 0, sgprs = 0, lds = 0, group = 256, wave = 0;
};
bool read_occupancy_ask(std::string_view line, OccupancyAsk* out, std::string* why);
std::string occupancy_ask_text(const OccupancyAsk& q);

// ---------------------------------------------------------------- rocminfo, ROCm installs

struct RocmAgent {
    std::string name;       // "gfx90a"
    std::string marketing;  // "AMD Instinct MI210"
    std::string uuid;
    int cus = 0, simds = 0, mhz = 0, wave = 0, max_waves_cu = 0, lds_kb = 0, group_max = 0;
};
// rocminfo's GPU agents, in its order.
std::vector<RocmAgent> read_rocminfo(std::string_view text);
// The architectures of a machine's AMD GPUs, each once, in ROCm's order: from
// what kArchsScript prints there (rocminfo's agents, else amdgpu-arch's).
inline constexpr const char* kArchsScript = "rocminfo 2>/dev/null; echo '--- amdgpu-arch'; amdgpu-arch 2>/dev/null; true";
std::vector<std::string> read_machine_archs(std::string_view text);
// The one to work for: a card before a processor's own graphics ("" of none).
std::string main_arch(const std::vector<std::string>& archs);

// The ROCm installs on a machine: the script run there (`opt`: where they
// are, /opt but for the tests), and what it printed read.
struct RocmInstall {
    std::string path;     // "/opt/rocm-6.2.0"
    std::string version;  // "6.2.0-62000" (its .info/version), else from its name
    std::string real;     // where it really is (/opt/rocm is a link, usually)
};
std::string rocm_installs_script(const std::string& opt);
std::vector<RocmInstall> read_rocm_installs(std::string_view out);
// The one of them that is used: ROCM_PATH's (`rocm_path`, "" where it is not
// set), else /opt/rocm, else the newest. Null: there is none.
const RocmInstall* rocm_in_use(const std::vector<RocmInstall>& list, std::string_view rocm_path);
// The variables blit sets for a project (projenv.hpp's overlay): those that
// pin ROCm `rocm` (ROCM_PATH, HIP_PATH, HIPCXX, CMAKE_PREFIX_PATH and
// PATH, its bin and llvm/bin first, as "NAME^=folders"), those that name
// the GPU architectures `archs` ("gfx90a;gfx942") to builds that are not
// CMake's configure (HIPARCHS, HIPCC_COMPILE_FLAGS_APPEND,
// PYTORCH_ROCM_ARCH), and gpu_visible_vars(`gpus`). Each left out if "".
std::vector<std::string> gpu_project_vars(const std::string& rocm, const std::string& archs, const std::string& gpus);
// The GPUs a project's runs see, as they are kept and typed: numbers with
// commas between ("1", "0,2") for ROCm's, "nvidia:0,2" for CUDA's (maker: as
// gpusample.hpp has it). False, and why, for anything else.
struct GpuChoice {
    std::string maker = "amd", ids;
};
bool read_gpu_choice(std::string_view typed, GpuChoice* out, std::string* why);
std::string gpu_choice_text(const std::string& maker, const std::string& ids);
// The variables that make a run see them: ROCm's own filter, and HIP's and
// CUDA's numbers after it (0 to n-1); or CUDA's own, its numbers made
// nvidia-smi's (by their place on the bus, not the fastest first).
std::vector<std::string> gpu_visible_vars(const std::string& chosen);

// ---------------------------------------------------------------- building for an architecture

// The GPU architectures a compilation database's HIP commands name, in order.
std::vector<std::string> db_offload_archs(std::string_view db);
// A compilation database (compile_commands.json's text) whose HIP commands
// compile only the host's code (`pass` "host": --cuda-host-only) or only
// one GPU's ("device": --cuda-device-only --offload-arch=`arch`, the
// command's first if none): what clangd then reads. Each such command
// written as "arguments". Empty when the text is not a database.
std::string hip_db_with_pass(std::string_view db, const std::string& pass, const std::string& arch);

// ---------------------------------------------------------------- a value in each lane

// What gdb printed of a value without its "$12 = " (and its last newline).
std::string gdb_value(std::string_view printed);
// The lane values' grid: a heading (lane, work-item (`item`), each expression),
// then a line a lane: its values, "-" for a lane not active. *odd: for each
// line, the byte ranges of the values that differ from what most active
// lanes have (none where they all agree).
struct LaneRow {
    int lane = 0;
    bool active = true;
    std::string pos;                  // its work-item ("[5,0,0]"), "" if not known
    std::vector<std::string> values;  // (by expression)
};
std::vector<std::string> lane_grid(const std::vector<std::string>& exprs, const std::vector<LaneRow>& rows, std::vector<std::vector<std::pair<u32, u32>>>* odd,
                                   std::string_view item = "work-item");
// "a; b[i]; c": the expressions asked for, each trimmed.
std::vector<std::string> lane_exprs(std::string_view typed);

// ---------------------------------------------------------------- porting lint

struct PortHit {
    u32 line = 0, col = 0;  // (from 1)
    std::string code;       // "warp-32", "lane-mask", ...
    std::string message;
};
// What hipify leaves of CUDA's assumptions in a file: a warp of 32 (a
// __shfl's width of 32, a 0xffffffff mask, threadIdx.x % 32 and its kin,
// a WARP_SIZE of 32), __activemask's mask kept in 32 bits, compute
// capability read from a device's properties, __CUDA_ARCH__ compared.
std::vector<PortHit> cuda_port_lint(std::string_view text);

// ---------------------------------------------------------------- sweeps

// "BLOCK=64,128,256 N=1e6,1e7 : ./bench -n {N}": its parameters (each a
// name and values; a range as 64..1024*2 or 1..8+1), the command, each of
// its points (the values in the parameters' order) and their commands
// ({NAME} replaced; each also in the point's environment).
struct Sweep {
    std::vector<std::pair<std::string, std::vector<std::string>>> params;
    std::string command;
};
bool read_sweep(std::string_view line, Sweep* out, std::string* why);
std::vector<std::vector<std::string>> sweep_points(const Sweep& s);
std::string sweep_command(const Sweep& s, const std::vector<std::string>& point);
// The metric a run printed: the first capture (or the whole match) of a
// Lua pattern, in its last line that has it; "" if none.
std::string sweep_metric(std::string_view output, std::string_view pattern);
// The sweep's results as CSV: the parameters, then "seconds", "metric"
// (when a pattern was given) and "status", a point a row.
// A kernel tuning sweep's run also has its GPU's kernels traced by its
// maker's tool (rocprofv3 --kernel-trace, or nsys and its cuda_gpu_trace
// report): the kernel that took the most time on the GPU, its dispatches and
// time, its registers, shared memory and work-group, and (AMD's) the
// occupancy they allow on the architecture.
struct SweepKernel {
    std::string maker;  // whose tool traced it ("amd", "nvidia"), "" none did
    std::string name;  // ("" none traced)
    std::string gpu;   // the architecture it ran on ("gfx1100"), "" not said
    u64 dispatches = 0;
    double gpu_ms = 0;
    int vgprs = -1, agprs = -1, sgprs = -1, lds = -1, scratch = -1, group = -1;
    int registers = -1, shared = -1;  // (NVIDIA's: registers a thread, bytes of shared memory)
    std::string occupancy;  // "8 waves/SIMD (VGPRs)", "" not known
};
// What is shown of it, in the words of its maker: a column's name in the CSV
// and in the tab, how wide it is there, and the count (none: its occupancy).
struct SweepColumn {
    const char* csv;
    const char* shown;  // (null: in the CSV alone)
    size_t wide;
    int SweepKernel::*count;
};
std::span<const SweepColumn> sweep_columns(std::string_view maker);
struct SweepRow {
    std::vector<std::string> point;
    double seconds = 0;
    std::string metric;
    int status = 0;
    SweepKernel kernel;
};
std::string sweep_csv(const Sweep& s, const std::vector<SweepRow>& rows, bool metric, bool kernels = false);
// The maker whose tool traced a sweep's kernels ("amd" where none did).
std::string sweep_maker(const std::vector<SweepRow>& rows);
// The point's command made to trace its kernels: run under the tool that is
// there (`maker`'s before the others': "" no preference), what the tool said
// of the kernels printed after a line of kSweepKernelsMark and its maker.
inline constexpr const char* kSweepKernelsMark = "@@blit-sweep-kernels@@";
std::string sweep_kernels_command(const std::string& command, const std::string& maker = {});
// That run's output split: what the program printed, and its kernels read
// (the busiest one; its occupancy on the GPU it ran on, else on `arch`).
std::string sweep_kernels_read(std::string_view output, const GpuArch* arch, SweepKernel* out);

}  // namespace blit
