// What the Problems tab leaves out (problemfilter.hpp).
#include "problemfilter.hpp"

#include <algorithm>

namespace blit {

bool ProblemFilter::shows(u8 severity, std::string_view code, bool in_front) const {
    if (severity > most || (here && !in_front)) return false;
    return code.empty() || std::ranges::find(hidden, code) == hidden.end();
}

bool ProblemFilter::toggle(std::string_view code) {
    if (const auto it = std::ranges::find(hidden, code); it != hidden.end()) return hidden.erase(it), false;
    if (code.empty() || code.find_first_of("\t\r\n") != std::string_view::npos) return false;
    hidden.emplace_back(code);
    return true;
}

std::string ProblemFilter::said() const {
    std::string out = most <= kErrors ? "errors only" : most < kAll ? "errors and warnings" : "";
    auto add = [&](const std::string& more) { out += (out.empty() ? "" : ", ") + more; };
    if (here) add("this file");
    if (hidden.size() == 1) add(hidden[0] + " hidden");
    else if (!hidden.empty()) add(std::to_string(hidden.size()) + " rules hidden");
    return out;
}

std::string ProblemFilter::kept() const {
    if (!on()) return {};
    std::string out = std::to_string(most) + "\t" + (here ? "1" : "0");
    for (const std::string& code : hidden) out += "\t" + code;
    return out;
}

ProblemFilter ProblemFilter::read(std::string_view kept) {
    ProblemFilter f;
    for (size_t n = 0; !kept.empty(); ++n) {
        const size_t tab = std::min(kept.find('\t'), kept.size());
        const std::string_view part = kept.substr(0, tab);
        kept.remove_prefix(std::min(tab + 1, kept.size()));
        if (n == 0) f.most = part == "1" ? kErrors : part == "2" ? kWarnings : kAll;
        else if (n == 1) f.here = part == "1";
        else if (std::ranges::find(f.hidden, part) == f.hidden.end()) (void)f.toggle(part);
    }
    return f;
}

std::string problem_rule_of(std::string_view code, std::string_view message) {
    if (!code.empty()) return std::string(code);
    message = message.substr(0, message.find('\n'));
    const size_t at = message.rfind(" [-W");
    if (at == std::string_view::npos || !message.ends_with(']')) return {};
    std::string rule(message.substr(at + 2, message.size() - at - 3));
    if (rule.contains(' ')) return {};
    if (rule.starts_with("-Werror=")) rule.erase(2, 6);
    return rule;
}

std::string problem_copied(std::string_view path, u32 line, u32 col, std::string_view message) {
    std::string out(path);
    if (!path.empty() && line) out += ":" + std::to_string(line) + (col ? ":" + std::to_string(col) : "");
    if (!out.empty()) out += ": ";
    while (!message.empty() && (message.back() == '\n' || message.back() == '\r' || message.back() == ' ')) message.remove_suffix(1);
    return out.append(message);
}

}  // namespace blit
