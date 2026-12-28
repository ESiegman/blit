#pragma once
// Every AMD GPU a compiler of ROCm's or LLVM's can build for, a row each
// (amdgpus.cpp): its names, whether it is part of a processor, and the
// limits that decide how many waves it holds. A new GPU is one row there:
// what chooses, builds for, explains or measures a GPU reads it from here.
#include <string>
#include <string_view>
#include <vector>

namespace blit {

// What the GPUs of a generation share. 0: no limit (or not published).
struct GpuLimits {
    const char* family;    // "CDNA 2"
    const char* banks;     // its row of bankpattern.cpp's gpu_banks(); "": not published
    int wave;              // the wavefront's size HIP compiles for
    bool wave64;           // waves of 64 too, where that is 32
    const char* unit;      // where a work-group runs: "CU", or on RDNA (in WGP mode) and CDNA 5 "WGP"
    int simds;             // SIMDs in that unit
    int max_waves;         // waves a SIMD holds at most
    int vgprs;             // a SIMD's VGPRs a lane (gfx90a on: VGPRs and AGPRs together), at `wave`
    int vgpr_granule;      // a wave's VGPRs are given in steps of this
    int max_vgprs;         // a wave's most (gfx90a on: VGPRs and AGPRs together)
    bool unified;          // the AGPRs are in the VGPRs' file
    int agprs;             // AGPRs a lane, a file of their own (gfx908); 0: none, or with the VGPRs
    int sgprs;             // a SIMD's SGPRs (GCN and CDNA to 4); 0: each wave has its own
    int sgpr_granule;
    int lds_kb;            // LDS in the unit
    int lds_wg_kb;         // a work-group's most
    int lds_granule;       // bytes: a work-group's LDS is given in steps of this
    int max_groups;        // work-groups of more than one wave in the unit at most (each needs a barrier of the hardware's)
};

struct GpuArch : GpuLimits {
    const char* name;      // "gfx90a"
    const char* products;  // "Instinct MI210 (104 CUs), MI250X (220 CUs)"; "": none is named by AMD or LLVM
    bool integrated;       // part of a processor: beside a card, not the one to compile for
    const char* runs_on;   // a generic target's GPUs, one space between ("gfx1200 gfx1201"); "" for a GPU
};
const std::vector<GpuArch>& gpu_archs();
// By its gfx name ("gfx90a:sramecc+:xnack-" as gfx90a); nullptr if not one of them.
const GpuArch* gpu_arch(std::string_view name);

// What it is, in words: its products, a generic target's GPUs, or that none is named.
std::string gpu_products(const GpuArch& a);

// Whether it is one that is part of a processor; all of those, `between` them.
bool integrated_gpu(std::string_view name);
std::string integrated_gpus(std::string_view between);

// The generic targets, whose code runs on several GPUs, for sh: the branches
// of a `case` on a GPU's name, each setting $g ("gfx1200|gfx1201) g=gfx12-generic ;; ").
std::string generic_cases();

}  // namespace blit
