// Firmware against the simulated design (cosim.hpp): "Set up a
// co-simulation for a module…" finds the module's bus, interrupts, clock and
// reset and the firmware that drives it, and writes a bench and an entry in
// .blit/cosim.json, both the project's to change; "Co-simulate the firmware
// and the design" builds both sides and runs them as a simulation is run;
// "Debug the firmware against the simulated design" gives the firmware to
// the debugger, and at each of its stops asks it to bring the design to the
// same moment, puts that much of the waves beside the source, and the
// waves' cursor there. Everything of a run is in .blit/cosim/NAME (a
// simulator's file list takes no path with a space in it, so not in blit's
// own state folder, which on a Mac has one).
#include "appcosim.hpp"

#include <algorithm>
#include <filesystem>
#include <map>
#include <shared_mutex>
#include <utility>
#include <vector>

#include "build.hpp"
#include "config.hpp"
#include "cosim.hpp"
#include "doc.hpp"
#include "filelist.hpp"
#include "fsio.hpp"
#include "hdlindex.hpp"
#include "lsp.hpp"
#include "regspace.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "simrun.hpp"
#include "strutil.hpp"
#include "wavedecode.hpp"
#include "wavetabs.hpp"
#include "waveview.hpp"

namespace blit {

namespace {

constexpr size_t kMostSources = 4000;     // of C looked through for a main
constexpr u64 kMostText = 4u << 20;       // of one of them
constexpr double kBeforeNs = 400;         // of the waves shown before the first stop: forty of the bench's clocks
const char* const kNone = "No co-simulation in this project yet: \"Set up a co-simulation for a module\xE2\x80\xA6\" makes one";

std::string config_path(const std::string& root) { return root + "/.blit/cosim.json"; }

FileListIo here_io() {
    FileListIo io;
    io.read = [](const std::string& p, std::string* t) { return fs_read(p, t); };
    io.exists = [](const std::string& p, bool dir) { return fs_kind(p) == (dir ? 2 : 1); };
    io.env = [](const std::string& n) {
        const char* v = SDL_getenv(n.c_str());
        return std::string(v ? v : "");
    };
    return io;
}

// A path as the project's own files name it: from its folder, where it is in it.
std::string from_root(const std::string& root, const std::string& path) { return path.starts_with(root + "/") ? path.substr(root.size() + 1) : path; }

u64 size_of(const std::string& path) {
    std::error_code ec;
    const auto n = std::filesystem::file_size(path, ec);
    return ec ? 0 : static_cast<u64>(n);
}

}  // namespace

struct CosimFeature::CosimUi {
    int working = 0;  // (a setup's or a start's jobs under way)
    // The last run: the design's terminal (one debugged), its dump, the bench's module
    // and bus (for the waves' decoder).
    std::string name, waves, bench;
    u64 term = 0;
    bool opened = false;  // (its waves shown, by its first stop)
    bool decode = false;  // (its bus not yet given to the waves to be decoded)
    u64 base = 0;         // (where its registers are)
    // The last stop: the design's time in picoseconds, how long the dump is
    // up to there, and whether the waves' cursor is still to go there.
    u64 ps = 0, bytes = 0;
    bool placing = false;
    bool asked = false;  // (the waves told to read on to there)
    bool first = false;  // (of the run's stops: the clocks before it shown)
};

// What a run needs, written in its folder.
struct CosimFeature::Ready {
    Cosim config;
    CosimRun run;
    std::string root, dir;
    u64 base = 0;  // (of the registers: the first address)
};

// A setup under way: what is known so far.
struct CosimFeature::SetUp {
    std::string root, tool;
    HdlModule module;
    CosimPorts ports;
    std::string firmware;                             // the source with the main
    std::vector<std::pair<std::string, std::string>> sources;  // the firmware's, each with its text
    std::vector<CosimWindow> registers;               // (none: the project's maps have them)
};

CosimFeature::CosimFeature(BufferAccess& docs, LayoutAccess& layout, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build,
                           HdlAccess& hdl_tools, TermAccess& terms, DebugAccess& debug)
    : docs_(docs), layout_(layout), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), hdl_tools_(hdl_tools), terms_(terms),
      debug_(debug), ui_(std::make_unique<CosimUi>()) {}
