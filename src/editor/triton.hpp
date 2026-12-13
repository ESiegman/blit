#pragma once
// Triton's compiled kernels, as its cache keeps them ($TRITON_CACHE_DIR,
// else ~/.triton/cache): a folder each, with the kernel's metadata
// (NAME.json: its name, target, warps, stages, shared memory) and, for
// AMD's GPUs, its assembly (NAME.amdgcn), whose .file and .loc lines name
// the Python file and lines it was written in.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct TritonKernel {
    std::string name, backend, arch;  // (backend "hip" or "cuda"; arch "gfx942", "90")
    int warps = -1, stages = -1, shared = -1, warp_size = -1;
    std::string assembly;  // NAME.amdgcn's (NAME.ptx's) path, "" if none
    std::string source;    // the Python file it came from (its .file's), "" if not said
    u32 line = 0;          // the first line of it the code is of
    i64 when = 0;          // (the folder's time, for newest first)
};

// One kernel's metadata (its .json) and assembly's text read; false when
// the JSON is not a kernel's (a __grp__ file's, or not Triton's).
bool triton_read_kernel(std::string_view json_text, std::string_view assembly, TritonKernel* out);
// The kernels in a cache folder, newest first (at most `most`).
std::vector<TritonKernel> triton_kernels(const std::string& cache, size_t most = 400);
// $TRITON_CACHE_DIR, else $HOME/.triton/cache.
std::string triton_cache_dir();
// "add_kernel · gfx942 · add.py:28 · 4 warps"
std::string triton_label(const TritonKernel& k);

}  // namespace blit
