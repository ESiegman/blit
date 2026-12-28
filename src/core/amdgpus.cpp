// AMD's GPUs, a row each (amdgpus.hpp).
//
// Where the figures are from:
// - the targets, what they are part of and the limits: LLVM's AMDGPU backend
//   (GCNFeatures.td, GCNProcessors.td; AMDGPUBaseInfo.cpp and
//   AMDGPUTargetParser.cpp: getMaxWavesPerEU, getTotalNumVGPRs,
//   getVGPRAllocGranule, getAddressableNumVGPRs, getTotalNumSGPRs,
//   getLocalMemorySize, getMaxWorkGroupsPerCU, the LDS granularity) and its
//   "User Guide for AMDGPU Backend";
// - the products and their units: ROCm's "Accelerator and GPU hardware
//   specifications", TheRock's list of targets, LLVM's guide;
// - CDNA 5: AMD's "CDNA 5 Architecture" whitepaper and its "CDNA 5 ISA
//   Reference Guide" (July 2026), which count WGPs, not CUs. That gfx1250 is
//   the MI455X: TheRock's cmake/therock_amdgpu_targets.cmake.
// A figure nobody publishes is left out (0 or ""), and said to be.
#include "amdgpus.hpp"

namespace blit {

namespace {

// Each generation from the one it is most like.
constexpr GpuLimits kGcn1{.family = "Southern Islands", .banks = "gcn", .wave = 64, .wave64 = true, .unit = "CU", .simds = 4, .max_waves = 10,
                          .vgprs = 256, .vgpr_granule = 4, .max_vgprs = 256, .unified = false, .agprs = 0, .sgprs = 512, .sgpr_granule = 8,
                          .lds_kb = 64, .lds_wg_kb = 32, .lds_granule = 256, .max_groups = 16};

template <typename F>
constexpr GpuLimits with(GpuLimits l, F change) {
    change(l);
    return l;
}

constexpr GpuLimits kGcn2 = with(kGcn1, [](GpuLimits& l) { l.family = "Sea Islands", l.lds_wg_kb = 64, l.lds_granule = 512; });
constexpr GpuLimits kGcn2Half = with(kGcn2, [](GpuLimits& l) { l.banks = "gcn16"; });  // (half the LDS banks)
constexpr GpuLimits kGcn3 = with(kGcn2, [](GpuLimits& l) { l.family = "Volcanic Islands", l.sgprs = 800, l.sgpr_granule = 16; });
constexpr GpuLimits kGcn3Fixed = with(kGcn3, [](GpuLimits& l) { l.sgpr_granule = 96; });  // (a hardware bug: each wave is given 96)
constexpr GpuLimits kGcn3Half = with(kGcn3, [](GpuLimits& l) { l.banks = "gcn16"; });
constexpr GpuLimits kVega = with(kGcn3, [](GpuLimits& l) { l.family = "Vega"; });
constexpr GpuLimits kCdna1 = with(kVega, [](GpuLimits& l) { l.family = "CDNA 1", l.banks = "cdna3", l.agprs = 256; });
constexpr GpuLimits kCdna2 = with(kCdna1, [](GpuLimits& l) { l.family = "CDNA 2", l.max_waves = 8, l.vgprs = l.max_vgprs = 512, l.vgpr_granule = 8, l.unified = true, l.agprs = 0; });
constexpr GpuLimits kCdna3 = with(kCdna2, [](GpuLimits& l) { l.family = "CDNA 3"; });
constexpr GpuLimits kCdna4 = with(kCdna3, [](GpuLimits& l) { l.family = "CDNA 4", l.banks = "cdna4", l.lds_kb = l.lds_wg_kb = 160, l.lds_granule = 1280; });

constexpr GpuLimits kRdna1{.family = "RDNA 1", .banks = "rdna", .wave = 32, .wave64 = true, .unit = "WGP", .simds = 4, .max_waves = 20,
                           .vgprs = 1024, .vgpr_granule = 8, .max_vgprs = 256, .unified = false, .agprs = 0, .sgprs = 0, .sgpr_granule = 0,
                           .lds_kb = 128, .lds_wg_kb = 64, .lds_granule = 512, .max_groups = 32};
constexpr GpuLimits kRdna2 = with(kRdna1, [](GpuLimits& l) { l.family = "RDNA 2", l.max_waves = 16, l.vgpr_granule = 16, l.lds_granule = 1024; });
constexpr GpuLimits kRdna3 = with(kRdna2, [](GpuLimits& l) { l.family = "RDNA 3"; });
constexpr GpuLimits kRdna3Large = with(kRdna3, [](GpuLimits& l) { l.vgprs = 1536, l.vgpr_granule = 24; });  // (half as many registers again)
constexpr GpuLimits kRdna35 = with(kRdna3, [](GpuLimits& l) { l.family = "RDNA 3.5"; });
constexpr GpuLimits kRdna35Large = with(kRdna3Large, [](GpuLimits& l) { l.family = "RDNA 3.5"; });
constexpr GpuLimits kRdna4m = with(kRdna3, [](GpuLimits& l) { l.family = "RDNA 4m"; });
constexpr GpuLimits kRdna4 = with(kRdna3Large, [](GpuLimits& l) { l.family = "RDNA 4"; });
constexpr GpuLimits kRdna5 = with(kRdna3, [](GpuLimits& l) { l.family = "RDNA 5", l.banks = "", l.lds_kb = l.lds_wg_kb = 192; });

constexpr GpuLimits kCdna5{.family = "CDNA 5", .banks = "cdna5", .wave = 32, .wave64 = false, .unit = "WGP", .simds = 4, .max_waves = 16,
                           .vgprs = 1024, .vgpr_granule = 16, .max_vgprs = 1024, .unified = false, .agprs = 0, .sgprs = 0, .sgpr_granule = 0,
                           .lds_kb = 320, .lds_wg_kb = 320, .lds_granule = 2048, .max_groups = 32};
constexpr GpuLimits kGfx125 = with(kCdna5, [](GpuLimits& l) { l.family = "GFX12.5", l.banks = "gfx12.5"; });  // (its kin: nobody has measured their banks)

constexpr bool kOwn = true, kCard = false;

}  // namespace

const std::vector<GpuArch>& gpu_archs() {
    static const std::vector<GpuArch> all = {
        {kGcn1, "gfx600", "Tahiti", kCard, ""},
        {kGcn1, "gfx601", "Pitcairn, Verde", kCard, ""},
        {kGcn1, "gfx602", "Hainan, Oland", kCard, ""},
        {kGcn2, "gfx700", "A6-7000 to A10-7400P, FX-7500 (Kaveri)", kOwn, ""},
        {kGcn2, "gfx701", "FirePro W8100, W9100, S9150, S9170 (Hawaii)", kCard, ""},
        {kGcn2Half, "gfx702", "Radeon R9 290, 290X, 390, 390X", kCard, ""},
        {kGcn2Half, "gfx703", "E1-2100 to E2-3800, A4-5000, A6-5200 (Kabini, Mullins)", kOwn, ""},
        {kGcn2, "gfx704", "Radeon HD 7790, HD 8770, R7 260, R7 260X (Bonaire)", kCard, ""},
        {kGcn2Half, "gfx705", "", kOwn, ""},
        {kGcn3, "gfx801", "A6-8500P to A12-9730P, FX-8800P, FX-9830P (Carrizo)", kOwn, ""},
        {kGcn3Fixed, "gfx802", "Radeon R9 285, R9 380, R9 385 (Iceland, Tonga)", kCard, ""},
        {kGcn3, "gfx803", "Instinct MI8 (64 CUs), MI6 (36 CUs), Radeon R9 Nano, R9 Fury, RX 460 to RX 480 (Fiji, Polaris)", kCard, ""},
        {kGcn3Fixed, "gfx805", "FirePro S7150, S7100, W7100, Mobile FirePro M7170 (Tonga Pro)", kCard, ""},
        {kGcn3Half, "gfx810", "Stoney", kOwn, ""},
        {kVega, "gfx900", "Instinct MI25 (64 CUs), Radeon RX Vega 56, RX Vega 64, Vega Frontier Edition", kCard, ""},
        {kVega, "gfx902", "Ryzen 3 2200G, Ryzen 5 2400G", kOwn, ""},
        {kVega, "gfx904", "", kCard, ""},
        {kVega, "gfx906", "Instinct MI50 (60 CUs), MI60 (64 CUs), Radeon VII (60 CUs), Radeon Pro VII", kCard, ""},
        {kCdna1, "gfx908", "Instinct MI100 (120 CUs)", kCard, ""},
        {kVega, "gfx909", "", kOwn, ""},
        {kCdna2, "gfx90a", "Instinct MI210 (104 CUs), MI250 (208 CUs), MI250X (220 CUs)", kCard, ""},
        {kVega, "gfx90c", "Ryzen 3 4300G, Ryzen 5 4600G, Ryzen 7 4700G", kOwn, ""},
        {kCdna3, "gfx940", "Instinct MI300 (early; ROCm 6 only)", kCard, ""},
        {kCdna3, "gfx941", "Instinct MI300 (early; ROCm 6 only)", kCard, ""},
        {kCdna3, "gfx942", "Instinct MI300X (304 CUs), MI300A (228 CUs), MI325X (304 CUs)", kCard, ""},
        {kCdna4, "gfx950", "Instinct MI355X (256 CUs), MI350X (256 CUs)", kCard, ""},
        {kRdna1, "gfx1010", "Radeon RX 5700, RX 5700 XT, Pro 5600 XT", kCard, ""},
        {kRdna1, "gfx1011", "Radeon Pro V520, Pro 5600M", kCard, ""},
        {kRdna1, "gfx1012", "Radeon RX 5500, RX 5500 XT", kCard, ""},
        {kRdna1, "gfx1013", "", kOwn, ""},
        {kRdna2, "gfx1030", "Radeon RX 6800 XT (72 CUs), RX 6900 XT (80 CUs), PRO W6800 (60 CUs)", kCard, ""},
        {kRdna2, "gfx1031", "Radeon RX 6700 XT (40 CUs)", kCard, ""},
        {kRdna2, "gfx1032", "Radeon RX 6600 XT (32 CUs), RX 6600 (28 CUs)", kCard, ""},
        {kRdna2, "gfx1033", "Van Gogh", kOwn, ""},
        {kRdna2, "gfx1034", "Radeon RX 6500 XT", kCard, ""},
        {kRdna2, "gfx1035", "Radeon 680M", kOwn, ""},
        {kRdna2, "gfx1036", "Radeon 610M (2 CUs, in Ryzen 7000/9000)", kOwn, ""},
        {kRdna2, "gfx1037", "", kOwn, ""},  // (Linux's driver names it; compilers build gfx1036 for it)
        {kRdna3Large, "gfx1100", "Radeon RX 7900 XTX (96 CUs), RX 7900 XT (84 CUs), RX 7900 GRE (80 CUs), PRO W7900 (96 CUs), PRO W7800 (70 CUs)", kCard, ""},
        {kRdna3Large, "gfx1101", "Radeon RX 7800 XT (60 CUs), RX 7700 XT (54 CUs), RX 7700 (40 CUs), PRO W7700 (48 CUs), PRO V710 (54 CUs)", kCard, ""},
        {kRdna3, "gfx1102", "Radeon RX 7600 (32 CUs), RX 7600 XT, RX 7700S", kCard, ""},
        {kRdna3, "gfx1103", "Radeon 780M (12 CUs, in Ryzen 7040/8040)", kOwn, ""},
        {kRdna35, "gfx1150", "Radeon 890M (16 CUs, in Ryzen AI 300)", kOwn, ""},
        {kRdna35Large, "gfx1151", "Radeon 8060S (40 CUs, in Ryzen AI Max)", kOwn, ""},
        {kRdna35, "gfx1152", "Radeon 860M (8 CUs)", kOwn, ""},
        {kRdna35, "gfx1153", "Radeon 820M", kOwn, ""},
        {kRdna35, "gfx1154", "", kOwn, ""},
        {kRdna4m, "gfx1170", "", kOwn, ""},
        {kRdna4m, "gfx1171", "", kOwn, ""},
        {kRdna4m, "gfx1172", "", kOwn, ""},
        {kRdna4, "gfx1200", "Radeon RX 9060 XT (32 CUs), RX 9060 (28 CUs), RX 9050 (16 CUs)", kCard, ""},
        {kRdna4, "gfx1201", "Radeon RX 9070 XT (64 CUs), RX 9070 (56 CUs), RX 9070 GRE (48 CUs), AI PRO R9700 (64 CUs), AI PRO R9600D (48 CUs)", kCard, ""},
        {kCdna5, "gfx1250", "Instinct MI455X (256 WGPs), MI450X, MI450", kCard, ""},
        {kCdna5, "gfx1250-strict", "gfx1250, its code only as the ISA document has it", kCard, ""},
        {kGfx125, "gfx1251", "", kCard, ""},
        {kGfx125, "gfx1260", "", kCard, ""},
        {kRdna5, "gfx1310", "", kCard, ""},
        // One code object for several GPUs: the limits LLVM compiles it by.
        {kVega, "gfx9-generic", "", kCard, "gfx900 gfx902 gfx904 gfx906 gfx909 gfx90c"},
        {kCdna3, "gfx9-4-generic", "", kCard, "gfx942 gfx950"},
        {kRdna1, "gfx10-1-generic", "", kCard, "gfx1010 gfx1011 gfx1012 gfx1013"},
        {kRdna2, "gfx10-3-generic", "", kCard, "gfx1030 gfx1031 gfx1032 gfx1033 gfx1034 gfx1035 gfx1036"},
        {kRdna3, "gfx11-generic", "", kCard, "gfx1100 gfx1101 gfx1102 gfx1103 gfx1150 gfx1151 gfx1152 gfx1153 gfx1154"},
        {kRdna4m, "gfx11-7-generic", "", kCard, "gfx1170 gfx1171 gfx1172"},
        {kRdna4, "gfx12-generic", "", kCard, "gfx1200 gfx1201"},
        {kGfx125, "gfx12-5-generic", "", kCard, "gfx1250 gfx1251 gfx1260"},
        {kRdna5, "gfx13-generic", "", kCard, "gfx1310"},
    };
    return all;
}

const GpuArch* gpu_arch(std::string_view name) {
    while (!name.empty() && (name.front() == ' ' || name.front() == '\t')) name.remove_prefix(1);
    name = name.substr(0, name.find_first_of(": \t\r\n"));
    for (const GpuArch& a : gpu_archs())
        if (name == a.name) return &a;
    return nullptr;
}

std::string gpu_products(const GpuArch& a) {
    if (*a.products) return a.products;
    if (!*a.runs_on) return a.integrated ? "part of a processor; no product is named" : "no product is named";
    std::string out = "for ";
    for (const char* c = a.runs_on; *c; ++c) out += *c == ' ' ? ", " : std::string(1, *c);
    return out;
}

bool integrated_gpu(std::string_view name) {
    const GpuArch* const a = gpu_arch(name);
    return a && a->integrated;
}

std::string integrated_gpus(std::string_view between) {
    std::string out;
    for (const GpuArch& a : gpu_archs())
        if (a.integrated) out += (out.empty() ? "" : std::string(between)) + a.name;
    return out;
}

std::string generic_cases() {
    std::string out;
    for (const GpuArch& a : gpu_archs()) {
        if (!*a.runs_on) continue;
        for (const char* c = a.runs_on; *c; ++c) out += *c == ' ' ? '|' : *c;
        out += ") g=" + std::string(a.name) + " ;; ";
    }
    return out;
}

}  // namespace blit
