// A Verilog or VHDL source checked as it is opened and saved, and
// its instances made and wired:
//   - blit's own checks of its always blocks (hdlindex.hpp's hdl_checks: a
//     latch, = in a clocked block, <= in a combinational one) and of its
//     logic, VHDL's too (rtlcheck.hpp: sensitivity lists, unsafe resets,
//     clocks that can glitch), under "Checks" and the file's name in the
//     Problems tab;
//   - the design's instances against their modules' ports as they are
//     now (a port the module has that the instance leaves out, one the
//     module has not got), under "Instances' ports";
//   - the design's clock and reset crossings, under "Clock domains" (apphdlcdc.cpp);
//   - a lint, run on a worker, under "Lint": Verilator's (--lint-only, the
//     project's file list given it), else verible-verilog-lint's (the file
//     alone, with the project's rules file: a heading of each file's own),
//     or as hdl.lint names one, slang's or svlint's; for VHDL, GHDL's
//     (ghdl -s) or nvc's (nvc -a). A file on another machine is checked
//     the same, from its tab's text and the design read there, its lint
//     run there;
//   - "Insert an instance of a module…": the module chosen from the
//     design's, written at the cursor with its parameters and its ports by
//     name; "Connect the instance's ports to same-named signals" and "Add
//     the instance's missing ports" for the instance at the cursor.
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <map>
#include <memory>
#include <set>

#include "acceptedmarks.hpp"
#include "appaccepted.hpp"
#include "apphdl.hpp"
#include "doc.hpp"
#include "builds.hpp"
#include "strutil.hpp"
#include "build.hpp"
#include "hdllint.hpp"
#include "buildscan.hpp"
#include "datafile.hpp"
#include "fsio.hpp"
#include "hdlindex.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "rtlcheck.hpp"

