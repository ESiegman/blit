// A Verilog or SystemVerilog source checked as it is opened and saved, and
// its instances made and wired:
//   - blit's own checks of its always blocks (hdlindex.hpp's hdl_checks: a
//     latch, = in a clocked block, <= in a combinational one), under
//     "Checks" and the file's name in the Problems tab;
//   - the design's instances against their modules' ports as they are
//     now (a port the module has that the instance leaves out, one the
//     module has not got), under "Instances' ports";
//   - Verilator's lint (--lint-only, the project's file list given it), or
//     verible-verilog-lint's, run on a worker, under "Lint";
//   - "Insert an instance of a module…": the module chosen from the
//     design's, written at the cursor with its parameters and its ports by
//     name; "Connect the instance's ports to same-named signals" and "Add
//     the instance's missing ports" for the instance at the cursor.
#include <algorithm>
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
    u64 lint = 0;                       // the last lint run's heading
    // The lint run on a worker: what it found (or why it could not run),
    // taken once it has ended; a file saved meanwhile is linted after it.
    std::mutex mu;
    bool busy = false, ended = false;
    std::string tool, why;
    std::vector<BuildProblem> found;
    std::string again;  // (a file saved while one ran)
    std::jthread worker;
};

namespace {

std::string base_name(const std::string& p) {
    const size_t slash = p.rfind('/');
    return slash == std::string::npos ? p : p.substr(slash + 1);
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

// An instance's text for a module: its parameters with their defaults,
// its ports each by name and lined up, `ind` before each line.
std::string instance_text(const HdlModule& m, const std::string& name, const std::string& ind) {
    const std::string in = ind + (ind.find('\t') != std::string::npos ? "\t" : "    ");
    std::string s = ind + m.name;
    std::vector<const HdlParam*> params;
    for (const HdlParam& p : m.params)
        if (!p.local) params.push_back(&p);
    if (!params.empty()) {
        size_t w = 0;
        for (const HdlParam* p : params) w = std::max(w, p->name.size());
        s += " #(\n";
        for (size_t i = 0; i < params.size(); ++i)
            s += in + "." + params[i]->name + std::string(w - params[i]->name.size(), ' ') + "(" + params[i]->value + ")" + (i + 1 < params.size() ? ",\n" : "\n");
        s += ind + ")";
    }
    s += " " + name + " (";
    size_t w = 0;
    for (const HdlPort& p : m.ports) w = std::max(w, p.name.size());
    for (size_t i = 0; i < m.ports.size(); ++i)
        s += "\n" + in + "." + m.ports[i].name + std::string(w - m.ports[i].name.size(), ' ') + "(" + m.ports[i].name + ")" + (i + 1 < m.ports.size() ? "," : "");
    s += m.ports.empty() ? ");\n" : "\n" + ind + ");\n";
    return s;
}

}  // namespace

void App::hdl_source_check(const std::string& path) {
    const std::string full = full_path(path);
    if (full.empty() || is_remote(full)) return;
    if (!hdlcheck_) hdlcheck_ = std::make_shared<HdlCheckUi>();
    HdlCheckUi& u = *hdlcheck_;
    std::string text;
    bool have = false;
    for (Doc* d : open_docs())
        if (d->ed.path == full && !d->loading) text = d->ed.buf.text(0, d->ed.buf.size()), have = true;
    if (!have && !fs_read(full, &text, 16u << 20)) return;
    // blit's own checks of the file's always blocks.
    u64& id = u.checks[full];
    if (!id) id = next_doc_id_++;
    build_forget(id);
    if (cfg_.hdl_checks) {
        std::vector<BuildProblem> found;
        for (const HdlCheck& c : hdl_checks(text)) {
            BuildProblem b;
            b.path = full, b.line = c.line, b.col = c.col, b.severity = 2, b.message = c.message, b.code = "blit";
            found.push_back(std::move(b));
        }
        if (!found.empty()) build_crashes(id, "Checks " + base_name(full), std::move(found));
    }
    // The design's instances against their modules' ports as they are now.
    if (const std::shared_ptr<const HdlIndex> ix = hdl_index_now()) {
        std::vector<BuildProblem> found;
        for (const auto& [mname, m] : ix->modules)
            for (const HdlInstance& in : m.instances) {
                const auto target = ix->modules.find(in.module);
                if (target == ix->modules.end()) continue;
                const HdlModule& tm = target->second;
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
    // The lint, on a worker.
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
    hdl_project_list(&list);
    const bool explicit_tool = tool != "auto";
    u.worker = std::jthread([&u, full, list, tool, explicit_tool](std::stop_token stop) {
        auto run = [&](const std::string& prog, std::string* out, std::string* why) {
            const std::string dir = list.empty() ? full.substr(0, full.rfind('/')) : list.substr(0, list.rfind('/'));
            std::string line = "cd " + sh_word(dir) + " && exec ";
            if (prog == "verilator") {
                line += "verilator --lint-only -Wall -Wno-fatal -Wno-DECLFILENAME -Wno-MULTITOP --bbox-unsup ";
                line += list.empty() ? sh_word(full) + " -y " + sh_word(dir) : "-f " + sh_word(list);
            } else {
                line += "verible-verilog-lint " + sh_word(full);
            }
            std::string err;
            int code = 0;
            const bool ran = engine_capture("", {"/bin/sh", "-c", line}, "", 120'000, stop, out, &err, &code, why);
            *out += err;
            return ran && code != 127;
        };
        std::string out, why, used;
        std::vector<BuildProblem> found;
        for (const std::string prog : {"verilator", "verible"}) {
            if (tool != "auto" && tool != prog) continue;
            out.clear();
            if (run(prog, &out, &why)) {
                used = prog;
                break;
            }
            if (why.empty()) why = not_installed(prog == "verible" ? "verible-verilog-lint" : prog, "");
        }
        if (!used.empty()) {
            const std::string dir = list.empty() ? full.substr(0, full.rfind('/')) : list.substr(0, list.rfind('/'));
            found = lint_lines(out, dir, used == "verilator");
            why.clear();
        } else if (!explicit_tool) {
            why.clear();  // (neither installed, and none asked for by name: blit's own checks alone, said by nobody)
        }
        std::lock_guard l(u.mu);
        u.tool = used, u.why = why, u.found = std::move(found);
        u.ended = true;
        post_wake(Wake::kHdlLint);
    });
}

void App::hdl_lint_done() {
    if (!hdlcheck_) return;
    HdlCheckUi& u = *hdlcheck_;
    std::string tool, why, again;
    std::vector<BuildProblem> found;
    {
        std::lock_guard l(u.mu);
        if (!u.ended) return;
        u.ended = false, u.busy = false;
        tool = u.tool, why = u.why, found = std::move(u.found);
        again = std::exchange(u.again, {});
    }
    if (u.worker.joinable()) u.worker.join();
    if (!u.lint) u.lint = next_doc_id_++;
    build_forget(u.lint);
    if (!why.empty()) notify(why, 1);
    if (!found.empty()) build_crashes(u.lint, "Lint (" + tool + ")", std::move(found));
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
    if (!d || d->read_only || !(d->ed.path.ends_with(".sv") || d->ed.path.ends_with(".v") || d->ed.path.ends_with(".svh") || d->ed.path.ends_with(".vh")))
        return notify("Insert an instance in a Verilog or SystemVerilog source", 1);
    const std::shared_ptr<const HdlIndex> ix = hdl_index_now();
    if (!ix || ix->modules.empty()) return notify("No Verilog modules found: no file list (files.f) in the working folder, and none beside the file in front", 1);
    std::vector<std::string> names, items;
    for (const auto& [name, m] : ix->modules) {
        std::string ports;
        for (const HdlPort& p : m.ports) ports += (ports.empty() ? "" : ", ") + p.name;
        names.push_back(name);
        items.push_back(name + "  (" + ports + ")");
    }
    const u64 doc = d->id;
    find_choose_item("Insert an instance of", std::move(items), [this, doc, names, ix](int i) {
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
                if (above.compare(w, 6, "module") == 0) ind += above.find('\t') < w ? "\t" : "    ";
                break;
            }
        // (a name none of the file's modules has for an instance)
        const std::string full = full_path(ed.path);
        auto taken = [&](const std::string& n) {
            for (const auto& [mn, mm] : ix->modules)
                if (mm.at.file == full && std::ranges::any_of(mm.instances, [&](const HdlInstance& in) { return in.name == n; })) return true;
            return false;
        };
        std::string name = "u_" + m.name;
        for (int k = 2; taken(name); ++k) name = "u_" + m.name + "_" + std::to_string(k);
        const std::string text = instance_text(m, name, ind);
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
    if (!ix) return notify("No Verilog modules found", 1);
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
    for (const HdlPort& p : target->second.ports) {
        if (std::ranges::any_of(in->conns, [&](const HdlConn& c) { return c.port == p.name; })) continue;
        if (outer->signals.contains(p.name)) adds.push_back("." + p.name + "(" + p.name + ")");
        else if (all) adds.push_back("." + p.name + "()");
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
