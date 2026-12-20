// C++20 modules (cxxmodules.hpp): "Show the C++ module graph" puts the
// project's modules on a page, each with its interface, partitions,
// implementation units and importers, and its cycles and unknown imports;
// "Go to the imported module" opens the interface the import at the cursor
// names.
#include "appcxxmodules.hpp"
#include "archmodel.hpp"
#include "cxxmodules.hpp"
#include "remote.hpp"

namespace blit {

namespace {

std::vector<CxxUnit> units_in(const std::string& root) {
    std::vector<CxxUnit> units;
    for (const ArchFile& f : arch_files(root)) {
        if (f.text.find("module") == std::string::npos && f.text.find("import") == std::string::npos) continue;
        const std::string& p = f.path;
        const bool c = cxx_module_ext(p) || p.ends_with(".cpp") || p.ends_with(".cc") || p.ends_with(".cxx") || p.ends_with(".hpp") || p.ends_with(".h");
        if (!c) continue;
        CxxUnit u = cxx_module_unit(f.text);
        u.path = root + "/" + p;
        if (!u.module.empty() || !u.imports.empty()) units.push_back(std::move(u));
    }
    return units;
}

}  // namespace

void CxxModulesFeature::show() {
    const std::string* root = workspace_.open_folder();
    if (!root || is_remote(*root)) return status_.notify("The C++ module graph: a project folder on this machine", 1);
    panels_.open_page("C++ modules", cxx_modules_markdown(units_in(*root), *root));
}

void CxxModulesFeature::go() {
    const std::string* root = workspace_.open_folder();
    if (!root || docs_.front_path().empty()) return;
    CxxUnit here = cxx_module_unit(docs_.front_text());
    CxxUnit one = cxx_module_unit(docs_.front_line());
    if (one.imports.empty()) return status_.notify("No import on this line", 1);
    std::string m = one.imports.front().first;
    if (m.starts_with(':')) m = here.module.substr(0, here.module.find(':')) + m;
    if (m == "std" || m == "std.compat") return status_.notify("std is the standard library's module: no source of the project's", 1);
    if (m.starts_with('<') || m.starts_with('"')) return status_.notify(m + " is a header unit: Go to definition opens the header", 1);
    const std::string file = cxx_module_file(units_in(*root), m);
    if (file.empty()) return status_.notify("No unit in the project declares " + m + " (export module " + m + ";)", 1);
    docs_.open_file(file);
}

}  // namespace blit
