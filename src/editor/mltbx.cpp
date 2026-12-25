#include "mltbx.hpp"
#include "markdown.hpp"
#include "shell.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>

namespace blit {

std::string mltbx_uuid(std::string_view name) {
    auto fnv = [&](u64 h) {
        for (char c : name) h = (h ^ static_cast<unsigned char>(c)) * 0x100000001b3ull;
        return h;
    };
    const u64 a = fnv(0xcbf29ce484222325ull), b = fnv(0x84222325cbf29ce4ull ^ 0x9e3779b97f4a7c15ull);
    unsigned char u[16];
    for (int i = 0; i < 8; ++i) u[i] = static_cast<unsigned char>(a >> (8 * i)), u[8 + i] = static_cast<unsigned char>(b >> (8 * i));
    u[6] = static_cast<unsigned char>((u[6] & 0x0f) | 0x40);  // version 4
    u[8] = static_cast<unsigned char>((u[8] & 0x3f) | 0x80);  // RFC 4122's variant
    char s[40];
    std::snprintf(s, sizeof s, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x", u[0], u[1], u[2], u[3], u[4], u[5], u[6], u[7], u[8], u[9], u[10], u[11], u[12], u[13], u[14], u[15]);
    return s;
}

std::string mltbx_version(std::string_view text) {
    size_t at = 0;
    while (at < text.size()) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        std::string_view l = text.substr(at, nl - at);
        at = nl + 1;
        size_t i = 0;
        while (i < l.size() && (l[i] == ' ' || l[i] == '\t')) ++i;
        if (i >= l.size() || l[i] != '%') continue;
        ++i;
        while (i < l.size() && l[i] == ' ') ++i;
        if (l.substr(i, 8) != "Version " && l.substr(i, 8) != "version ") continue;
        i += 8;
        std::string v;
        while (i < l.size() && (std::isdigit(static_cast<unsigned char>(l[i])) || l[i] == '.')) v += l[i++];
        while (!v.empty() && v.back() == '.') v.pop_back();
        if (v.empty()) continue;
        int dots = 0;
        for (char c : v) dots += c == '.';
        if (dots > 2) v = v.substr(0, v.find('.', v.find('.', v.find('.') + 1) + 1));
        for (; dots < 2; ++dots) v += ".0";
        return v;
    }
    return "1.0.0";
}

bool mltbx_is_toolbox_prj(std::string_view prj) { return prj.find("plugin.toolbox") != std::string_view::npos; }

namespace {

std::string rel(const std::string& path, const std::string& root) {
    return !root.empty() && path.starts_with(root + "/") ? path.substr(root.size() + 1) : path;
}

std::string link(const std::string& path, const std::string& root) { return md_link(rel(path, root), path); }

std::string size_text(u64 b) {
    char s[32];
    if (b >= 1u << 20) std::snprintf(s, sizeof s, "%.1f MB", static_cast<double>(b) / (1 << 20));
    else if (b >= 1024) std::snprintf(s, sizeof s, "%.1f KB", static_cast<double>(b) / 1024);
    else std::snprintf(s, sizeof s, "%llu bytes", static_cast<unsigned long long>(b));
    return s;
}

std::string products_md(const std::vector<MlProduct>& products) {
    std::string md;
    size_t others = 0;
    for (const MlProduct& p : products) others += p.name != "MATLAB";
    if (others == 0) return "Only MATLAB itself: no other toolbox.\n\n";
    md += "| Product | Version | |\n|---|---|---|\n";
    for (const MlProduct& p : products) md += "| " + p.name + " | " + p.version + " | " + (p.certain ? "" : "maybe (a call MATLAB could not be sure of)") + " |\n";
    return md + "\n";
}

}  // namespace

std::string mltbx_markdown(const MlPackaged& p, const std::string& root) {
    std::string md = "# Toolbox " + p.name + " " + p.version + "\n\n" + link(p.path, root) + (p.bytes ? " (" + size_text(p.bytes) + ")" : std::string()) +
                     ", packaged by MATLAB (matlab.addons.toolbox.packageToolbox). Installed again from a newer one, it replaces this: the same identifier, `" + p.id + "`.\n\n";
    md += "## Needs\n\nThe products its code calls (matlab.codetools.requiredFilesAndProducts over its .m and .mlx files), which whoever installs it needs too:\n\n" + products_md(p.products);
    md += "## Files (" + std::to_string(p.files.size()) + ")\n\n";
    size_t shown = 0;
    for (const std::string& f : p.files) {
        if (shown++ == 300) {
            md += "- \xE2\x80\xA6 and " + std::to_string(p.files.size() - 300) + " more\n";
            break;
        }
        md += "- " + link(f, root) + "\n";
    }
    return md;
}

std::string mldeps_markdown(const std::string& file, const std::vector<std::string>& files, const std::vector<MlProduct>& products, const std::string& root) {
    const std::string name = file.substr(file.rfind('/') + 1);
    std::string md = "# What " + name + " needs\n\nMATLAB's own reading (matlab.codetools.requiredFilesAndProducts, as the Dependency Analyzer's): the files it calls, and theirs, and the products.\n\n## Products\n\n" + products_md(products);
    std::vector<std::string> mine, others;
    for (const std::string& f : files)
        if (f != file) (root.empty() || f.starts_with(root + "/") ? mine : others).push_back(f);
    md += "## The project's files (" + std::to_string(mine.size()) + ")\n\n";
    if (mine.empty()) md += "None: it calls no other file of the project.\n";
    for (const std::string& f : mine) md += "- " + link(f, root) + "\n";
    if (!others.empty()) {
        md += "\n## Files outside the project (" + std::to_string(others.size()) + ")\n\nOn MATLAB's path, not shipped with it: whoever runs it needs them too.\n\n";
        for (const std::string& f : others) md += "- " + link(f, root) + "\n";
    }
    return md;
}

std::string codegen_default_args(std::string_view source) {
    size_t at = 0;
    std::string_view fn;
    while (at < source.size()) {
        size_t end = source.find('\n', at);
        if (end == std::string_view::npos) end = source.size();
        std::string_view line = source.substr(at, end - at);
        at = end + 1;
        while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) line.remove_prefix(1);
        if (line.starts_with("%") && line.find("codegen") != std::string_view::npos) {
            if (const size_t a = line.find("-args"); a != std::string_view::npos) {
                std::string_view rest = line.substr(a + 5);
                while (!rest.empty() && rest.front() == ' ') rest.remove_prefix(1);
                if (rest.starts_with('{') && rest.rfind('}') != std::string_view::npos) return std::string(rest.substr(0, rest.rfind('}') + 1));
            }
        }
        if (fn.empty() && line.starts_with("function")) fn = line;
    }
    if (fn.empty()) return "{}";
    const size_t open = fn.find('('), close = fn.rfind(')');
    if (open == std::string_view::npos || close == std::string_view::npos || close < open) return "{}";
    const std::string_view inside = fn.substr(open + 1, close - open - 1);
    int n = 0;
    bool word = false;
    for (const char c : inside) {
        if (c == ',') word = false;
        else if (c != ' ' && c != '\t' && !word) word = true, ++n;
    }
    if (inside.find("varargin") != std::string_view::npos) --n;
    std::string s = "{";
    for (int i = 0; i < n; ++i) s += i ? ", 0" : "0";
    return s + "}";
}