namespace blit {

// A lint by Verilator that was given waivers: the same with none, to see
// which of them still match something.
struct LintWaived {
    std::string file, command, host, prefix, dir, root;  // (dir and root as their machine has them)
    std::vector<std::string> vlt;                         // the files, as blit names them
    std::vector<std::string> design;                      // the sources it is given (empty: `file` and what it uses)
};

struct HdlFeature::HdlCheckUi {
    std::map<std::string, u64> checks;  // blit's checks' heading, by file
    u64 ports = 0;                      // the instances' ports' heading
    u64 lint = 0;                       // the last lint run's heading (of a lint of the whole design)
    std::map<std::string, u64> lint_files;  // a lint of one file at a time (verible's): each file's heading, by file
    // A lint runs on a worker: a file saved meanwhile is linted after it.
    bool busy = false;
    std::vector<std::string> again;  // (the files saved while one ran, the last one last)
    // The project's .vlt files as Verilator was last given them, the source
    // it was asked about then, and their entries being looked at.
    std::map<std::string, i64> vlt;
    std::string linted;
    std::shared_ptr<LintWaived> waived, waived_next;
};

namespace {

// (The project's waivers, its .vlt files near a lint's folder, in $vlt, and named in its output.)
constexpr const char* kFindVlt = "vlt=$(find . -maxdepth 2 -name '*.vlt' ! -path './.*' 2>/dev/null | sed 's|^[.]/||'); for f in $vlt; do echo \"blit-vlt: $f\"; done; ";
constexpr std::string_view kVltSaid = "blit-vlt: ";

// The entries of a project's .vlt files, as last read, taken out (false: there were none).
bool forget_waivers(const std::string& project) {
    bool any = false;
    for (const Accepted& a : accepted_looks().marks(project))
        if (a.kind == Accepted::kVerilator && !a.beside) accepted_looks().marks(project, a.file, {}), any = true;
    return any;
}

// The sources that a co-simulation's bench is run with (appcosim.cpp): the
// file list naming it, in its run's folder (.blit/cosim/NAME, in the project
// it is in); "": it is no bench of one.
std::string cosim_list_of(const std::string& bench) {
    std::error_code ec;
    for (std::string dir = parent_of(bench); dir.size() > 1; dir = parent_of(dir))
        for (std::filesystem::directory_iterator it(dir + "/.blit/cosim", ec), end; !ec && it != end; it.increment(ec)) {
            const std::string list = it->path().string() + "/files.f";
            if (std::string text; fs_read(list, &text, 1u << 20) && ("\n" + text).find("\n" + bench + "\n") != std::string::npos) return list;
        }
    return {};
}

std::string base_name(const std::string& p) { return std::string(path_base(p)); }

}  // namespace

void HdlFeature::hdl_source_check(const std::string& path) {
    const std::string full = full_path(path);
    if (full.empty()) return;
    const bool remote = is_remote(full);
    const bool vhdl = full.ends_with(".vhd") || full.ends_with(".vhdl");
    // (Another machine's file, or one of a large design: once its design has been read, said while it is.)
    if (hdl_wait_far([this, full] { hdl_source_check(full); })) return;
    if (!hdlcheck_) hdlcheck_ = std::make_shared<HdlCheckUi>();
    HdlCheckUi& u = *hdlcheck_;
    // (Its text: as it is in its tab, else from the disk, or as another machine's design was read there.)
    std::string text;
    bool have = false;
    for (Doc* d : docs_.open_docs())
        if ((d->ed.path == full || full_path(d->ed.path) == full) && !d->loading) text = d->ed.buf.text(0, d->ed.buf.size()), have = true;
    if (!have) have = remote ? hdl_text(full, &text) : fs_read(full, &text, 16u << 20);
    const std::shared_ptr<const HdlIndex> design = hdl_index_now();
    const std::shared_ptr<const HdlIndex> ix = vhdl ? nullptr : design;
    // blit's own checks of the file's always blocks (Verilog's) and of its logic.
    if (have) {
        u64& id = u.checks[full];
        if (!id) id = layout_.new_id();
        build_.forget_problems(id);
        if (workspace_.config().hdl_checks) {
            std::vector<BuildProblem> found;
            std::vector<HdlCheck> checks = vhdl ? std::vector<HdlCheck>() : hdl_checks(text, ix.get());
            for (HdlCheck& c : rtl_checks(full, text, design.get())) checks.push_back(std::move(c));
            for (const HdlCheck& c : checks) {
                BuildProblem b;
                b.path = full, b.line = c.line, b.col = c.col, b.severity = 2, b.message = c.message, b.code = "blit";
                found.push_back(std::move(b));
            }
            if (!found.empty()) build_.build_crashes(id, "Checks " + base_name(full), std::move(found));
        }
    }
    // The design's instances against their modules' ports as they are now.
    if (ix) {
        std::vector<BuildProblem> found;
        for (const auto& [mname, m] : ix->modules)
            for (const HdlInstance& in : m.instances) {
                const auto target = ix->modules.find(in.module);
                if (target == ix->modules.end()) continue;
                const HdlModule& tm = target->second;
                if (tm.vhdl && tm.ports.empty()) continue;  // (an architecture whose entity is not among the sources: its ports unknown)
                auto add = [&](u8 severity, std::string message) {
                    BuildProblem b;
                    b.path = in.at.file, b.line = in.at.line, b.col = in.at.col, b.severity = severity, b.message = std::move(message);
                    found.push_back(std::move(b));
                };
                const bool positional = std::ranges::any_of(in.conns, [](const HdlConn& c) { return c.port.empty(); });
                if (positional) {
                    if (in.conns.size() > tm.ports.size())
                        add(1, in.name + " has " + std::to_string(in.conns.size()) + " connections by position, but " + tm.name + " has " + std::to_string(tm.ports.size()) + " ports");
                    else if (in.conns.size() < tm.ports.size() && !tm.ports.empty())
                        add(2, in.name + " connects " + std::to_string(in.conns.size()) + " of " + tm.name + "'s " + std::to_string(tm.ports.size()) + " ports, by position");
                    continue;
                }
                std::string missing;
                if (!in.wildcard)
                    for (const HdlPort& p : tm.ports)
                        if (std::ranges::none_of(in.conns, [&](const HdlConn& c) { return c.port == p.name; })) missing += (missing.empty() ? "" : ", ") + p.name;
                if (!missing.empty())
                    add(2, in.name + " leaves out " + tm.name + "'s " + (missing.find(',') == std::string::npos ? "port " : "ports ") + missing + " (\"Add the instance's missing ports\")");
                for (const HdlConn& c : in.conns)
                    if (std::ranges::none_of(tm.ports, [&](const HdlPort& p) { return p.name == c.port; })) {
                        BuildProblem b;
                        b.path = c.at.file, b.line = c.at.line, b.col = c.at.col, b.severity = 1, b.message = tm.name + " has no port " + c.port;
                        found.push_back(std::move(b));
                    }
            }
        if (!u.ports) u.ports = layout_.new_id();
        build_.forget_problems(u.ports);
        if (!found.empty()) build_.build_crashes(u.ports, "Instances' ports", std::move(found));
    }
    cdc_look(true, {});  // its clock domains (apphdlcdc.cpp)
    // The lint, on a worker (another machine's run there).
    std::string tool = workspace_.config().hdl_lint;
    if (tool == "none") return;
    if (u.busy) {
        std::erase(u.again, full);
        u.again.push_back(full);
        return;
    }
    u.busy = true;
    std::string list;
    if (!vhdl) hdl_project_list(&list);
    if (!list.empty() && is_remote(list) != remote) list.clear();
    // (A co-simulation's bench: with what it is run with, blit's bus master among it.)
    const std::string with = vhdl || remote ? std::string() : cosim_list_of(full);
    if (!with.empty()) list = with;
    std::string host, there = full, list_there = list;
    if (remote) {
        split_remote(full, &host, &there);
        if (std::string list_host; !list.empty()) split_remote(list, &list_host, &list_there);
    }
    const std::string prefix = remote ? remote_prefix(host) : std::string();
    std::string open = workspace_.open_folder() ? *workspace_.open_folder() : std::string();  // (as its machine has it)
    if (std::string open_host, at; remote && split_remote(open, &open_host, &at)) open = open_host == host ? at : std::string();
    const bool explicit_tool = tool != "auto";
    // (A VHDL file's: the design's others, and those beside it, of which the lint takes what it needs.)
    std::vector<std::pair<std::string, std::string>> others;
    if (vhdl) {
        const auto as_there = [](const std::string& far) {
            std::string h, at = far;
            return split_remote(far, &h, &at) ? at : far;
        };
        std::set<std::string> known = {full};
        others.emplace_back(there, text);
        if (remote) {
            for (const std::string& f : hdl_far_files())
                if (std::string of; vhdl_source_name(f) && known.insert(f).second && hdl_text(f, &of)) others.emplace_back(as_there(f), std::move(of));
        } else {
            for (const auto& [source, one] : hdl_design_files())
                if (one && !one->vhdl_path.empty() && known.insert(source).second) others.emplace_back(source, one->vhdl);
            const std::string beside = full.substr(0, full.rfind('/'));
            for (const FsEntry& e : fs_list(beside))
                if (std::string of; !e.dir && vhdl_source_name(e.name) && known.insert(beside + "/" + e.name).second && fs_read(beside + "/" + e.name, &of, 16u << 20)) others.emplace_back(beside + "/" + e.name, std::move(of));
        }
    }
    auto waived = std::make_shared<LintWaived>();
    if (!list.empty() && with.empty())
        for (const auto& [source, part] : hdl_design_files()) waived->design.push_back(source);
    tasks_.job([this, full, there, list_there, host, prefix, tool, explicit_tool, vhdl, open, waived, others = std::move(others), bench = !with.empty()](std::stop_token stop) -> std::function<void()> {
        const std::string dir = list_there.empty() ? there.substr(0, there.rfind('/')) : list_there.substr(0, list_there.rfind('/'));
        const std::string& root = !open.empty() && there.starts_with(open + "/") ? open : dir;
        // (No file list: the modules it uses found beside it, and in rtl, src
        // and hdl beside that and in the project's, as "Run this testbench" does.)
        std::string near = " -y " + sh_word(dir);
        if (list_there.empty()) {
            std::set<std::string> had = {dir};
            for (const std::string& base : {dir.substr(0, dir.rfind('/')), root})
                for (const char* sub : {"/rtl", "/src", "/hdl"})
                    if (const std::string d = base + sub; had.insert(d).second && fs_kind(prefix + d) == 2) near += " -y " + sh_word(d);
        }
        auto run = [&](const std::string& prog, std::string* out, std::string* why) {
            std::string line = "cd " + sh_word(dir) + " && ";
            if (prog == "verilator") {
                // (The project's waivers, its .vlt files near it, given with the
                // sources; --timing for Verilator 5, which otherwise wants a
                // choice made for a testbench's delays, and with --no-timing
                // calls its "@(posedge clk);" an error; --bbox-sys for a
                // co-simulation's bench's own $ call, where its simulator has no DPI.)
                line += kFindVlt;
                line += "nt=$(verilator --version 2>/dev/null | awk '{split($2, v, \".\"); if (v[1] + 0 >= 5) print \"--";
                line += bench ? "timing --bbox-sys" : "timing";
                line += "\"}'); ";
                line += lint_verilator_sh(root, "--lint-only -Wall -Wno-fatal -Wno-DECLFILENAME -Wno-MULTITOP --bbox-unsup $nt $vlt",
                                          list_there.empty() ? sh_word(there) + near : "-f " + sh_word(list_there));
            } else if (prog == "verible") {
                // (The file alone, with the rules file the project has: .rules.verible_lint, found from the file up.)
                line += "exec verible-verilog-lint --rules_config_search " + sh_word(there);
            } else if (prog == "slang") {
                line += lint_vendor_sh(root) + "exec slang --lint-only --color-diagnostics=false -Wextra ";
                line += list_there.empty() ? sh_word(there) + near : "-f " + sh_word(list_there);
            } else if (prog == "svlint") {  // (its rules: the project's .svlint.toml, which svlint finds itself)
                line += "exec svlint --oneline ";
                line += list_there.empty() ? sh_word(there) : "-f " + sh_word(list_there);
            } else {  // (GHDL's or nvc's, of the sources the file needs, in their order, and the file last: those beside it by their names alone, as the problems name them)
                const std::string fdir = there.substr(0, there.rfind('/') + 1);
                std::string first;
                for (const std::string& f : vhdl_needs(others, there)) first += sh_word(f.starts_with(fdir) ? f.substr(fdir.size()) : f) + " ";
                line += "cd " + sh_word(fdir) + " && ";
                if (prog == "ghdl") {
                    line += "exec ghdl -s --std=08 -frelaxed " + first + sh_word(there);
                } else {
                    const std::string lib = private_tmp_on(prefix + "/", why);
                    if (lib.empty()) return false;
                    std::string in = lib, h;
                    split_remote(lib, &h, &in);
                    in = sh_word(in + "/nvc");
                    line += "mkdir -p " + in + " && exec nvc --std=2008 --work=" + in + "/work -a --messages=compact " + first + sh_word(there);
                }
            }
            if (prog == "verilator") waived->command = line;
            std::string err;
            int code = 0;
            const bool ran = engine_capture(host, {"/bin/sh", "-c", line}, "", 120'000, stop, out, &err, &code, why);
            *out += err;
            return ran && code != 127;
        };
        std::string out, why, used;
        std::vector<BuildProblem> found;
        const std::vector<std::string> tools = vhdl ? std::vector<std::string>{"ghdl", "nvc"} : explicit_tool ? std::vector<std::string>{"verilator", "verible", "slang", "svlint"} : std::vector<std::string>{"verilator", "verible"};
        for (const std::string& prog : tools) {
            if (explicit_tool && tool != prog) continue;
            out.clear();
            if (run(prog, &out, &why)) {
                used = prog;
                break;
            }
            if (why.empty()) why = not_installed(prog == "verible" ? "verible-verilog-lint" : prog, "");
        }
        // (A VHDL file with a Verilog lint named: GHDL's or nvc's, whichever is here, said by nobody if neither.)
        if (vhdl && explicit_tool && used.empty() && tool != "ghdl" && tool != "nvc") why.clear();
        if (!used.empty()) {
            found = used == "verilator" || used == "verible" ? lint_lines(out, dir, used == "verilator") : lint_gcc_lines(out, used == "ghdl" || used == "nvc" ? there.substr(0, there.rfind('/')) : dir);
            if (used == "verilator" || used == "slang") lint_vendor(out, dir, &found);
            if (bench) std::erase_if(found, [&](const BuildProblem& b) { return b.path.starts_with(dir + "/"); });  // (blit's own, made again at each run)
            for (BuildProblem& b : found) b.path = prefix + b.path;
            if (used == "verilator")
                for (std::string_view l : str_split(out, '\n'))
                    if (l.starts_with(kVltSaid)) waived->vlt.push_back(prefix + dir + "/" + std::string(l.substr(kVltSaid.size())));
            why.clear();
        } else if (!explicit_tool) {
            why.clear();  // (none installed, and none asked for by name: blit's own checks alone, said by nobody)
        }
        waived->file = full, waived->host = host, waived->prefix = prefix, waived->dir = dir, waived->root = root;
        return [this, full, used, why, found, waived] {
            hdl_lint_done(full, used, why, found);
            if (used == "verilator") hdl_waivers_look(waived);
        };
    });
}

// The design linted again with the project's .vlt files left out, where
// they waive anything, after the lint's own problems are told (so that it
// takes nothing from them): their entries held against what it says.
void HdlFeature::hdl_waivers_look(std::shared_ptr<LintWaived> ask) {
    HdlCheckUi& u = *hdlcheck_;
    u.linted = ask->file;
    u.vlt.clear();
    for (const std::string& f : ask->vlt) u.vlt[f] = file_stamp(f);
    if (u.waived) {
        u.waived_next = std::move(ask);
        return;
    }
    const std::string* open = workspace_.open_folder();
    const std::string project = open && ask->file.starts_with(*open + "/") ? *open : ask->prefix + ask->root;
    if (ask->vlt.empty()) {
        // (The last of them gone: nothing is left to say of it.)
        if (forget_waivers(project)) accepted_tell(panels_);
        return;
    }
    u.waived = ask;
    tasks_.job([this, ask, project](std::stop_token stop) -> std::function<void()> {
        auto marks = std::make_shared<std::map<std::string, std::vector<Accepted>>>();
        auto look = std::make_shared<VerilatorLook>();
        bool any = false;
        for (const std::string& f : ask->vlt) {
            std::string text;
            fs_read(f, &text, 4u << 20);
            std::vector<Accepted>& of = (*marks)[f] = accepted_marks(f, text);
            any = any || !of.empty();
        }
        bool whole = false;  // (it read the whole design: an error stops it before its warnings are all said)
        if (any) {
            std::string command = ask->command, out, err, why;
            command.replace(command.find(kFindVlt), std::string_view(kFindVlt).size(), "vlt=; ");
            int code = 0;
            const bool ran = engine_capture(ask->host, {"/bin/sh", "-c", command}, "", 120'000, stop, &out, &err, &code, &why);
            out += err;
            whole = ran && code != 127 && out.find(" error(s)") == std::string::npos;
            look->root = project, look->dir = ask->prefix + ask->dir;
            for (const BuildProblem& b : lint_lines(out, ask->dir, true)) look->found.push_back({Accepted::kVerilator, b.code, ask->prefix + b.path, b.message, b.line});
            look->linted = ask->design.empty() ? std::vector<std::string>{ask->file} : ask->design;
            for (const AcceptedFinding& f : look->found) look->linted.push_back(f.where);  // (and what it found beside them)
            look->sources = files_under(project, {".v", ".sv", ".vh", ".svh"}, 12, 20'000);
        }
        if (stop.stop_requested()) whole = false;
        return [this, project, marks, look, whole] {
            HdlCheckUi& to = *hdlcheck_;
            to.waived = nullptr;
            AcceptedLooks& looks = accepted_looks();
            forget_waivers(project);
            for (const auto& [file, list] : *marks) looks.marks(project, file, list);
            AcceptedLook l;
            l.root = project;
            if (whole) l.use = [look](const Accepted& a) { return verilator_use(*look, a); };
            looks.put("Verilator", std::move(l));
            accepted_tell(panels_);
            if (to.waived_next) hdl_waivers_look(std::exchange(to.waived_next, nullptr));
        };
    });
}

// A waiver file opened or saved: where it is not as Verilator was given it,
// the last design linted is linted again, with it.
void HdlFeature::hdl_waivers_saved(const std::string& path) {
    if (!hdlcheck_ || hdlcheck_->linted.empty()) return;
    const std::string full = full_path(path);
    const auto had = hdlcheck_->vlt.find(full);
    if (had != hdlcheck_->vlt.end() && !is_remote(full) && had->second == file_stamp(full)) return;
    hdl_source_check(hdlcheck_->linted);
}

// The lint `tool` ran for a file has ended (why: it could not run).
void HdlFeature::hdl_lint_done(const std::string& file, const std::string& tool, const std::string& why, std::vector<BuildProblem> found) {
    HdlCheckUi& u = *hdlcheck_;
    u.busy = false;
    std::vector<std::string> again = std::exchange(u.again, {});
    const bool one_file = tool == "verible" || tool == "ghdl" || tool == "nvc";
    // (A lint of one file at a time: that file's heading, the others' kept;
    // of the whole design: one heading, put in the last one's place.)
    u64& id = one_file ? u.lint_files[file] : u.lint;
    if (!id) id = layout_.new_id();
    build_.forget_problems(id);
    if (!why.empty()) status_.notify(why, 1);
    if (!found.empty()) build_.build_crashes(id, "Lint (" + tool + ")" + (one_file ? " " + base_name(file) : std::string()), std::move(found));
    // Those saved meanwhile, one after another: each VHDL file, and of the
    // Verilog the last one, where a lint is of the whole design.
    const auto vhdl = [](const std::string& f) { return f.ends_with(".vhd") || f.ends_with(".vhdl"); };
    if (!one_file) {
        const auto last = std::ranges::find_if_not(again.rbegin(), again.rend(), vhdl);
        const std::string keep = last == again.rend() ? std::string() : *last;
        std::erase_if(again, [&](const std::string& f) { return !vhdl(f) && f != keep; });
    }
    for (size_t i = 0; i < again.size(); ++i) {
        hdl_source_check(again[i]);
        if (!u.busy) continue;  // (nothing to lint it with)
        u.again.insert(u.again.begin(), again.begin() + static_cast<std::ptrdiff_t>(i) + 1, again.end());
        break;
    }
    status_.redraw();
}

// "Insert an instance of a module…": the design's modules to choose from;
// the one chosen written at the cursor's line (on it, if it is blank;
// else after it), named u_MODULE (with a number, if its module has one).
void HdlFeature::hdl_insert_instance() {
    Doc* d = docs_.front_doc();
    const bool vhdl = d && vhdl_source_name(d->ed.path);
    if (!d || d->read_only || !(vhdl || d->ed.path.ends_with(".sv") || d->ed.path.ends_with(".v") || d->ed.path.ends_with(".svh") || d->ed.path.ends_with(".vh")))
        return status_.notify("Insert an instance in a Verilog, SystemVerilog or VHDL source", 1);
    if (docs_.vendor_refuse(*d)) return;
    if (hdl_wait_far([this] { hdl_insert_instance(); })) return;
    const std::shared_ptr<const HdlIndex> ix = hdl_index_now();
    if (!ix || ix->modules.empty()) return status_.notify("No Verilog or VHDL modules found: no file list (files.f) in the working folder, and none beside the file in front", 1);
    std::vector<std::string> names, items;
    for (const auto& [name, m] : ix->modules) {
        std::string ports;
        for (const HdlPort& p : m.ports) ports += (ports.empty() ? "" : ", ") + p.name;
        names.push_back(name);
        items.push_back(name + "  (" + ports + ")");
    }
    const u64 doc = d->id;
    status_.choose("Insert an instance of", std::move(items), [this, doc, names, ix, vhdl](int i) {
        if (i < 0 || static_cast<size_t>(i) >= names.size()) return;
        Doc* dd = docs_.find_doc(doc);
        if (!dd) return;
        const HdlModule& m = ix->modules.at(names[static_cast<size_t>(i)]);
        Editor& ed = dd->ed;
        const u64 line = ed.buf.line_of(ed.cursor());
        const std::string here = ed.buf.text(ed.buf.line_start(line), ed.line_end(line) - ed.buf.line_start(line));
        std::string ind = here.substr(0, here.find_first_not_of(" \t") == std::string::npos ? here.size() : here.find_first_not_of(" \t"));
        if (here.find_first_not_of(" \t") == std::string::npos)  // (a blank line: the indent of the line above that has words, inside a module's header one more)
            for (u64 l = line; l-- > 0;) {
                const std::string above = ed.buf.text(ed.buf.line_start(l), ed.line_end(l) - ed.buf.line_start(l));
                const size_t w = above.find_first_not_of(" \t");
                if (w == std::string::npos) continue;
                ind = above.substr(0, w);
                if (above.compare(w, 6, "module") == 0 || above.compare(w, 5, "begin") == 0) ind += above.find('\t') < w ? "\t" : "    ";
                break;
            }
        // (a name none of the file's modules has for an instance)
        const std::string full = full_path(ed.path);
        auto taken = [&](const std::string& n) {
            for (const auto& [mn, mm] : ix->modules)
                if (mm.at.file == full && std::ranges::any_of(mm.instances, [&](const HdlInstance& in) { return in.name == n; })) return true;
            return false;
        };
        std::string base = "u_" + m.name;
        if (vhdl)  // (VHDL's names in lower case, as its index keeps them)
            for (char& c : base) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        std::string name = base;
        for (int k = 2; taken(name); ++k) name = base + "_" + std::to_string(k);
        // (an instance in a VHDL source is VHDL's, whichever language its module is written in)
        const std::string text = vhdl ? vhdl_instance_text(m, name, ind) : hdl_instance_text(m, name, ind);
        const bool blank = here.find_first_not_of(" \t") == std::string::npos;
        const u64 at = blank ? ed.buf.line_start(line) : (ed.line_end(line) < ed.buf.size() ? ed.line_end(line) + 1 : ed.buf.size());
        const u64 to = blank ? std::min<u64>(ed.line_end(line) + 1, ed.buf.size()) : at;
        const bool nl_before = !blank && at == ed.buf.size() && at > 0 && ed.buf.text(at - 1, 1) != "\n";
        std::string put = (nl_before ? "\n" : "") + text;
        if (blank && to == ed.buf.size() && (to == 0 || ed.buf.text(to - 1, 1) != "\n")) put.pop_back();  // (the file's last line: no newline added after it)
        ed.replace(at, to, put);
        ed.move_to(at + (nl_before ? 1 : 0) + ind.size(), false);
        layout_.tab_cursor_shown(dd->id);
        status_.redraw();
    });
}

// The instance at the cursor's ports that it leaves out, added at the end
// of its port list: each by the signal of its name in the module it is in
// (`.clk(clk)`), and (all) the others too, left open (`.irq()`).
void HdlFeature::hdl_connect_ports(bool all) {
    Doc* d = docs_.front_doc();
    if (!d || d->read_only || docs_.vendor_refuse(*d)) return;
    if (hdl_wait_far([this, all] { hdl_connect_ports(all); })) return;
    const std::shared_ptr<const HdlIndex> ix = hdl_index_now();
    if (!ix) return status_.notify("No Verilog or VHDL modules found", 1);
    Editor& ed = d->ed;
    const std::string full = full_path(ed.path);
    const u32 line = static_cast<u32>(ed.buf.line_of(ed.cursor())) + 1;
    const HdlModule* outer = nullptr;
    const HdlInstance* in = nullptr;
    for (const auto& [mn, m] : ix->modules)
        for (const HdlInstance& x : m.instances)
            if (x.at.file == full && x.start.line <= line && line <= x.close.line) outer = &m, in = &x;
    if (!in) return status_.notify("The cursor is in no instance of a module", 1);
    const auto target = ix->modules.find(in->module);
    if (target == ix->modules.end()) return status_.notify(in->module + " is not among the design's sources", 1);
    if (std::ranges::any_of(in->conns, [](const HdlConn& c) { return c.port.empty(); })) return status_.notify(in->name + " connects its ports by position", 1);
    if (in->wildcard) return status_.notify(in->name + " connects the rest with .*", 1);
    std::vector<std::string> adds;
    std::string unwired;
    // (VHDL's: `clk => clk`, an output left out `irq => open`; Verilog's: `.clk(clk)`, `.irq()`)
    const bool vhdl = outer->vhdl;
    if (vhdl && in->close.line == in->at.line && in->close.col == in->at.col) return status_.notify(in->name + " has no port map to add to", 1);
    for (const HdlPort& p : target->second.ports) {
        if (std::ranges::any_of(in->conns, [&](const HdlConn& c) { return c.port == p.name; })) continue;
        if (outer->signals.contains(p.name)) adds.push_back(vhdl ? p.name + " => " + p.name : "." + p.name + "(" + p.name + ")");
        else if (all) adds.push_back(vhdl ? p.name + " => open" : "." + p.name + "()");
        else unwired += (unwired.empty() ? "" : ", ") + p.name;
    }
    if (adds.empty())
        return status_.notify(unwired.empty() ? "Every port of " + in->name + " is connected" : "No signal in " + outer->name + " is named as " + in->name + "'s ports left out: " + unwired);
    auto offset = [&](const HdlPlace& p) { return std::min<u64>(ed.buf.line_start(p.line - 1) + (p.col ? p.col - 1 : 0), ed.buf.size()); };
    std::string put;
    u64 at = 0;
    if (in->conns.empty()) {
        // (an empty list: one a line, inside its parentheses)
        at = offset(in->close);
        const u64 l = ed.buf.line_of(at);
        const std::string first = ed.buf.text(ed.buf.line_start(l), ed.line_end(l) - ed.buf.line_start(l));
        const std::string ind = first.substr(0, first.find_first_not_of(" \t") == std::string::npos ? 0 : first.find_first_not_of(" \t"));
        for (size_t i = 0; i < adds.size(); ++i) put += "\n" + ind + "    " + adds[i] + (i + 1 < adds.size() ? "," : "");
        put += "\n" + ind;
    } else {
        // (after the last connection: on lines of their own if it is on its own line, else on its line)
        const HdlConn& last = in->conns.back();
        at = offset(last.end);
        const u64 l = ed.buf.line_of(offset(last.at));
        const std::string text = ed.buf.text(ed.buf.line_start(l), offset(last.at) - ed.buf.line_start(l));
        const bool own = text.find_first_not_of(" \t") == std::string::npos;
        for (const std::string& a : adds) put += own ? ",\n" + text + a : ", " + a;
    }
    ed.replace(at, at, put);
    status_.notify(std::string(all ? "Added " : "Connected ") + std::to_string(adds.size()) + (adds.size() == 1 ? " port" : " ports") + " of " + in->name);
    status_.redraw();
}

}  // namespace blit
