// GPU code from every vendor (src/editor/gpucode.hpp), against what the real
// compilers and disassemblers wrote (tests/gpu/code). With a folder: all of
// that checked. Else, for looking at one:
//
//   blit_gpucode_test read VENDOR FORM FILE SOURCE [ERRORS]  a compiler's output: "line|text" each line, then each kernel's counts
//   blit_gpucode_test program VENDOR FORM FILE                a program's listing: "file:line|address|text"
//   blit_gpucode_test make VENDOR FORM ARCH FILE [WORDS...]   the command that makes a file's, a word a line
//   blit_gpucode_test script PROGRAM ARCH FORM                the script that lists a program's
//   blit_gpucode_test write FOLDER                            the expected listings (*.shown) written again: look at what changed
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "gpucode.hpp"
#include "gpukit.hpp"
#include "ir.hpp"

namespace blit {
extern const GpuAdded amd_gpu, nvidia_gpu, metal_gpu, spirv_gpu;
extern const IrAdded llvm_ir;
}
// (Named, or the linker leaves an adapter in a library out: nothing else here names them.)
[[gnu::used]] static const blit::GpuAdded* const vendors[] = {&blit::amd_gpu, &blit::nvidia_gpu, &blit::metal_gpu, &blit::spirv_gpu};
[[gnu::used]] static const blit::IrAdded* const irs[] = {&blit::llvm_ir};

using namespace blit;

namespace {

std::string slurp(const std::string& path) {
    std::string s;
    if (FILE* f = std::fopen(path.c_str(), "rb")) {
        char buf[65536];
        for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) s.append(buf, n);
        std::fclose(f);
    }
    return s;
}

// A listing as text: what the tab has, each line's source line in front.
std::string shown(const GpuListing& l, bool program = false) {
    std::string out;
    const IsaView& c = l.code;
    size_t at = 0;
    for (size_t k = 0; k < c.v.line.size(); ++k) {
        const size_t nl = std::min(c.v.text.find('\n', at), c.v.text.size());
        std::string from;
        if (program) {
            char hex[32];
            std::snprintf(hex, sizeof hex, "|%llx", static_cast<unsigned long long>(c.addr[k]));
            from = (c.file[k] < 0 ? "-" : c.files[static_cast<size_t>(c.file[k])] + ":" + std::to_string(c.v.line[k])) + hex;
        } else {
            for (const LinePlaces::Place& p : c.v.places.of(k)) {
                const std::string& f = c.v.places.files[p.file];
                from += (from.empty() ? "" : "<") + f.substr(f.rfind('/') + 1) + ":" + std::to_string(p.line);
            }
            from = std::to_string(c.v.line[k]) + (from.empty() ? "" : " " + from);
        }
        out += from + "|" + c.v.text.substr(at, nl - at) + "\n";
        at = nl + 1;
    }
    if (!l.arch.empty()) out += "for " + l.arch + "\n";
    for (const KernelResources& r : l.res)
        out += r.name + (r.line ? " (line " + std::to_string(r.line) + ")" : "") + ": " + resource_label(r) + (resource_warn(r) ? "  !" : "") + "\n";
    return out;
}

int failed = 0;

void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n  got:  [%s]\n  want: [%s]\n", what.c_str(), got.c_str(), want.c_str());
    ++failed;
}

// ---------------------------------------------------------------- the tools' outputs

// Each made by its real tool on its source of the same name (tests/gpu/code),
// and what the tab shows of it. (blur.metal.ll alone is not Apple's: Clang's
// for the same shader as OpenCL C, with AIR's names; picture.frag.ll is.)
struct Listing {
    const char* vendor;
    size_t form;
    const char* out;
    const char* source;  // ("": a program's)
    const char* err = "";
    const char* usage = "";
};
constexpr Listing kListings[] = {
    {"NVIDIA", 0, "kernels.sass", "kernels.cu", "kernels.ptxas"},
    {"NVIDIA", 1, "kernels.ptx", "kernels.cu"},
    {"NVIDIA", 0, "kernels.sass", "", "", "kernels.usage"},
    {"SPIR-V", 0, "blur.comp.spvasm", "blur.comp"},
    {"SPIR-V", 0, "blur.hlsl.spvasm", "blur.hlsl"},
    {"SPIR-V", 0, "blur.slang.spvasm", "blur.slang"},
    {"SPIR-V", 0, "blur.comp.spvasm", ""},
    {"Metal", 0, "blur.metal.ll", "blur.metal"},
    {"Metal", 0, "picture.frag.ll", ""},
};

