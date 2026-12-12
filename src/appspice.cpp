// "Run the SPICE netlist (ngspice)" (spice.hpp): the netlist in front run by
// ngspice in batch, its raw file written as text; a transient analysis
// opened in the wave tab (its voltages and currents as plots), and a page:
// the operating point, an AC sweep's -3 dB points, each signal's range.
#include "app.hpp"
#include "fsio.hpp"
#include "spice.hpp"

namespace blit {

void App::spice_run() {
    if (!pane_ || !pane_->doc || pane_->doc->ed.path.empty()) return notify("SPICE: a netlist (.cir, .sp, .spice, .net) in front", 1);
    const std::string path = full_path(pane_->doc->ed.path);
    if (!spice_path(path)) return notify("SPICE: a netlist (.cir, .sp, .spice, .net) in front", 1);
    if (is_remote(path)) return notify("SPICE netlists are run here, on this machine's files", 1);
    if (pane_->doc->ed.modified() && !save()) return;
    const std::string name = path.substr(path.rfind('/') + 1), stem = name.substr(0, name.rfind('.'));
    const std::string dir = cache_dir() + "/spice/" + std::to_string(std::hash<std::string>{}(path));
    std::string why;
    const std::string raw = dir + "/" + stem + ".raw", vcd = dir + "/" + stem + ".vcd";
    if (!fs_mkdirs(dir, &why) || !fs_write(raw, "", &why)) return notify("SPICE: cannot write " + raw + ": " + why, 1);
    // (ASCII: the raw file read here; -b: batch, its analyses run and written to -r's file.)
    const u64 term = build_command(parent_of(path), "SPICE_ASCIIRAWFILE=1 ngspice -b -r " + sh_word(raw) + " " + sh_word(name), "SPICE: " + name);
    ended_then_[term] = [this, path, name, raw, vcd](int status) {
        std::string text;
        fs_read(raw, &text, 256u << 20);
        if (text.empty()) {
            if (status == 127) return notify("ngspice is not installed (apt install ngspice, brew install ngspice)", 1);
            return notify("ngspice wrote no results" + (status ? " (status " + std::to_string(status) + "): its terminal says why" : std::string(": does the netlist have an analysis (.tran, .ac, .dc, .op) outside a .control block?")), 1);
        }
        const std::vector<SpicePlot> plots = spice_raw(text);
        docs_open("SPICE: " + name, spice_markdown(plots, name));
        for (const SpicePlot& p : plots) {
            const std::string v = spice_vcd(p);
            if (v.empty()) continue;
            std::string err;
            if (!fs_write(vcd, v, &err)) return notify("Cannot write " + vcd + ": " + err, 1);
            wave_open(vcd);
            break;
        }
        if (status) notify("ngspice ended with status " + std::to_string(status) + ": its terminal says why", 1);
    };
}

}  // namespace blit
