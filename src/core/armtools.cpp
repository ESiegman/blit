#include "armtools.hpp"

namespace blit {

namespace {

constexpr std::string_view kFolders[] = {"$ARM_TOOLCHAIN/bin", "~/.local/opt/arm-gnu-toolchain*/bin", "/Applications/ArmGNUToolchain/*/arm-none-eabi/bin", "/opt/arm-gnu-toolchain*/bin"};

}  // namespace

std::span<const std::string_view> arm_gcc_folders() { return kFolders; }

std::string arm_gcc_patterns() {
    std::string out;
    for (const std::string_view f : kFolders) {
        const std::string program = std::string(f) + "/arm-none-eabi-gcc";
        out += (out.empty() ? "" : " ") + (f.starts_with('$') ? "\"" + program + "\"" : program);  // (a variable may hold spaces)
    }
    return out;
}

std::string arm_gcc_cmake() {
    std::string out;
    for (const std::string_view f : arm_gcc_folders().subspan(1)) out += (out.empty() ? "" : " ") + (f.starts_with('~') ? "$ENV{HOME}" + std::string(f.substr(1)) : std::string(f));
    return out;
}

}  // namespace blit