CosimFeature::~CosimFeature() = default;

// ---- the project's co-simulations ----

std::string CosimFeature::local_root() {
    const std::string* root = workspace_.open_folder();
    if (!root) return status_.notify("Open the project's folder first", 1), std::string();
    if (is_remote(*root)) return status_.notify("A co-simulation runs on this machine, for now: the project is on another", 1), std::string();
    return *root;
}

bool CosimFeature::read(Cosims* all, std::string* root) {
    *root = local_root();
    if (root->empty()) return false;
    std::string text, why;
    if (!fs_read(config_path(*root), &text, 1u << 20)) {
        status_.notify_act(kNone, 1, "Set up", [this] { set_up(); });
        return false;
    }
    if (!cosims_read(text, all, &why)) return status_.notify(".blit/cosim.json: " + why, 1), false;
    if (all->configs.empty()) return status_.notify(".blit/cosim.json has no co-simulation in it", 1), false;
    return true;
}

bool CosimFeature::write(const std::string& root, const Cosims& all) {
    std::string why;
    if (fs_mkdirs(root + "/.blit", &why) && fs_write(config_path(root), cosims_text(all), &why)) return true;
    status_.notify("Could not write .blit/cosim.json: " + why, 1);
    return false;
}

void CosimFeature::choose() {
    Cosims all;
    std::string root;
    if (!read(&all, &root)) return;
    std::vector<std::string> names;
    const Cosim* now = cosim_find(all);
    for (const Cosim& c : all.configs) names.push_back(c.name + "  " + c.design.top + ", " + std::string(sim_tool_name(c.design.tool)) + (&c == now ? "  (chosen)" : ""));
    status_.choose("Co-simulation", std::move(names), [this, all, root](int i) mutable {
        if (i < 0 || static_cast<size_t>(i) >= all.configs.size()) return;
        all.active = all.configs[static_cast<size_t>(i)].name;
        if (write(root, all)) status_.notify("Co-simulation: " + all.active);
    });
}

void CosimFeature::edit() {
    const std::string root = local_root();
    if (root.empty()) return;
    if (fs_kind(config_path(root)) != 1) return status_.notify_act(kNone, 1, "Set up", [this] { set_up(); });
    docs_.open_file(config_path(root));
}

void CosimFeature::stop_when() {
    Cosims all;
    std::string root;
    if (!read(&all, &root)) return;
    const Cosim& c = *cosim_find(all);
    status_.ask("Stop the firmware when (SystemVerilog, in " + c.design.top + ": dut.count == 3; nothing: never)", c.stop, [this, all, root, name = c.name](const std::string& typed) mutable {
        const std::string stop(str_trim(typed));
        for (Cosim& x : all.configs)
            if (x.name == name) x.stop = stop;
        if (write(root, all)) status_.notify(stop.empty() ? name + ": the design no longer stops the firmware" : name + ": the debugger stops the firmware when " + stop);
    });
}

// ---- a run ----