void check_listings(const std::string& folder, bool write) {
    for (const Listing& c : kListings) {
        const GpuVendor* const v = gpu_vendor(c.vendor);
        const bool program = !*c.source;
        std::string out = slurp(folder + "/" + c.out);
        check(std::string(c.out) + " is there", out.empty() ? "no" : "yes", "yes");
        if (*c.usage) out += "\n--- resources\n" + slurp(folder + "/" + c.usage);
        GpuListing l;
        if (program) {
            l = v->program_read({out, {}, {}, c.form});
        } else {
            const std::string err = *c.err ? slurp(folder + "/" + c.err) : "", source = std::string("/w/") + c.source;
            l = v->read({out, err, source, c.form});
            place_kernels(&l.res, l.code.v, slurp(folder + "/" + c.source), source);
        }
        const std::string got = shown(l, program), name = std::string(c.out) + (program ? ".program" : "") + ".shown", path = folder + "/" + name;
        if (write) {
            if (FILE* f = std::fopen(path.c_str(), "wb")) std::fputs(got.c_str(), f), std::fclose(f);
        } else {
            check(name, got, slurp(path));
        }
    }
}

// What the tools' outputs hold in other versions and orders than those in the files.
void check_shapes() {
    const GpuVendor& nv = *gpu_vendor("NVIDIA");
    // Clang's PTX says what was inlined where in comments alone.
    check("Clang's PTX", shown(nv.read({".version 7.0\n.target sm_80, debug\n.address_size 64\n.visible .entry go(\n\t.param .u64 go_param_0\n)\n{\n"
                                        "\t.reg .b32 \t%r<4>;\n\t.reg .f32 \t%f<3>;\n\t.loc\t1 6 0\n// %bb.0:\n\t.loc\t2 3 18 // scale.hpp:3:18 @[ kernels.cu:6:24 ]\n"
                                        "\tmul.rn.f32 \t%f1, %f2, %f2;\n\tret;\n}\n\t.file\t1 \"/w/kernels.cu\"\n\t.file\t2 \"/w/scale.hpp\"\n",
                                        "", "/w/kernels.cu", 1})),
          "0|go:  ; kernel\n0 scale.hpp:3<kernels.cu:6|    mul.rn.f32 %f1, %f2, %f2\n0 scale.hpp:3<kernels.cu:6|    ret\nfor sm_80\ngo: virtual registers 5\n");
    // A build's output: each kernel ptxas spoke of, and nothing where it only warned.
    const std::string built = "[1/2] Building CUDA object a.o\nptxas info    : Compiling entry function '_Z2gov' for 'sm_90'\nptxas info    : Function properties for _Z2gov\n"
                              "    2120 bytes stack frame, 64 bytes spill stores, 128 bytes spill loads\n"
                              "ptxas info    : Used 255 registers, 63 uniform registers, used 1 barriers, 2120 bytes cumulative stack size, 1024 bytes smem, 360 bytes cmem[0]\n";
    std::string said;
    for (const KernelResources& r : nv.build_said(built)) said += r.name + ": " + resource_label(r) + (resource_warn(r) ? " !" : "");
    check("ptxas's remarks in a build", said, "_Z2gov: registers 255 \xC2\xB7 uniform 63 \xC2\xB7 shared 1 KB \xC2\xB7 stack 2.1 KB \xC2\xB7 spilled 64 B out, 128 B in \xC2\xB7 barriers 1 \xC2\xB7 constants 360 B !");
    check("a build without any", std::to_string(nv.build_said("gcc -c a.c\nptxas warning : Unresolved extern variable 'x'\n").size()), "0");
    for (const GpuVendor* v : gpu_vendors())
        for (size_t f = 0; f < v->forms.size(); ++f) {
            check(v->name + " reads nothing from nothing", shown(v->read({"", "", "/w/a", f})), "");
            check(v->name + " reads no code from other text", std::to_string(v->read({"error: no\n", "", "/w/a", f}).res.size()), "0");
        }
}

// ---------------------------------------------------------------- commands

// The words of a command that come after its shell's part, where it has one.
std::string words(const GpuVendor& v, const GpuAsk& ask, GpuMake* made = nullptr) {
    GpuMake m = v.make(ask);
    std::string out;
    for (size_t i = m.argv.size() > 3 && m.argv[0] == "sh" ? 4 : 0; i < m.argv.size(); ++i) out += (out.empty() ? "" : " ") + m.argv[i];
    if (made) *made = std::move(m);
    return out;
}

