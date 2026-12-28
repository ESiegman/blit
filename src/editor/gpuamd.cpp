// AMD's GPU code (gpucode.hpp's adapter): a HIP file's, made by a
// device-only compile of its own command, or a program's, out of its code
// objects. What reads them is isa.cpp, what their instructions do gpukit.cpp.
#include "gpucode.hpp"
#include "gpuflow.hpp"
#include "gpukit.hpp"
#include "isa.hpp"

namespace blit {

namespace {

GpuMake amd_make(const GpuAsk& ask) {
    GpuMake m;
    m.argv = compile_view_command(ask.argv.empty() ? std::vector<std::string>{"hipcc", "-x", "hip", "-O2", ask.file} : ask.argv, AsmKind::kAssembly, ask.extra);
    hip_device_command(&m.argv, ask.arch, &m.archs, &m.arch);
    m.argv = one_native_gpu(std::move(m.argv));
    return m;
}

GpuListing amd_read(const GpuOutput& o) {
    GpuListing l;
    l.code.v = read_asm(o.out, o.source, false);  // (its kernels by their own names, as its resources and samples name them)
    // Each kernel's resources: the remarks (with their places), then the metadata's counts.
    l.res = read_resource_remarks(o.err);
    merge_resources(&l.res, read_amdgpu_metadata(o.out));
    // (Which GPU `native` was: its name, without the features after it, "gfx90a:sramecc+".)
    l.arch = code_object_arch(o.out);
    l.arch.resize(std::min(l.arch.size(), l.arch.find_first_of(":'\"")));
    return l;
}

GpuListing amd_program_read(const GpuOutput& o) {
    GpuListing l;
    const size_t split = o.out.find("\n--- notes"), places = o.out.find("\n--- places");
    l.code = read_objdump(o.out.substr(0, std::min(split, places)));
    if (split != std::string_view::npos) {
        const std::string_view notes = o.out.substr(split, places == std::string_view::npos ? places : places - split);
        l.res = read_amdgpu_metadata(notes);
        l.arch = code_object_arch(notes);  // (none asked for: which one was taken, not the first of the list)
    }
    if (places != std::string_view::npos) add_symbolized(&l.code, o.out.substr(places + std::string_view("\n--- places\n").size() - 1));
    return l;
}

}  // namespace

BLIT_GPU(amd, 100, {
    .name = "AMD",
    .forms = {"ISA"},
    .files = {".hip"},
    .command = [](const std::vector<std::string>& argv) { return hip_command(argv, {}); },
    .arch = [](std::string_view a) { return a.starts_with("gfx") || a == "native"; },
    .archs = "gfx942, gfx1100, ...",
    .path = kRocmPath,
    .path_said = "nor in /opt/rocm/bin",
    .maker = "hipcc",
    .make = amd_make,
    .read = amd_read,
    .program_is = "",
    .program = [](size_t) { return isa_from_binary_script(); },
    .program_read = amd_program_read,
    .build_said = [](std::string_view out) { return out.find("kernel-resource-usage") == std::string_view::npos ? std::vector<KernelResources>() : read_resource_remarks(out); },
    .insn = insn_name,
    .doc = insn_doc,
    .kind = [](std::string_view insn) { return insn_kind(insn_name(insn)); },
    .kinds = "VALU, SMEM, VMEM, LDS, MFMA, branches and waits each its own colour",
    .registers = {{"v", "s", "a"}, true, {".L"}, registers_meant},
    .occupancy = true,
    .flow = &kAmdFlow,
})

}  // namespace blit