// The chosen co-simulation ready to run: its tools here, its folder written.
void CosimFeature::prepare(std::function<void(const Ready&)> then) {
    auto r = std::make_shared<Ready>();
    Cosims all;
    if (!read(&all, &r->root)) return;
    r->config = *cosim_find(all);
    const Cosim& c = r->config;
    const std::string program(sim_tool_program(c.design.tool));
    if (c.design.bin.empty() ? Lsp::find_program(program).empty() : fs_kind(c.design.bin + "/" + program) != 1)
        return status_.notify_act(c.name + " is simulated by " + std::string(sim_tool_name(c.design.tool)) + ", and " + program + " is not " + (c.design.bin.empty() ? "on the PATH" : "in " + c.design.bin), 1, "Install",
                                  [this, program] { status_.install_offer(program, ""); });
    if (c.build.empty()) {
        const std::vector<std::string> cc = sh_words(c.compiler);
        if (cc.empty() || (cc[0].find('/') == std::string::npos && Lsp::find_program(cc[0]).empty()))
            return status_.notify_act(c.name + "'s firmware is built by " + c.compiler + ", which is not on the PATH", 1, "Install", [this, cc] { status_.install_offer(cc.empty() ? "cc" : cc[0], ""); });
    }
    make(std::move(r), std::move(then));
}

// The run's folder written.
void CosimFeature::make(std::shared_ptr<Ready> r, std::function<void(const Ready&)> then) {
    const Cosim& c = r->config;
    r->dir = r->root + "/.blit/cosim/" + c.name;
    auto go = [this, r, then = std::move(then)](const std::vector<CosimWindow>& registers) {
        FileList list;
        if (r->config.design.files.empty() && r->config.design.filelists.empty()) {
            if (const std::shared_ptr<const FileList> fl = hdl_tools_.hdl_project_list()) list = *fl;
        } else {
            list = sim_config_list(r->config.design, r->root, here_io());
        }
        for (const FileListProblem& p : list.problems)
            if (!p.warning) status_.notify(from_root(r->root, p.list) + ":" + std::to_string(p.line) + ": " + p.message, 1);
        std::string why;
        if (list.files.empty()) return status_.notify(r->config.name + ": no sources for the design (its \"files\", or a file list)", 1);
        if (!cosim_run(r->config, r->root, r->dir, list, registers, &r->run, &why)) return status_.notify(r->config.name + ": " + why, 1);
        bool ok = fs_mkdirs(r->dir, &why);
        if (const std::string ignore = r->root + "/.blit/cosim/.gitignore"; ok && fs_kind(ignore) == 0) ok = fs_write(ignore, "*\n", &why);
        for (const CosimFile& f : r->run.files) ok = ok && fs_write(r->dir + "/" + f.name, f.text, &why);
        if (!ok) return status_.notify("Could not write " + r->dir + ": " + why, 1);
        if (!registers.empty()) r->base = registers.front().base;
        then(*r);
    };
    if (!c.registers.empty()) return go(c.registers);
    ++ui_->working;
    hdl_tools_.design_registers([this, go = std::move(go)](const std::shared_ptr<const RegSpace>& space) {
        --ui_->working;
        go(space ? cosim_windows(*space) : std::vector<CosimWindow>());
    });
}

// A run to come: what is left of the last one ended.
void CosimFeature::fresh(const Ready& r) {
    CosimUi& u = *ui_;
    if (u.term) terms_.term_stop(std::exchange(u.term, 0), true);
    u.name = r.config.name, u.waves = r.run.waves, u.bench = r.config.design.top, u.base = r.base;
    u.opened = u.placing = u.first = false;
    u.decode = true;
    u.ps = 0;
}

void CosimFeature::run() {
    prepare([this](const Ready& r) {
        fresh(r);
        BuildTask t;
        t.name = "Co-simulation " + r.config.name;
        t.kind = "simulation";
        t.cmd = "sh " + sh_word(r.run.build) + " && sh " + sh_word(r.run.run) + " " + sh_word(r.run.waves);
        build_.run_task(r.root, t.cmd, t);
    });
}

void CosimFeature::debug() {
    prepare([this](const Ready& r) {
        fresh(r);
        ++ui_->working;
        tasks_.run_command(r.root, "sh " + sh_word(r.run.build), "Building co-simulation " + r.config.name, [this, r](int status) {
            --ui_->working;
            if (status) return status_.notify(r.config.name + " did not build", 1);
            start(r);
        });
    });
}

