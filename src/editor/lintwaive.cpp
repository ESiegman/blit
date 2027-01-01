#include "lintwaive.hpp"

#include <algorithm>

#include "accepted.hpp"

namespace blit {

bool lint_waivable(std::string_view path, std::string_view code) {
    const size_t dot = path.rfind('.');
    if (dot == std::string_view::npos) return false;
    const std::string_view ext = path.substr(dot);
    if (ext != ".v" && ext != ".sv" && ext != ".vh" && ext != ".svh") return false;
    return !code.empty() && code[0] >= 'A' && code[0] <= 'Z' && std::ranges::all_of(code, [](char c) { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; });
}

LintAround lint_waive_around(std::string_view text, u32 line, const std::string& code, const std::string& reason, const std::string& until) {
    if (reason.empty()) return {};
    size_t at = 0;
    for (u32 l = 1; l < line && at < text.size(); ++l) {
        const size_t nl = text.find('\n', at);
        at = nl == std::string_view::npos ? text.size() : nl + 1;
    }
    std::string indent;
    while (at < text.size() && (text[at] == ' ' || text[at] == '\t')) indent += text[at++];
    return {indent + "// " + accepted_comment(reason, until) + "\n" + indent + "// verilator lint_off " + code + "\n", indent + "// verilator lint_on " + code + "\n"};
}

std::string lint_waive_vlt(std::string_view vlt, const std::string& code, const std::string& rel_path, u32 line, const std::string& reason, const std::string& until) {
    if (reason.empty()) return std::string(vlt);
    const std::string entry = "lint_off -rule " + code + " -file \"*" + rel_path + "\" -lines " + std::to_string(line);
    if (vlt.find(entry + "\n") != std::string_view::npos || vlt.ends_with(entry)) return std::string(vlt);
    std::string out(vlt);
    if (out.find("`verilator_config") == std::string::npos) out = "`verilator_config\n" + out;
    if (!out.empty() && out.back() != '\n') out += '\n';
    return out + "// " + accepted_comment(reason, until) + "\n" + entry + "\n";
}

}  // namespace blit
