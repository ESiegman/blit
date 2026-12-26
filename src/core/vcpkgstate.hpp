#pragma once
// vcpkg in a project (milestone 23): its state, what the manifest
// (vcpkg.json) asks for beside what each build folder's vcpkg_installed has
// (its vcpkg/status, by triplet), as a table; and chain-loading, a cross
// preset's own toolchain loaded by vcpkg's (VCPKG_CHAINLOAD_TOOLCHAIN_FILE),
// with the triplet the toolchain says, as a preset of the user's
// (CMakeUserPresets.json) that inherits it. Nothing here reads files.
#include <string>
#include <string_view>
#include <vector>

namespace blit {

// One vcpkg_installed's status (Debian-control-like paragraphs: Package,
// Version, Port-Version, Architecture, Feature, Status) read.
struct VcpkgInstalled {
    std::string port, version, triplet;
    std::vector<std::string> features;
};
std::vector<VcpkgInstalled> vcpkg_status(std::string_view text);

// The table: a row for each port the manifest names (with its version
// constraint, features and platform) or that is installed (pulled in by
// another), its installed version for each triplet. TSV, with its header.
std::string vcpkg_state_tsv(std::string_view manifest, const std::vector<VcpkgInstalled>& installed);

// vcpkg.json's text with `port` added to its dependencies, all else in it
// as it was; `manifest` empty: a new one, of the project `name` (made one
// of vcpkg's), at `baseline` (a commit; "" none). Empty, with why, where it
// asks for that port already, or is not a manifest.
std::string vcpkg_with_port(std::string_view manifest, const std::string& name, const std::string& baseline, const std::string& port, std::string* why);
// vcpkg's name for a project: lower case letters and digits, in words joined by -.
std::string vcpkg_name(std::string_view name);

// The triplet a toolchain file is for, by its CMAKE_SYSTEM_NAME and
// CMAKE_SYSTEM_PROCESSOR ("arm64-linux"); empty where vcpkg has none for it
// (a bare-metal one's Generic), with why.
std::string vcpkg_triplet_for(std::string_view toolchain, std::string* why);

// CMakeUserPresets.json's text (empty: none yet) with a configure preset
// "<preset>-vcpkg" put in it (or put again): inheriting the preset, vcpkg's
// toolchain its own, the preset's toolchain chain-loaded, the triplet set.
// Empty, with why, where the text is not a presets file.
std::string vcpkg_chain_preset(std::string_view user_presets, const std::string& preset, const std::string& toolchain, const std::string& triplet, std::string* why);

}  // namespace blit