// Both sides built: the design in a terminal, waiting; the firmware in the debugger.
void CosimFeature::start(const Ready& r) {
    CosimUi& u = *ui_;
    u.term = terms_.term_docked(r.root, "sh " + sh_word(r.run.run) + " " + sh_word(r.run.waves) + " design", std::string(sim_tool_name(r.config.design.tool)) + ": " + r.config.name);
    terms_.term_ended(u.term, [this, term = u.term](int) {
        if (ui_->term == term) ui_->term = 0;
    });
    debug_.debug_call_at_stops(r.run.program, std::string(kCosimSync), [this](const std::string& answer) { stopped(answer); });
    debug_.debug_once_in(r.run.program, r.config.args, r.root, {"BLIT_COSIM_DIR=" + r.dir, "BLIT_COSIM_DEBUG=1"});
}

// The firmware has stopped in the debugger, and its design with it: the
// waves beside the source, and their cursor to that moment once the dump is
// read up to it.
void CosimFeature::stopped(const std::string& answer) {
    CosimUi& u = *ui_;
    u.ps = cosim_time_read(answer);
    u.bytes = size_of(u.waves);
    u.placing = u.ps != 0 && u.bytes != 0;
    u.asked = false;
    if (!u.placing) return;
    if (!std::exchange(u.opened, true)) {
        u.first = true;
        const auto is_it = [&](const Doc& d) { return d.wave && WaveTabs::path(*d.wave) == u.waves; };
        Pane* in = nullptr;
        size_t at = 0;
        if (layout_.tab_where(is_it, &in, &at) && in == layout_.tab_split(docs_.front_id())) layout_.tab_close_at(in, at, true), in = nullptr;  // (where the source is shown: not over it)
        if (in) {
            const std::vector<Doc*> tabs = layout_.split_tabs(in);
            if (at < tabs.size()) layout_.tab_to_front(tabs[at]->id);
            panels_.waves_changed(u.waves);
        } else {
            layout_.in_other_split([&] { panels_.open_waves(u.waves); });
        }
    }
    waves_read();
}

void CosimFeature::waves_read() {
    CosimUi& u = *ui_;
    if (!u.placing && !u.decode) return;
    WaveView* v = nullptr;
    for (WaveView* w : hdl_tools_.wave_views(false))
        if (WaveTabs::path(*w) == u.waves) v = w;
    if (!v) return void(u.placing = false);  // (closed since, or not open yet)
    // The bus as its registers, in a dump blit has not shown before.
    if (u.decode && WaveTabs::shown(*v)) {
        u.decode = false;
        for (const auto& [word, address] : {std::pair<const char*, const char*>{"axi", ".awaddr"}, {"wb", ".adr"}}) {
            u32 bits = 0;
            {
                const std::shared_ptr<const Wave> w = WaveTabs::dump(*v);
                const std::shared_lock lock(w->mu);
                if (const i64 i = w->find(u.bench + address); i >= 0) bits = w->vars[static_cast<size_t>(i)].width;
            }
            if (!bits) continue;
            // (A port with fewer address lines than the system has: where its address 0 is.)
            char regs[24] = "all";
            if (bits < 64 && u.base >> bits) std::snprintf(regs, sizeof regs, "0x%llx", static_cast<unsigned long long>(u.base >> bits << bits));
            hdl_tools_.wave_first_decoder(*v, std::string(word) + " clk=" + u.bench + ".clk prefix=" + u.bench + ". regs=" + regs);
        }
    }
    if (!u.placing) return;
    // (Longer than what has been read of it: read on, once for each stop.)
    const u64 read = WaveTabs::bytes_read(*v);
    const bool longer = read && read < u.bytes && !std::exchange(u.asked, true);
    hdl_tools_.wave_read_if_changed(*v, longer);
    double ns = 0;
    if (WaveTabs::bytes_read(*v) < u.bytes || !WaveTabs::unit_ns(*v, &ns) || ns <= 0) return;  // (more of it is still to be read)
    u64 last = 0;
    {
        const std::shared_ptr<const Wave> w = WaveTabs::dump(*v);
        const std::shared_lock lock(w->mu, std::try_to_lock);
        if (!lock.owns_lock()) return;
        last = w->end;
    }
    // (The dump's last change, where nothing has changed since.)
    const u64 at = std::min(last, static_cast<u64>(static_cast<double>(u.ps) / 1000.0 / ns + 0.5));
    if (!WaveTabs::set_cursor_time(*v, at)) return;
    if (std::exchange(u.first, false)) WaveTabs::first_stretch(*v, static_cast<double>(at) - kBeforeNs / ns, static_cast<double>(at) + kBeforeNs / 10 / ns);
    u.placing = false;
    status_.redraw();
}

