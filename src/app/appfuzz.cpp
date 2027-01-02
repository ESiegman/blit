// "Fuzz the design with coverage (Verilator)…" (rtlfuzz.hpp): a module
// chosen, its harness written in the project's state folder, built and run
// for the time asked as a simulation task (its coverage in the sources'
// gutters, a failing input's waves opened, as any Verilator run's are),
// and, as it ends, its coverage over time plotted.
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "appfuzz.hpp"
#include "build.hpp"
#include "doc.hpp"
#include "filelist.hpp"
#include "fsio.hpp"
#include "hdlindex.hpp"
#include "libfuzz.hpp"
#include "lsp.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "rtlfuzz.hpp"
#include "rtlwidth.hpp"
#include "tabletabs.hpp"

namespace blit {

namespace {

// The last fuzzing run's folder and module, for when it ends.
struct FuzzLast {
    std::string dir, top;
};
FuzzLast& fuzz_last() {
    static FuzzLast f;
    return f;
}

}  // namespace

void FuzzFeature::hdl_fuzz() {
    if (hdl_tools_.hdl_wait_far([this] { hdl_fuzz(); })) return;
    const std::shared_ptr<const HdlIndex> ix = hdl_tools_.hdl_index_now();
    if (!ix || ix->modules.empty()) return status_.notify("No Verilog modules found: no file list (files.f) in the working folder, and none beside the file in front", 1);
    if (Lsp::find_program("verilator").empty()) return status_.notify("Fuzzing builds the design with Verilator: " + not_installed("verilator", ""), 1);
    // The modules with inputs: the one the cursor is in first, then the tops, then the rest.
    std::string here;
    if (const Doc* d = docs_.front_doc(); d && !d->ed.path.empty()) {
        const std::string f = full_path(d->ed.path);
        const u32 line = static_cast<u32>(d->ed.buf.line_of(d->ed.cursor()) + 1);
        u32 best = 0;
        for (const auto& [name, m] : ix->modules)
            if (m.at.file == f && m.at.line <= line && m.at.line >= best) best = m.at.line, here = name;
    }
    std::vector<std::string> names;
    auto add = [&](const std::string& n) {
        const auto it = ix->modules.find(n);
        if (it == ix->modules.end() || std::ranges::find(names, n) != names.end()) return;
        if (std::ranges::none_of(it->second.ports, [](const HdlPort& p) { return p.dir == "input"; })) return;
        names.push_back(n);
    };
    if (!here.empty()) add(here);
    for (const std::string& t : ix->tops) add(t);
    for (const auto& [name, m] : ix->modules) add(name);
    if (names.empty()) return status_.notify("No module with inputs to fuzz", 1);
    status_.choose("Fuzz which module", names, [this, names](int i) {
        if (i < 0 || static_cast<size_t>(i) >= names.size()) return;
        const std::string top = names[static_cast<size_t>(i)];
        // (A name escaped in the source, \\a+b, is no file's name, nor Verilator's for its class.)
        if (!std::ranges::all_of(top, [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }))
            return status_.notify("Fuzzing: " + top + " is not a plain name (letters, digits and _). Fuzz a module around it", 1);
        hdl_fuzz_ask(top, "60");
    });
}

void FuzzFeature::hdl_fuzz_ask(const std::string& top, const std::string& start) {
    status_.ask("Fuzz " + top + " for how many seconds", start, [this, top](const std::string& typed) -> std::string {
        if (typed.empty()) return {};
        double secs = 0;
        if (fuzz_seconds(typed, &secs) && secs > 0) return hdl_fuzz_run(top, secs), std::string();
        return "Not a time to fuzz for: " + typed + " (seconds, or with a unit: 90, 10 min, 2 h)";
    });
}

void FuzzFeature::hdl_fuzz_run(const std::string& top, double seconds) {
    const std::shared_ptr<const HdlIndex> ix = hdl_tools_.hdl_index_now();
    if (!ix) return;
    const auto it = ix->modules.find(top);
    if (it == ix->modules.end()) return status_.notify("No module " + top, 1);
    const HdlModule& m = it->second;
    const std::string* rootp = workspace_.open_folder();
    const std::string root = rootp ? *rootp : parent_of(m.at.file);
    if (is_remote(root)) return status_.notify("Fuzzing runs on this machine: the project is on another", 1);
    // Its sources: the project's file list, else the Verilog beside it (and in rtl, src, hdl).
    std::vector<std::string> files, incdirs, defines;
    if (const std::shared_ptr<const FileList> fl = hdl_tools_.hdl_project_list(); fl && !fl->files.empty()) {
        files = fl->files, incdirs = fl->incdirs, defines = fl->defines;
    } else {
        std::vector<std::string> dirs = {parent_of(m.at.file)};
        for (const char* sub : {"rtl", "src", "hdl"}) dirs.push_back(root + "/" + sub);
        for (size_t k = 0; k < dirs.size(); ++k) {
            if (std::find(dirs.begin(), dirs.begin() + static_cast<std::ptrdiff_t>(k), dirs[k]) != dirs.begin() + static_cast<std::ptrdiff_t>(k)) continue;
            for (const FsEntry& e : fs_list(dirs[k]))
                if (!e.dir && (e.name.ends_with(".sv") || e.name.ends_with(".v"))) files.push_back(dirs[k] + "/" + e.name);
        }
    }
    if (files.empty()) files.push_back(m.at.file);
    // Its inputs: clocks, a reset, and the rest driven from the bytes.
    std::vector<std::pair<std::string, int>> inputs;
    for (const HdlPort& p : m.ports) {
        if (p.dir != "input") continue;
        const std::optional<u32> bits = hdl_port_bits(m, p);
        inputs.emplace_back(p.name, bits ? static_cast<int>(*bits) : -1);
    }
    const FuzzPlan plan = fuzz_plan(top, inputs);
    if (plan.inputs.empty())
        return status_.notify("Nothing to fuzz in " + top + ": " + (plan.skipped.empty() ? "its only inputs are clocks and a reset" : "blit cannot tell how many bits " + plan.skipped[0] + " has" + (plan.skipped.size() > 1 ? " (nor " + std::to_string(plan.skipped.size() - 1) + " more)" : "")), 1);
    std::string text;
    std::vector<u64> constants;
    for (const std::string& f : files)
        if (fs_read(f, &text)) {
            for (const u64 v : fuzz_constants(text))
                if (std::ranges::find(constants, v) == constants.end() && constants.size() < 256) constants.push_back(v);
        }
    std::string err;
    const std::string dir = project_state(root, "hdl") + "/fuzz-" + top;
    (void)fs_mkdirs(dir, &err);  // (what is made in it says if this failed)
    if (!fs_write(dir + "/fuzz.cpp", fuzz_harness(plan, constants), &err)) return status_.notify("Could not write " + dir + "/fuzz.cpp: " + err, 1);
    std::string srcs, incs;
    for (const std::string& f : files) srcs += " " + sh_word(f);
    for (const std::string& i : incdirs) incs += " -I" + sh_word(i);
    for (const std::string& d : defines) incs += " -D" + sh_word(d);
    char secs[32];
    std::snprintf(secs, sizeof secs, "%g", seconds);
    const std::string cmd = "rm -f coverage.dat coverage.csv crash-*.bin crash-*.vcd && verilator --cc --exe --build -j 0 -O2 --coverage-line --assert --trace -Wno-fatal -Wno-MULTITOP --top-module " +
                            sh_word(top) + " --Mdir obj_dir" + incs + srcs + " fuzz.cpp -o fuzz && ./obj_dir/fuzz " + secs;
    BuildTask t;
    t.name = "Fuzz " + top;
    t.cmd = cmd;
    t.kind = "simulation";
    fuzz_last() = {dir, top};
    std::string said = "Fuzzing " + top + " for " + std::string(secs) + " s: " + std::to_string(plan.inputs.size()) + (plan.inputs.size() == 1 ? " input" : " inputs") + " driven";
    if (!plan.clocks.empty()) said += ", clocked by " + plan.clocks[0];
    if (!plan.reset.empty()) said += ", reset by " + plan.reset;
    if (!plan.skipped.empty()) said += " (" + std::to_string(plan.skipped.size()) + " of a type it cannot size left 0)";
    status_.notify(said);
    build_.run_task(dir, cmd, t);
}

// A run ended: a fuzzing run's coverage over time opened, plotted.
void FuzzFeature::ended(const std::string& dir, const std::string& name, int status) {
    const FuzzLast& f = fuzz_last();
    if (f.dir.empty() || dir != f.dir || name != "Fuzz " + f.top) return;
    std::string csv;
    if (!fs_read(dir + "/coverage.csv", &csv)) return;  // (it did not build, or did not run)
    // (Its last row: the coverage at the end.)
    std::string last = csv;
    while (!last.empty() && last.back() == '\n') last.pop_back();
    last = last.substr(last.rfind('\n') + 1);
    unsigned long long runs = 0, cov = 0, pts = 0;
    double secs = 0;
    std::sscanf(last.c_str(), "%lf,%llu,%llu,%llu", &secs, &runs, &cov, &pts);
    if (!docs_.open_file((dir + "/coverage.csv").c_str())) return;
    if (docs_.front_doc() && docs_.front_doc()->table) TableTabs::plot_when_read(*docs_.front_doc()->table, 0, {2});
    status_.notify(f.top + ": " + std::to_string(cov) + " of " + std::to_string(pts) + " branches reached in " + std::to_string(runs) + " runs" + (status == 1 ? "; an assertion failed (the shortest input that fails it, in the waves)" : ""));
}

}  // namespace blit
