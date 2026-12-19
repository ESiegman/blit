// FuseSoC's cores and Bender's packages (hdlpkg.hpp): "Show the HDL cores
// (FuseSoC, Bender)" puts the project's on a page; "Make a simulation
// configuration from a core…" writes a core's target's files, its
// dependencies' first, as a -f list (.blit/cores/NAME.f) and adds a
// configuration of .blit/sim.json that runs it ("Run the simulation…").
// "Fetch the HDL dependencies" runs bender update, or fusesoc library
// update, in the terminal.
#include <algorithm>
#include <cctype>

#include "apphdlpkg.hpp"
#include "fsio.hpp"
#include "hdlpkg.hpp"
#include "svconfig.hpp"
#include "remote.hpp"

namespace blit {

namespace {

std::vector<HdlCore> cores_in(const std::string& root, std::vector<std::string>* bad) {
    std::vector<std::string> files = files_under(root, {".core", "Bender.yml"}, 6, 2000);
    // (Bender's checkouts, in a hidden folder files_under leaves out.)
    for (const std::string& d : files_under(root + "/.bender/git/checkouts", {"Bender.yml"}, 2, 500)) files.push_back(d);
    std::vector<HdlCore> out;
    for (std::string f : files) {
        if (!f.starts_with("/")) f = root + "/" + f;
        std::string text, why;
        if (!fs_read(f, &text, 4u << 20)) continue;
        HdlCore c;
        const bool bender = f.ends_with("/Bender.yml");
        if (!bender && !text.starts_with("CAPI=2")) continue;  // (another .core: not FuseSoC's)
        if (bender ? bender_read(text, f, &c, &why) : fusesoc_read(text, f, &c, &why)) out.push_back(std::move(c));
        else if (bad) bad->push_back(f.substr(root.size() + 1) + ": " + why);
    }
    return out;
}

std::string safe(std::string s) {
    for (char& c : s)
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '-' && c != '_' && c != '.') c = '_';
    while (s.starts_with('_')) s.erase(0, 1);
    return s;
}

}  // namespace

void HdlPkgFeature::cores_show() {
    const std::string* root = workspace_.open_folder();
    if (!root || is_remote(*root)) return status_.notify("The HDL cores: a project folder on this machine", 1);
    std::vector<std::string> bad;
    const std::vector<HdlCore> cores = cores_in(*root, &bad);
    std::string md = hdl_cores_markdown(cores, *root);
    if (!bad.empty()) {
        md += "## Not read\n\n";
        for (const std::string& b : bad) md += "- " + b + "\n";
    }
    panels_.open_page("HDL cores", md);
}

void HdlPkgFeature::core_sim() {
    const std::string* rootp = workspace_.open_folder();
    if (!rootp || is_remote(*rootp)) return status_.notify("A simulation from a core: a project folder on this machine", 1);
    const std::string root = *rootp;
    const std::vector<HdlCore> cores = cores_in(root, nullptr);
    if (cores.empty()) return status_.notify("No FuseSoC core (.core) or Bender package (Bender.yml) in the project", 1);
    struct Pick {
        size_t core;
        std::string target, toplevel, tool;
    };
    std::vector<Pick> picks;
    std::vector<std::string> items;
    for (size_t i = 0; i < cores.size(); ++i) {
        const HdlCore& c = cores[i];
        if (c.path.find("/.bender/") != std::string::npos) continue;  // (a dependency's checkout)
        if (c.kind == "Bender") {
            picks.push_back({i, "", "", ""});
            items.push_back(c.name + "  \xC2\xB7 Bender, no target");
        }
        for (const HdlTarget& t : c.targets) {
            picks.push_back({i, t.name, t.toplevel, t.tool});
            items.push_back(c.name + "  \xC2\xB7 " + t.name + (t.toplevel.empty() ? "" : "  \xC2\xB7 top " + t.toplevel) + (t.tool.empty() ? "" : "  \xC2\xB7 " + t.tool));
        }
    }
    status_.choose("A simulation configuration from", items, [this, picks, cores, root](int k) {
        if (k < 0 || static_cast<size_t>(k) >= picks.size()) return;
        const Pick& p = picks[static_cast<size_t>(k)];
        const HdlCore& c = cores[p.core];
        std::string tool = sim_tool_canon(p.tool);
        if (tool.empty()) tool = "verilator";
        const HdlFiles f = hdl_core_files(cores, p.core, p.target, tool);
        if (f.files.empty()) return status_.notify(c.name + (p.target.empty() ? "" : " " + p.target) + " has no files", 1);
        const std::string name = safe(c.kind == "FuseSoC" ? c.name.substr(c.name.find_first_not_of(':')) : c.name) + (p.target.empty() ? "" : "-" + p.target);
        std::string why;
        (void)fs_mkdirs(root + "/.blit/cores", &why);  // (what is made in it says if this failed)
        const std::string list = ".blit/cores/" + name + ".f";
        if (!fs_write(root + "/" + list, hdl_flist(f), &why)) return status_.notify("Cannot write " + list + ": " + why, 1);
        SimConfigs cs;
        std::string text;
        if (fs_read(root + "/.blit/sim.json", &text) && !sim_configs_read(text, &cs, &why)) return status_.notify(".blit/sim.json: " + why + " (left as it is)", 1);
        SimConfig sc;
        sc.name = name, sc.tool = tool, sc.top = p.toplevel;
        sc.filelists = {list};
        std::erase_if(cs.configs, [&](const SimConfig& o) { return o.name == name; });
        cs.configs.push_back(sc);
        cs.active = name;
        (void)fs_mkdirs(root + "/.blit", &why);  // (what is made in it says if this failed)
        if (!fs_write(root + "/.blit/sim.json", sim_configs_text(cs), &why)) return status_.notify("Cannot write .blit/sim.json: " + why, 1);
        std::string missing;
        for (const std::string& m : f.missing) missing += (missing.empty() ? "" : ", ") + m;
        status_.notify("Simulation configuration " + name + ": " + std::to_string(f.files.size()) + " files from " + std::to_string(f.cores.size()) + (f.cores.size() == 1 ? " core" : " cores") +
                   (missing.empty() ? std::string(" (\"Run the simulation\xE2\x80\xA6\" runs it)") : std::string()) +
                   (missing.empty() ? std::string() : "; not in the project, so left out: " + missing + " (\"Fetch the HDL dependencies\")"),
               missing.empty() ? 0 : 1);
    });
}

void HdlPkgFeature::deps_fetch() {
    const std::string* root = workspace_.open_folder();
    if (!root || is_remote(*root)) return status_.notify("Fetching the HDL dependencies: a project folder on this machine", 1);
    const bool bender = fs_kind(*root + "/Bender.yml") == 1;
    const std::string cmd = bender ? "command -v bender >/dev/null 2>&1 || { echo 'bender is not installed (https://github.com/pulp-platform/bender)' >&2; exit 127; }; bender update && bender checkout"
                                   : "command -v fusesoc >/dev/null 2>&1 || { echo 'fusesoc is not installed (pip install fusesoc)' >&2; exit 127; }; fusesoc library update";
    tasks_.run_command(*root, cmd, bender ? "bender update" : "fusesoc library update");
}

}  // namespace blit