void check_commands() {
    const GpuVendor &nv = *gpu_vendor("NVIDIA"), &metal = *gpu_vendor("Metal"), &spirv = *gpu_vendor("SPIR-V");
    using Words = std::vector<std::string>;
    GpuMake m;
    const Words nvcc{"nvcc", "-O3", "-dlto", "-gencode", "arch=compute_80,code=sm_80", "--generate-code=arch=compute_90,code=[sm_90,compute_90]", "-c", "a.cu", "-o", "a.o"};
    check("nvcc's SASS", words(nv, {nvcc, "/w/a.cu", "", "", {}, 0}, &m), "nvcc -lineinfo -cubin -res-usage -arch=sm_80 -O3 a.cu");
    std::string archs;
    for (const std::string& a : m.archs) archs += a + " ";
    check("the architectures its command names", archs + "for " + m.arch, "sm_80 sm_90 for sm_80");
    check("nvcc's PTX for another", words(nv, {nvcc, "/w/a.cu", "", "sm_90", {}, 1}), "nvcc -lineinfo -ptx -o - -arch=sm_90 -O3 a.cu");
    check("a file no build names", words(nv, {{}, "/w/a.cu", "", "", {}, 1}), "nvcc -lineinfo -ptx -o - /w/a.cu");
    check("Clang's PTX", words(nv, {{"clang++", "-x", "cuda", "--offload-arch=sm_80", "--offload-arch=sm_90", "-O2", "-c", "a.cu", "-o", "a.o"}, "/w/a.cu", "", "", {}, 1}),
          "clang++ --cuda-device-only -g -S -o - --cuda-gpu-arch=sm_80 -x cuda -O2 a.cu");
    check("Metal's", words(metal, {{"xcrun", "-sdk", "iphoneos", "metal", "-O2", "-c", "a.metal", "-o", "a.air"}, "/w/a.metal", "", "", {}, 0}),
          "xcrun -sdk iphoneos metal -O2 -S -emit-llvm -gline-tables-only a.metal");
    check("Metal's without a build", words(metal, {{}, "/w/a.metal", "", "", {}, 0}), "xcrun -sdk macosx metal -S -emit-llvm -gline-tables-only /w/a.metal");
    check("a library", words(metal, {{}, "/w/a.metallib", "", "", {}, 0}), "/w/a.metallib");
    auto has = [&](const std::string& what, const std::string& in, const std::string& part) { check(what + ": " + in, in.find(part) == std::string::npos ? "no" : part, part); };
    has("a fragment shader's stage by its name", words(spirv, {{}, "/w/a.frag", "void main() {}", "", {}, 0}), "-fshader-stage=fragment");
    has("a .glsl's by its text", words(spirv, {{}, "/w/a.glsl", "layout(local_size_x = 8) in;\nvoid main() {}", "", {}, 0}), "-fshader-stage=compute");
    has("the entry point of an HLSL compute shader", words(spirv, {{}, "/w/a.hlsl", "// [numthreads(1, 1, 1)] void no()\n[numthreads(8, 8, 1)]\nvoid Blur(uint3 id : SV_DispatchThreadID) {}", "", {}, 0}), "-E Blur");
    has("and of a pixel shader", words(spirv, {{}, "/w/a.hlsl", "float4 Shade(float4 at : SV_Position) : SV_Target { return at; }", "", {}, 0}), "-T ps_6_0 -E Shade");
    has("a build's own compiler", words(spirv, {{"glslangValidator", "-V", "a.comp", "-o", "a.spv"}, "/w/a.comp", "", "", {}, 0}), "glslangValidator");
    has("options asked for", words(spirv, {{}, "/w/a.comp", "", "", {"-DN=4"}, 0}), "-DN=4");

    auto whose = [](const Words& argv, const char* file) {
        const GpuVendor* const v = gpu_vendor_of(argv, file);
        return v ? v->name : std::string("none");
    };
    check("whose a command is", whose(nvcc, "a.cu") + " " + whose({"clang++", "-x", "cuda", "a.cpp"}, "a.cpp") + " " + whose({"hipcc", "a.cpp"}, "a.cpp") + " " + whose({"xcrun", "metal", "a.metal"}, "a.metal") +
                                    " " + whose({"glslc", "a.comp"}, "a.comp") + " " + whose({"g++", "-c", "a.cpp"}, "a.cpp"),
          "NVIDIA NVIDIA AMD Metal SPIR-V none");
    check("whose a file is by its name", whose({}, "a.cu") + " " + whose({}, "a.metal") + " " + whose({}, "a.wgsl") + " " + whose({}, "a.cl") + " " + whose({}, "a.slang") + " " + whose({}, "a.c"),
          "NVIDIA Metal SPIR-V SPIR-V SPIR-V none");
    const Words both{"gfx942;sm_90", "sm_80"};
    check("each vendor takes its own architecture from a setting", gpu_arch_for(nv, both) + " " + gpu_arch_for(*gpu_vendor("AMD"), both) + " [" + gpu_arch_for(spirv, both) + "]", "sm_90 gfx942 []");
}

