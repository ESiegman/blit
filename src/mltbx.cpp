#include "mltbx.hpp"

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

std::string link(const std::string& path, const std::string& root) { return "[" + rel(path, root) + "](" + path + ")"; }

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

}  // namespace blit
