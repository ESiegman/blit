#include "hls.hpp"
#include "amdtools.hpp"
#include "strutil.hpp"
#include "shell.hpp"
#include "tclsession.hpp"

#include <algorithm>
#include <cstdlib>

namespace blit {

namespace {

std::string_view trim(std::string_view s) { return str_trim(s, " \t\r"); }

// A boxed table's row "| a | b |" as its cells, untrimmed.
std::vector<std::string_view> cells(std::string_view line) {
    std::vector<std::string_view> out;
    line = trim(line);
    if (line.size() < 2 || line.front() != '|') return out;
    line.remove_prefix(1);
    if (line.back() == '|') line.remove_suffix(1);
    for (size_t at = 0; at <= line.size();) {
        const size_t bar = std::min(line.find('|', at), line.size());
        out.push_back(line.substr(at, bar - at));
        at = bar + 1;
    }
    return out;
}

// "* Version:        2026.2 (Build ...)" -> "2026.2 (Build ...)"
bool info(std::string_view line, std::string_view key, std::string* out) {
    const std::string_view t = trim(line);
    if (!t.starts_with("* ")) return false;
    const std::string_view rest = t.substr(2);
    if (!rest.starts_with(key) || rest.size() <= key.size() || rest[key.size()] != ':') return false;
    *out = std::string(trim(rest.substr(key.size() + 1)));
    return true;
}

std::string cell(std::string s) {
    for (char& c : s)
        if (c == '|' || c == '\n') c = ' ';
    return s;
}

// The estimates' table has its columns in another order from one version to
// the next (2026.2 has a violation's type, the latency after the interval),
// under a heading of two lines, a word of it over two columns now and then
// ("Latency", over "(cycles)" and "(ns)"): each column by what is over it.
struct Columns {
    std::vector<std::pair<size_t, size_t>> at;  // (each column's place in the line, from the table's +---+---+)
    std::vector<std::string> names;

