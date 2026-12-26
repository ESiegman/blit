#include "amdtools.hpp"

#include <algorithm>
#include <cstdlib>

#include "common.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr std::string_view kFolders[] = {"/tools/Xilinx", "/opt/Xilinx"};
constexpr std::string_view kBins[] = {"Vivado/bin", "Vitis/bin", "gnu/riscv/lin/bin", "Vitis/gnu/riscv/lin/bin", "gnu/microblaze/lin/bin", "Vitis/gnu/microblaze/lin/bin"};

// (Paths, a line each, each with its version before it, sorted by that; sort
// -V is not every system's. The last sed takes the version off again.)
constexpr std::string_view kNewest = " | sed \"s|^.*/\\([0-9][0-9.]*\\)/.*|\\1 &|\" | sort -t. -k1,1n -k2,2n | tail -n 1 | sed \"s|^[0-9.]* ||\"";

bool digit(char c) { return c >= '0' && c <= '9'; }

}  // namespace

std::span<const std::string_view> amd_folders() { return kFolders; }

std::string amd_patterns(std::initializer_list<std::string_view> tools, std::string_view leaf) {
    std::string out;
    auto add = [&](const std::string& folder) {
        for (const std::string_view t : tools) {
            const std::string tool(t), end = "/" + std::string(leaf);
            out += (out.empty() ? "" : " ") + folder + "/*/" + tool + end + " " + folder + "/" + tool + "/*" + end;
        }
    };
    for (const std::string_view f : kFolders) add(std::string(f));
    add("\"$HOME\"/Xilinx");
    return out;
}

std::string amd_newest(std::initializer_list<std::string_view> tools, std::string_view leaf) {
    return "for d in " + amd_patterns(tools, leaf) + "; do [ -e \"$d\" ] && echo \"$d\"; done" + std::string(kNewest);
}

std::span<const std::string_view> amd_bins() { return kBins; }

std::string amd_function() {
    std::string folders, all;
    for (const std::string_view f : kFolders) folders += std::string(f) + ":";
    for (const std::string_view b : kBins) {
        const std::string bin(b);
        const size_t slash = bin.find('/');
        all += " \"$h\"/*/" + bin + "/\"$1\" \"$h\"/" + bin.substr(0, slash) + "/*" + bin.substr(slash) + "/\"$1\"";
    }
    // (in a shell of its own: the ':' between the folders is its alone)
    return "amd() { (IFS=:; for h in ${BLIT_VIVADO_HOMES:-" + folders + "$HOME/Xilinx}; do for d in" + all + "; do [ ! -f \"$d\" ] || echo \"$d\"; done; done)" + std::string(kNewest) + "; }; ";
}

std::string amd_newest_make(std::initializer_list<std::string_view> tools, std::string_view leaf) {
    std::string out;
    for (const char c : amd_newest(tools, leaf)) out += c == '$' ? "$$" : std::string(1, c);
    return out;
}

bool amd_version(std::string_view name) {
    return !name.empty() && digit(name.front()) && digit(name.back()) && std::ranges::all_of(name, [](char c) { return digit(c) || c == '.'; });
}

int amd_version_compare(std::string_view a, std::string_view b) {
    auto part = [](std::string_view& s) -> i64 {
        if (s.empty()) return -1;  // (2025.1 is before 2025.1.0)
        i64 n = 0;
        size_t i = 0;
        for (; i < s.size() && digit(s[i]); ++i) n = std::min<i64>(n * 10 + (s[i] - '0'), 1'000'000'000);
        s.remove_prefix(std::min(i + 1, s.size()));
        return n;
    };
    while (!a.empty() || !b.empty())
        if (const i64 x = part(a), y = part(b); x != y) return x < y ? -1 : 1;
    return 0;
}

std::string rocm_newest(const std::vector<std::string>& dirs) {
    auto version = [](std::string_view dir) { return dir.substr(std::min(dir.find('-', dir.rfind('/') + 1), dir.size() - 1) + 1); };
    std::string best;
    for (const std::string& d : dirs)
        if (!d.empty() && (best.empty() || amd_version_compare(version(d), version(best)) > 0)) best = d;
    return best;
}

std::string rocm_newest_command(std::string_view leaf) {
    const std::string l(leaf);
    return "ls -d /opt/rocm-*" + l + " /opt/rocm/core-*" + l + " 2>/dev/null | sort -t- -k2 -V | tail -n 1";
}

std::string rocm_copy_name(std::string_view name) {
    constexpr std::string_view kCopy = "MEMORY_COPY_";
    return name.starts_with(kCopy) ? str_sentence(name.substr(kCopy.size())) : std::string(name);
}

}  // namespace blit
