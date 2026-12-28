#pragma once
// AMD's GPU code (AMDGPU's ISA) beside its HIP source: what its adapter
// (gpuamd.cpp, one of gpucode.hpp's) is made of, without drawing anything.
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
#include "gpucode.hpp"
#include "isasamples.hpp"

namespace blit {

// clang's kernel-resource-usage remarks, in a compiler's output (a build's,
// with whatever else it printed): each kernel's, in the order given. The
// remarks' names have changed between LLVM versions ("bytes/thread" against
// "bytes/lane"), so they are read by their first words. The counts are
// "vgpr", "sgpr", "agpr", "scratch" (bytes a lane), "lds" (bytes a
// work-group), "occ" (waves a SIMD), "vgpr_spill", "sgpr_spill",
// "dynamic_stack", and from the metadata "wave" (the wavefront's size).
std::vector<KernelResources> read_resource_remarks(std::string_view text);
// The AMDGPU metadata (amdhsa.kernels) as `llvm-readelf --notes` prints it,
// or as an assembly's .amdgpu_metadata block holds it: each kernel's counts.
std::vector<KernelResources> read_amdgpu_metadata(std::string_view text);
// Whether a compile command compiles HIP: `-x hip`, a .hip file, an
// --offload-arch, or hipcc/amdclang++ as its compiler.
bool hip_command(const std::vector<std::string>& argv, std::string_view file);
// The architectures a command names (--offload-arch=, --cuda-gpu-arch=,
// --amdgpu-target=), each once, in its order; *rest: its other words.
std::vector<std::string> hip_archs(const std::vector<std::string>& argv, std::vector<std::string>* rest = nullptr);
// A HIP command made one that compiles only the host's code, or only the
// `device`'s, for one architecture: `arch` if given, else the first the
// command names (*archs), else "native", clang's own look at this machine's
// GPU. *chosen: that one.
void hip_one_pass(std::vector<std::string>* argv, bool device, const std::string& arch, std::vector<std::string>* archs = nullptr, std::string* chosen = nullptr);
// The command (asm_command's: writing assembly to the standard output) made
// into one for the GPU's code alone, for one architecture (hip_one_pass),
// with the resource remarks asked for.
void hip_device_command(std::vector<std::string>* argv, const std::string& arch, std::vector<std::string>* archs, std::string* chosen);
// A command run with ROCm's programs found after the PATH's ($ROCM_PATH's,
// /opt/rocm's and its LLVM's): sh -c with the words after it, one_native_gpu's.
std::vector<std::string> with_rocm_path(std::vector<std::string> argv);
// A compile for the "native" GPU, as it is where the machine has one kind of
// AMD GPU. clang takes that for each kind there is: with a card beside the
// processor's own there are two assemblies, which cannot go to one output.
// Then for one of them, asked as it runs (amdgpu-arch, on the PATH): the
// first that is not a processor's own (amdgpus.hpp).
std::vector<std::string> one_native_gpu(std::vector<std::string> argv);
// Whether a compiler's errors say that it found no GPU here to be "native"
// (not only that its command line, which hipcc repeats, names it).
bool gpu_native_unknown(std::string_view err);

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
// Whether ROCm said a kernel faulted: surer, for a program that ended well after it.
bool gpu_fault_seen(std::string_view output);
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
// file, and its address.
IsaView read_objdump(std::string_view text);
// The architecture a code object's notes say it is for ("gfx90a:xnack+";
// "" not said): llvm-readelf --notes' amdhsa.target line.
std::string code_object_arch(std::string_view notes);
// The places llvm-symbolizer --inlines --print-address gives for some of its
// addresses: the calls each was inlined at too.
void add_symbolized(IsaView* view, std::string_view text);
// The shell script run on the program's machine that takes the code object
// for "$a" ("": the first there is) out of the program "$p" and disassembles
// it: its listing, then a line "--- notes", then llvm-readelf's notes of it,
// then a line "--- places" and llvm-symbolizer's of the barriers, comparisons
// and spills (where there is one: ROCm has it).
// (ROCm's programs on the PATH: kRocmPath.)
std::string isa_from_binary_script();
// A line of a listing with its registers by the numbers they mean. From
// gfx1250 on an instruction names one of 256 VGPRs, s_set_vgpr_msb says of
// which of the wave's 1,024, and LLVM writes it beside: "v24 /*v792*/" is
// v792. "" for the s_set_vgpr_msb itself, which does nothing else.
std::string registers_meant(std::string_view line);
extern const char* const kRocmPath;  // as GpuVendor::path

// The kind of an AMDGPU instruction, from its name.
InsnKind insn_kind(std::string_view mnemonic);
const char* insn_kind_name(InsnKind k);

// (InsnSamples, IsaSamples: isasamples.hpp.)
// An instruction's text as the samples and the tab both give it: words
// separated by one space, no comment.
std::string insn_key(std::string_view text);
// rocprofv3's PC-sample CSV, its rows summed by instruction (another
// machine's files: `prefix` put before each path). False: not that CSV.
bool read_isa_samples(std::string_view csv, const std::string& prefix, IsaSamples* out, std::string* why);

}  // namespace blit
