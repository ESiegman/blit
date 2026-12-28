#pragma once
// A GPU's code beside its source, whoever made the GPU: what the ISA tab
// (appisa.cpp) shows, how it is made and how it is read, a vendor behind an
// interface (GpuVendor). A vendor's own words (its compilers, its
// architectures, its registers) are in its adapter alone: gpuamd.cpp (HIP),
// gpunvidia.cpp (CUDA's SASS and PTX), gpumetal.cpp (Metal's AIR) and
// gpuspirv.cpp (GLSL, HLSL, Slang, WGSL and OpenCL C). To add one: a file
// ending in BLIT_GPU(...), and a line in CMakeLists.txt. (What is worked out
// from the code, threads that part and barriers some never reach: gpuflow.hpp.)
//
// Every adapter gives the same text: a function's name and a colon at the
// start of a line, its own labels at the start of theirs, beginning with one
// of . $ %, and each instruction four spaces in.
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "asm.hpp"
#include "common.hpp"

namespace blit {

// ---------------------------------------------------------------- a kernel's resources

// How a count is said after a kernel's name: its name, and its value with
// the counts in it, {vgpr} a number, {lds:b} bytes ("16 KB"), {deep:}
// nothing (its name says it all). Said where any of its counts is known.
struct CountShown {
    const char* name;
    const char* value;
    enum : u8 { kAlways = 0, kNotZero = 1, kWarn = 2 };
    u8 how = kAlways;  // kNotZero: left out when all of them are 0; kWarn: a kernel with some of it is one to look at
};
struct KernelResources {
    std::string name;  // the function, as the compiler names it (mangled)
    std::string file;  // where it is defined, "" if not known
    u32 line = 0;      // (from 1; 0: not known)
    std::map<std::string, i64, std::less<>> counts;  // what was said of it, by its vendor's names for them
    const std::vector<CountShown>* shown = nullptr;  // its vendor's words for those
    i64 count(std::string_view what) const {  // (-1: not said)
        const auto it = counts.find(what);
        return it == counts.end() ? -1 : it->second;
    }
};
// What is known of it, a name and a value each, and whether that is a warning.
struct ResourceSaid {
    std::string name, value;
    bool warn = false;
};
std::vector<ResourceSaid> resources_said(const KernelResources& r);
// The label shown after a kernel's definition: "VGPR 96 · SGPR 40 · LDS 16
// KB · scratch 0 · occ 5". Warn: it spills, or uses memory for want of registers.
std::string resource_label(const KernelResources& r);
bool resource_warn(const KernelResources& r);
// The two put together by kernel name: the first's, filled in from the second's.
void merge_resources(std::vector<KernelResources>* into, const std::vector<KernelResources>& more);
// Where a compiler did not say where its kernels are defined: at their name
// in the source, the nearest above their first instruction of that file.
void place_kernels(std::vector<KernelResources>* res, const AsmView& v, std::string_view source_text, const std::string& path);

// ---------------------------------------------------------------- the code, read

// The function a line of such a text is the heading of ("main:  ; kernel"), "" where it is none.
std::string_view gpu_function(std::string_view line);

// A GPU's code as a view (each function a label, then its instructions), each
// line's source line and file (an index into *files; -1 none), and its
// address (0 for a label, or not known).
struct IsaView {
    AsmView v;                       // (v.line: the line in files[file[k]], 0 none; of a file compiled: that file's lines alone)
    std::vector<std::string> files;  // the source files named
    std::vector<i32> file;           // for each line
    std::vector<u64> addr;           // for each line
};
struct GpuListing {
    IsaView code;
    std::vector<KernelResources> res;
    std::string arch;  // the architecture it is for, where it says
};

// A listing written line by line, in the text every adapter gives.
class GpuText {
public:
    // `source`: the file compiled, its full path ("": a program, of many files).
    // `columns`: operands start in one column, as an assembler writes them (LLVM's IR has no such thing).
    explicit GpuText(std::string_view source, bool columns = true) : source_(source), columns_(columns) {}
    // Where the lines that follow are from: the innermost place first, then the calls it was inlined at.
    struct Place {
        std::string file;
        u32 line = 0;
    };
    void place(std::vector<Place> at);
    void function(std::string_view name, std::string_view note = {});
    void label(std::string_view name);
    void insn(std::string_view text, std::string_view note = {}, u64 addr = 0);
    IsaView done();

private:
    void mark(u8 style);
    void end(bool code, u64 addr);
    std::string source_;
    bool columns_;
    std::vector<Place> at_;
    IsaView iv_;
};

// Memory the work-items of a group share, for each function: that of the
// variables it names and those of the functions it calls.
struct GpuShared {
    std::map<std::string, i64, std::less<>> bytes;                          // each such variable's
    std::map<std::string, std::vector<std::string>, std::less<>> names;     // what each function names: variables and functions
    i64 of(std::string_view function) const;
};

// ---------------------------------------------------------------- instructions

// The kinds of instruction the ISA tab can tone ('t'), a colour each: what
// is done once for a whole group of lanes, by each lane, the loads of
// constants and arguments, the GPU's memory, the memory a work-group shares,
// the matrix units, jumps, and waits.
enum class InsnKind : u8 { kOther, kSalu, kValu, kSmem, kVmem, kLds, kMfma, kBranch, kWait };

// An instruction's family in plain words, by the start of its name.
struct InsnFamily {
    const char* prefix;
    const char* text;
};
// The words of the longest prefix the name starts with, "" for none.
std::string_view insn_family(std::string_view mnemonic, const InsnFamily* families, size_t count);
// The first word of an instruction that is its name: past a predicate
// (@P0, @!%p1) and what it is assigned to ("%5 = ").
std::string_view insn_name(std::string_view insn);

// How registers are written, for two builds of a kernel to be compared with
// each function's numbered afresh (isa_normalized).
struct GpuRegisters {
    std::vector<std::string_view> classes;  // what comes before their numbers: "v", "%rd", "UR"
    bool ranges = false;                    // several of them as v[4:5]
    std::vector<std::string_view> labels;   // how a local label starts where it is jumped to: ".L" (none: as a register is written)
    std::string (*meant)(std::string_view line) = nullptr;  // a line with each register by the number it means, "" for one that only says how they are numbered (null: they are written so)
};

// ---------------------------------------------------------------- a vendor

// What a listing is made of: a file, and what is asked for.
struct GpuAsk {
    std::vector<std::string> argv;   // its own compile command, its outputs left out (empty: a build has none for it)
    std::string file;                // as its machine names it
    std::string text;                // the source itself (a shader's stage and entry point are found in it)
    std::string arch;                // the architecture asked for ("": the command's own first)
    std::vector<std::string> extra;  // the compiler's options asked for besides
    size_t form = 0;
};
struct GpuMake {
    std::vector<std::string> argv;   // writes the listing to its standard output
    std::vector<std::string> archs;  // those the file's command names
    std::string arch;                // the one it is made for ("": the compiler's own choice; the listing says)
    std::string by;                  // the compiler, where it is not the title's to leave out
};
// What a tool wrote, to be read: `source` as in GpuText.
struct GpuOutput {
    std::string_view out, err;
    std::string_view source;
    size_t form = 0;
};

struct GpuVendor {
    std::string name;                // "NVIDIA"
    std::vector<std::string> forms;  // its kinds of code, as a tab's title names them, the one shown first in front ("SASS", "PTX")
    std::vector<std::string_view> files;  // the endings of files that are always its
    bool (*command)(const std::vector<std::string>& argv);  // whether a compile command is for its GPUs
    bool (*arch)(std::string_view name) = nullptr;          // whether that is an architecture of its (null: its code is for none)
    std::string archs = {};          // a few of them, as one says what blit.opt.gpu.arch can be
    std::string path;                // where its tools are, after the PATH's: ":/opt/rocm/bin", as sh reads it in quotes
    std::string path_said;           // that in words, for when they are not there
    std::string maker;               // the program that makes its code, as one says it is not installed

