// (cxxmodules.hpp)
#include "cxxmodules.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <functional>
#include <map>
#include <set>

namespace blit {

namespace {

bool name_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.' || c == ':'; }

std::string_view trim(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return s;
}

// The text with its comments blanked (lines kept).
std::string uncommented(std::string_view t) {
    std::string out(t);
    for (size_t i = 0; i + 1 < out.size(); ++i) {
        if (out[i] == '/' && out[i + 1] == '/') {
            while (i < out.size() && out[i] != '\n') out[i++] = ' ';
        } else if (out[i] == '/' && out[i + 1] == '*') {
            const size_t e = out.find("*/", i + 2);
            const size_t end = e == std::string::npos ? out.size() : e + 2;
            for (; i < end; ++i)
                if (out[i] != '\n') out[i] = ' ';
            --i;
        } else if (out[i] == '"') {  // (a string: skipped whole)
            for (++i; i < out.size() && out[i] != '"' && out[i] != '\n'; ++i)
                if (out[i] == '\\') ++i;
        }
    }
    return out;
}

std::string primary(std::string_view m) { return std::string(m.substr(0, m.find(':'))); }

std::string rel(const std::string& p, const std::string& root) { return p.starts_with(root + "/") ? p.substr(root.size() + 1) : p; }

}  // namespace

bool cxx_module_ext(std::string_view p) {
    for (const std::string_view e : {".cppm", ".ixx", ".mpp", ".cxxm", ".ccm", ".c++m"})
        if (p.ends_with(e)) return true;
    return false;
}

CxxUnit cxx_module_unit(std::string_view text) {
    CxxUnit u;
    const std::string t = uncommented(text);
    u32 line = 0;
    for (size_t at = 0; at <= t.size();) {
        size_t nl = t.find('\n', at);
        if (nl == std::string::npos) nl = t.size();
        std::string_view l = trim(std::string_view(t).substr(at, nl - at));
        at = nl + 1;
        ++line;
        const bool ex = l.starts_with("export ") || l.starts_with("export\t");
        if (ex) l = trim(l.substr(7));
        const bool mod = l.starts_with("module ") || l.starts_with("module\t"), imp = l.starts_with("import ") || l.starts_with("import\t") || l.starts_with("import<") || l.starts_with("import\"");
        if (!mod && !imp) continue;
        std::string_view rest = trim(l.substr(6));
        const size_t semi = rest.find(';');
        if (semi == std::string_view::npos) continue;
        rest = trim(rest.substr(0, semi));
        if (mod) {
            // ("module;" is the global module fragment's start; "module :private;" the private one's.)
            if (rest.empty() || rest.starts_with(':') || !u.module.empty()) continue;
            if (!std::ranges::all_of(rest, name_char)) continue;
            u.module = std::string(rest);
            u.exported = ex;
        } else {
            std::string name(rest);
            if (name.starts_with('<') || name.starts_with('"')) {  // (a header unit, as written)
                u.imports.emplace_back(name, line);
                continue;
            }
            if (name.empty() || !std::ranges::all_of(name, name_char)) continue;
            if (name.starts_with(':')) name = primary(u.module) + name;
            u.imports.emplace_back(std::move(name), line);
        }
    }
    return u;
}

std::string cxx_module_file(const std::vector<CxxUnit>& units, std::string_view module) {
    for (const CxxUnit& u : units)
        if (u.module == module && u.exported) return u.path;
    for (const CxxUnit& u : units)  // (an internal partition: module a:impl; with no export)
        if (u.module == module && module.find(':') != std::string_view::npos) return u.path;
    return {};
}

std::string cxx_modules_markdown(const std::vector<CxxUnit>& units, const std::string& root) {
    std::string md = "# C++ modules\n\n";
    std::map<std::string, std::vector<const CxxUnit*>> by;  // a primary module: its units
    for (const CxxUnit& u : units)
        if (!u.module.empty()) by[primary(u.module)].push_back(&u);
    if (by.empty()) {
        bool imports = false;
        for (const CxxUnit& u : units) imports = imports || !u.imports.empty();
        return md + (imports ? "No module is declared here (export module NAME;); the project only imports.\n" : "No source here declares or imports a module.\n");
    }
    auto link = [&](const std::string& p, u32 line = 0) {
        return "[" + rel(p, root) + (line ? ":" + std::to_string(line) : "") + "](" + p + (line ? "#L" + std::to_string(line) : "") + ")";
    };
    // Who imports each module (a partition counted as its primary's, when another module imports it).
    std::map<std::string, std::vector<std::pair<const CxxUnit*, u32>>> importers;
    std::vector<std::pair<const CxxUnit*, std::pair<std::string, u32>>> unknown;
    for (const CxxUnit& u : units)
        for (const auto& [m, line] : u.imports) {
            if (m.starts_with('<') || m.starts_with('"') || m == "std" || m == "std.compat") continue;
            if (cxx_module_file(units, m).empty()) unknown.push_back({&u, {m, line}});
            else importers[m].push_back({&u, line});
        }
    md += std::to_string(by.size()) + (by.size() == 1 ? " module" : " modules") + ".\n";
    for (const auto& [m, us] : by) {
        md += "\n## " + m + "\n\n";
        for (const CxxUnit* u : us) {
            const std::string what = u->module.find(':') != std::string::npos ? (u->exported ? "partition " : "internal partition ") + u->module.substr(u->module.find(':')) : u->exported ? "interface" : "implementation unit";
            md += "- " + what + ": " + link(u->path) + "\n";
        }
        std::vector<std::string> by_whom;
        for (const auto& [im, list] : importers)
            if (primary(im) == m)
                for (const auto& [who, line] : list)
                    if (primary(who->module) != m || who->module.empty()) by_whom.push_back(link(who->path, line));
        if (!by_whom.empty()) {
            md += "\nImported by: ";
            for (size_t i = 0; i < by_whom.size(); ++i) md += (i ? ", " : "") + by_whom[i];
            md += ".\n";
        }
    }
    // Cycles between the modules (a partition as its primary).
    std::map<std::string, std::set<std::string>> edges;
    for (const CxxUnit& u : units)
        if (!u.module.empty())
            for (const auto& [m, line] : u.imports)
                if (by.contains(primary(m)) && primary(m) != primary(u.module)) edges[primary(u.module)].insert(primary(m));
    std::vector<std::string> cycles;
    std::map<std::string, int> state;
    std::vector<std::string> stack;
    std::function<void(const std::string&)> dfs = [&](const std::string& n) {
        state[n] = 1;
        stack.push_back(n);
        for (const std::string& to : edges[n]) {
            if (state[to] == 1) {
                std::string c;
                for (auto it = std::ranges::find(stack, to); it != stack.end(); ++it) c += *it + " \xE2\x86\x92 ";
                cycles.push_back(c + to);
            } else if (state[to] == 0) dfs(to);
        }
        stack.pop_back();
        state[n] = 2;
    };
    for (const auto& [m, us] : by)
        if (state[m] == 0) dfs(m);
    if (!cycles.empty()) {
        md += "\n## Cycles\n\nModules cannot import each other in a cycle; the build stops at these:\n\n";
        for (const std::string& c : cycles) md += "- " + c + "\n";
    }
    if (!unknown.empty()) {
        md += "\n## Imports no unit here declares\n\n";
        for (const auto& [u, mi] : unknown) md += "- " + mi.first + " at " + link(u->path, mi.second) + "\n";
    }
    bool std_mod = false;
    for (const CxxUnit& u : units)
        for (const auto& [m, line] : u.imports) std_mod = std_mod || m == "std" || m == "std.compat";
    if (std_mod) md += "\n`import std;` needs C++23 and a standard library that ships it as a module (libc++ 17 on, MSVC; CMake 3.30 with CMAKE_CXX_MODULE_STD).\n";
    return md;
}

bool cxx_compdb_has_modules(std::string_view json) {
    for (const std::string_view w : {".cppm\"", ".ixx\"", ".mpp\"", ".cxxm\"", ".ccm\"", "-fmodule-file", ".modmap", "-fmodules-ts", "-fmodule-output"})
        if (json.find(w) != std::string_view::npos) return true;
    return false;
}

int clangd_major(std::string_view v) {
    const size_t at = v.find("clangd version ");
    if (at == std::string_view::npos) return 0;
    return std::atoi(std::string(v.substr(at + 15, 4)).c_str());
}

}  // namespace blit
