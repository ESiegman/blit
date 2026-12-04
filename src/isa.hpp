#pragma once
// A GPU kernel's instructions (AMDGPU's ISA) beside its HIP source: what the
// ISA tab is read from, without drawing anything.
//
// - The compiler's, without running anything: a HIP file's command from
//   compile_commands.json made into a device-only one for one architecture
//   (`--cuda-device-only --offload-arch=gfx942 -S -g`), its assembly read by
//   asm.hpp's read_asm as any other is (AMDGPU's .loc lines are the same).
// - The built program's: its code objects listed and taken out by
//   clang-offload-bundler (or `llvm-objdump --offloading`), then
//   `llvm-objdump -d -l` read here (read_objdump): what actually ran.
// - Each kernel's resources: clang's `-Rpass-analysis=kernel-resource-usage`
//   remarks (the build's output, or the device-only compile's), or a code
//   object's AMDGPU metadata note (`llvm-readelf --notes`, or the assembly's
//   own .amdgpu_metadata block).
// - PC samples (rocprofv3's) joined to the instructions by their source line
//   and their text.
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "asm.hpp"
#include "common.hpp"

namespace blit {

// A kernel's registers and memory, as the compiler counted them. -1: not said.
struct KernelResources {
    std::string name;  // the function, as the compiler names it (mangled)
    std::string file;  // where it is defined (the remark's), "" if not known
    u32 line = 0;      // (from 1; 0: not known)
    int sgpr = -1, vgpr = -1, agpr = -1;
    int scratch = -1;    // bytes a lane (a work-item)
    int lds = -1;        // bytes a work-group
    int occupancy = -1;  // waves a SIMD
    int sgpr_spill = -1, vgpr_spill = -1;
    int wave = -1;  // the wavefront's size (32 or 64), from the metadata
    bool dynamic_stack = false;
    bool operator==(const KernelResources&) const = default;
};

// clang's kernel-resource-usage remarks, in a compiler's output (a build's,
// with whatever else it printed): each kernel's, in the order given. The
// remarks' names have changed between LLVM versions ("bytes/thread" against
// "bytes/lane"), so they are read by their first words.
std::vector<KernelResources> read_resource_remarks(std::string_view text);
// The AMDGPU metadata (amdhsa.kernels) as `llvm-readelf --notes` prints it,
// or as an assembly's .amdgpu_metadata block holds it: each kernel's counts.
std::vector<KernelResources> read_amdgpu_metadata(std::string_view text);
// The label shown after a kernel's definition: "VGPR 96 · SGPR 40 · LDS 16 KB
// · scratch 0 · occ 5" (what is known of it). Warn: it spills, or uses scratch.
std::string resource_label(const KernelResources& r);
bool resource_warn(const KernelResources& r);
// The two put together by kernel name: the remarks' (with their places and
// occupancy) first, filled in from the metadata.
void merge_resources(std::vector<KernelResources>* into, const std::vector<KernelResources>& more);

// Whether a compile command compiles HIP: `-x hip`, a .hip file, an
// --offload-arch, or hipcc/amdclang++ as its compiler.
bool hip_command(const std::vector<std::string>& argv, std::string_view file);
// The command (asm_command's: writing assembly to the standard output) made
// into one for the GPU's code alone, for one architecture: `arch` if given
// (and the command's own if not; "native", clang's own look at this
// machine's GPU, if it names none), with the resource remarks asked for.
// *archs: those the command names, in its order.
void hip_device_command(std::vector<std::string>* argv, const std::string& arch, std::vector<std::string>* archs, std::string* chosen);
// A command run with ROCm's programs found after the PATH's ($ROCM_PATH's,
// /opt/rocm's and its LLVM's): sh -c with the words after it.
std::vector<std::string> with_rocm_path(std::vector<std::string> argv);

// For clangd where ROCm is not installed: the flags that read HIP without
// its runtime headers and device libraries, with Blit's stand-in for
// <hip/hip_runtime.h> (in the folder `stub`) found instead.
std::vector<std::string> hip_flags_without_rocm(const std::string& stub);
// A compilation database (compile_commands.json's text) with those flags in
// each command, after the compiler (a C++ file's too: clangd gives a HIP
// file the commands of its neighbours where the database has none of its
// own). Empty when the text is not a database.
std::string hip_db_without_rocm(std::string_view db, const std::string& stub);

// The kernel's log for a GPU program that failed: whether its output looks
// like a GPU's failure (a memory access fault, an HSA or HIP error, a queue
// error), the script that reads the log on its machine (journalctl -k's
// JSON since the run began, else dmesg, with the clock to place its lines),
// and that script's output read: the GPU driver's lines (amdgpu, its kfd,
// drm) since then, each "+S.S s text" from the run's start.
bool gpu_failure_seen(std::string_view output);
std::string kernel_log_script(i64 since);
struct KernelLog {
    std::vector<std::string> lines;
    bool read = false;  // the log could be read (by either)
    std::string why;    // and if not, why
    int telling = -1;   // the first line of a fault, a reset, a timeout or an error (-1 none)
};
KernelLog read_kernel_log(std::string_view out, i64 since);

// `llvm-objdump -d -l` of an AMDGPU code object: as read_asm's view (each
// function a label, then its instructions), each line's source line and
// file (an index into *files; -1 none), and its address (0 for a label).
struct IsaView {
    AsmView v;                       // (v.line: the line in files[file[k]], 0 none)
    std::vector<std::string> files;  // the source files named
    std::vector<i32> file;           // for each line
    std::vector<u64> addr;           // for each line
};
IsaView read_objdump(std::string_view text);
// What a program's code objects are: clang-offload-bundler --list's lines
// ("hipv4-amdgcn-amd-amdhsa--gfx1100"), the GPU's among them, their arch.
std::vector<std::string> bundle_archs(std::string_view list);
// The shell script run on the program's machine that takes the code object
// for `arch` out of `program` and disassembles it: its listing, then a line
// "--- notes", then llvm-readelf's notes of it. Run with with_rocm_path.
std::string isa_from_binary_script(const std::string& program, const std::string& arch);

// The kinds of instruction the ISA tab can tone ('t'): from its name.
enum class InsnKind : u8 { kOther, kSalu, kValu, kSmem, kVmem, kLds, kMfma, kBranch, kWait };
InsnKind insn_kind(std::string_view mnemonic);
const char* insn_kind_name(InsnKind k);

// PC samples for the instructions: by source file and line, then the
// instruction's text (spaces made single), the samples on it, how many of
// them issued, and each stall reason's count.
struct InsnSamples {
    u64 samples = 0, issued = 0;
    bool issued_known = false;
    std::map<std::string, u64> stalls;
};
using IsaSamples = std::map<std::string, std::map<u32, std::map<std::string, InsnSamples>>>;
// An instruction's text as the samples and the tab both give it: words
// separated by one space, no comment.
std::string insn_key(std::string_view text);
// rocprofv3's PC-sample CSV, its rows summed by instruction (another
// machine's files: `prefix` put before each path). False: not that CSV.
bool read_isa_samples(std::string_view csv, const std::string& prefix, IsaSamples* out, std::string* why);

}  // namespace blit