bool CosimFeature::busy() const { return ui_->working > 0 || ui_->placing; }
bool CosimFeature::simulating() const { return ui_->term != 0; }

std::string CosimFeature::dump() const {
    const CosimUi& u = *ui_;
    if (u.name.empty()) return "co-simulation: none debugged";
    return "co-simulation: " + u.name + ", the design at " + (u.ps ? cosim_time_text(u.ps) : std::string("no time yet")) + (u.term ? "" : ", its simulator ended");
}

// ---- a setup ----

void CosimFeature::set_up() {
    if (local_root().empty()) return;
    const std::shared_ptr<const HdlIndex> ix = hdl_tools_.hdl_index_now();
    if (!ix || ix->modules.empty()) return status_.notify("No Verilog modules found: no file list (files.f) in the working folder, and none beside the file in front", 1);
    // The modules with a bus blit can drive, the one the cursor is in first.
    std::string here;
    if (const Doc* d = docs_.front_doc(); d && !d->ed.path.empty()) {
        const std::string f = full_path(d->ed.path);
        const u32 line = static_cast<u32>(d->ed.buf.line_of(d->ed.cursor()) + 1);
        u32 best = 0;
        for (const auto& [name, m] : ix->modules)
            if (m.at.file == f && m.at.line <= line && m.at.line >= best) best = m.at.line, here = name;
    }
    std::vector<std::string> names, rows;
    for (const auto& [name, m] : ix->modules)
        if (CosimPorts p; !m.vhdl && cosim_ports(m, &p)) {
            const auto at = name == here ? names.begin() : names.end();
            rows.insert(name == here ? rows.begin() : rows.end(), name + "  " + std::string(p.bus->title) + (p.irqs.empty() ? "" : ", interrupt " + p.irqs[0].name));
            names.insert(at, name);
        }
    if (names.empty()) {
        std::string buses;
        for (const CosimBus& b : cosim_buses()) buses += (buses.empty() ? "" : ", ") + std::string(b.title);
        return status_.notify("No Verilog module here has a bus the firmware could be given (" + buses + ", as a slave, by its ports' names)", 1);
    }
    if (names.size() == 1) return set_up_module(names[0]);
    status_.choose("Co-simulate which module", std::move(rows), [this, names](int i) {
        if (i >= 0 && static_cast<size_t>(i) < names.size()) set_up_module(names[static_cast<size_t>(i)]);
    });
}

