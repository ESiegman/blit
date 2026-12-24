// C++20 modules (cxxmodules.hpp): "Show the C++ module graph" puts the
// project's modules on a page, each with its interface, partitions,
// implementation units and importers, and its cycles and unknown imports;
// "Go to the imported module" opens the interface the import at the cursor
// names. Both read the project's sources on a worker.
#include "appcxxmodules.hpp"

#include <algorithm>
#include <stop_token>
#include <string_view>

#include "archmodel.hpp"
#include "fsio.hpp"
#include "remote.hpp"

namespace blit {

namespace {

const std::vector<std::string_view> kExtensions = {"cppm", "ixx", "mpp", "cxxm", "ccm", "cpp", "cc", "cxx", "hpp", "h"};
constexpr size_t kUnitMost = 1u << 20;  // (as arch_paths: a larger file is no source someone wrote)

bool unit_path(std::string_view path) {
    const size_t dot = path.find_last_of('.');
    return dot != std::string_view::npos && std::ranges::find(kExtensions, path.substr(dot + 1)) != kExtensions.end();
}

CxxUnit unit_of(const std::string& path) {
    std::string text;
    CxxUnit u;
    if (fs_read(path, &text, kUnitMost) && (text.find("module") != std::string::npos || text.find("import") != std::string::npos)) u = cxx_module_unit(text);
    u.path = path;
    return u;
}

}  // namespace

std::vector<CxxUnit> CxxModulesFeature::units_in(Read& read, const std::string& root, std::stop_token stop) {
    const std::scoped_lock lock(read.mutex);
    if (read.root != root) read.root = root, read.units.clear();
    std::map<std::string, std::pair<u64, CxxUnit>> now;
    std::vector<CxxUnit> units;
    for (const auto& [path, stamp] : arch_paths(root, 20000, [&](const std::string&) { return stop.stop_requested(); })) {
        if (stop.stop_requested()) return {};
        if (!unit_path(path)) continue;
        const auto had = read.units.find(path);
        const auto& [at, kept] = *now.emplace(path, had != read.units.end() && had->second.first == stamp ? std::move(had->second) : std::pair(stamp, unit_of(root + "/" + path))).first;
        if (!kept.second.module.empty() || !kept.second.imports.empty()) units.push_back(kept.second);
    }
    read.units = std::move(now);
    return units;
}

// On another machine each file read is a round trip: grep looks there, and
// only the files that name the module are read.
std::vector<CxxUnit> CxxModulesFeature::units_there(const std::string& root, const std::string& module, std::stop_token stop) {
    std::string name;
    for (const char c : module.substr(0, module.find(':'))) name += c == '.' ? std::string("\\.") : std::string(1, c);
    std::vector<std::string> paths;
    std::string out;
    if (fs_run(root, arch_search_command(kExtensions, "module[[:space:]]+" + name + "([^[:alnum:]_.]|$)"), &out, 60000, stop)) {
        for (size_t at = 0; at < out.size();) {
            const size_t nl = std::min(out.find('\n', at), out.size());
            std::string_view l = std::string_view(out).substr(at, nl - at);
            at = nl + 1;
            if (l.starts_with("./")) paths.emplace_back(l.substr(2));
        }
        std::ranges::sort(paths);
    } else {
        for (const auto& [path, stamp] : arch_paths(root, 20000, [&](const std::string&) { return stop.stop_requested(); }))
            if (unit_path(path)) paths.push_back(path);
    }
    std::vector<CxxUnit> units;
    for (const std::string& p : paths) {
        if (stop.stop_requested()) return {};
        units.push_back(unit_of(root + "/" + p));
    }
    return units;
}

void CxxModulesFeature::look(const std::string& what, bool remote, std::function<std::vector<CxxUnit>(std::stop_token)> look, std::function<void(const std::vector<CxxUnit>&)> then) {
    status_.notify(what);
    auto work = [this, what, look = std::move(look), then = std::move(then), id = ++asked_](std::stop_token stop) -> std::function<void()> {
        std::vector<CxxUnit> units = look(stop);
        if (stop.stop_requested()) return [] {};
        return [this, what, then, id, units = std::move(units)] {
            status_.unnotify(what);
            if (id == asked_) then(units);
        };
    };
    if (!remote || !tasks_.remote_errand(work)) tasks_.job(std::move(work));
}

void CxxModulesFeature::show() {
    const std::string* root = workspace_.open_folder();
    if (!root || is_remote(*root)) return status_.notify("The C++ module graph: a project folder on this machine", 1);
    look("Reading the project's modules\xE2\x80\xA6", false, [read = read_, r = *root](std::stop_token stop) { return units_in(*read, r, stop); },
         [this, r = *root](const std::vector<CxxUnit>& units) { panels_.open_page("C++ modules", cxx_modules_markdown(units, r)); });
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
    const bool remote = is_remote(*root);
    look("Looking for module " + m + "\xE2\x80\xA6", remote,
         [read = read_, r = *root, m, remote](std::stop_token stop) { return remote ? units_there(r, m, stop) : units_in(*read, r, stop); },
         [this, m](const std::vector<CxxUnit>& units) {
             const std::string file = cxx_module_file(units, m);
             if (file.empty()) return status_.notify("No unit in the project declares " + m + " (export module " + m + ";)", 1);
             docs_.open_file(file);
         });
}

}  // namespace blit
