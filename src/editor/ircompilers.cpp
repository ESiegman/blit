#include "ircompilers.hpp"

#include <algorithm>

#include "ir.hpp"

namespace blit {

bool is_gcc(std::string_view version) { return version.find("Free Software Foundation") != std::string_view::npos; }

std::vector<std::vector<std::string>> gcc_compilers(const std::vector<std::string>& command) {
    const std::string kind = !command.empty() && compiler_name(command[0]).cxx ? "g++" : "gcc";
    const std::string target = compile_target(command);
    if (target.empty()) return {{kind}};
    std::vector<std::vector<std::string>> out{{target + "-" + kind}};
    // (riscv64-unknown-linux-gnu is riscv64-linux-gnu to a distribution's packages.)
    if (const size_t vendor = target.find("-unknown-"); vendor != std::string::npos) out.push_back({target.substr(0, vendor) + target.substr(vendor + 8) + "-" + kind});
    return out;
}

std::vector<std::vector<std::string>> clang_compilers(const std::vector<std::string>& command) {
    const bool cxx = !command.empty() && compiler_name(command[0]).cxx;
    std::vector<std::string> c{cxx ? "clang++" : "clang"};
    if (const std::string target = compile_target(command); !target.empty()) c.push_back("--target=" + target);
    return {c};
}

bool gcc_dump_file(std::string_view name, char kind) {
    const size_t dot = name.rfind('.');
    if (dot == std::string_view::npos || dot < 5) return false;
    const size_t before = name.rfind('.', dot - 1);
    const std::string_view pass = name.substr(before + 1, dot - before - 1);
    return pass.size() == 4 && pass[3] == kind && std::ranges::all_of(pass.substr(0, 3), [](char c) { return c >= '0' && c <= '9'; });
}

}  // namespace blit
