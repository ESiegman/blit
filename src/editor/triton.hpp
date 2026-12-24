#pragma once
// Triton's compiled kernels, as its cache keeps them ($TRITON_CACHE_DIR,
// else ~/.triton/cache): a folder each, with the kernel's metadata
// (NAME.json: its name, target, warps, stages, shared memory) and the
// kernel as it was after each stage of its compile, a file a stage
// (NAME.ttir, NAME.llir, NAME.ptx, ...), whose locations name the Python
// file and lines it was written in. Which files those can be, and what
// reads each, is one table (triton_stages()): a GPU of another maker is a
// row or two more in it, and nothing else knows one from another.
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// A stage of a compile, by its file's ending.
struct TritonStage {
    std::string_view ending;  // "ttir"
    std::string_view name;    // "Triton IR"
    std::string_view ir;      // the IR it is in (ir_adapter's), "" for a GPU's code
    std::string_view gpu;     // the maker of the GPU whose code it is (gpu_vendor's), "" for an IR
    u8 form = 0;              // which of that maker's forms
    bool binary = false;      // it is a program's bytes: read by that maker's disassembler
    enum Lines : u8 { kNone, kMlir, kAssembly } lines = kNone;  // how its text says the kernel's own place, where it is asked for it
};
std::span<const TritonStage> triton_stages();  // in the order of a compile

struct TritonKernel {
    std::string name, backend, arch;  // (backend "hip" or "cuda"; arch "gfx942", "90")
    int warps = -1, stages = -1, shared = -1, warp_size = -1;  // (stages: its pipeline's, num_stages)
    std::string source;  // the Python file it is written in, "" if not said
    u32 line = 0;        // where it is defined there
    // What was kept of its compile: the stage (of triton_stages()) and its file, in order.
    struct Kept {
        size_t stage = 0;
        std::string path;
    };
    std::vector<Kept> kept;
    std::string json;    // its metadata's path
    std::string tools;   // the folder of the tools that Triton has of its own for that GPU (nvdisasm, say), "" if not said
    // Of `kept`, the GPU's code to show first: its own instructions before a code
    // its driver compiles, and of two alike the text, for it needs no other program (-1: none).
    int code() const;
    int first_ir() const;  // (-1: none)
};

// One kernel's metadata (its .json) and where its text says it is written (an
// IR's locations, or an assembly's .file and .loc lines: all of it, or those
// lines alone); false when the JSON is not a kernel's (a __grp__ file's, or
// not Triton's).
bool triton_read_kernel(std::string_view json_text, std::string_view places, TritonKernel* out);

// The kernels in a cache, listed on the cache's own machine: a script for sh
// -c that says where the cache is, and each kernel's metadata, stages and
// place, the newest first (at most `most`); and what it wrote, read.
std::string triton_list_script(size_t most = 400);
struct TritonCache {
    std::string dir;
    std::vector<TritonKernel> kernels;
};
TritonCache triton_list_read(std::string_view text);
// Where each kernel is defined, by its name; one of a name that is
// defined in several places is left out.
std::map<std::string, std::pair<std::string, u32>> triton_places(const TritonCache& cache);

// The command that writes a stage (of `kept`) to its standard output: its
// text, or what its maker's disassembler makes of it (gpucode.hpp's
// gpu_program_command, which says so).
std::vector<std::string> triton_stage_command(const TritonKernel& k, size_t stage);
// A stage's name, and which it is of how many: "TritonGPU IR: add_kernel (gfx942, 3 of 6)".
std::string triton_stage_title(const TritonKernel& k, size_t stage);

// "gfx942", "cuda 90": what it was compiled for.
std::string triton_target(const TritonKernel& k);
// "add_kernel · gfx942 · add.py:28 · 4 warps"
std::string triton_label(const TritonKernel& k);

}  // namespace blit
