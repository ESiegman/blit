// "Show the ULP programs (ESP-IDF)" (ulp.hpp): the programs the project's
// build made (build/esp-idf/COMPONENT/NAME/NAME.ld and its ELF), what each
// takes of the RTC memory sdkconfig reserves, the variables each shares
// with the main core and where the main core's code uses them. "Watch the
// ULP's variables live" puts them in the live watch, read while the board
// runs.

#include <cstdlib>

#include "appulp.hpp"
#include "elf.hpp"
#include "espparts.hpp"
#include "fsio.hpp"
#include "ulp.hpp"

namespace blit {

bool UlpFeature::read(UlpReport* r) {
    const std::string root = workspace_.work_root();
    std::string sdk;
    if (root.empty() || !fs_read(root + "/sdkconfig", &sdk, 1 << 20)) {
        status_.notify("No sdkconfig here: open an ESP-IDF project's folder (and build it once)", 1);
        return false;
    }
    r->kind = ulp_kind(sdk);
    r->reserved = std::strtoull(sdkconfig_value(sdk, "CONFIG_ULP_COPROC_RESERVE_MEM").c_str(), nullptr, 0);
    const std::string built = root + "/build/esp-idf";
    for (const FsEntry& comp : fs_list(built)) {
        if (!comp.dir) continue;
        for (const FsEntry& sub : fs_list(built + "/" + comp.name)) {
            const std::string dir = built + "/" + comp.name + "/" + sub.name;
            std::string ld;
            if (!sub.dir || !fs_read(dir + "/" + sub.name + ".ld", &ld, 1 << 20)) continue;
            const auto exports = ulp_exports(ld);
            if (exports.empty() || !exports.front().first.starts_with("ulp_")) continue;
            UlpProgram p;
            p.name = sub.name;
            p.dir = dir;
            std::string why;
            std::shared_ptr<const Elf> elf = Elf::read_file(dir + "/" + sub.name + ".elf", &why);
            if (!elf) elf = Elf::read_file(dir + "/" + sub.name, &why);
            if (elf) {
                for (const ElfSection& s : elf->sections())
                    if ((s.flags & 2) && s.size) p.image += s.size;  // (SHF_ALLOC: what is loaded, or zeroed, in RTC memory)
                p.image_known = true;
            }
            for (const auto& [name, addr] : exports) {
                UlpVar v;
                v.name = name;
                v.addr = addr;
                if (elf)
                    for (const ElfSymbol& y : elf->symbols())
                        if (y.name == std::string_view(name).substr(4)) v.size = y.size;
                p.vars.push_back(std::move(v));
            }
            r->programs.push_back(std::move(p));
        }
    }
    return true;
}

void UlpFeature::show() {
    UlpReport r;
    if (!read(&r)) return;
    // The main core's sources: the project's components, the ULP's own left out.
    const std::string root = workspace_.work_root();
    std::vector<std::pair<std::string, std::string>> sources;
    for (const char* d : {"/main", "/components"})
        for (const std::string& f : files_under(root + d, {".c", ".cpp", ".cc", ".h", ".hpp"}, 6, 4000)) {
            const std::string_view in = path_inside(f, root);  // (not a folder the project is in)
            if (in.find("/ulp/") != std::string_view::npos || in.find("/ulp_") != std::string_view::npos || in.find("/lp_core/") != std::string_view::npos) continue;
            std::string text;
            if (fs_read(f, &text, 4u << 20)) sources.emplace_back(f.substr(root.size() + 1), std::move(text));
        }
    ulp_check(&r, sources);
    panels_.open_page("ULP programs", ulp_markdown(r));
    if (!r.problems.empty()) status_.notify("ULP: " + r.problems.front(), 1);
}

void UlpFeature::watch() {
    UlpReport r;
    if (!read(&r)) return;
    std::vector<std::string> names;
    for (const UlpProgram& p : r.programs)
        for (const UlpVar& v : p.vars) names.push_back(v.name);
    if (names.empty()) return status_.notify("No ULP variables: build the project (its ULP program's NAME.ld lists them)", 1);
    debug_.watch_live(names);
    status_.notify("Watching " + std::to_string(names.size()) + " ULP variables live: their addresses are read once the board stops (F5, then a breakpoint or pause)");
}

}  // namespace blit