    GpuMake (*make)(const GpuAsk& ask);
    GpuListing (*read)(const GpuOutput& o);

    // A built program's code: whether "$p" has some (sh's own words; "": what
    // no other vendor's test says is looked at as its), a script that writes
    // the listing for "$a" ("": the first) and says each architecture there
    // is on its error stream ("blit-gpu-arch: NAME"), and what it wrote read.
    std::string program_is;
    std::string (*program)(size_t form);
    GpuListing (*program_read)(const GpuOutput& o);
    // What a build's own output says of the kernels it compiled (null: such a build says nothing).
    std::vector<KernelResources> (*build_said)(std::string_view output) = nullptr;

    std::string_view (*insn)(std::string_view line);     // an instruction's name (insn_name's)
    std::string (*doc)(std::string_view mnemonic);       // what it does, "" where blit has no words for it
    InsnKind (*kind)(std::string_view insn);
    std::string kinds;               // those it has, in words ("VALU, SMEM, ... each its own colour")
    GpuRegisters registers;
    bool occupancy = false;          // blit knows its GPUs' limits (gpukit.hpp's occupancy)
    const struct GpuFlow* flow = nullptr;  // what its instructions do, for its kernels to be checked (gpuflow.hpp; null: they are not)
};
const std::vector<const GpuVendor*>& gpu_vendors();  // in the order of their BLIT_GPU
const GpuVendor* gpu_vendor(std::string_view name);
// Whose GPU a file is compiled for: by its command, else by its name; null: no GPU's.
const GpuVendor* gpu_vendor_of(const std::vector<std::string>& argv, std::string_view file);
// The first architecture of its among those named (each perhaps several, "gfx942;sm_90"), "" for none.
std::string gpu_arch_for(const GpuVendor& v, const std::vector<std::string>& named);

// A command run with a vendor's tools found after the PATH's: sh -c with the words after it.
std::vector<std::string> with_tools(const std::string& path, std::vector<std::string> argv);
// A program's code listed, on its machine: whose it is found out there, and
// said on the error stream ("blit-gpu: NVIDIA 0", its form too). `arch`:
// what blit.opt.gpu.arch or the tab asks for, given to the vendor whose it is.
std::vector<std::string> gpu_program_command(const std::string& program, const std::string& arch, size_t form);
// What such a script said on its error stream.
struct GpuSaid {
    const GpuVendor* vendor = nullptr;
    size_t form = 0;
    std::vector<std::string> archs;
    std::string why;      // ("blit-gpu-why: ...", why there is none)
    std::string missing;  // ("blit-gpu-missing: ...", a program that is not there)
};
GpuSaid gpu_said(std::string_view err);

struct GpuAdded {
    GpuAdded(int order, GpuVendor v);
};
// At the end of an adapter's file, in namespace blit: its place in the list,
// and its GpuVendor. (`name`_gpu can be named from outside, so that a
// program linking the file from a library, a test, can ask for it.)
#define BLIT_GPU(name, order, ...)    \
    extern const GpuAdded name##_gpu; \
    const GpuAdded name##_gpu{order, __VA_ARGS__};

}  // namespace blit