void check_said() {
    GpuSaid s = gpu_said("cc: a warning\nblit-gpu: NVIDIA 0\nblit-gpu: NVIDIA 1\nblit-gpu-arch: sm_80\nblit-gpu-arch: sm_90\n");
    check("a program's vendor, form and architectures", s.vendor ? s.vendor->name + " " + std::to_string(s.form) + " " + std::to_string(s.archs.size()) : "none", "NVIDIA 1 2");
    s = gpu_said("blit-gpu: SPIR-V 0\nblit-gpu-missing: spirv-dis\nblit-gpu-why: it is empty\n");
    check("what is missing, and why", (s.vendor ? s.vendor->name : "none") + ", " + s.missing + ", " + s.why, "SPIR-V, spirv-dis, it is empty");
    const std::vector<std::string> run = gpu_program_command("/w/it's a.out", "sm_90", 0);
    check("a program's name in its script", run.back().find("p='/w/it'\\''s a.out'") == std::string::npos ? "no" : "yes", "yes");
}

// ---------------------------------------------------------------- instructions

void check_instructions() {
    struct Case {
        const char* vendor;
        const char* line;
        const char* name;
        InsnKind kind;
    };
    constexpr Case kCases[] = {
        {"NVIDIA", "    @!P0 LDG.E.64 R2, [R4.64]", "LDG.E.64", InsnKind::kVmem},
        {"NVIDIA", "    LDS     R5, [R4]", "LDS", InsnKind::kLds},
        {"NVIDIA", "    BAR.SYNC.DEFER_BLOCKING 0x0", "BAR.SYNC.DEFER_BLOCKING", InsnKind::kWait},
        {"NVIDIA", "    ULDC.64 UR4, c[0x0][0x118]", "ULDC.64", InsnKind::kSmem},
        {"NVIDIA", "    UIADD3  UR4, UR4, 0x1, URZ", "UIADD3", InsnKind::kSalu},
        {"NVIDIA", "    IMAD    R4, R4, c[0x0][0x0], R3", "IMAD", InsnKind::kValu},
        {"NVIDIA", "    BRA     `(.L_x_2)", "BRA", InsnKind::kBranch},
        {"NVIDIA", "    @%p1 bra     $L__BB1_2", "bra", InsnKind::kBranch},
        {"NVIDIA", "    ld.global.f32 %f2, [%rd5]", "ld.global.f32", InsnKind::kVmem},
        {"NVIDIA", "    ld.shared.f32 %f2, [%r7]", "ld.shared.f32", InsnKind::kLds},
        {"NVIDIA", "    ld.param.u32 %r2, [f_param_0]", "ld.param.u32", InsnKind::kSmem},
        {"NVIDIA", "    fma.rn.f32 %f3, %f2, %f1, 0f3F800000", "fma.rn.f32", InsnKind::kValu},
        {"NVIDIA", "    bar.sync 0", "bar.sync", InsnKind::kWait},
        {"SPIR-V", "    %17 = OpFAdd %float %15 %float_1", "OpFAdd", InsnKind::kValu},
        {"SPIR-V", "    OpControlBarrier %uint_2 %uint_2 %uint_264", "OpControlBarrier", InsnKind::kWait},
        {"SPIR-V", "    OpBranch %55", "OpBranch", InsnKind::kBranch},
        {"Metal", "    %7 = load float, ptr addrspace(1) %6, align 4", "load", InsnKind::kVmem},
        {"Metal", "    store float %11, ptr addrspace(3) %14, align 16", "store", InsnKind::kLds},
        {"Metal", "    %6 = load <4 x float>, ptr addrspace(2) %5, align 16", "load", InsnKind::kSmem},
        {"Metal", "    tail call void @air.wg.barrier(i32 2, i32 1)", "air.wg.barrier", InsnKind::kWait},
        {"Metal", "    %2 = tail call float @air.fast_fma.f32(float %0, float 5.000000e-01, float 1.000000e+00)", "air.fast_fma.f32", InsnKind::kValu},
        {"AMD", "    v_add_f32_e32 v1, v2, v3", "v_add_f32_e32", InsnKind::kValu},
        {"AMD", "    s_waitcnt vmcnt(0)", "s_waitcnt", InsnKind::kWait},
    };
    for (const Case& c : kCases) {
        const GpuVendor& v = *gpu_vendor(c.vendor);
        check(std::string("the instruction of") + c.line, std::string(v.insn(c.line)), c.name);
        check(std::string("the kind of") + c.line, std::to_string(static_cast<int>(v.kind(c.line))), std::to_string(static_cast<int>(c.kind)));
        check(std::string("words for") + c.line, v.doc(v.insn(c.line)).empty() ? "none" : "some", "some");
    }
    for (const GpuVendor* v : gpu_vendors()) check(v->name + " has no words for what is no instruction", v->doc("zzz") + std::string(v->insn("name:")), std::string(v->insn("name:")));
}

