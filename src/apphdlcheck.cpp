// A Verilog or SystemVerilog source checked as it is opened and saved, and
// its instances made and wired:
//   - blit's own checks of its always blocks (hdlindex.hpp's hdl_checks: a
//     latch, = in a clocked block, <= in a combinational one), under
//     "Checks" and the file's name in the Problems tab;
//   - the design's instances against their modules' ports as they are
//     now (a port the module has that the instance leaves out, one the
//     module has not got), under "Instances' ports";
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
#include <map>
#include <mutex>
#include <thread>

#include "app.hpp"
#include "build.hpp"
#include "buildscan.hpp"
#include "datafile.hpp"
#include "fsio.hpp"
#include "hdlindex.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "wake.hpp"

namespace blit {

struct App::HdlCheckUi {
    std::map<std::string, u64> checks;  // blit's checks' heading, by file
    u64 ports = 0;                      // the instances' ports' heading
    u64 lint = 0;                       // the last lint run's heading (of a lint of the whole design)
    std::map<std::string, u64> lint_files;  // a lint of one file at a time (verible's): each file's heading, by file
    // The lint run on a worker: what it found (or why it could not run),
    // taken once it has ended; a file saved meanwhile is linted after it.
    std::mutex mu;
    bool busy = false, ended = false;
    std::string tool, why;
    std::vector<BuildProblem> found;
    std::string file;       // (the file it ran for, and whether what it found is of that file alone)
    bool one_file = false;
    std::string again;  // (a file saved while one ran)
    std::jthread worker;
};

namespace {

std::string base_name(const std::string& p) {
    const size_t slash = p.rfind('/');
    return slash == std::string::npos ? p : p.substr(slash + 1);
}

// slang's, GHDL's, nvc's (--messages=compact) and svlint's (--oneline)
// lines: file:line:col: error: message [-Wcode], file:line:col:warning:
// message, "Fail: file:line:col rule hint: ...". Where the file is not
// absolute it is in `dir`.
std::vector<BuildProblem> lint_gcc_lines(const std::string& out, const std::string& dir) {
    std::vector<BuildProblem> found;
    size_t at = 0;
    while (at < out.size()) {
        const size_t nl = std::min(out.find('\n', at), out.size());
        std::string_view l(out.data() + at, nl - at);
        at = nl + 1;
        BuildProblem b;
        b.severity = 2;
        if (l.starts_with("Fail: ")) l.remove_prefix(6), b.severity = 2;  // (svlint's)
        // (a file of an HDL's, then :line:col)
        size_t c1 = std::string_view::npos;
        for (const std::string_view ext : {".sv:", ".svh:", ".v:", ".vh:", ".vhd:", ".vhdl:"})
            if (const size_t e = l.find(ext); e != std::string_view::npos && (c1 == std::string_view::npos || e + ext.size() - 1 < c1)) c1 = e + ext.size() - 1;
        if (c1 == std::string_view::npos) continue;
        size_t start = c1;
        while (start > 0 && l[start - 1] != ' ' && l[start - 1] != '\t') --start;
        size_t k = c1 + 1;
        u32 line = 0, col = 0;
        while (k < l.size() && l[k] >= '0' && l[k] <= '9') line = line * 10 + static_cast<u32>(l[k++] - '0');
        if (!line) continue;
        if (k < l.size() && l[k] == ':') {
            ++k;
            while (k < l.size() && l[k] >= '0' && l[k] <= '9') col = col * 10 + static_cast<u32>(l[k++] - '0');
        }
        std::string_view m = l.substr(std::min(k, l.size()));
        while (!m.empty() && (m.front() == ':' || m.front() == ' ')) m.remove_prefix(1);
        for (const auto& [word, sev] : {std::pair<std::string_view, u8>{"fatal error:", 1}, {"fatal:", 1}, {"error:", 1}, {"warning:", 2}, {"note:", 3}})
            if (m.starts_with(word)) {
                b.severity = sev;
                m.remove_prefix(word.size());
                break;
            }
        if (b.severity == 3) continue;  // (a note about the line before)
        while (!m.empty() && m.front() == ' ') m.remove_prefix(1);
        if (m.ends_with("]"))  // (slang's [-Wcode])
            if (const size_t open = m.rfind(" [-W"); open != std::string_view::npos) b.code = std::string(m.substr(open + 4, m.size() - open - 5)), m = m.substr(0, open);
        std::string path(l.substr(start, c1 - start));
        b.path = path.starts_with('/') ? path : dir + "/" + path;
        b.line = line, b.col = col;
        b.message = std::string(m);
        if (!b.message.empty()) found.push_back(std::move(b));
    }
    return found;
}

// Verilator's lines: %Warning-CODE: file:line:col: message, %Error: ...;
// verible-verilog-lint's: file:line:col[-col]: message [Style: ...] [rule].
std::vector<BuildProblem> lint_lines(const std::string& out, const std::string& dir, bool verilator) {
    std::vector<BuildProblem> found;
    size_t at = 0;
    while (at < out.size()) {
        const size_t nl = std::min(out.find('\n', at), out.size());
        std::string_view l(out.data() + at, nl - at);
        at = nl + 1;
        BuildProblem b;
        if (verilator) {
            if (!l.starts_with("%Warning") && !l.starts_with("%Error")) continue;
            b.severity = l.starts_with("%Error") ? 1 : 2;
            const size_t colon = l.find(": ");
            if (colon == std::string_view::npos) continue;
            if (const size_t dash = l.find('-'); dash < colon) b.code = std::string(l.substr(dash + 1, colon - dash - 1));
            l.remove_prefix(colon + 2);
        } else {
            b.severity = 2;
        }
        // (file:line:col: message)
        const size_t c1 = l.find(':');
        if (c1 == std::string_view::npos || c1 == 0) continue;
        size_t k = c1 + 1;
        u32 line = 0, col = 0;
        while (k < l.size() && l[k] >= '0' && l[k] <= '9') line = line * 10 + static_cast<u32>(l[k++] - '0');
        if (!line || k >= l.size() || l[k] != ':') continue;
        ++k;
        while (k < l.size() && l[k] >= '0' && l[k] <= '9') col = col * 10 + static_cast<u32>(l[k++] - '0');
        while (k < l.size() && l[k] != ':') ++k;  // (verible's -col)
        if (k + 1 >= l.size()) continue;
        std::string path(l.substr(0, c1));
        b.path = path.starts_with('/') ? path : dir + "/" + path;
        b.line = line, b.col = col;
        std::string_view m = l.substr(k + 1);
        while (!m.empty() && m.front() == ' ') m.remove_prefix(1);
        if (!verilator && m.ends_with("]")) {  // (verible's rule, its code)
            if (const size_t open = m.rfind('['); open != std::string_view::npos) {
                b.code = std::string(m.substr(open + 1, m.size() - open - 2));
                m = m.substr(0, open);
                if (const size_t style = m.rfind(" [Style:"); style != std::string_view::npos) m = m.substr(0, style);
                while (!m.empty() && m.back() == ' ') m.remove_suffix(1);
            }
        }
        b.message = std::string(m);
        found.push_back(std::move(b));
    }
    return found;
}

}  // namespace

void App::hdl_source_check(const std::string& path) {
    const std::string full = full_path(path);
    if (full.empty()) return;
    const bool remote = is_remote(full);
    const bool vhdl = full.ends_with(".vhd") || full.ends_with(".vhdl");
    // (Another machine's file: once its design has been read there, said while it is.)
    if (remote && !vhdl && hdl_wait_far([this, full] { hdl_source_check(full); })) return;
    if (!hdlcheck_) hdlcheck_ = std::make_shared<HdlCheckUi>();
    HdlCheckUi& u = *hdlcheck_;
    // (Its text: as it is in its tab, else from the disk, or as another machine's design was read there.)
    std::string text;
    bool have = false;
    for (Doc* d : open_docs())
        if ((d->ed.path == full || full_path(d->ed.path) == full) && !d->loading) text = d->ed.buf.text(0, d->ed.buf.size()), have = true;
    if (!have) have = remote ? hdl_text(full, &text) : fs_read(full, &text, 16u << 20);
    const std::shared_ptr<const HdlIndex> ix = vhdl ? nullptr : hdl_index_now();
    // blit's own checks of the file's always blocks (Verilog's).
    if (!vhdl && have) {
        u64& id = u.checks[full];
        if (!id) id = next_doc_id_++;
        build_forget(id);
        if (cfg_.hdl_checks) {
            std::vector<BuildProblem> found;
            for (const HdlCheck& c : hdl_checks(text, ix.get())) {
                BuildProblem b;
                b.path = full, b.line = c.line, b.col = c.col, b.severity = 2, b.message = c.message, b.code = "blit";
                found.push_back(std::move(b));
            }
            if (!found.empty()) build_crashes(id, "Checks " + base_name(full), std::move(found));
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
        if (!u.ports) u.ports = next_doc_id_++;
        build_forget(u.ports);
        if (!found.empty()) build_crashes(u.ports, "Instances' ports", std::move(found));
    }
    // The lint, on a worker (another machine's run there).
    std::string tool = cfg_.hdl_lint;
    if (tool == "none") return;
    {
        std::lock_guard l(u.mu);
        if (u.busy) {
            u.again = full;
            return;
        }
        u.busy = true, u.ended = false;
    }
    std::string list;
    if (!vhdl) hdl_project_list(&list);
    if (!list.empty() && is_remote(list) != remote) list.clear();
    std::string host, there = full, list_there = list;
    if (remote) {
        split_remote(full, &host, &there);
        if (std::string list_host; !list.empty()) split_remote(list, &list_host, &list_there);
    }
    const std::string prefix = remote ? remote_prefix(host) : std::string();
    const bool explicit_tool = tool != "auto";
    u.worker = std::jthread([&u, full, there, list_there, host, prefix, tool, explicit_tool, vhdl](std::stop_token stop) {
        const std::string dir = list_there.empty() ? there.substr(0, there.rfind('/')) : list_there.substr(0, list_there.rfind('/'));
        auto run = [&](const std::string& prog, std::string* out, std::string* why) {
            std::string line = "cd " + sh_word(dir) + " && ";
            if (prog == "verilator") {
                // (The project's waivers, its .vlt files near it, given with the
                // sources; --no-timing for Verilator 5, which otherwise wants a
                // choice made for a testbench's delays.)
                line += "vlt=$(find . -maxdepth 2 -name '*.vlt' ! -path './.*' 2>/dev/null); "
                        "nt=$(verilator --version 2>/dev/null | awk '{split($2, v, \".\"); if (v[1] + 0 >= 5) print \"--no-timing\"}'); "
                        "exec verilator --lint-only -Wall -Wno-fatal -Wno-DECLFILENAME -Wno-MULTITOP --bbox-unsup $nt $vlt ";
                line += list_there.empty() ? sh_word(there) + " -y " + sh_word(dir) : "-f " + sh_word(list_there);
            } else if (prog == "verible") {
                // (The file alone, with the rules file the project has: .rules.verible_lint, found from the file up.)
                line += "exec verible-verilog-lint --rules_config_search " + sh_word(there);
            } else if (prog == "slang") {
                line += "exec slang --lint-only --color-diagnostics=false -Wextra ";
                line += list_there.empty() ? sh_word(there) + " -y " + sh_word(dir) : "-f " + sh_word(list_there);
            } else if (prog == "svlint") {  // (its rules: the project's .svlint.toml, which svlint finds itself)
                line += "exec svlint --oneline ";
                line += list_there.empty() ? sh_word(there) : "-f " + sh_word(list_there);
            } else if (prog == "ghdl") {  // (the VHDL beside the file analysed first, for what it uses; the file last)
                const std::string fdir = there.substr(0, there.rfind('/'));
                line += "cd " + sh_word(fdir) + " && others=$(ls *.vhd *.vhdl 2>/dev/null | grep -vx " + sh_word(there.substr(there.rfind('/') + 1)) +
                        "); exec ghdl -s --std=08 -frelaxed $others " + sh_word(there);
            } else {  // nvc
                const std::string fdir = there.substr(0, there.rfind('/'));
                line += "cd " + sh_word(fdir) + " && mkdir -p ${TMPDIR:-/tmp}/blit-nvc && others=$(ls *.vhd *.vhdl 2>/dev/null | grep -vx " + sh_word(there.substr(there.rfind('/') + 1)) +
                        "); exec nvc --std=2008 --work=${TMPDIR:-/tmp}/blit-nvc/work -a --messages=compact $others " + sh_word(there);
            }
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
            for (BuildProblem& b : found) b.path = prefix + b.path;
            why.clear();
        } else if (!explicit_tool) {
            why.clear();  // (none installed, and none asked for by name: blit's own checks alone, said by nobody)
        }
        std::lock_guard l(u.mu);
        u.tool = used, u.why = why, u.found = std::move(found);
        u.file = full;
        u.one_file = used == "verible" || used == "ghdl" || used == "nvc";
        u.ended = true;
        post_wake(Wake::kHdlLint);
    });
}

void App::hdl_lint_done() {
    if (!hdlcheck_) return;
    HdlCheckUi& u = *hdlcheck_;
    std::string tool, why, again, file;
    bool one_file = false;
    std::vector<BuildProblem> found;
    {
        std::lock_guard l(u.mu);
        if (!u.ended) return;
        u.ended = false, u.busy = false;
        tool = u.tool, why = u.why, found = std::move(u.found);
        file = u.file, one_file = u.one_file;
        again = std::exchange(u.again, {});
    }
    if (u.worker.joinable()) u.worker.join();
    // (A lint of one file at a time: that file's heading, the others' kept;
    // of the whole design: one heading, put in the last one's place.)
    u64& id = one_file ? u.lint_files[file] : u.lint;
    if (!id) id = next_doc_id_++;
    build_forget(id);
    if (!why.empty()) notify(why, 1);
    if (!found.empty()) build_crashes(id, "Lint (" + tool + ")" + (one_file ? " " + base_name(file) : std::string()), std::move(found));
    if (!again.empty()) hdl_source_check(again);
    dirty_ = true;
}

bool App::hdl_lint_busy() const {
    if (!hdlcheck_) return false;
    std::lock_guard l(hdlcheck_->mu);
    return hdlcheck_->busy;
}

// "Insert an instance of a module…": the design's modules to choose from;
// the one chosen written at the cursor's line (on it, if it is blank;
// else after it), named u_MODULE (with a number, if its module has one).
void App::hdl_insert_instance() {
    Doc* d = pane_->doc;
    const bool vhdl = d && vhdl_source_name(d->ed.path);
    if (!d || d->read_only || !(vhdl || d->ed.path.ends_with(".sv") || d->ed.path.ends_with(".v") || d->ed.path.ends_with(".svh") || d->ed.path.ends_with(".vh")))
        return notify("Insert an instance in a Verilog, SystemVerilog or VHDL source", 1);
    const std::shared_ptr<const HdlIndex> ix = hdl_index_now();
    if (!ix || ix->modules.empty()) return notify("No Verilog or VHDL modules found: no file list (files.f) in the working folder, and none beside the file in front", 1);
    std::vector<std::string> names, items;
    for (const auto& [name, m] : ix->modules) {
        std::string ports;
        for (const HdlPort& p : m.ports) ports += (ports.empty() ? "" : ", ") + p.name;
        names.push_back(name);
        items.push_back(name + "  (" + ports + ")");
    }
    const u64 doc = d->id;
    find_choose_item("Insert an instance of", std::move(items), [this, doc, names, ix, vhdl](int i) {
        if (i < 0 || static_cast<size_t>(i) >= names.size()) return;
        Pane* where = nullptr;
        Doc* dd = find_doc(doc, &where);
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
        if (where) {
            Pane* const keep = pane_;
            pane_ = where;
            scroll_to_cursor();
            pane_ = keep;
        }
        dirty_ = true;
    });
}

// The instance at the cursor's ports that it leaves out, added at the end
// of its port list: each by the signal of its name in the module it is in
// (`.clk(clk)`), and (all) the others too, left open (`.irq()`).
void App::hdl_connect_ports(bool all) {
    Doc* d = pane_->doc;
    if (!d || d->read_only) return;
    const std::shared_ptr<const HdlIndex> ix = hdl_index_now();
    if (!ix) return notify("No Verilog or VHDL modules found", 1);
    Editor& ed = d->ed;
    const std::string full = full_path(ed.path);
    const u32 line = static_cast<u32>(ed.buf.line_of(ed.cursor())) + 1;
    const HdlModule* outer = nullptr;
    const HdlInstance* in = nullptr;
    for (const auto& [mn, m] : ix->modules)
        for (const HdlInstance& x : m.instances)
            if (x.at.file == full && x.start.line <= line && line <= x.close.line) outer = &m, in = &x;
    if (!in) return notify("The cursor is in no instance of a module", 1);
    const auto target = ix->modules.find(in->module);
    if (target == ix->modules.end()) return notify(in->module + " is not among the design's sources", 1);
    if (std::ranges::any_of(in->conns, [](const HdlConn& c) { return c.port.empty(); })) return notify(in->name + " connects its ports by position", 1);
    if (in->wildcard) return notify(in->name + " connects the rest with .*", 1);
    std::vector<std::string> adds;
    std::string unwired;
    // (VHDL's: `clk => clk`, an output left out `irq => open`; Verilog's: `.clk(clk)`, `.irq()`)
    const bool vhdl = outer->vhdl;
    if (vhdl && in->close.line == in->at.line && in->close.col == in->at.col) return notify(in->name + " has no port map to add to", 1);
    for (const HdlPort& p : target->second.ports) {
        if (std::ranges::any_of(in->conns, [&](const HdlConn& c) { return c.port == p.name; })) continue;
        if (outer->signals.contains(p.name)) adds.push_back(vhdl ? p.name + " => " + p.name : "." + p.name + "(" + p.name + ")");
        else if (all) adds.push_back(vhdl ? p.name + " => open" : "." + p.name + "()");
        else unwired += (unwired.empty() ? "" : ", ") + p.name;
    }
    if (adds.empty())
        return notify(unwired.empty() ? "Every port of " + in->name + " is connected" : "No signal in " + outer->name + " is named as " + in->name + "'s ports left out: " + unwired);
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
    notify(std::string(all ? "Added " : "Connected ") + std::to_string(adds.size()) + (adds.size() == 1 ? " port" : " ports") + " of " + in->name);
    dirty_ = true;
}

}  // namespace blit
