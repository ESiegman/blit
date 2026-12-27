#include "ulp.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

namespace blit {

namespace {

std::string hex(u64 v) {
    char b[24];
    std::snprintf(b, sizeof b, "0x%08llX", static_cast<unsigned long long>(v));
    return b;
}

std::string sdk_value(std::string_view sdk, std::string_view key) {
    size_t at = 0;
    while (at < sdk.size()) {
        size_t nl = sdk.find('\n', at);
        if (nl == std::string_view::npos) nl = sdk.size();
        std::string_view l = sdk.substr(at, nl - at);
        at = nl + 1;
        if (l.size() > key.size() && l.starts_with(key) && l[key.size()] == '=') {
            std::string v(l.substr(key.size() + 1));
            while (!v.empty() && (v.back() == '\r' || v.back() == ' ')) v.pop_back();
            if (v.size() >= 2 && v.front() == '"') v = v.substr(1, v.size() - 2);
            return v;
        }
    }
    return {};
}

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

}  // namespace

std::vector<std::pair<std::string, u64>> ulp_exports(std::string_view ld) {
    std::string text;  // (the comments left out)
    for (size_t at = 0; at < ld.size();) {
        const size_t open = ld.find("/*", at), close = open == std::string_view::npos ? open : ld.find("*/", open + 2);
        text += ld.substr(at, open == std::string_view::npos ? open : open - at);
        at = close == std::string_view::npos ? ld.size() : close + 2;
    }
    std::vector<std::pair<std::string, u64>> out;
    for (size_t at = 0, semi; (semi = text.find(';', at)) != std::string::npos; at = semi + 1) {
        std::string one = text.substr(at, semi - at);
        std::erase_if(one, [](char c) { return std::isspace(static_cast<unsigned char>(c)); });
        if (one.starts_with("PROVIDE(") && one.ends_with(")")) one = one.substr(8, one.size() - 9);
        const size_t eq = one.find('=');
        if (!eq || eq == std::string::npos || eq + 1 == one.size() || !std::ranges::all_of(one.substr(0, eq), word_char)) continue;
        char* end = nullptr;
        const u64 v = std::strtoull(one.c_str() + eq + 1, &end, 0);
        if (*end == '\0') out.emplace_back(one.substr(0, eq), v);
    }
    return out;
}

std::string ulp_kind(std::string_view sdk) {
    if (sdk_value(sdk, "CONFIG_ULP_COPROC_ENABLED") != "y") return {};
    if (sdk_value(sdk, "CONFIG_ULP_COPROC_TYPE_LP_CORE") == "y") return "LP core";
    if (sdk_value(sdk, "CONFIG_ULP_COPROC_TYPE_RISCV") == "y") return "RISC-V";
    return "FSM";
}

bool ulp_unmasked_read(std::string_view line, std::string_view var) {
    if (const size_t c = line.find("//"); c != std::string_view::npos) line = line.substr(0, c);
    size_t at = 0;
    while ((at = line.find(var, at)) != std::string_view::npos) {
        const size_t end = at + var.size();
        const bool whole = (at == 0 || !word_char(line[at - 1])) && (end >= line.size() || !word_char(line[end]));
        if (!whole) {
            at = end;
            continue;
        }
        // (A write: the name, then = but not ==; a declaration: extern.)
        size_t k = end;
        while (k < line.size() && line[k] == ' ') ++k;
        const bool write = k < line.size() && line[k] == '=' && (k + 1 >= line.size() || line[k + 1] != '=');
        const bool declared = line.find("extern") != std::string_view::npos;
        const bool masked = line.find("0xFFFF") != std::string_view::npos || line.find("0xffff") != std::string_view::npos ||
                            line.find("UINT16_MAX") != std::string_view::npos || line.find("uint16_t") != std::string_view::npos ||
                            line.find("65535") != std::string_view::npos;
        const bool address = at > 0 && line[at - 1] == '&';
        if (!write && !declared && !masked && !address) return true;
        at = end;
    }
    return false;
}

void ulp_check(UlpReport* r, const std::vector<std::pair<std::string, std::string>>& sources) {
    for (UlpProgram& p : r->programs) {
        if (p.image_known && r->reserved && p.image > r->reserved)
            r->problems.push_back(p.name + " takes " + std::to_string(p.image) + " bytes of RTC memory, more than the " + std::to_string(r->reserved) +
                                  " CONFIG_ULP_COPROC_RESERVE_MEM reserves for it.");
        for (UlpVar& v : p.vars) {
            for (const auto& [path, text] : sources) {
                size_t at = 0, line = 1;
                while (at < text.size()) {
                    size_t nl = text.find('\n', at);
                    if (nl == std::string::npos) nl = text.size();
                    const std::string_view l = std::string_view(text).substr(at, nl - at);
                    if (l.find(v.name) != std::string_view::npos) {
                        bool whole = false;
                        for (size_t f = l.find(v.name); f != std::string_view::npos; f = l.find(v.name, f + 1))
                            whole |= (f == 0 || !word_char(l[f - 1])) && (f + v.name.size() >= l.size() || !word_char(l[f + v.name.size()]));
                        if (whole && l.find("extern") == std::string_view::npos) {
                            v.used.push_back(path + ":" + std::to_string(line));
                            if (r->kind == "FSM" && ulp_unmasked_read(l, v.name))
                                r->warnings.push_back(path + ":" + std::to_string(line) + " reads " + v.name +
                                                      " whole: the FSM ULP writes only its low 16 bits (the high half is the address of the instruction that wrote it). Read it as " +
                                                      v.name + " & UINT16_MAX.");
                        }
                    }
                    at = nl + 1;
                    ++line;
                }
            }
        }
    }
    if (r->programs.empty()) r->problems.push_back("No ULP program in the build: build the project (ulp_embed_binary in a component's CMakeLists.txt makes one).");
}

std::string ulp_markdown(const UlpReport& r) {
    std::string md = "# ULP programs\n\n";
    md += r.kind.empty() ? std::string("sdkconfig has the ULP off (CONFIG_ULP_COPROC_ENABLED).") : "The " + r.kind + " ULP" + (r.kind == "LP core" ? "" : " coprocessor") + ", " +
                                                                                                     std::to_string(r.reserved) + " bytes of RTC memory reserved for it.";
    md += "\n\n";
    if (!r.problems.empty() || !r.warnings.empty()) {
        for (const std::string& p : r.problems) md += "- **" + p + "**\n";
        for (const std::string& w : r.warnings) md += "- " + w + "\n";
        md += "\n";
    }
    for (const UlpProgram& p : r.programs) {
        md += "## " + p.name + "\n\n";
        if (p.image_known)
            md += std::to_string(p.image) + " bytes in RTC memory" + (r.reserved ? " (" + std::to_string(p.image * 100 / std::max<u64>(r.reserved, 1)) + "% of what is reserved)" : std::string()) + ". ";
        md += std::to_string(p.vars.size()) + (p.vars.size() == 1 ? " variable" : " variables") + " shared with the main core.\n\n";
        if (!p.vars.empty()) {
            md += "| Variable | Address | Bytes | Used by the main core at |\n|---|---|---:|---|\n";
            for (const UlpVar& v : p.vars) {
                std::string used;
                for (size_t i = 0; i < v.used.size() && i < 4; ++i) used += (i ? ", " : "") + v.used[i];
                if (v.used.size() > 4) used += ", and " + std::to_string(v.used.size() - 4) + " more";
                md += "| " + v.name + " | " + hex(v.addr) + " | " + (v.size ? std::to_string(v.size) : std::string("")) + " | " + (used.empty() ? std::string("not used") : used) + " |\n";
            }
            md += "\n";
        }
    }
    return md;
}

}  // namespace blit