    void rule(std::string_view line) {
        at.clear();
        for (size_t a = line.find('+'), b; a != std::string_view::npos && (b = line.find('+', a + 1)) != std::string_view::npos; a = b) at.push_back({a, b});
        names.assign(at.size(), "");
    }
    void heading(std::string_view line) {
        for (size_t k = 0; k < at.size(); ++k) {
            // (what is between the bars round the column's middle)
            const size_t mid = (at[k].first + at[k].second) / 2;
            if (mid >= line.size()) continue;
            const size_t a = line.rfind('|', mid), b = line.find('|', mid);
            if (a == std::string_view::npos || b == std::string_view::npos || a == b) continue;
            const std::string_view word = trim(line.substr(a + 1, b - a - 1));
            if (!word.empty()) names[k] += (names[k].empty() ? "" : " ") + std::string(word);
        }
    }
    [[nodiscard]] size_t of(std::string_view name) const { return static_cast<size_t>(std::ranges::find(names, name) - names.begin()); }
};

// "1021 (~0%)" -> "1021 (~0%)"; "-" -> "".
std::string res(std::string_view s) {
    s = trim(s);
    return s == "-" ? std::string() : std::string(s);
}

}  // namespace

bool hls_read_csynth(std::string_view text, HlsReport* out, std::string* why) {
    HlsReport r;
    const std::vector<std::string_view> lines = str_lines(text);
    bool in_table = false, any = false;
    Columns columns;
    for (std::string_view line : lines) {
        const std::string_view t = trim(line);
        if (const size_t of = t.find("Report of '"); t.starts_with("== ") && of != std::string_view::npos) {
            const size_t end = t.find('\'', of + 11);
            if (end != std::string_view::npos) r.top = std::string(t.substr(of + 11, end - of - 11));
            continue;
        }
        std::string v;
        if (info(line, "Version", &v)) {
            r.version = v.substr(0, v.find(" ("));
            continue;
        }
        if (info(line, "Target device", &v)) {
            r.device = v;
            continue;
        }
        if (info(line, "Solution", &v)) {
            r.solution = v.substr(0, v.find(" ("));
            continue;
        }
        // (The clock, where a module's report gives it: "| ap_clk | 10.00 ns | 7.300 ns | 2.70 ns |".)
        if (const std::vector<std::string_view> c = cells(line); c.size() >= 3 && trim(c[0]) == "ap_clk") {
            if (!trim(c[1]).ends_with("ns")) continue;  // (the summary's own row of that name: "| ap_clk | clock | ap_clk |")
            r.clock_target = std::string(trim(c[1]));
            r.clock_estimated = std::string(trim(c[2]));
            continue;
        }
        if (t.starts_with("+ Performance & Resource Estimates") || t.starts_with("* Performance & Resource Estimates")) {
            in_table = true;
            continue;
        }
        if (in_table && t.starts_with("==")) in_table = false;
        if (!in_table) continue;
        if (t.starts_with("+--") && columns.at.empty()) columns.rule(line);
        const std::vector<std::string_view> c = cells(line);
        if (c.size() < 9) continue;
        // (A row's first cell: its depth in spaces, '+' or 'o', its name.)
        std::string_view first = c[0];
        size_t depth = 0;
        while (depth < first.size() && first[depth] == ' ') ++depth;
        first.remove_prefix(depth);
        if (first.size() < 2 || (first[0] != '+' && first[0] != 'o' && first[0] != '*') || first[1] != ' ') {
            if (!any) columns.heading(line);
            continue;
        }
        HlsRow row;
        row.depth = static_cast<int>(depth);
        row.loop = first[0] == 'o';
        row.name = std::string(trim(first.substr(2)));
        const auto at = [&](std::string_view name) {
            const size_t i = columns.of(name);
            return i < c.size() ? std::string(trim(c[i])) : std::string();
        };
        row.issue = at("Issue Type"), row.why = at("Violation Type"), row.slack = at("Slack"), row.latency = at("Latency (cycles)"), row.latency_ns = at("Latency (ns)");
        row.iteration = at("Iteration Latency"), row.interval = at("Interval"), row.trip = at("Trip Count"), row.pipelined = at("Pipelined");
        row.bram = res(at("BRAM")), row.dsp = res(at("DSP")), row.ff = res(at("FF")), row.lut = res(at("LUT")), row.uram = res(at("URAM"));
        for (std::string* s : {&row.issue, &row.why, &row.iteration, &row.interval, &row.trip, &row.slack})
            if (*s == "-") s->clear();
        r.rows.push_back(std::move(row));
        any = true;
    }
    if (!any) {
        if (why) *why = "no \"Performance & Resource Estimates\" table: not a Vitis HLS synthesis report (csynth.rpt)";
        return false;
    }
    if (r.top.empty()) r.top = r.rows.front().name;
    *out = std::move(r);
    return true;
}

bool hls_read_cosim(std::string_view text, HlsReport* out) {
    bool any = false;
    for (std::string_view line : str_lines(text)) {
        const std::vector<std::string_view> c = cells(line);
        if (c.size() < 9) continue;
        const std::string_view rtl = trim(c[0]), status = trim(c[1]);
        if (rtl != "VHDL" && rtl != "Verilog" && rtl != "SystemC") continue;
        if (status == "NA") continue;
        HlsCosim k;
        k.rtl = std::string(rtl), k.status = std::string(status);
        k.latency_min = std::string(trim(c[2])), k.latency_avg = std::string(trim(c[3])), k.latency_max = std::string(trim(c[4]));
        k.interval_min = std::string(trim(c[5])), k.interval_avg = std::string(trim(c[6])), k.interval_max = std::string(trim(c[7]));
        k.total = std::string(trim(c[8]));
        out->cosim.push_back(std::move(k));
        any = true;
    }
    return any;
}

std::string hls_markdown(const HlsReport& r) {
    std::string md = "# HLS: " + r.top + "\n\n";
    std::string about;
    auto also = [&](const std::string& s) {
        if (!s.empty()) about += (about.empty() ? "" : " \xC2\xB7 ") + s;
    };
    if (!r.version.empty()) also("Vitis HLS " + r.version);
    also(r.device);
    if (!r.solution.empty()) also("solution " + r.solution);
    if (!r.clock_target.empty()) also("clock " + r.clock_target + (r.clock_estimated.empty() ? std::string() : ", estimated " + r.clock_estimated));
    if (!about.empty()) md += about + "\n\n";

    // What needs looking at: a loop or module the tool flagged (II not met, timing), a loop not pipelined.
    std::vector<std::string> look;
    for (const HlsRow& row : r.rows) {
        const std::string what = (row.loop ? "Loop `" : "Module `") + row.name + "`";
        if (row.issue == "II") look.push_back(what + ": the initiation interval asked for was not met (" + (row.interval.empty() ? std::string("?") : row.interval) + " achieved" + (row.why.empty() ? std::string() : "; " + str_lower(row.why)) + ")");
        else if (row.issue == "Timing" || row.issue == "timing") look.push_back(what + ": timing not met (slack " + row.slack + " ns)");
        else if (!row.issue.empty()) look.push_back(what + ": " + row.issue);
        if (row.loop && row.pipelined == "no") look.push_back(what + " is not pipelined: each of its " + (row.trip.empty() ? std::string("") : row.trip + " ") + "iterations takes " + (row.iteration.empty() ? std::string("its") : row.iteration) + " cycles in turn");
    }
    if (!look.empty()) {
        md += "## To look at\n\n";
        for (const std::string& l : look) md += "- " + l + "\n";
        md += "\n";
    }

    md += "## Modules and loops\n\n| Module or loop | Latency (cycles) | Latency (ns) | Iteration latency | II | Trip count | Pipelined | Issue | Slack | BRAM | DSP | FF | LUT | URAM |\n|---|---|---|---|---|---|---|---|---|---|---|---|---|---|\n";
    for (const HlsRow& row : r.rows) {
        std::string name;
        for (int d = 0; d < row.depth; ++d) name += "\xC2\xB7 ";
        name += row.loop ? "loop " + row.name : row.name;
        md += "| " + cell(name) + " | " + cell(row.latency) + " | " + cell(row.latency_ns) + " | " + cell(row.iteration) + " | " + cell(row.interval) + " | " + cell(row.trip) + " | " + cell(row.pipelined) + " | " + cell(row.issue) + " | " + cell(row.slack) + " | " + cell(row.bram) + " | " + cell(row.dsp) + " | " + cell(row.ff) + " | " + cell(row.lut) + " | " + cell(row.uram) + " |\n";
    }
    md += "\nII is the initiation interval: how many cycles apart a loop starts its iterations (a module, its calls).\n\n";

    if (!r.cosim.empty()) {
        md += "## C/RTL co-simulation\n\n| RTL | Status | Latency min | avg | max | Interval min | avg | max | Total cycles |\n|---|---|---|---|---|---|---|---|---|\n";
        for (const HlsCosim& k : r.cosim)
            md += "| " + k.rtl + " | " + (k.status == "Pass" ? std::string("Pass") : "**" + k.status + "**") + " | " + k.latency_min + " | " + k.latency_avg + " | " + k.latency_max + " | " + k.interval_min + " | " + k.interval_avg + " | " + k.interval_max + " | " + k.total + " |\n";
        md += "\n";
    }
    return md;
}

std::vector<ReportTable> hls_tables(const HlsReport& r) {
    const auto used = [](const std::string& s) { return s.substr(0, s.find(" (")); };  // ("1021 (~0%)")
    std::vector<ReportTable> out(1);
    out[0].name = "Modules and loops";
    out[0].header = {"Module or loop", "Kind", "In", "Latency (cycles)", "Latency (ns)", "Iteration latency", "II", "Trip count", "Pipelined", "Issue", "Slack", "BRAM", "DSP", "FF", "LUT", "URAM"};
    std::vector<const HlsRow*> in;  // (those a row is in, from the top)
    for (const HlsRow& row : r.rows) {
        while (!in.empty() && in.back()->depth >= row.depth) in.pop_back();
        out[0].rows.push_back({row.name, row.loop ? "loop" : "module", in.empty() ? std::string() : in.back()->name, row.latency, row.latency_ns, row.iteration, row.interval, row.trip, row.pipelined, row.issue, row.slack,
                               used(row.bram), used(row.dsp), used(row.ff), used(row.lut), used(row.uram)});
        in.push_back(&row);
    }
    if (r.cosim.empty()) return out;
    ReportTable& c = out.emplace_back();
    c.name = "C/RTL co-simulation";
    c.header = {"RTL", "Status", "Latency min", "Latency avg", "Latency max", "Interval min", "Interval avg", "Interval max", "Total cycles"};
    for (const HlsCosim& k : r.cosim) c.rows.push_back({k.rtl, k.status, k.latency_min, k.latency_avg, k.latency_max, k.interval_min, k.interval_avg, k.interval_max, k.total});
    return out;
}

namespace {

std::string parent(const std::string& p) { return std::string(path_dir(p)); }
std::string leaf(const std::string& p) { return std::string(path_base(p)); }
int depth_of(const std::string& p) { return static_cast<int>(std::ranges::count(p, '/')); }

// A word for sh: as it is when it is plain (= too), else quoted (shell.hpp).
std::string shq(std::string_view w) { return sh_word(w, "="); }

// A word for Tcl: as it is when it is plain, else in braces.
// A name as one word of Tcl's: as it is, in braces, or with braces of its own (or a \) quoted.
std::string tcl_word(const std::string& w) {
    if (w.find_first_of("{}\\\r\n") != std::string::npos) return tcl_quote(w);
    return !w.empty() && w.find_first_of(" \t;$[]\"#") == std::string::npos ? w : "{" + w + "}";
}

}  // namespace

bool hls_find(const std::vector<std::string>& files, const std::function<std::string(const std::string&)>& read, HlsProject* out) {
    // The unified flow's config: hls_config.cfg, or a .cfg with a [hls] section; the shallowest.
    std::vector<std::string> cfgs;
    for (const std::string& f : files)
        if (f.ends_with(".cfg") && (leaf(f) == "hls_config.cfg" || read(f).find("[hls]") != std::string::npos)) cfgs.push_back(f);
    std::ranges::stable_sort(cfgs, [](const std::string& a, const std::string& b) { return depth_of(a) < depth_of(b); });
    if (!cfgs.empty()) {
        HlsProject p;
        p.unified = true;
        p.dir = parent(cfgs.front());
        p.config = leaf(cfgs.front());
        *out = std::move(p);
        return true;
    }
    // The classic flow's project: PROJECT/hls.app (vivado_hls.app), its solution the folder beside it with a .aps.
    std::vector<std::string> apps;
    for (const std::string& f : files)
        if (leaf(f) == "hls.app" || leaf(f) == "vivado_hls.app") apps.push_back(f);
    std::ranges::stable_sort(apps, [](const std::string& a, const std::string& b) { return depth_of(a) < depth_of(b); });
    if (apps.empty()) return false;
    HlsProject p;
    const std::string proj = parent(apps.front());
    p.tool = leaf(apps.front()) == "vivado_hls.app" ? "vivado_hls" : "vitis_hls";
    p.dir = parent(proj);
    p.project = leaf(proj);
    for (const std::string& f : files)
        if (f.ends_with(".aps") && parent(parent(f)) == proj) {
            p.solution = leaf(parent(f));
            break;
        }
    if (p.solution.empty()) p.solution = "solution1";
    *out = std::move(p);
    return true;
}

std::string hls_place(const std::string& root, HlsProject* p) {
    if (p->unified || !p->project.empty()) return p->dir.empty() ? root : root + "/" + p->dir;
    p->project = leaf(root);
    p->script = p->project + "/.blit-hls.tcl";  // (nothing of blit's outside the folder opened)
    return parent(root);
}

std::string hls_command(const HlsProject& p, HlsStep step) {
    if (p.unified) {
        const std::string cfg = " --config " + shq(p.config) + " --work_dir hls";
        switch (step) {
            case HlsStep::kCsim: return "vitis-run --mode hls --csim" + cfg;
            case HlsStep::kSynth: return "v++ -c --mode hls" + cfg;
            case HlsStep::kCosim: return "vitis-run --mode hls --cosim" + cfg;
        }
    }
    const char* what = step == HlsStep::kCsim ? "csim_design" : step == HlsStep::kSynth ? "csynth_design" : "cosim_design";
    // (A script of its own, given to the tool on its standard input: the project and solution opened, the step run.)
    return "printf '%s\\n' " + shq("open_project " + tcl_word(p.project)) + " " + shq("open_solution " + tcl_word(p.solution)) + " " + shq(what) + " exit > " + shq(p.script) + " && " + p.tool + " -f " + shq(p.script);
}

std::string hls_report_dir(const HlsProject& p) { return p.unified ? std::string("hls") : p.project + "/" + p.solution; }

std::string hls_clangd() {
    return "inc=$(/bin/sh -c " + shq(amd_newest({"Vitis", "Vitis_HLS"}, "include/ap_int.h")) +
           "); inc=${inc%/ap_int.h}; "
           "{ printf 'CompileFlags:\\n  Add: [-xc++, -std=c++14, -Isrc'; [ -n \"$inc\" ] && printf ', -I%s' \"$inc\"; printf ']\\n'; } > .clangd; "
           "[ -n \"$inc\" ] || echo 'no Vitis include folder found (ap_int.h): add -I<Vitis>/include to .clangd' >&2";
}

std::string hls_path(const HlsProject& p) {
    // (Run by the user's login shell: the folders looked through by sh, as
    // zsh stops at a pattern that matches nothing, "no matches found".)
    const std::string program = p.unified ? "vitis-run" : p.tool;
    return "command -v " + program + " >/dev/null 2>&1 || { x=$(/bin/sh -c " + shq(amd_newest({"Vitis", "Vitis_HLS", "Vivado"}, "bin/" + program)) +
           "); [ -z \"$x\" ] || { PATH=\"${x%/*}:$PATH\"; export PATH; }; }; ";
}

}  // namespace blit