void CosimFeature::set_up_module(const std::string& module) {
    auto s = std::make_shared<SetUp>();
    s->root = local_root();
    const std::shared_ptr<const HdlIndex> ix = hdl_tools_.hdl_index_now();
    if (s->root.empty() || !ix || !ix->modules.contains(module)) return;
    s->module = ix->modules.at(module);
    if (!cosim_ports(s->module, &s->ports)) return;
    // The simulator: the one configured, else what is installed, of those that read SystemVerilog.
    const std::string configured = sim_tool_canon(workspace_.config().hdl_simulator);
    for (const std::string& t : {configured, std::string("verilator"), std::string("icarus"), std::string("questa"), std::string("xcelium"), std::string("vcs"), std::string("xsim")})
        if (s->tool.empty() && !t.empty() && t != "ghdl" && t != "nvc" && !Lsp::find_program(std::string(sim_tool_program(t))).empty()) s->tool = t;
    if (s->tool.empty())
        return status_.notify_act("A co-simulation needs a simulator on the PATH: Verilator (verilator), Icarus (iverilog), or a vendor's", 1, "Install", [this] { status_.install_offer("verilator", ""); });
    ++ui_->working;
    tasks_.job([this, s](std::stop_token stop) -> std::function<void()> {
        std::vector<std::string> mains;
        for (const std::string& f : files_under(s->root, {".c", ".cpp", ".cc", ".cxx"}, 10, kMostSources)) {
            if (stop.stop_requested()) break;
            std::string text;
            if (f.find("/obj_dir/") == std::string::npos && fs_read(f, &text, kMostText) && cosim_has_main(text)) mains.push_back(f);
        }
        return [this, s, mains] {
            --ui_->working;
            if (mains.empty()) return status_.notify("No C source with a main in this project: the firmware that drives " + s->module.name + " is run on this machine, from its main", 1);
            if (mains.size() == 1) return s->firmware = mains[0], set_up_firmware(s);
            std::vector<std::string> rows;
            for (const std::string& m : mains) rows.push_back(from_root(s->root, m));
            status_.choose("Which firmware drives " + s->module.name, std::move(rows), [this, s, mains](int i) {
                if (i >= 0 && static_cast<size_t>(i) < mains.size()) s->firmware = mains[static_cast<size_t>(i)], set_up_firmware(s);
            });
        };
    });
}

// Its sources: the others in the main's folder, but those with a main of their own.
void CosimFeature::set_up_firmware(std::shared_ptr<SetUp> s) {
    const std::string dir = parent_of(s->firmware);
    std::string text;
    for (const std::string& f : files_under(dir, {".c", ".cpp", ".cc", ".cxx"}, 0, 200))
        if (fs_read(f, &text, kMostText) && (f == s->firmware || !cosim_has_main(text))) s->sources.emplace_back(f, text);
    for (const std::string& f : files_under(dir, {".h", ".hpp"}, 0, 200))  // (for the registers' base alone)
        if (fs_read(f, &text, kMostText)) s->sources.emplace_back(f, text);
    set_up_registers(std::move(s));
}

// Where the registers are: the project's register maps say, else the firmware's macros and the user.
void CosimFeature::set_up_registers(std::shared_ptr<SetUp> s) {
    ++ui_->working;
    hdl_tools_.design_registers([this, s](const std::shared_ptr<const RegSpace>& space) {
        --ui_->working;
        // (A map that starts at 0 is a block's own, not said where it is.)
        if (space)
            if (const std::vector<CosimWindow> w = cosim_windows(*space); !w.empty() && w.front().base >= 0x10000) return set_up_done(*s);
        std::string guess;
        for (const auto& [path, text] : s->sources)
            if (const std::vector<u64> b = cosim_bases(text); !b.empty() && guess.empty()) {
                char hex[24];
                std::snprintf(hex, sizeof hex, "0x%08llx", static_cast<unsigned long long>(b[0]));
                guess = hex;
            }
        status_.ask("Where the firmware has " + s->module.name + "'s registers (0x40000000, or 0x40000000+0x1000; a comma between several)", guess, [this, s](const std::string& typed) {
            if (!cosim_windows_read(typed, &s->registers)) return status_.notify("Not an address: " + typed, 1);
            set_up_done(*s);
        });
    });
}

