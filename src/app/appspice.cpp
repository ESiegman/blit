// "Run the SPICE netlist (ngspice)" (spice.hpp): the netlist in front run by
// ngspice in batch, its raw file written as text; a transient analysis
// opened in the wave tab (its voltages and currents as plots), and a page:
// the operating point, an AC sweep's -3 dB points, each signal's range.
#include "appspice.hpp"
#include "fsio.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "spice.hpp"

#include <cerrno>
#include <cstdio>

namespace blit {

void SpiceFeature::run() {
    const std::string path = docs_.front_path();
    if (path.empty() || !spice_path(path)) return status_.notify("SPICE: a netlist (.cir, .sp, .spice, .net) in front", 1);
    if (is_remote(path)) return status_.notify("SPICE netlists are run here, on this machine's files", 1);
    if (!docs_.front_save()) return;
    const std::string name = path.substr(path.rfind('/') + 1), stem = name.substr(0, name.rfind('.'));
    const std::string dir = cache_dir() + "/spice/" + std::to_string(std::hash<std::string>{}(path));
    std::string why;
    const std::string raw = dir + "/" + stem + ".raw", vcd = dir + "/" + stem + ".vcd";
    if (!fs_mkdirs(dir, &why) || !fs_write(raw, "", &why)) return status_.notify("SPICE: cannot write " + raw + ": " + why, 1);
    // (ASCII: the raw file read here; -b: batch, its analyses run and written to -r's file.)
    tasks_.run_command(parent_of(path), "SPICE_ASCIIRAWFILE=1 ngspice -b -r " + sh_word(raw) + " " + sh_word(name), "SPICE: " + name, [this, name, raw, vcd](int status) {
        // (Read and drawn up on a worker: a long transient's file is hundreds
        // of megabytes. Only the last run's is shown.)
        const u64 run = ++runs_[raw];
        tasks_.job([this, name, raw, vcd, status, run](std::stop_token stop) -> std::function<void()> {
            constexpr u64 kMost = 256u << 20;
            std::string text;
            fs_read(raw, &text, kMost + 1);
            const bool more = text.size() > kMost;
            if (more) text.resize(kMost);
            const bool empty = text.empty();
            const std::vector<SpicePlot> plots = spice_raw(text);
            std::string{}.swap(text);
            std::string page, cut, waves, no;
            if (!empty) page = spice_markdown(plots, name);
            for (const SpicePlot& p : plots) {
                if (cut.empty() && p.cut) cut = p.name + ", " + spice_cut_words(p);
                if (stop.stop_requested() || !waves.empty()) continue;
                const std::string v = spice_vcd(p);
                // (A name of its own for each run: another may be writing the last one's.)
                if (!v.empty() && fs_write(waves = vcd + "." + std::to_string(run), v, &no)) no.clear();
            }
            if (more) cut = "its first 256 MB are read" + (cut.empty() ? std::string() : ": " + cut);
            return [this, name, raw, vcd, status, run, empty, page = std::move(page), cut = std::move(cut), waves = std::move(waves), no = std::move(no)] {
                if (runs_[raw] != run) return (void)std::remove(waves.c_str());
                if (empty) {
                    if (status == 127) return status_.notify("ngspice is not installed (apt install ngspice, brew install ngspice)", 1);
                    return status_.notify("ngspice wrote no results" + (status ? " (status " + std::to_string(status) + "): its terminal says why" : std::string(": does the netlist have an analysis (.tran, .ac, .dc, .op) outside a .control block?")), 1);
                }
                panels_.open_page("SPICE: " + name, page);
                if (!waves.empty()) {
                    if (!no.empty() || std::rename(waves.c_str(), vcd.c_str()) != 0) return status_.notify("Cannot write " + vcd + ": " + (no.empty() ? errno_text(errno) : no), 1);
                    panels_.open_waves(vcd);
                }
                std::string said = status ? "ngspice ended with status " + std::to_string(status) + ": its terminal says why" : std::string();
                if (!cut.empty()) said += (said.empty() ? "ngspice's results are cut off (" : " (its results are cut off: ") + cut + ")";
                if (!said.empty()) status_.notify(said, 1);
            };
        });
    });
}

}  // namespace blit
