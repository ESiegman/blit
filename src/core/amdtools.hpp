#pragma once
// Where AMD's installer puts its FPGA tools (Vivado, Vitis, Vitis HLS), and
// the newest version there of one: for what runs them when the PATH has not
// got them (a shell over ssh has no settings64.sh sourced). One list, for
// the Makefiles blit writes, the steps it runs and the tools it looks for.
// ROCm's installs too, and its profiler's names in words.
#include <initializer_list>
#include <iterator>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include "common.hpp"

namespace blit {

// The folders it is installed under ($HOME/Xilinx is one more).
std::span<const std::string_view> amd_folders();

// Every place a tool's file may be, as patterns for sh: FOLDER/VERSION/TOOL/
// LEAF (2025.1 on) and FOLDER/TOOL/VERSION/LEAF (before), in each folder.
std::string amd_patterns(std::initializer_list<std::string_view> tools, std::string_view leaf);

// The sh commands that print where the newest one is, by its version as
// numbers ("" with none). No ' and no # in them: they can go in sh -c '...'.
std::string amd_newest(std::initializer_list<std::string_view> tools, std::string_view leaf);

// The same for a Makefile's $(shell ...).
std::string amd_newest_make(std::initializer_list<std::string_view> tools, std::string_view leaf);

// Where a program of AMD's is under a version's folder (2025.1 on; before,
// the first word's own folder has the version's): "Vivado/bin", and the
// compilers and gdbs that come with Vitis, "gnu/riscv/lin/bin".
std::span<const std::string_view> amd_bins();

// An sh function, `amd NAME`, that prints where the newest NAME AMD
// installed is (nothing: none), in amd_folders() or $BLIT_VIVADO_HOMES.
std::string amd_function();

// Versions compared as numbers, part by part: 2024.2 before 2025.1, before
// 2025.1.1 (<0, 0, >0); whether a name is a version at all.
int amd_version_compare(std::string_view a, std::string_view b);
bool amd_version(std::string_view name);

// ROCm's installs with a version in their folder's name: /opt/rocm-6.10.0,
// and from ROCm 10 /opt/rocm/core-10.1. The newest of those given by that
// version ("" of none), and the sh command that prints the newest that has
// `leaf` in it ("/bin/rocgdb").
std::string rocm_newest(const std::vector<std::string>& dirs);
std::string rocm_newest_command(std::string_view leaf);

// A copy's kind as rocprofv3 names it, in words: "MEMORY_COPY_HOST_TO_DEVICE"
// is "Host to device" (another name: as it is).
std::string rocm_copy_name(std::string_view name);

// The architectures of GPUs that are part of a processor: beside a card, not the one to compile for.
inline constexpr std::string_view kIntegratedGpus[] = {"gfx902", "gfx909", "gfx90c", "gfx1033", "gfx1035", "gfx1036", "gfx1037", "gfx1103", "gfx1150", "gfx1152", "gfx1153"};

// rocprofiler numbers a machine's agents, its processors first ("Agent 4" is
// the first GPU of a machine with four): the GPUs' own numbers, which are
// ROCm's (ROCR_VISIBLE_DEVICES, amd-smi, blit's Machine tab). add: each GPU's
// agent number, in any order; one not added is taken as it is.
struct GpuNumbers {
    std::set<u64> agents;
    void add(u64 agent) { agents.insert(agent); }
    u64 operator()(u64 agent) const { return agents.contains(agent) ? static_cast<u64>(std::distance(agents.begin(), agents.find(agent))) : agent; }
};

}  // namespace blit