void CosimFeature::set_up_done(const SetUp& s) {
    Cosims all;
    std::string text, why, said;
    if (fs_read(config_path(s.root), &text, 1u << 20) && !cosims_read(text, &all, &why)) return status_.notify(".blit/cosim.json: " + why, 1);
    Cosim c;
    c.name = s.module.name;
    for (int n = 2; cosim_find(all, c.name); ++n) c.name = s.module.name + "-" + std::to_string(n);
    c.design.tool = s.tool;
    c.design.top = s.module.name + "_cosim";
    c.registers = s.registers;
    // The design's sources: those the module needs of the project's list (its
    // own, the modules' in it, and packages), else where they are.
    const std::shared_ptr<const HdlIndex> ix = hdl_tools_.hdl_index_now();
    std::vector<std::string> modules = {s.module.name}, needed;
    std::map<std::string, bool> has_module;
    if (ix) {
        for (size_t i = 0; i < modules.size(); ++i)
            if (const auto it = ix->modules.find(modules[i]); it != ix->modules.end()) {
                needed.push_back(it->second.at.file);
                for (const HdlInstance& in : it->second.instances)
                    if (std::ranges::find(modules, in.module) == modules.end()) modules.push_back(in.module);
            }
        for (const auto& [name, m] : ix->modules) has_module[m.at.file] = true;
    }
    if (needed.empty()) needed.push_back(s.module.at.file);
    std::vector<std::string> files;
    if (const std::shared_ptr<const FileList> fl = hdl_tools_.hdl_project_list(); fl) {
        for (const std::string& f : fl->files)
            if (!has_module[f] || std::ranges::find(needed, f) != needed.end()) files.push_back(f);
        for (const std::string& i : fl->incdirs) c.design.incdirs.push_back(from_root(s.root, i));
        c.design.defines = fl->defines;
    }
    for (const std::string& f : needed)
        if (std::ranges::find(files, f) == files.end()) files.push_back(f);
    for (const std::string& f : files) c.design.files.push_back(from_root(s.root, f));
    const std::string bench = "cosim/" + c.design.top + ".sv";
    c.design.files.push_back(bench);
    // The firmware's, and a handler for each interrupt that has one by its name.
    std::vector<std::string> handlers;
    for (const auto& [path, code] : s.sources) {
        if (path.ends_with(".h") || path.ends_with(".hpp")) continue;
        c.sources.push_back(from_root(s.root, path));
        for (const std::string& h : cosim_handlers(code)) handlers.push_back(h);
    }
    c.incdirs = {from_root(s.root, parent_of(s.firmware))};
    if (parent_of(s.firmware) == s.root) c.incdirs = {"."};
    int line = 0;
    const std::vector<int> match = cosim_match(s.ports.irqs, handlers);
    for (size_t i = 0; i < match.size(); ++i) {
        if (match[i] >= 0 && line < 32) c.interrupts.push_back({.line = line, .handler = handlers[static_cast<size_t>(match[i])]});
        else said += (said.empty() ? "" : ", ") + s.ports.irqs[i].name;
        line += static_cast<int>(s.ports.irqs[i].width);
    }
    if (fs_kind(s.root + "/" + bench) == 0 && (!fs_mkdirs(s.root + "/cosim", &why) || !fs_write(s.root + "/" + bench, cosim_bench(s.module, s.ports, c.design.top), &why)))
        return status_.notify("Could not write " + bench + ": " + why, 1);
    all.active = c.name;
    all.configs.push_back(c);
    if (!write(s.root, all)) return;
    // (What it is run with is there from now on: the bench's lint needs blit's part of it.)
    auto r = std::make_shared<Ready>();
    r->root = s.root, r->config = c;
    make(std::move(r), [](const Ready&) {});
    docs_.open_file(s.root + "/" + bench);
    docs_.open_file(config_path(s.root));
    status_.notify(c.name + " is set up, in " + std::string(sim_tool_name(c.design.tool)) + ", its bench " + bench + (said.empty() ? "" : "; no handler found for " + said + ": say it in \"interrupts\""), said.empty() ? 0 : 1);
}

}  // namespace blit
