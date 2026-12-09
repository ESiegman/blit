#pragma once
// HDL package managers' files: FuseSoC's cores (CAPI2 .core: filesets of
// files, their dependencies by VLNV, targets naming filesets and a top
// level) and Bender's packages (Bender.yml: dependencies, sources with
// include folders, defines and targets). Read here so that a core's target
// becomes a file list and a simulation configuration, its dependencies
// found among the cores in the project (a FuseSoC library checked out
// in it, Bender's .bender/git/checkouts).
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct HdlFileset {
    std::string name;               // FuseSoC's fileset; a Bender source group's "sources[N]"
    std::vector<std::string> files;  // relative to the core's folder
    std::vector<std::string> incdirs, defines;  // the folders of include files (FuseSoC's is_include_file), Bender's include_dirs and defines
    std::string file_type;          // FuseSoC's ("systemVerilogSource")
    std::vector<std::string> depend;  // FuseSoC's VLNVs
    std::string target;             // Bender's target expression ("" any)
};
struct HdlTarget {
    std::string name, toplevel, tool, description;
    std::vector<std::string> filesets;  // as written ("tool_verilator ? (tb)")
};
struct HdlCore {
    std::string kind;  // "FuseSoC", "Bender"
    std::string name;  // a VLNV ("::uart:0.1"), a package's name
    std::string path, dir;  // the file, its folder (whole)
    std::string description;
    std::vector<std::string> depends;  // VLNVs; Bender's dependencies' names
    std::vector<HdlFileset> filesets;
    std::vector<HdlTarget> targets;  // FuseSoC's; Bender's targets its sources name
    std::vector<std::string> export_incdirs;  // Bender's export_include_dirs
};

// YAML's anchors and merge keys (`default: &default` ... `<<: *default`)
// expanded, so that the plain YAML reader takes a FuseSoC core.
std::string yaml_expand_anchors(std::string_view yaml);
bool fusesoc_read(std::string_view text, const std::string& path, HdlCore* out, std::string* why);
bool bender_read(std::string_view text, const std::string& path, HdlCore* out, std::string* why);

// Whether a FuseSoC fileset entry is taken for this target and tool
// ("tool_verilator ? (tb)", "!target_synth ? (sim)"; plain: always), and
// its name.
bool fusesoc_use(std::string_view entry, std::string_view target, std::string_view tool, std::string* name);
// Whether a Bender target expression holds for these targets
// ("simulation", "any(simulation, test)", "all(rtl, not(asic))", "*").
bool bender_target(std::string_view expr, const std::vector<std::string>& targets);

struct HdlFiles {
    std::vector<std::string> files, incdirs, defines;  // whole paths; NAME or NAME=VALUE
    std::vector<std::string> cores;    // those whose files are in it, dependencies first
    std::vector<std::string> missing;  // dependencies no core here is
};
// A core's files for a target (FuseSoC: the target's filesets, "default"
// when it has none of that name; Bender: the sources whose targets hold
// for `target`, empty for none), its dependencies' first, found among
// `cores` (FuseSoC's by VLNV, the version left out; Bender's by name).
HdlFiles hdl_core_files(const std::vector<HdlCore>& cores, size_t which, const std::string& target, const std::string& tool);
// The list as a -f file: +incdir+, +define+, then the files.
std::string hdl_flist(const HdlFiles& f);
// A page: the cores, their dependencies (found or not), targets, filesets.
std::string hdl_cores_markdown(const std::vector<HdlCore>& cores, const std::string& root);

}  // namespace blit
