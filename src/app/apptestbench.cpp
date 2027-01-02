// Testbenches written from a module's ports (tbgen.hpp) and from the waves
// (tbreplay.hpp), put where they run as they are:
//   - cocotb's in cocotb_MODULE/ in the project, a Makefile and a test the
//     Tests tab lists and runs;
//   - UVM's in tb/MODULE_uvm/, with a file list of its own and a simulation
//     configuration (.blit/sim.json) that "Run the simulation…" runs;
//   - a replay of the stretch chosen in the wave tab in MODULE_replay_tb,
//     its steps in a file beside it, which "Run this testbench" runs.
// Nothing written by hand is written over: a testbench that is there is
// opened, and a replay takes the next number.
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "apptestbench.hpp"
#include "doc.hpp"
#include "filelist.hpp"
#include "fsio.hpp"
#include "hdlindex.hpp"
#include "lsp.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "svconfig.hpp"
#include "tbgen.hpp"
#include "tbreplay.hpp"
#include "wave.hpp"
#include "wavetabs.hpp"

namespace blit {

namespace {

constexpr u64 kMostSteps = 2'000'000;  // (a replay's: past it, it begins at a reset)

std::string leaf(const std::string& path) { return std::string(path_base(path)); }

std::string relative_to(const std::string& path, const std::string& dir) {
    const std::string r = std::filesystem::path(path).lexically_relative(dir).generic_string();
    return r.empty() ? path : r;
}

// A simulator chosen that is not installed, said ("": it is; `bin`: the folder a configuration has it in).
std::string not_here(const std::string& tool, const std::string& bin) {
    const std::string program(sim_tool_program(tool));
    return bin.empty() && Lsp::find_program(program).empty() ? std::string(sim_tool_name(tool)) + "'s " + not_installed(program, "") : std::string();
}

bool vhdl_file(const std::string& f) { return f.ends_with(".vhd") || f.ends_with(".vhdl"); }

}  // namespace

std::string tb_folder(const std::string* root, const std::string& source) {
    const std::string src_dir = parent_of(source);
    if (root && !is_remote(*root) && fs_kind(*root + "/tb") == 2) return *root + "/tb";
    if (fs_kind(parent_of(src_dir) + "/tb") == 2) return parent_of(src_dir) + "/tb";
    return src_dir;
}

std::string tb_listed(HdlAccess& hdl_tools, const std::string& path, const std::string& name) {
    std::string list, text, err;
    hdl_tools.hdl_project_list(&list);
    if (list.empty()) return {};
    // (All of it, as all of it is written back.)
    if (!fs_read_whole(list, &text, &err, 64u << 20, {})) return "Not added to " + list + ": " + err;
    if (text.find(name) != std::string::npos) return {};
    const std::string dir = parent_of(list);
    if (!text.empty() && !text.ends_with('\n')) text += '\n';
    text += (path.starts_with(dir + "/") ? path.substr(dir.size() + 1) : path) + "\n";
    return fs_write(list, text, &err) ? std::string() : "Not added to " + list + ": " + err;
}

// What a module's testbench is compiled with: the sources it needs, in order.
struct TestbenchFeature::Design {
    std::string root;
    TbPlan plan;
    std::vector<std::string> sources, incdirs, defines;
};

TestbenchFeature::Design TestbenchFeature::design_of(const HdlModule& m) {
    Design d;
    const std::string* root = workspace_.open_folder();
    d.root = root ? *root : parent_of(m.at.file);
    std::string text;
    hdl_tools_.hdl_text(m.at.file, &text);
    d.plan = tb_plan(m, text, *hdl_tools_.hdl_index_now());
    // The project's file list, else the sources beside the module's and in rtl/, src/ and hdl/.
    std::vector<std::string> files;
    const std::shared_ptr<const FileList> fl = hdl_tools_.hdl_project_list();
    const bool listed = fl && !fl->files.empty();
    if (listed) {
        files = fl->files, d.incdirs = fl->incdirs, d.defines = fl->defines;
    } else {
        std::vector<std::string> dirs = {parent_of(m.at.file)};
        for (const char* sub : {"/rtl", "/src", "/hdl"})
            if (std::ranges::find(dirs, d.root + sub) == dirs.end()) dirs.push_back(d.root + sub);
        for (const std::string& dir : dirs)
            for (const FsEntry& e : fs_list(dir))
                if (!e.dir && (e.name.ends_with(".sv") || e.name.ends_with(".v") || vhdl_file(e.name))) files.push_back(dir + "/" + e.name);
    }
    if (std::ranges::find(files, m.at.file) == files.end()) files.push_back(m.at.file);
    std::vector<TbSource> all;
    for (const std::string& f : files) {
        TbSource s;
        s.path = f;
        if (hdl_tools_.hdl_text(f, &s.text)) all.push_back(std::move(s));
    }
    d.sources = tb_sources(all, listed, m.name);
    if (!listed)  // (a header beside a source is found)
        for (const TbSource& s : all)
            if (const std::string dir = parent_of(s.path); s.text.find("`include") != std::string::npos && std::ranges::find(d.sources, s.path) != d.sources.end() &&
                                                           std::ranges::find(d.incdirs, dir) == d.incdirs.end())
                d.incdirs.push_back(dir);
    return d;
}

// The design's modules with ports to choose from, the one the cursor is in first.
void TestbenchFeature::choose_module(const std::string& what, bool vhdl, std::function<void(const HdlModule&)> then) {
    if (const std::string* root = workspace_.open_folder(); root && is_remote(*root)) return status_.notify(what + " is written for a project on this machine: this one is on another", 1);
    if (hdl_tools_.hdl_wait_far([this, what, vhdl, then] { choose_module(what, vhdl, then); })) return;
    const std::shared_ptr<const HdlIndex> ix = hdl_tools_.hdl_index_now();
    if (!ix || ix->modules.empty())
        return status_.notify(std::string("No Verilog ") + (vhdl ? "or VHDL " : "") + "modules found: no file list (files.f) in the working folder, and none beside the file in front", 1);
    std::string here;
    if (const Doc* d = docs_.front_doc(); d && !d->ed.path.empty()) {
        const std::string f = full_path(d->ed.path);
        const u64 line = d->ed.buf.line_of(d->ed.cursor()) + 1;
        u32 best = 0;
        for (const auto& [name, m] : ix->modules)
            if (m.at.file == f && m.at.line <= line && m.at.line >= best && !m.ports.empty()) best = m.at.line, here = name;
    }
    std::vector<std::string> names, items;
    auto add = [&](const std::string& name, const HdlModule& m) {
        if (m.ports.empty() || (m.vhdl && !vhdl)) return;
        std::string ports;
        for (const HdlPort& p : m.ports) ports += (ports.empty() ? "" : ", ") + p.name;
        names.push_back(name);
        items.push_back(name + "  (" + ports + ")");
    };
    if (!here.empty()) add(here, ix->modules.at(here));
    for (const auto& [name, m] : ix->modules)
        if (name != here) add(name, m);
    if (names.empty()) return status_.notify(vhdl ? "The design's modules all have no ports" : "No Verilog module with ports: UVM's testbenches are SystemVerilog's, for Verilog modules", 1);
    status_.choose(what + " for", std::move(items), [names, ix, then = std::move(then)](int i) {
        if (i < 0 || static_cast<size_t>(i) >= names.size()) return;
        then(ix->modules.at(names[static_cast<size_t>(i)]));
    });
}

// ---------------------------------------------------------------- cocotb

void TestbenchFeature::cocotb() {
    choose_module("Write a cocotb testbench", true, [this](const HdlModule& m) { write_cocotb(m); });
}

// A testbench's files: one of them that is there already is asked about.
bool TestbenchFeature::write_all(const std::string& what, const std::string& folder, const std::vector<TbFile>& files) {
    std::vector<FileWrite> writes;
    for (const TbFile& f : files) {
        writes.emplace_back(folder + "/" + f.name, std::string(), FileWrite::kChanged);
        writes.back().text = f.text, writes.back().folder = true;
    }
    std::string why;
    const WriteAccess::Wrote wrote = writes_.write_files(what, std::move(writes), &why);
    if (wrote == WriteAccess::kFailed) status_.notify("Not written: " + why, 1);
    return wrote == WriteAccess::kWrote || wrote == WriteAccess::kSame;
}

void TestbenchFeature::write_cocotb(const HdlModule& m) {
    const Design d = design_of(m);
    if (!d.plan.interface.empty()) return status_.notify(m.name + "'s port " + d.plan.interface + " is an interface, which cocotb cannot drive by its bits", 1);
    const std::string folder = d.root + "/cocotb_" + m.name, test = folder + "/test_" + m.name + ".py";
    if (fs_kind(test) == 1) {
        docs_.open_file(test, true);
        return status_.notify(relative_to(test, d.root) + " is there already: opened");
    }
    // The simulator: the one the settings name, the project's own, else one installed that reads the module's language.
    const std::vector<std::string> able = m.vhdl ? std::vector<std::string>{"ghdl", "nvc", "questa"} : std::vector<std::string>{"icarus", "verilator", "questa", "xcelium", "vcs"};
    auto runs = [&](const std::string& s) { return std::ranges::find(able, s) != able.end(); };
    TbCocotb with;
    if (const std::string s = sim_tool_canon(workspace_.config().hdl_simulator); runs(s)) with.sim = s;
    if (with.sim.empty())
        if (const SimConfigs* cs = hdl_tools_.sim_configs(d.root))
            if (const SimConfig* c = sim_config_find(*cs); c && runs(c->tool)) with.sim = c->tool;
    bool found = !with.sim.empty();
    for (const std::string& s : able)
        if (!found && !Lsp::find_program(std::string(sim_tool_program(s))).empty()) with.sim = s, found = true;
    if (!found) with.sim = able[0];
    for (const std::string& f : d.sources) with.sources.push_back(relative_to(f, folder));
    for (const std::string& f : d.incdirs) with.incdirs.push_back(relative_to(f, folder));
    with.defines = d.defines;
    if (!write_all("the cocotb testbench", folder, tb_cocotb(d.plan, with))) return;
    docs_.open_file(test, true);
    // (cocotb where the project's Python has it: cocotb-config is beside that one.)
    python_.python_exe_when(d.root, [this, found, sim = with.sim, written = relative_to(test, d.root)](const std::string& python) {
        std::string missing;
        if (Lsp::find_program("cocotb-config").empty() && (python.empty() || fs_kind(parent_of(python) + "/cocotb-config") != 1)) missing = python_not_installed("cocotb", python, "");
        if (!found) missing += (missing.empty() ? "" : "; ") + std::string("no simulator cocotb drives was found: the Makefile says ") + sim;
        else if (const std::string no = not_here(sim, {}); !no.empty()) missing += (missing.empty() ? "" : "; ") + no;
        status_.notify("Written: " + written + ", for " + std::string(sim_tool_name(sim)) + (missing.empty() ? ". The Tests tab runs it" : ". " + missing), missing.empty() ? 0 : 1);
    });
}

// ---------------------------------------------------------------- UVM

void TestbenchFeature::uvm() {
    choose_module("Write a UVM testbench", false, [this](const HdlModule& m) { write_uvm(m); });
}

void TestbenchFeature::write_uvm(const HdlModule& m) {
    const Design d = design_of(m);
    if (!d.plan.interface.empty()) return status_.notify(m.name + "'s port " + d.plan.interface + " is an interface, which a testbench cannot drive by its bits", 1);
    const std::string name = m.name + "_uvm", folder = d.root + "/tb/" + name, pkg = folder + "/" + name + "_pkg.sv";
    if (fs_kind(pkg) == 1) {
        docs_.open_file(pkg, true);
        return status_.notify(relative_to(pkg, d.root) + " is there already: opened");
    }
    // The configurations there are, and the simulator: the active one's, else one installed that runs UVM.
    SimConfigs cs;
    std::string text, why;
    const std::string sim_json = d.root + "/.blit/sim.json";
    if (fs_read(sim_json, &text) && !sim_configs_read(text, &cs, &why)) return status_.notify(".blit/sim.json: " + why + " (left as it is)", 1);
    const SimConfig* active = sim_config_find(cs);
    std::string tool = active && tb_uvm_tool(active->tool) ? active->tool : std::string();
    const std::string bin = tool.empty() ? std::string() : active->bin;
    bool found = !tool.empty();
    for (const char* t : {"questa", "xcelium", "vcs", "xsim", "verilator"})
        if (!found && !Lsp::find_program(std::string(sim_tool_program(t))).empty()) tool = t, found = true;
    if (!found) tool = "verilator";
    const TbUvmTool& with = *tb_uvm_tool(tool);

    std::string err;
    if (!fs_mkdirs(d.root + "/.blit", &err)) return status_.notify("Could not make " + d.root + "/.blit: " + err, 1);
    // Its file list: the library where the simulator has none of its own, the design and the testbench.
    // (Its paths from the project's folder, as a configuration's are.)
    std::string list = "# " + m.name + "'s UVM testbench (written by blit): the design's sources it needs, then its own.\n# The paths are from the project's folder, where it is run.\n";
    for (const std::string& l : with.list) list += l + "\n";
    for (const std::string& i : d.incdirs) list += "+incdir+" + relative_to(i, d.root) + "\n";
    for (const std::string& def : d.defines) list += "+define+" + def + "\n";
    for (const std::string& f : d.sources)
        if (!vhdl_file(f)) list += relative_to(f, d.root) + "\n";
    std::vector<TbFile> files = tb_uvm(d.plan);
    for (const TbFile& f : files) list += "tb/" + name + "/" + f.name + "\n";
    files.push_back({name + ".f", list});
    if (!write_all("the UVM testbench", folder, files)) return;

    // Its configuration, chosen; the file list the project had, one to go back to.
    if (std::string own; cs.configs.empty() && hdl_tools_.hdl_project_list(&own) && !own.empty()) {
        SimConfig c;
        c.name = "design", c.tool = tool, c.filelists = {relative_to(own, d.root)};
        if (parent_of(own) != d.root) {  // (one whose paths are from its own folder)
            c.filelists = {".blit/design.f"};
            if (!fs_write(d.root + "/.blit/design.f", "-F " + relative_to(own, d.root) + "\n", &err)) return status_.notify("Could not write .blit/design.f: " + err, 1);
        }
        cs.configs.push_back(std::move(c));
    }
    SimConfig c;
    c.name = name, c.tool = tool, c.top = name + "_tb";
    c.filelists = {"tb/" + name + "/" + name + ".f"};
    c.options = with.options, c.run_options = with.run_options;
    if (!bin.empty()) c.bin = bin;
    std::erase_if(cs.configs, [&](const SimConfig& o) { return o.name == name; });
    cs.configs.push_back(std::move(c));
    cs.active = name;
    if (!fs_write(sim_json, sim_configs_text(cs), &err)) return status_.notify("Could not write .blit/sim.json: " + err, 1);
    docs_.open_file(pkg, true);
    std::string missing;
    if (!found) missing = "no simulator that runs UVM was found (Questa, Xcelium, VCS, xsim, Verilator): the configuration says Verilator";
    else missing = not_here(tool, bin);
    if (!with.list.empty() && (!std::getenv("UVM_HOME") || fs_kind(std::string(std::getenv("UVM_HOME")) + "/src/uvm_pkg.sv") != 1))
        missing += (missing.empty() ? "" : "; ") + std::string(sim_tool_name(tool)) + " comes without UVM: UVM_HOME must name a folder with its src/uvm_pkg.sv";
    status_.notify("Written: tb/" + name + "/, and the simulation configuration " + name + ", chosen now" + (missing.empty() ? " (\"Run the simulation\xE2\x80\xA6\" runs it)" : ". " + missing), missing.empty() ? 0 : 1);
}

// ---------------------------------------------------------------- a replay of the waves

void TestbenchFeature::replay() {
    WaveView* v = hdl_tools_.wave_in_use(nullptr);
    if (!v) return status_.notify("No wave tab open: a replay is of the waves in one", 1);
    if (replaying_) return status_.notify("A replay is being written already");
    if (const std::string* root = workspace_.open_folder(); root && is_remote(*root)) return status_.notify("A replay is written for a project on this machine: this one is on another", 1);
    if (hdl_tools_.hdl_wait_far([this] { replay(); })) return;
    const std::shared_ptr<const HdlIndex> ix = hdl_tools_.hdl_index_now();
    if (!ix || ix->modules.empty()) return status_.notify("No Verilog or VHDL modules found to replay the waves on: no file list (files.f) in the working folder, and none beside the file in front", 1);
    const std::shared_ptr<const Wave> w = WaveTabs::dump(*v);
    const std::string dump = WaveTabs::path(*v);
    const auto [from, to] = WaveTabs::stretch(*v);
    std::vector<ReplayInstance> all;
    i64 at = -1;
    {
        std::shared_lock lock(w->mu);
        if (!w->error.empty() && !w->header) return status_.notify(leaf(dump) + ": " + w->error, 1);
        if (!w->header || (!w->done && !w->settled && w->reached < to)) return status_.notify(leaf(dump) + " is still being read: again once it is", 1);
        all = replay_instances(*w, *ix);
        if (const i64 var = WaveTabs::chosen_var(*v); var >= 0) at = replay_instance_of(all, *w, static_cast<u32>(var));
    }
    if (all.empty()) return status_.notify("No instance in " + leaf(dump) + " to replay: none of a module of this project has its inputs in the dump", 1);
    // (The instance of the row chosen first.)
    if (at > 0) std::rotate(all.begin(), all.begin() + at, all.begin() + at + 1);
    std::vector<std::string> items;
    for (const ReplayInstance& i : all) items.push_back(i.path + "  (" + i.module + ")");
    status_.choose("Replay the inputs of", std::move(items), [this, all, w, dump, from, to](int i) {
        if (i >= 0 && static_cast<size_t>(i) < all.size()) write_replay(w, dump, all[static_cast<size_t>(i)], from, to);
    });
}

void TestbenchFeature::write_replay(const std::shared_ptr<const Wave>& w, const std::string& dump, const ReplayInstance& in, u64 from, u64 to) {
    const std::shared_ptr<const HdlIndex> ix = hdl_tools_.hdl_index_now();
    const auto it = ix ? ix->modules.find(in.module) : decltype(ix->modules.end()){};
    if (!ix || it == ix->modules.end()) return status_.notify("No module " + in.module + " in the design now", 1);
    const HdlModule& m = it->second;
    std::string text;
    hdl_tools_.hdl_text(m.at.file, &text);
    TbPlan plan = tb_plan(m, text, *ix);
    // The lanes it reads: those of a large dump, or of another machine's, come as they are asked for.
    std::vector<u32> lanes;
    {
        std::shared_lock lock(w->mu);
        lanes = replay_lanes(*w, in, plan);
    }
    for (WaveView* v : hdl_tools_.wave_views(false))
        if (WaveTabs::dump(*v) == w) WaveTabs::want(*v, lanes);
    // Its name: the first not taken.
    const std::string* rootp = workspace_.open_folder();
    const std::string root = rootp ? *rootp : parent_of(m.at.file), dir = tb_folder(rootp, m.at.file), ext = m.vhdl ? ".vhd" : ".sv";
    std::string name;
    for (int n = 1; name.empty() || fs_kind(dir + "/" + name + ext) != 0 || fs_kind(dir + "/" + name + ext + ".vec") != 0; ++n) name = m.name + "_replay" + (n > 1 ? std::to_string(n) : std::string()) + "_tb";
    const std::string path = dir + "/" + name + ext;
    replaying_ = true;
    status_.notify("Replaying " + in.path + " from " + leaf(dump) + "\xE2\x80\xA6");
    tasks_.job([this, w, ix, in, plan = std::move(plan), lanes, from, to, name, path, root, dump](std::stop_token stop) -> std::function<void()> {
        std::string why;
        // (as long as more of it comes)
        const auto absent = [&] {
            std::shared_lock lock(w->mu);
            return static_cast<size_t>(std::ranges::count_if(lanes, [&](u32 l) { return l < w->absent.size() && w->absent[l]; }));
        };
        size_t left = absent();
        for (auto since = std::chrono::steady_clock::now(); left && !stop.stop_requested();) {
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
            if (const size_t now = absent(); now != left) left = now, since = std::chrono::steady_clock::now();
            else if (std::chrono::steady_clock::now() - since > std::chrono::minutes(1)) break;
        }
        if (left) why = std::to_string(left) + " of its signals did not come";
        Replay r;
        if (why.empty()) {
            std::shared_lock lock(w->mu);
            if (replay_make(*w, *ix, in, plan, from, to, kMostSteps, &r, &why, [stop] { return stop.stop_requested(); })) why.clear();
            else if (why.empty()) why = "stopped";
        }
        r.dump = leaf(dump);
        const std::string vectors = path + ".vec";
        if (why.empty()) {
            std::string err;
            if (!fs_write(vectors, r.vectors, &err)) why = "could not write " + vectors + ": " + err;
            else if (!fs_write(path, replay_bench(r, name, relative_to(vectors, root)), &err)) why = "could not write " + path + ": " + err;
        }
        r.vectors = {};
        std::string checked, begins;
        if (why.empty()) {
            std::shared_lock lock(w->mu);
            checked = w->time_text(r.from) + " to " + w->time_text(r.to);
            begins = w->time_text(r.begin);
        }
        return [this, why, r = std::move(r), checked, begins, path, name, root] {
            replaying_ = false;
            if (!why.empty()) return status_.notify("No replay of " + r.instance + (r.instance.empty() ? "" : ": ") + why, 1);
            const std::string not_listed = tb_listed(hdl_tools_, path, name);
            docs_.open_file(path, true);
            std::string said = "Written: " + relative_to(path, root) + ": " + std::to_string(r.steps) + (r.steps == 1 ? " step" : " steps") + ", its outputs checked from " + checked;
            if (r.from_reset) said += ", replayed from the reset at " + begins;
            if (!r.not_in_dump.empty()) said += "; not in the dump, so not checked: " + [&] {
                std::string l;
                for (const std::string& n : r.not_in_dump) l += (l.empty() ? "" : ", ") + n;
                return l;
            }();
            status_.notify(said + (not_listed.empty() ? "" : ". " + not_listed), not_listed.empty() ? 0 : 1);
        };
    });
}

}  // namespace blit
