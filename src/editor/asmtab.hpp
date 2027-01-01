#pragma once
// A file's assembly's tab, or a GPU kernel's ISA tab (appasm.cpp, appisa.cpp).
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "asm.hpp"
#include "common.hpp"
#include "gpucode.hpp"
#include "gpuflow.hpp"
#include "ir.hpp"

namespace blit {

struct AsmTab {
    u64 source = 0;          // the file's document (0: a program's ISA, of no one file)
    std::string path;        // its full path (another machine's: ssh://host/path)
    std::vector<u32> line;   // each of the tab's lines: the file's line it is of (from 1; 0: none)
    bool asking = false;     // being made
    bool again = false;      // (saved while it was: made again once it is)
    AsmKind kind = AsmKind::kAssembly;  // (or the file preprocessed)
    std::vector<std::string> extra;  // the compiler's options asked for besides its own: those set for the file (appfilecompile.hpp), or a column's
    std::string from;                // the build folder whose database gave its command (none: the plain compiler's)
    std::vector<std::string> argv;   // the command it was made with (llvm-mca's target and CPU are read from it)
    size_t run = 0;                  // an LLVM IR file's: which of its RUN lines' runs of llc or opt it is made as (one more than its place among them; 0: the first that will do)
    std::string run_said;            // (and that said, for the heading: "RUN line 1"; "": it has none)
    OwnCompilers own;                // the compilers in builds of your own that there were for it
    bool mangled = false;    // (names as the compiler wrote them)
    // An IR's: which one, which of its forms, and whether its debug
    // information's own lines are shown too.
    const IrAdapter* ir = nullptr;
    size_t form = 0;
    bool debug_info = false;
    // An IR another feature fills (the pass stepper's, apppasses.cpp): how it
    // is made again, as the file is saved or its options changed.
    std::function<void()> remake;
    LinePlaces places;  // (every place each line is of, settled: lineplaces.hpp; empty: `line` is all there is)
    // The source, an IR and the assembly side by side (AsmFeature::panes_open):
    // the IR's to be the one the file's own compiler makes (`pick`); its
    // compiler's command (`by`), with which the assembly beside it is made
    // (its `beside`: the IR's tab), so that the one is made of the other. It
    // waits while the IR's compiler is looked for.
    bool pick = false, looking = false, waiting = false;
    std::vector<std::string> by;
    std::string by_dir;  // (and the folder it is run in)
    u64 beside = 0;
    std::vector<IrSpan> span;  // (a syntax tree's: the piece of the source each line's node is of)
    // A column of a comparison of compilers ("Compare compilers' assembly…",
    // appcxxtools.cpp): the compiler put in place of the file's own, and the
    // file it is of (`path` a copy of its text as it is, unsaved or not,
    // written again each time it is made). Its options are `extra`.
    std::string cc, of;
    // The GPU's code (an ISA tab): whose GPU (null: not such a tab), the
    // architecture it is for, those the file's command names, and each
    // kernel's registers and memory. (`form`: which of its vendor's.)
    const GpuVendor* vendor = nullptr;
    std::string arch;
    std::vector<std::string> archs;
    std::vector<KernelResources> res;
    // A program's (from its code objects): the program, and for each line
    // the file it is of (an index into files; -1: none) and its address.
    std::string program;
    std::vector<std::string> files;
    std::vector<i32> file_of;
    std::vector<u64> addr;
    // What there is to say of the kernels' code (gpuflow.hpp; its places
    // settled as `places`), and whether it was asked for: listed as problems
    // each time the code is made from then on.
    GpuChecked checked;
    u64 checked_gen = 0;  // (one more each time)
    enum Check : u8 { kNoCheck, kAsked, kListed, kClean } check = kNoCheck;
    AsmView made;               // the text as made, before the samples' columns and the tones
    bool tones = false;         // ('t') each kind of instruction in a colour of its own
    bool placed = false;        // (its cursor put on the file's own code, the first time there was some)
    const void* samples = nullptr;  // (the samples it was filled with)
    std::vector<u64> weight;    // each line's samples (for ]s and [s)
    // A listing kept by a compiler of its own (a Triton kernel's .amdgcn in
    // Triton's cache): read as it is, not made; `path` the source it names.
    std::string listing;
    // A stage of a Triton kernel's compile (triton.hpp): which of those
    // kept, its file the listing.
    std::shared_ptr<const struct TritonKernel> kernel;
    size_t stage = 0;
    // The place its stages are followed at: a file as `places` has it (""
    // the tab's own) and a line (0: none yet). `now`: its cursor goes there
    // once the stage is read. The rows its cursor and its file's were at
    // then: which was moved since says what the next stage is followed at.
    struct Follow {
        std::string file;
        u32 line = 0;
        bool now = false;
        u64 row = 0, source_row = 0;
    } at;
};

}  // namespace blit
