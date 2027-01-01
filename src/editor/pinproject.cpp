#include "pinproject.hpp"

#include <algorithm>
#include <set>

#include "fsio.hpp"
#include "ioc.hpp"
#include "pins.hpp"
#include "simrun.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u64 kMostText = 16u << 20, kMostSource = 1u << 20;
constexpr size_t kMostSources = 3000;

bool ioc_name(std::string_view p) { return p.ends_with(".ioc"); }
bool constraints_or_core(std::string_view p) { return pins_constraint_file(p) || pins_core_file(p); }

// The devicetree that is meant without asking: the one chosen, else a
// build's, else the only one.
std::optional<DtSource> tree_of(const PinAsk& ask, std::stop_token stop, std::vector<std::string>* notes) {
    if (ask.tree) return ask.tree;
    std::string why;
    const std::vector<DtSource> found = dt_sources({ask.root, ask.front}, stop, &why);
    if (found.empty() || found.front().overlay) return std::nullopt;
    if (found.size() == 1 || found.front().kind == "Zephyr build") return found.front();
    notes->push_back(std::to_string(found.size()) + " devicetrees are here: \"Show the devicetree's pins\" chooses the one this list takes its names from");
    return std::nullopt;
}

}  // namespace

std::vector<std::string> pin_files(const std::string& root, bool (*want)(std::string_view)) {
    std::vector<std::string> out;
    for (const SimDump& f : files_written_here(root, 0, want)) out.push_back(root + "/" + f.path);
    std::ranges::sort(out);
    return out;
}

std::vector<FwPin> pin_firmware(const std::string& root, const PinReadFile& read, std::stop_token stop) {
    std::vector<std::pair<std::string, std::string>> files;
    for (const std::string& f : pin_files(root, fw_source_name)) {
        if (files.size() == kMostSources || stop.stop_requested()) break;
        std::string text;
        if (read(f, &text) && text.size() <= kMostSource) files.emplace_back(f, std::move(text));
    }
    return fw_pins(files);
}

std::string pin_ioc_file(const std::string& root, const std::string& front) {
    if (ioc_name(front)) return front;
    if (root.empty()) return {};
    std::vector<std::string> found = pin_files(root, ioc_name);
    // (The folder's own before one in a folder of it.)
    std::ranges::stable_sort(found, {}, [](const std::string& f) { return std::ranges::count(f, '/'); });
    return found.empty() ? std::string() : found.front();
}

bool PinProject::made_of(std::string_view path) const {
    if (path == ioc || ioc_name(path) || fw_source_name(path) || pins_constraint_file(path) || path.ends_with("/.blit/pins.json")) return true;
    if (tree && std::ranges::find(tree->tree.tree.files, path) != tree->tree.tree.files.end()) return true;
    return std::ranges::any_of(std::initializer_list<std::string_view>{".dts", ".dtsi", ".dtso", ".overlay"}, [&](std::string_view e) { return path.ends_with(e); });
}

PinProject pin_project(const PinAsk& ask, std::stop_token stop) {
    PinProject p;
    const PinReadFile read = [](const std::string& f, std::string* text) { return fs_read(f, text, kMostText); };
    const auto named = [](const std::string& f) { return std::string(path_base(f)); };

    p.ioc = pin_ioc_file(ask.root, ask.front);
    if (!p.ioc.empty()) {
        Ioc ioc;
        std::string text, why;
        if (!read(p.ioc, &text)) why = "it cannot be read";
        else if (ioc.read(text, &why)) pins_of_ioc(&p.list, ioc, p.ioc), p.from.push_back(named(p.ioc));
        if (!why.empty()) p.notes.push_back(named(p.ioc) + ": " + why), p.ioc.clear();
    }
    if (const std::optional<DtSource> s = tree_of(ask, stop, &p.notes)) {
        auto t = std::make_shared<DtPinsLoaded>(dt_load_pins(*s, ask.root, stop));
        if (!t->tree.ok) p.notes.push_back(s->name + ": " + t->tree.why + (t->tree.missing.empty() ? "" : " (" + t->tree.missing + " is not installed)"));
        else pins_of_devicetree(&p.list, t->tree.tree, t->pins), p.from.push_back(s->name);
        if (!t->rules_why.empty()) p.notes.push_back(".blit/pins.json: " + t->rules_why);
        p.tree = std::move(t), p.source = *s;
    }
    if (ask.root.empty()) return p;
    const std::vector<FwPin> names = pin_firmware(ask.root, read, stop);
    std::set<std::string> sources;
    for (const FwPin& f : names) sources.insert(f.file);
    pins_of_firmware(&p.list, names);
    if (!sources.empty()) p.from.push_back(sources.size() == 1 ? named(*sources.begin()) : std::to_string(sources.size()) + " source files");

    std::vector<std::string> cores, files;
    for (std::string& f : pin_files(ask.root, constraints_or_core)) (pins_core_file(f) ? cores : files).push_back(std::move(f));
    std::vector<PinSetting> settings;
    for (const std::string& f : pins_project_files(std::move(files), cores)) {
        std::string text;
        if (!read(f, &text)) continue;
        std::vector<PinSetting> s = pins_read(f, text);
        if (std::ranges::any_of(s, [](const PinSetting& x) { return x.prop == "pin"; })) p.from.push_back(named(f));
        settings.insert(settings.end(), std::make_move_iterator(s.begin()), std::make_move_iterator(s.end()));
    }
    pins_of_constraints(&p.list, settings);
    p.list.sort();
    return p;
}

}  // namespace blit