bool codegen_copied(std::string_view name) {
    if (!(name.ends_with(".c") || name.ends_with(".h") || name.ends_with(".cpp") || name.ends_with(".hpp"))) return false;
    return !name.starts_with("_coder_") && name.find("_mex") == std::string_view::npos && name != "main.c" && name != "main.h";
}

std::string codegen_cmake_block(std::string_view folder, std::string_view target) {
    const std::string f(folder), t(target);
    std::string v = f;
    for (char& c : v) c = std::isalnum(static_cast<unsigned char>(c)) ? static_cast<char>(std::toupper(static_cast<unsigned char>(c))) : '_';
    return "\n# MATLAB Coder's C, copied by blit from the MATLAB project (" + f + "/)\n"
           "file(GLOB " + v + "_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/" + f + "/*.c)\n"
           "target_sources(" + t + " PRIVATE ${" + v + "_SOURCES})\n"
           "target_include_directories(" + t + " PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/" + f + ")\n";
}

namespace {

bool product_name(std::string_view s) {
    if (s.empty() || s.size() > 80 || s.find_first_of("'\"/\\()") != std::string_view::npos) return false;
    for (const std::string_view end : {"Toolbox", "Coder", "Blockset", "Toolkit", "Library", "Report Generator", "Qualification Kit", "Certification Kit"})
        if (s.ends_with(end)) return true;
    for (const std::string_view family : {"Simulink", "Simscape", "Stateflow", "Polyspace"})
        if (s == family || (s.starts_with(family) && s[family.size()] == ' ')) return true;
    // (The others, by name: not every program that "requires" something is MATLAB.)
    static constexpr std::string_view kOthers[] = {"MATLAB Compiler", "MATLAB Compiler SDK", "MATLAB Parallel Server", "MATLAB Production Server", "MATLAB Web App Server", "MATLAB Online Server",
                                                   "MATLAB Test", "Fixed-Point Designer", "System Composer", "HDL Verifier", "ASIC Testbench", "RoadRunner", "RoadRunner Asset Library", "RoadRunner Scenario", "Spreadsheet Link"};
    return std::ranges::find(kOthers, s) != std::end(kOthers);
}

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '.')) s.remove_suffix(1);
    return s;
}

}  // namespace

