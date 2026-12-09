// C++20 modules (cxxmodules.hpp): "Show the C++ module graph" puts the
// project's modules on a page, each with its interface, partitions,
// implementation units and importers, and its cycles and unknown imports;
// "Go to the imported module" opens the interface the import at the cursor
// names.
#include "app.hpp"
#include "archmodel.hpp"
#include "cxxmodules.hpp"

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

void App::cxx_modules_show() {
    const std::string* root = panel_root();
    if (!root || is_remote(*root)) return notify("The C++ module graph: a project folder on this machine", 1);
    docs_open("C++ modules", cxx_modules_markdown(units_in(*root), *root));
}

void App::cxx_module_go() {
    const std::string* root = panel_root();
    if (!root || !pane_->doc) return;
    const Doc& d = *pane_->doc;
    const u64 line = d.ed.buf.line_of(d.ed.cursor());
    const std::string text = d.ed.buf.text(d.ed.buf.line_start(line), d.ed.buf.line_start(line + 1) - d.ed.buf.line_start(line));
    CxxUnit here = cxx_module_unit(d.ed.buf.text(0, d.ed.buf.size()));
    CxxUnit one = cxx_module_unit(text);
    if (one.imports.empty()) return notify("No import on this line", 1);
    std::string m = one.imports.front().first;
    if (m.starts_with(':')) m = here.module.substr(0, here.module.find(':')) + m;
    if (m == "std" || m == "std.compat") return notify("std is the standard library's module: no source of the project's", 1);
    if (m.starts_with('<') || m.starts_with('"')) return notify(m + " is a header unit: Go to definition opens the header", 1);
    const std::string file = cxx_module_file(units_in(*root), m);
    if (file.empty()) return notify("No unit in the project declares " + m + " (export module " + m + ";)", 1);
    open_path(file.c_str());
}

}  // namespace blit