// Two builds' registers numbered afresh compare equal; another instruction does not.
void check_normalized() {
    struct Case {
        const char* vendor;
        const char* a;
        const char* b;
    };
    constexpr Case kCases[] = {
        {"NVIDIA", "f:  ; kernel\n    FADD    R5, R9.reuse, UR4\n.L_x_7:\n    @P1 BRA `(.L_x_7)\n", "f:  ; kernel\n    FADD    R2, R3.reuse, UR6\n.L_x_1:\n    @P0 BRA `(.L_x_1)\n"},
        {"NVIDIA", "f:\n    add.s64 %rd3, %SPL, %rd9\n    @%p2 bra $L__BB1_2\n$L__BB1_2:\n", "f:\n    add.s64 %rd1, %SPL, %rd2\n    @%p1 bra $L__BB4_7\n$L__BB4_7:\n"},
        {"SPIR-V", "f:\n%54:\n    %60 = OpLoad %uint %61\n    OpBranch %54\n", "f:\n%7:\n    %8 = OpLoad %uint %9\n    OpBranch %7\n"},
        {"Metal", "f:\n    %18 = add nsw i32 %4, 1\n", "f:\n    %2 = add nsw i32 %1, 1\n"},
    };
    for (const Case& c : kCases) {
        const GpuRegisters& r = gpu_vendor(c.vendor)->registers;
        check(std::string(c.vendor) + "'s registers numbered afresh", isa_normalized(c.a, r), isa_normalized(c.b, r));
    }
    const GpuRegisters& r = gpu_vendor("NVIDIA")->registers;
    check("another instruction stays another", isa_normalized("f:\n    FADD R1, R2, R3\n", r) == isa_normalized("f:\n    FMUL R1, R2, R3\n", r) ? "same" : "other", "other");
    check("and so does another order of registers", isa_normalized("f:\n    FADD R1, R1, R3\n", r) == isa_normalized("f:\n    FADD R1, R2, R3\n", r) ? "same" : "other", "other");
}

void run_checks(const std::string& folder) {
    std::string names;
    for (const GpuVendor* v : gpu_vendors()) names += v->name + " ";
    check("the vendors", names, "AMD NVIDIA Metal SPIR-V ");
    check_listings(folder, false);
    check_shapes();
    check_commands();
    check_said();
    check_instructions();
    check_normalized();
}

}  // namespace

int main(int argc, char** argv) {
    const std::string what = argc > 1 ? argv[1] : "";
    const GpuVendor* const v = argc > 2 ? gpu_vendor(argv[2]) : nullptr;
    const size_t form = argc > 3 ? static_cast<size_t>(std::atoi(argv[3])) : 0;
    if (what == "read" && v && argc > 5) {
        const std::string out = slurp(argv[4]), err = argc > 6 ? slurp(argv[6]) : "";
        GpuListing l = v->read({out, err, argv[5], form});
        place_kernels(&l.res, l.code.v, slurp(argv[5]), argv[5]);
        std::fputs(shown(l).c_str(), stdout);
    } else if (what == "program" && v && argc > 4) {
        const std::string out = slurp(argv[4]);
        std::fputs(shown(v->program_read({out, {}, {}, form}), true).c_str(), stdout);
    } else if (what == "make" && v && argc > 5) {
        GpuAsk ask;
        ask.argv.assign(argv + 6, argv + argc), ask.file = argv[5], ask.text = slurp(argv[5]), ask.arch = argv[4], ask.form = form;
        for (const std::string& w : with_tools(v->path, v->make(ask).argv)) std::printf("%s%c", w.c_str(), std::getenv("NUL") ? '\0' : '\n');
    } else if (what == "script" && argc > 4) {
        for (const std::string& w : gpu_program_command(argv[2], argv[3], static_cast<size_t>(std::atoi(argv[4])))) std::printf("%s%c", w.c_str(), std::getenv("NUL") ? '\0' : '\n');
    } else if (what == "write" && argc > 2) {
        check_listings(argv[2], true);
    } else {
        run_checks(what);
        std::printf("%s\n", failed ? "failed" : "ok");
        return failed ? 1 : 0;
    }
    return 0;
}