std::vector<std::string> matlab_missing_products(std::string_view out) {
    std::vector<std::string> found;
    auto add = [&](std::string_view p) {
        p = trimmed(p);
        if (product_name(p) && std::ranges::find(found, p) == found.end()) found.emplace_back(p);
    };
    for (size_t at = out.find("' requires "); at != std::string_view::npos; at = out.find("' requires ", at + 1)) {
        const size_t from = at + 11;
        size_t end = out.find('\n', from);
        if (end == std::string_view::npos) end = out.size();
        std::string_view rest = out.substr(from, end - from);
        if (rest.starts_with("one of the following")) {  // (the products on the lines under it: the first)
            size_t next = end + 1;
            while (next < out.size()) {
                size_t e = out.find('\n', next);
                if (e == std::string_view::npos) e = out.size();
                const std::string_view line = trimmed(out.substr(next, e - next));
                if (!line.empty()) {
                    add(line);
                    break;
                }
                next = e + 1;
            }
            continue;
        }
        add(rest);
    }
    return found;
}

std::string mpm_product(std::string_view name) {
    std::string s(name);
    std::ranges::replace(s, ' ', '_');
    return s;
}

std::string mpm_install_script(std::string_view release, std::string_view root, const std::vector<std::string>& products) {
    const auto sq = [](std::string_view v) { return sh_quote(v); };
    std::string s = "set -e; m=$(command -v mpm || true); if [ -z \"$m\" ]; then "
                    "case \"$(uname -s)-$(uname -m)\" in Darwin-*) a=maca64 ;; *) a=glnxa64 ;; esac; "
                    "m=\"$HOME/.cache/blit/mpm/mpm\"; mkdir -p \"${m%/*}\"; "
                    "if [ ! -x \"$m\" ]; then echo \"Fetching mpm (MathWorks' installer) from www.mathworks.com/mpm/$a/mpm\"; "
                    "curl -fsSL -o \"$m.part\" \"https://www.mathworks.com/mpm/$a/mpm\"; chmod +x \"$m.part\"; mv \"$m.part\" \"$m\"; fi; fi; "
                    "\"$m\" install --release=" + sq(release) + " --destination=" + sq(root) + " --products";
    for (const std::string& p : products) s += " " + sq(mpm_product(p));
    return s;
}

}  // namespace blit
