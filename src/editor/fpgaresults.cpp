#include "fpgaresults.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <tuple>

#include "buildscan.hpp"
#include "strutil.hpp"
#include "json.hpp"
#include "runfeed.hpp"
#include "uri.hpp"

namespace blit {

namespace {

std::string_view trim(std::string_view s) { return str_trim(s, " \t\r"); }

bool number(std::string_view s, double* out) {
    s = trim(s);
    if (s.starts_with('+')) s.remove_prefix(1);
    if (s.empty()) return false;
    const auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), *out);
    return ec == std::errc() && p == s.data() + s.size() && std::isfinite(*out);
}

const double kUnknown = std::nan("");

// (A figure that may not be known: then nothing.)
std::string fmt(const char* f, double v) {
    if (std::isnan(v)) return {};
    char buf[64];
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-nonliteral"  // (f is one of this file's own, each with one double)
    std::snprintf(buf, sizeof buf, f, v);
#pragma GCC diagnostic pop
    return buf;
}

std::string count(double v) { return fmt("%.0f", v); }

std::string pct(double p) {
    if (p == 0) return "0%";
    return fmt(p < 1 ? "%.2f%%" : p < 10 ? "%.1f%%" : "%.0f%%", p);
}

// The unit a power is said in, and how many of it a watt is: W down to 10
// mW, as an FPGA's is said, then the one it is a tenth of or more.
std::pair<const char*, double> power_unit(double watts) {
    const double w = std::fabs(watts);
    if (w == 0 || w >= 0.01) return {"W", 1};
    if (w >= 1e-4) return {"mW", 1e3};
    if (w >= 1e-7) return {"\xC2\xB5W", 1e6};
    return {"nW", 1e9};
}

std::string power_text(double watts) {
    const auto [unit, times] = power_unit(watts);
    return fmt("%.3f", watts * times) + " " + unit;
}

}  // namespace

std::string fpga_use_kind(std::string_view name) {
    const std::string n = str_lower(name);
    auto has = [&](std::string_view w) { return n.find(w) != std::string::npos; };
    if (has("uram")) return "URAM";
    if (has("block ram") || has("bram") || n.starts_with("ramb") || has("_ram") || has("ebr") || has("dp16kd") || has("pdpw16kd") || has("lram") || has("block rams") || has("m9k") || has("m10k") || has("m20k") || n == "dpb" || n == "dpx9b" || n == "sdpb" || n == "sdpx9b") return "BRAM";
    if (has("dsp") || has("mult") || has("mac16")) return "DSP";
    if (has("lut") || has("_comb") || n == "icestorm_lc") return "LUT";
    if (has("register") || has("dff") || has("_ffx") || n.ends_with("_ff") || n == "ff" || (n.starts_with("fd") && n.size() == 4)) return "FF";
    if (has("bufg") || n == "sb_gb" || has("dcc") || has("global clock")) return "Clock";
    if (n.starts_with("iob33")) return {};  // (nextpnr's parts of a 7-series pad, which it counts too: PAD)
    if (n == "pad" || has("iob") || has("pio") || has("i/o") || n.ends_with("_io") || n == "sb_io" || n == "io") return "IO";
    return {};
}

namespace {

// Vivado's Design State as how late a stage it is: routed beats placed beats synthesised.
u8 stage_rank(std::string_view state, std::string_view name) {
    const std::string s = str_lower(state), f = str_lower(name);
    for (const std::string* w : {&s, &f}) {
        if (w->find("rout") != std::string::npos) return 4;
        if (w->find("place") != std::string::npos || w->find("phys") != std::string::npos) return 3;
        if (w->find("opt") != std::string::npos) return 2;
        if (w->find("synth") != std::string::npos) return 1;
    }
    return 1;
}

// "| Key   : Value" in Vivado's heading block.
std::string heading_value(const std::vector<std::string_view>& lines, std::string_view key) {
    for (const std::string_view l : lines) {
        std::string_view t = trim(l);
        if (!t.starts_with("| ")) continue;
        t = trim(t.substr(2));
        if (!t.starts_with(key)) continue;
        t = trim(t.substr(key.size()));
        if (t.starts_with(':')) return std::string(trim(t.substr(1)));
    }
    return {};
}

// A table's columns as a row of dashes sets them out ("-------  ------"): each column's first byte.
std::vector<size_t> dash_columns(std::string_view dash) {
    std::vector<size_t> cols;
    for (size_t c = 0; c < dash.size();) {
        if (dash[c] != '-') {
            ++c;
            continue;
        }
        cols.push_back(c);
        while (c < dash.size() && dash[c] == '-') ++c;
    }
    return cols;
}

std::vector<std::string_view> cut(std::string_view row, const std::vector<size_t>& cols) {
    std::vector<std::string_view> out;
    for (size_t k = 0; k < cols.size(); ++k) {
        const size_t a = cols[k], b = k + 1 < cols.size() ? cols[k + 1] : row.size();
        out.push_back(a < row.size() ? trim(row.substr(a, std::min(b, row.size()) - a)) : std::string_view());
    }
    return out;
}

bool dashes(std::string_view l) {
    const std::string_view t = trim(l);
    return !t.empty() && t.find_first_not_of("- ") == std::string_view::npos;
}

FpgaClock& clock_named(FpgaResults* r, std::string_view name) {
    for (FpgaClock& c : r->clocks)
        if (c.name == name) return c;
    r->clocks.push_back({});
    r->clocks.back().name = std::string(name);
    return r->clocks.back();
}

// A clock by its net as nextpnr has it: "clk$SB_IO_IN_$glb_clk" (made global) is clk; one yosys named ("$abc$125147$aiger$o100") is itself.
std::string_view net_clock(std::string_view net) { return net.substr(0, net.starts_with('$') ? net.size() : std::min(net.find('$'), net.size())); }

// ---------------------------------------------------------------- Vivado

bool vivado_utilization(std::string_view name, const std::vector<std::string_view>& lines, FpgaResults* r) {
    std::vector<FpgaUse> use;
    std::string_view section;  // (the numbered heading over the table: "2. Slice Logic Distribution" repeats the first's rows, left out)
    for (size_t i = 0; i < lines.size(); ++i) {
        const std::string_view h = trim(lines[i]);
        if (!h.empty() && std::isdigit(static_cast<unsigned char>(h[0])) && i + 1 < lines.size() && dashes(lines[i + 1])) section = h;
        if (section.find("Distribution") != std::string_view::npos) continue;
        if (!h.starts_with('|') || h.find("Site Type") == std::string_view::npos || h.find("| Used") == std::string_view::npos || h.find("Available") == std::string_view::npos) continue;
        // (the columns by the header's names)
        std::vector<std::string_view> head;
        for (size_t at = 1; at < h.size();) {
            const size_t e = std::min(h.find('|', at), h.size());
            head.push_back(trim(h.substr(at, e - at)));
            at = e + 1;
        }
        const auto col = [&](std::string_view w) { return static_cast<size_t>(std::ranges::find(head, w) - head.begin()); };
        const size_t c_used = col("Used"), c_avail = col("Available");
        if (c_used >= head.size() || c_avail >= head.size()) continue;
        size_t j = i + 1;
        for (; j < lines.size(); ++j) {
            const std::string_view l = trim(lines[j]);
            if (l.starts_with('+')) continue;
            if (!l.starts_with('|')) break;
            std::vector<std::string_view> cells;
            for (size_t at = 1; at < l.size();) {
                const size_t e = std::min(l.find('|', at), l.size());
                cells.push_back(l.substr(at, e - at));
                at = e + 1;
            }
            // (a top row: its name one space in; those under it are further in)
            if (cells.size() <= std::max(c_used, c_avail) || cells[0].size() < 2 || cells[0][0] != ' ' || cells[0][1] == ' ') continue;
            FpgaUse u;
            u.name = std::string(trim(cells[0]));
            if (!number(cells[c_used], &u.used) || !number(cells[c_avail], &u.available)) continue;
            u.kind = fpga_use_kind(u.name);
            if (std::ranges::find(use, u.name, &FpgaUse::name) == use.end()) use.push_back(std::move(u));
        }
        i = j - 1;
    }
    if (use.empty()) return false;
    const std::string state = heading_value(lines, "Design State");
    const u8 rank = stage_rank(state, name);
    if (rank < r->use_rank) return true;
    r->use = std::move(use);
    r->use_rank = rank;
    r->tool = "Vivado";
    if (const std::string d = heading_value(lines, "Device"); !d.empty()) r->device = d;
    if (!state.empty()) r->state = state;
    return true;
}

bool vivado_timing(std::string_view name, const std::vector<std::string_view>& lines, FpgaResults* r) {
    // The Design Timing Summary: "WNS(ns)  TNS(ns)  TNS Failing Endpoints ...", dashes, its figures.
    bool design = false;
    double f[6] = {};
    std::vector<FpgaClock> clocks;
    std::vector<std::pair<std::string, double>> freqs;
    for (size_t i = 0; i + 2 < lines.size(); ++i) {
        const std::string_view t = trim(lines[i]);
        if (!dashes(lines[i + 1])) continue;
        if (t.starts_with("WNS(ns)") && t.find("WHS(ns)") != std::string_view::npos) {
            const std::vector<std::string_view> w = str_words(lines[i + 2]);
            if (w.size() < 6) continue;
            double v[6];
            for (size_t k = 0; k < 6; ++k)
                if (!number(w[k], &v[k])) v[k] = kUnknown;  // ("NA": it has no such path)
            if (std::isnan(v[0]) && std::isnan(v[4])) continue;
            std::ranges::copy(v, f);
            design = true;
        } else if (t.starts_with("Clock ") && t.find("WNS(ns)") != std::string_view::npos && t.find("WHS(ns)") != std::string_view::npos) {
            // The Intra Clock Table: each clock's own (a clock with no paths has blanks).
            const std::vector<size_t> cols = dash_columns(lines[i + 1]);
            for (size_t j = i + 2; j < lines.size() && !trim(lines[j]).empty(); ++j) {
                const std::vector<std::string_view> c = cut(lines[j], cols);
                if (c.size() < 7 || c[0].empty()) continue;
                FpgaClock k;
                k.name = std::string(c[0]);
                k.slack = number(c[1], &k.wns) && number(c[2], &k.tns);
                if (!number(c[5], &k.whs)) k.whs = kUnknown;
                if (!number(c[6], &k.ths)) k.ths = kUnknown;
                if (k.slack) clocks.push_back(std::move(k));
            }
        } else if (t.starts_with("Clock ") && t.find("Frequency(MHz)") != std::string_view::npos) {
            // The Clock Summary: each clock's frequency (a generated clock's name set further in).
            const std::vector<size_t> cols = dash_columns(lines[i + 1]);
            for (size_t j = i + 2; j < lines.size() && !trim(lines[j]).empty(); ++j) {
                const std::vector<std::string_view> c = cut(lines[j], cols);
                double mhz = 0;
                if (c.size() >= 2 && !c[0].empty() && number(c.back(), &mhz)) freqs.emplace_back(std::string(c[0]), mhz);
            }
        }
    }
    if (!design && clocks.empty()) return false;
    const std::string state = heading_value(lines, "Design State");
    const u8 rank = stage_rank(state, name);
    if (rank < r->timing_rank) return true;
    r->timing_rank = rank;
    r->tool = "Vivado";
    if (const std::string d = heading_value(lines, "Device"); !d.empty() && r->device.empty()) r->device = d;  // (report_utilization's names the part whole)
    if (!state.empty() && r->state.empty()) r->state = state;
    if (design) {
        r->timing = true;
        r->wns = f[0], r->tns = f[1], r->failing = std::isnan(f[2]) ? 0 : static_cast<u32>(f[2]), r->whs = f[4], r->ths = f[5];
    }
    if (!clocks.empty()) r->clocks = std::move(clocks);
    for (const auto& [n, mhz] : freqs)
        for (FpgaClock& c : r->clocks)
            if (c.name == n) c.wanted = mhz;
    return true;
}

// ---------------------------------------------------------------- nextpnr

// A boxed table's row as its cells ("| a | b |" -> a, b); none if it is not one.
std::vector<std::string_view> box_cells(std::string_view l) {
    std::vector<std::string_view> cells;
    l = trim(l);
    if (!l.starts_with('|')) return cells;
    for (size_t at = 1; at < l.size();) {
        const size_t e = std::min(l.find('|', at), l.size());
        if (e > at || e < l.size()) cells.push_back(trim(l.substr(at, e - at)));
        at = e + 1;
    }
    if (!cells.empty() && cells.back().empty() && l.ends_with('|')) cells.pop_back();
    return cells;
}

// Which report_* a Vivado report is, by its heading's Command ("report_power -file power.rpt" -> "report_power").
std::string vivado_command(const std::vector<std::string_view>& lines) {
    const std::string c = heading_value(lines, "Command");
    return c.substr(0, c.find(' '));
}

// "0.071", "<0.001": a table's watts.
bool watts_cell(std::string_view cell, FpgaPower* p) {
    p->less = cell.starts_with('<');
    if (p->less) cell.remove_prefix(1);
    return number(cell, &p->watts);
}

// report_power's summary: "| Total On-Chip Power (W)  | 0.123 |", and the
// rest of its key | value rows; then what each kind of component and each
// instance has of it ("| On-Chip | Power (W) | Used | ...", "| Name | Power (W) |").
bool vivado_power(const std::vector<std::string_view>& lines, FpgaResults* r) {
    bool any = false;
    std::string activity, matched;
    std::vector<FpgaPower> kinds, instances;
    std::vector<FpgaPower>* table = nullptr;
    for (const std::string_view l : lines) {
        const std::vector<std::string_view> c = box_cells(l);
        if (c.size() >= 2 && c[1] == "Power (W)" && (c[0] == "On-Chip" || c[0] == "Name")) {
            table = c[0] == "Name" ? &instances : &kinds;
            table->clear();
            continue;
        }
        if (table && !trim(l).starts_with('+')) {
            FpgaPower p;
            if (c.size() < 2) {
                table = nullptr;
            } else {
                // (A kind's own kinds are set in under it: they are in its number. The first instance is the whole.)
                const std::string_view raw = trim(l);
                const bool under = raw.size() > 2 && raw[1] == ' ' && raw[2] == ' ';
                if (table == &kinds && (under || c[0] == "Total")) continue;
                if (watts_cell(c[1], &p)) p.name = std::string(c[0]), table->push_back(std::move(p));
                continue;
            }
        }
        if (c.size() != 2) continue;
        double v = 0;
        const bool n = number(c[1].substr(0, c[1].find_first_of(" *")), &v);
        if (c[0] == "Total On-Chip Power (W)" && n) r->watts = v, any = true;
        else if (c[0] == "Dynamic (W)" && n) r->dynamic = v;
        else if (c[0] == "Device Static (W)" && n) r->device_static = v;
        else if (c[0] == "Junction Temperature (C)" && n) r->junction = v;
        else if (c[0] == "Confidence Level") r->confidence = std::string(c[1]);
        else if (c[0] == "Simulation Activity File" && c[1] != "---") activity = std::string(c[1]);
        else if (c[0] == "Design Nets Matched" && c[1] != "NA") {  // ("97%  (34/35)")
            const size_t open = c[1].find('(');
            matched = std::string(trim(c[1].substr(0, open))) + (open < c[1].size() ? " " + std::string(c[1].substr(open)) : std::string()) + " of the nets";
        }
    }
    if (!any) return false;
    if (!instances.empty()) instances.erase(instances.begin());
    r->activity = std::move(activity), r->annotated = std::move(matched);
    r->power_kinds = std::move(kinds), r->power_instances = std::move(instances);
    r->power = true;
    r->tool = "Vivado";
    if (const std::string d = heading_value(lines, "Device"); !d.empty() && r->device.empty()) r->device = d;
    return true;
}

// What blit's own script says of the activity a report is worked out with
// (poweractivity.cpp): "blit: activity of tb/dut in tb.vcd, 0 ps to 125 ns".
void activity_said(const std::vector<std::string_view>& lines, FpgaResults* r) {
    constexpr std::string_view kSaid = "blit: activity of ";
    if (!r->power) return;
    for (const std::string_view l : lines)
        if (l.starts_with(kSaid)) r->activity = std::string(trim(l.substr(kSaid.size())));
}

// OpenSTA's report_power: "Sequential  2.99e-04  3.58e-05  2.96e-10  3.35e-04
// 46.9%" for each group and the total (internal, switching, leakage,
// total), then with -highest_power_instances the same four before an
// instance's name; and report_activity_annotation's "saif  937",
// "unannotated  0" (pins). Of several reports, the last.
bool sta_power(const std::vector<std::string_view>& lines, FpgaResults* r) {
    bool any = false, table = false, instances = false;
    double had = 0, pins = 0;
    std::vector<FpgaPower> groups, top;
    for (const std::string_view l : lines) {
        const std::vector<std::string_view> w = str_words(l);
        if (w.size() == 5 && w[0] == "Group" && w[1] == "Internal" && w[4] == "Total") {
            table = true, instances = false;
            groups.clear();
            continue;
        }
        if (w.size() == 4 && w[0] == "Internal" && w[1] == "Switching" && w[2] == "Leakage" && w[3] == "Total") {
            instances = true, table = false;
            top.clear();
            continue;
        }
        double v[4];
        auto four = [&](size_t from) {
            for (size_t i = 0; i < 4; ++i)
                if (from + i >= w.size() || !number(w[from + i], &v[i])) return false;
            return true;
        };
        if (table && w.size() == 6 && four(1)) {
            if (w[0] != "Total") {
                groups.push_back({std::string(w[0]), v[3], false});
                continue;
            }
            r->watts = v[3], r->dynamic = v[0] + v[1], r->device_static = v[2], r->junction = 0;
            r->confidence.clear();
            table = false, any = true;
        } else if (instances && w.size() == 5 && four(0)) {
            top.push_back({std::string(w[4]), v[3], false});
        } else if (double n = 0; w.size() == 2 && !table && !instances && number(w[1], &n)) {
            const bool from = w[0] == "saif" || w[0] == "vcd";
            if (from) had += n;
            if (from || w[0] == "unannotated" || w[0] == "input" || w[0] == "user") pins += n;
        }
    }
    if (!any) return false;
    r->power = true;
    r->tool = "OpenSTA";
    r->annotated = had > 0 ? pct(100 * had / pins) + " (" + count(had) + "/" + count(pins) + ") of the pins" : std::string();
    r->power_kinds = std::move(groups), r->power_instances = std::move(top);
    return true;
}

// report_methodology's and report_drc's summary table: "| Rule | Severity | Description | Violations |"
// (the last headed "Checks" in 2026.2's report_methodology).
bool vivado_rules(const std::vector<std::string_view>& lines, std::vector<FpgaCheck>* out) {
    bool table = false, any = false;
    std::vector<FpgaCheck> got;
    for (const std::string_view l : lines) {
        const std::vector<std::string_view> c = box_cells(l);
        if (c.size() == 4 && c[0] == "Rule" && c[1] == "Severity" && (c[3] == "Violations" || c[3] == "Checks")) {
            table = any = true;
            continue;
        }
        if (!table) {
            if (trim(l).starts_with("Violations found:") || trim(l).starts_with("Checks found:")) any = true;  // (none broken: no table)
            continue;
        }
        if (trim(l).starts_with('+')) continue;
        if (c.size() != 4) {
            table = false;
            continue;
        }
        double n = 0;
        if (!number(c[3], &n)) continue;
        got.push_back({std::string(c[0]), std::string(c[1]), std::string(c[2]), static_cast<u32>(n)});
    }
    if (!any) return false;
    *out = std::move(got);
    return true;
}

// report_cdc's rules: "Critical  CDC-1  4  1-bit unknown CDC circuitry" (its
// Summary by Type), boxed or set out under dashes; 2026.2's have the rule
// first, "CDC-3  Info  9  1-bit synchronized with ASYNC_REG property".
bool vivado_cdc(const std::vector<std::string_view>& lines, FpgaResults* r) {
    std::vector<FpgaCheck> got;
    for (const std::string_view l : lines) {
        std::vector<std::string_view> w;
        if (const std::vector<std::string_view> c = box_cells(l); c.size() >= 4) w = c;
        else w = str_words(l);
        if (w.size() >= 4 && w[0].starts_with("CDC-")) std::swap(w[0], w[1]);
        if (w.size() < 4 || (w[0] != "Critical" && w[0] != "Warning" && w[0] != "Info") || !w[1].starts_with("CDC-")) continue;
        double n = 0;
        if (!number(w[2], &n)) continue;
        std::string what;
        if (box_cells(l).size() >= 4) what = std::string(w[3]);
        else {
            const size_t at = l.find(w[3]);
            what = std::string(trim(l.substr(at)));
        }
        if (std::ranges::find(got, std::string(w[1]), &FpgaCheck::id) == got.end()) got.push_back({std::string(w[1]), std::string(w[0]), what, static_cast<u32>(n)});
    }
    if (got.empty() && vivado_command(lines) != "report_cdc") return false;
    r->cdc = std::move(got);
    r->has_cdc = true;
    r->tool = "Vivado";
    return true;
}

bool nextpnr_json(const json::Doc& d, FpgaResults* r) {
    const json::Value u = d.root()["utilization"], f = d.root()["fmax"];
    if (!u.is_object() && !f.is_object()) return false;
    if (u.is_object()) {
        r->use.clear();
        for (const json::Value b : u) {
            FpgaUse x;
            x.name = std::string(b.key());
            x.used = b["used"].number();
            x.available = b["available"].number();
            x.kind = fpga_use_kind(x.name);
            r->use.push_back(std::move(x));
        }
        r->use_rank = 5;
    }
    if (f.is_object()) {
        r->clocks.clear();
        for (const json::Value c : f) {
            const std::string_view full = c.key();
            FpgaClock& k = clock_named(r, net_clock(full));
            const std::string rise = "posedge " + std::string(full), fall = "negedge " + std::string(full);
            for (const json::Value p : d.root()["critical_paths"]) {
                const std::string_view from = p["from"].str(), to = p["to"].str();
                k.opposite = k.opposite || (from == rise && to == fall) || (from == fall && to == rise);
            }
            k.mhz = c["achieved"].number();
            k.wanted = c["constraint"].number();
        }
        r->timing_rank = 5;
    }
    r->tool = "nextpnr";
    return true;
}

bool nextpnr_log(const std::vector<std::string_view>& lines, FpgaResults* r) {
    bool took = false;
    std::vector<FpgaUse> use;
    std::vector<std::string_view> opposite;  // (the clocks whose worst path, just reported, is between opposite edges)
    bool in_use = false;
    for (const std::string_view raw : lines) {
        std::string_view l = raw;
        std::string_view head;
        for (const std::string_view h : {"Info: ", "ERROR: ", "Warning: "})
            if (l.starts_with(h)) {
                head = h;
                l = l.substr(h.size());
                break;
            }
        if (head.empty()) {
            in_use = false;
            continue;
        }
        const std::string_view t = trim(l);
        if (t == "Device utilisation:" || t == "Device utilization:") {
            in_use = true;
            use.clear();
            continue;
        }
        if (in_use) {
            // "         ICESTORM_LC:     103/   1280     8%"
            const size_t colon = t.find(':'), slash = t.find('/');
            FpgaUse u;
            if (colon != std::string_view::npos && slash != std::string_view::npos && slash > colon && number(t.substr(colon + 1, slash - colon - 1), &u.used)) {
                const std::vector<std::string_view> w = str_words(t.substr(slash + 1));
                if (!w.empty() && number(w[0], &u.available)) {
                    u.name = std::string(trim(t.substr(0, colon)));
                    u.kind = fpga_use_kind(u.name);
                    use.push_back(std::move(u));
                    continue;
                }
            }
            in_use = false;
        }
        // "Max frequency for clock 'clk$SB_IO_IN_$glb_clk': 48.31 MHz (PASS at 12.00 MHz)" (the last of each is the routed one),
        // after the report of its worst path.
        if (bool other = false; t.starts_with("Critical path report for clock '")) {
            const std::string_view clock = nextpnr_path_clock(t, &other);
            std::erase(opposite, clock);
            if (other) opposite.push_back(clock);
            continue;
        }
        if (const std::string_view rest = nextpnr_fmax(t); !rest.empty()) {
            const size_t q = rest.find("': ");
            if (q == std::string_view::npos) continue;
            const std::string_view full = rest.substr(0, q);
            const std::vector<std::string_view> w = str_words(rest.substr(q + 3));
            double mhz = 0, wanted = 0;
            if (w.size() < 2 || !number(w[0], &mhz) || w[1] != "MHz") continue;
            if (w.size() >= 5) number(w[4], &wanted);
            if (r->timing_rank > 4) continue;
            FpgaClock& k = clock_named(r, net_clock(full));
            k.mhz = mhz, k.wanted = wanted, k.opposite = std::erase(opposite, full) > 0;
            r->timing_rank = 4;
            r->tool = "nextpnr";
            took = true;
        }
    }
    if (!use.empty() && r->use_rank <= 4) {
        r->use = std::move(use);
        r->use_rank = 4;
        r->tool = "nextpnr";
        took = true;
    }
    return took;
}

// ---------------------------------------------------------------- yosys

bool yosys_json(const json::Doc& d, FpgaResults* r) {
    json::Value cells = d.root()["design"]["num_cells_by_type"];
    if (!cells.is_object())
        for (const json::Value m : d.root()["modules"])
            if (m["num_cells_by_type"].is_object()) cells = m["num_cells_by_type"];
    if (!cells.is_object()) return false;
    if (r->use_rank > 1) return true;
    r->use.clear();
    for (const json::Value c : cells) {
        FpgaUse u;
        u.name = std::string(c.key());
        u.used = c.number();
        u.kind = fpga_use_kind(u.name);
        r->use.push_back(std::move(u));
    }
    r->use_rank = 1;
    if (r->tool.empty()) r->tool = "yosys";
    return true;
}

bool yosys_stat(const std::vector<std::string_view>& lines, FpgaResults* r) {
    // "=== name ===" sections, each with its cells' count and the cells by
    // type under it: "     SB_CARRY   24" (older), or "       24   SB_CARRY"
    // under "31 cells"; the last section's (the design hierarchy's, or the
    // one module's).
    std::vector<FpgaUse> last, cur;
    bool section = false, cells = false;
    for (const std::string_view l : lines) {
        const std::string_view t = trim(l);
        if (t.starts_with("=== ") && t.ends_with(" ===")) {
            if (!cur.empty()) last = std::move(cur);
            cur.clear();
            section = true;
            cells = false;
            continue;
        }
        if (!section) continue;
        if (t.starts_with("Number of cells:") || (t.ends_with(" cells") && str_words(t).size() == 2)) {
            cells = true;
            cur.clear();
            continue;
        }
        if (!cells) continue;
        const std::vector<std::string_view> w = str_words(t);
        if (w.size() == 2 && w[1] == "submodules") {  // (modules of the design's own, not cells)
            cells = false;
            continue;
        }
        double n = 0;
        double m = 0;
        if (w.size() == 2 && !number(w[0], &m) && number(w[1], &n)) {
            cur.push_back({std::string(w[0]), fpga_use_kind(w[0]), n, 0});
        } else if (w.size() == 2 && number(w[0], &n) && !w[1].empty() && !std::isdigit(static_cast<unsigned char>(w[1][0]))) {
            cur.push_back({std::string(w[1]), fpga_use_kind(w[1]), n, 0});
        } else {
            cells = false;
        }
    }
    if (!cur.empty()) last = std::move(cur);
    if (last.empty()) return false;
    if (r->use_rank <= 1) {
        r->use = std::move(last);
        r->use_rank = 1;
        if (r->tool.empty()) r->tool = "yosys";
    }
    return true;
}

// ---------------------------------------------------------------- Lattice

bool lattice_map(const std::vector<std::string_view>& lines, FpgaResults* r) {
    // "Number of LUT4s:   41 out of 32256 (0%)" (those further in, parts of one above, left out)
    std::vector<FpgaUse> use;
    std::string device;
    for (const std::string_view l : lines) {
        const std::string_view t = trim(l);
        if (t.starts_with("Device:") && device.empty()) device = std::string(trim(t.substr(7)));
        if (!t.starts_with("Number of ")) continue;
        const size_t colon = t.find(':'), of = t.find(" out of ");
        if (colon == std::string_view::npos || of == std::string_view::npos || of < colon) continue;
        FpgaUse u;
        const std::vector<std::string_view> w = str_words(t.substr(of + 8));
        if (!number(t.substr(colon + 1, of - colon - 1), &u.used) || w.empty() || !number(w[0], &u.available)) continue;
        u.name = std::string(t.substr(10, colon - 10));
        u.kind = fpga_use_kind(u.name);
        use.push_back(std::move(u));
    }
    if (use.empty()) return false;
    if (r->use_rank <= 3) {
        r->use = std::move(use);
        r->use_rank = 3;
        r->tool = "Lattice";
        if (!device.empty()) r->device = device;
    }
    return true;
}

bool lattice_timing(const std::vector<std::string_view>& lines, FpgaResults* r) {
    // Diamond's TRACE: 'Preference: FREQUENCY NET "clk_c" 100.000000 MHz ;'
    // then "Report:  157.035MHz is the maximum frequency for this
    // preference."; "Timing errors: N  Score: S" in its summary.
    std::vector<FpgaClock> clocks;
    std::string name;
    double wanted = 0;
    bool took = false;
    u32 errors = 0;
    for (const std::string_view l : lines) {
        const std::string_view t = trim(l);
        if (t.starts_with("Preference: FREQUENCY ")) {
            const size_t q = t.find('"'), e = q == std::string_view::npos ? q : t.find('"', q + 1);
            name.clear();
            wanted = 0;
            if (e == std::string_view::npos) continue;
            name = std::string(t.substr(q + 1, e - q - 1));
            const std::vector<std::string_view> w = str_words(t.substr(e + 1));
            if (!w.empty()) number(w[0], &wanted);
            continue;
        }
        if (t.starts_with("Report:") && t.find("is the maximum frequency") != std::string_view::npos && !name.empty()) {
            std::string_view v = trim(t.substr(7));
            v = v.substr(0, v.find("MHz"));
            FpgaClock k;
            k.name = name;
            k.wanted = wanted;
            if (number(v, &k.mhz)) {
                const auto it = std::ranges::find(clocks, k.name, &FpgaClock::name);
                if (it == clocks.end()) clocks.push_back(std::move(k));
                else *it = std::move(k);
            }
            continue;
        }
        if (t.starts_with("Timing errors:")) {
            double n = 0;
            const std::vector<std::string_view> w = str_words(t.substr(14));
            if (!w.empty() && number(w[0], &n)) errors = static_cast<u32>(n), took = true;
        }
    }
    if (clocks.empty() && !took) return false;
    if (r->timing_rank <= 4) {
        if (!clocks.empty()) r->clocks = std::move(clocks);
        r->failing = errors;
        r->timing_rank = 4;
        if (r->tool.empty() || r->tool == "yosys") r->tool = "Lattice";
    }
    return true;
}

// ---------------------------------------------------------------- words

std::string pct_of(const FpgaUse& u) {
    if (u.available <= 0) return {};
    return pct(100.0 * u.used / u.available);
}

// A change, as "+2" or "-0.512" ("" when there is none).
std::string change(double now, double was, const char* f) {
    if (std::isnan(now) || std::isnan(was)) return {};
    const std::string a = fmt(f, now), b = fmt(f, was);
    if (a == b) return {};
    const std::string d = fmt(f, now - was);
    return d.starts_with('-') || d.starts_with('+') ? d : "+" + d;
}

// A kind's row: the first with any used (nextpnr counts a chip's block RAMs
// as RAMB18E1 and as RAMB36E1, a design may have only the second), else the first.
const FpgaUse* first_of(const FpgaResults& r, std::string_view kind) {
    const FpgaUse* first = nullptr;
    for (const FpgaUse& u : r.use) {
        if (u.kind != kind) continue;
        if (u.used > 0) return &u;
        if (!first) first = &u;
    }
    return first;
}

const FpgaUse* same_in(const FpgaResults* r, const FpgaUse& u) {
    if (!r) return nullptr;
    for (const FpgaUse& b : r->use)
        if (b.name == u.name) return &b;
    return nullptr;
}

const FpgaClock* clock_in(const FpgaResults* r, std::string_view name) {
    if (!r) return nullptr;
    for (const FpgaClock& c : r->clocks)
        if (c.name == name) return &c;
    return nullptr;
}

// A Markdown table, its columns set out to the widest cell (so that it reads as it is).
std::string table(const std::vector<std::vector<std::string>>& rows) {
    std::vector<size_t> w;
    auto width = [](const std::string& s) {
        size_t n = 0;
        for (const unsigned char c : s) n += (c & 0xC0) != 0x80;
        return n;
    };
    for (const auto& row : rows)
        for (size_t k = 0; k < row.size(); ++k) {
            if (w.size() <= k) w.push_back(3);
            w[k] = std::max(w[k], width(row[k]));
        }
    std::string out;
    for (size_t i = 0; i < rows.size(); ++i) {
        out += "|";
        for (size_t k = 0; k < w.size(); ++k) {
            const std::string c = k < rows[i].size() ? rows[i][k] : std::string();
            out += " " + c + std::string(w[k] - width(c), ' ') + " |";
        }
        out += "\n";
        if (i == 0) {
            out += "|";
            for (const size_t n : w) out += std::string(n + 2, '-') + "|";
            out += "\n";
        }
    }
    return out;
}

}  // namespace

bool fpga_results_file(std::string_view name) {
    const std::string n = str_lower(name.substr(name.find_last_of('/') + 1));
    for (const std::string_view e : {".rpt", ".twr", ".mrp", ".json", ".txt", ".summary", ".log", ".stat", ".utilization", ".floorplan"})
        if (n.ends_with(e)) return true;
    return false;
}

std::string_view fpga_tool(std::string_view cmd) {
    for (const std::string_view w : str_words(cmd)) {
        const std::string_view p = w.substr(w.find_last_of('/') + 1);
        if (p == "vivado") return "Vivado";
        if (p == "yosys") return "yosys";
        if (p.starts_with("nextpnr-") || p == "nextpnr") return "nextpnr";
        if (p == "sta" || p == "opensta") return "OpenSTA";
        if (p == "radiantc") return "Radiant";
        if (p == "diamondc" || p == "pnmainc") return "Diamond";
    }
    return {};
}

bool fpga_results_take(std::string_view name, std::string_view text, FpgaResults* r) {
    const std::string_view t = trim(text);
    if (t.starts_with('{')) {
        if (t.find("\"fmax\"") == std::string_view::npos && t.find("\"utilization\"") == std::string_view::npos && t.find("\"num_cells_by_type\"") == std::string_view::npos)
            return false;
        json::Doc d;
        if (!d.parse(std::string(t))) return false;
        const bool took = nextpnr_json(d, r) || yosys_json(d, r);
        if (took && !name.empty()) r->from.emplace_back(name);
        return took;
    }
    const std::vector<std::string_view> lines = str_lines(text);
    bool took = false;
    took = vivado_utilization(name, lines, r) || took;
    took = vivado_timing(name, lines, r) || took;
    {
        // (Vivado's checks, each by what its heading says it is.)
        const std::string cmd = vivado_command(lines);
        if (cmd == "report_power" || cmd.empty()) took = vivado_power(lines, r) || took;
        if (cmd == "report_methodology" || (cmd.empty() && text.find("Report Methodology") != std::string_view::npos)) {
            if (vivado_rules(lines, &r->methodology)) r->has_methodology = took = true, r->tool = "Vivado";
        } else if (cmd == "report_drc" || (cmd.empty() && text.find("Report DRC") != std::string_view::npos)) {
            if (vivado_rules(lines, &r->drc)) r->has_drc = took = true, r->tool = "Vivado";
        }
        if (cmd == "report_cdc" || (cmd.empty() && text.find("CDC Report") != std::string_view::npos)) took = vivado_cdc(lines, r) || took;
    }
    took = sta_power(lines, r) || took;
    activity_said(lines, r);
    took = nextpnr_log(lines, r) || took;
    took = yosys_stat(lines, r) || took;
    took = lattice_map(lines, r) || took;
    took = lattice_timing(lines, r) || took;
    if (took && !name.empty()) r->from.emplace_back(name);
    return took;
}

std::optional<double> fpga_clock_slack(const FpgaClock& c) {
    if (c.opposite || !(c.mhz > 0) || !(c.wanted > 0)) return {};
    return 1000.0 / c.wanted - 1000.0 / c.mhz;
}

std::string fpga_results_words(const FpgaResults& now, const FpgaResults* before) {
    std::vector<std::string> parts;
    std::string timing;
    if (now.timing) {
        const bool b = before && before->timing;
        auto put = [&](const char* what, double v, double was) {
            if (std::isnan(v)) return;
            std::string s = std::string(what) + " " + fmt("%+.3f", v) + " ns";
            if (b)
                if (const std::string d = change(v, was, "%.3f"); !d.empty()) s += " (" + d + ")";
            timing += (timing.empty() ? "" : ", ") + s;
        };
        put("WNS", now.wns, b ? before->wns : 0);
        put("TNS", now.tns, b ? before->tns : 0);
        put("WHS", now.whs, b ? before->whs : 0);
    } else {
        for (const FpgaClock& c : now.clocks) {
            if (c.mhz <= 0) continue;
            std::string s = c.name + " " + fmt("%.1f", c.mhz) + " MHz";
            if (const FpgaClock* was = clock_in(before, c.name); was && was->mhz > 0)
                if (const std::string d = change(c.mhz, was->mhz, "%.1f"); !d.empty()) s += " (" + d + ")";
            if (const std::optional<double> slack = fpga_clock_slack(c)) s += ", slack " + fmt("%+.2f", *slack) + " ns";
            else if (c.wanted > 0) s += ", " + fmt("%.1f", c.wanted) + " asked, slack unknown";
            timing += (timing.empty() ? "" : "; ") + s;
        }
    }
    if (!timing.empty()) parts.push_back(std::move(timing));
    std::string use;
    for (const std::string_view kind : {"LUT", "FF", "BRAM", "URAM", "DSP"}) {
        const FpgaUse* u = first_of(now, kind);
        const FpgaUse* had = u ? same_in(before, *u) : nullptr;
        if (!u || (kind != "LUT" && kind != "FF" && u->used == 0 && !(had && had->used != 0))) continue;
        std::string s = std::string(kind) + " " + (u->available > 0 ? pct_of(*u) : count(u->used));
        if (const FpgaUse* was = same_in(before, *u))
            if (const std::string d = change(u->used, was->used, "%.0f"); !d.empty()) s += " (" + d + ")";
        use += (use.empty() ? "" : ", ") + s;
    }
    if (!use.empty()) parts.push_back(std::move(use));
    if (now.power) {
        const auto [unit, times] = power_unit(now.watts);
        std::string w = fmt("%.3f", now.watts * times) + " " + unit;
        if (before && before->power)
            if (const std::string d = change(now.watts * times, before->watts * times, "%.3f"); !d.empty()) w += " (" + d + ")";
        parts.push_back(std::move(w));
    }
    // (The checks: their rules broken of the worst severities, counted.)
    std::string checks;
    auto broken = [&](const std::vector<FpgaCheck>& v, bool has, const char* what) {
        if (!has) return;
        u32 crit = 0, warn = 0;
        for (const FpgaCheck& c : v) {
            if (c.severity.starts_with("Critical") || c.severity == "Error") crit += c.count;
            else if (c.severity == "Warning") warn += c.count;
        }
        std::string s = std::string(what) + " ";
        if (!crit && !warn) s += "clean";
        else s += (crit ? std::to_string(crit) + " critical" : std::string()) + (crit && warn ? ", " : "") + (warn ? std::to_string(warn) + (warn == 1 ? " warning" : " warnings") : std::string());
        checks += (checks.empty() ? "" : ", ") + s;
    };
    broken(now.cdc, now.has_cdc, "CDC");
    broken(now.methodology, now.has_methodology, "methodology");
    broken(now.drc, now.has_drc, "DRC");
    if (!checks.empty()) parts.push_back(std::move(checks));
    std::string out;
    for (const std::string& p : parts) out += (out.empty() ? "" : " \xC2\xB7 ") + p;
    return out;
}

std::string fpga_entry_named(std::string_view link, const std::vector<ReportTable>& tables) {
    if (link.starts_with(kFpgaEntry)) link.remove_prefix(kFpgaEntry.size());
    std::string what = percent_decoded(link);
    const size_t colon = what.find(':');
    if (colon == std::string::npos) return what;
    const std::string kind = what.substr(0, colon);
    if (kind != "setup" && kind != "hold" && kind != "module") return what;
    size_t row = 0;
    const char* const end = what.data() + what.size();
    if (const auto [p, ec] = std::from_chars(what.data() + colon + 1, end, row); ec != std::errc() || p != end) return {};
    for (const ReportTable& t : tables)
        if (t.name == (kind == "module" ? "Power by instance" : "Clocks") && row > 0 && row <= t.rows.size()) return kind + ":" + t.rows[row - 1][0];
    return {};
}

std::string fpga_results_markdown(const FpgaResults& now, const FpgaResults* before, std::string_view title, std::vector<ReportTable>* tables, const FpgaOpens& opens) {
    // (`address`: shorter than `what`, which may be a long name: the page is read as it is written too.)
    const auto entry = [&](const std::string& text, const std::string& what, const std::string& address = {}) {
        return text.empty() || !opens || !opens(what) ? text : "[" + text + "](" + std::string(kFpgaEntry) + percent_encoded(address.empty() ? what : address, "-._~:/") + ")";
    };
    // A table of the page, and its rows for the table tab (`as`: those, where they are written otherwise there).
    const auto put = [&](std::string name, const std::vector<std::vector<std::string>>& rows, std::vector<std::vector<std::string>> as = {}) {
        if (tables) {
            if (as.empty()) as = rows;
            ReportTable t;
            t.name = std::move(name);
            t.header = std::move(as.front());
            if (t.header.front().empty()) t.header.front() = "Of";
            as.erase(as.begin());
            for (std::vector<std::string>& row : as)
                for (std::string& c : row)
                    if (c.ends_with('%')) c.pop_back();
            t.rows = std::move(as);
            tables->push_back(std::move(t));
        }
        return table(rows);
    };
    std::string md = "# " + std::string(title) + "\n\n";
    std::string about = now.tool;
    if (!now.device.empty()) about += (about.empty() ? "" : " \xC2\xB7 ") + now.device;
    if (!now.state.empty()) about += (about.empty() ? "" : " \xC2\xB7 ") + now.state;
    if (!about.empty()) md += about + "\n\n";
    md += before ? "Changes are from the run before.\n\n" : "No run before this one to compare with.\n\n";
    // Timing.
    if (now.timing || !now.clocks.empty() || now.failing) {
        md += "## Timing\n\n";
        if (now.timing) {
            std::vector<std::vector<std::string>> rows{{"", "WNS (ns)", "TNS (ns)", "WHS (ns)", "THS (ns)", "Failing endpoints"}};
            rows.push_back({"Design", fmt("%+.3f", now.wns), fmt("%+.3f", now.tns), fmt("%+.3f", now.whs), fmt("%+.3f", now.ths), std::to_string(now.failing)});
            std::vector<std::vector<std::string>> as = rows;
            rows[1][1] = entry(rows[1][1], "setup"), rows[1][3] = entry(rows[1][3], "hold");
            if (before && before->timing) {
                as.push_back({"Change", change(now.wns, before->wns, "%.3f"), change(now.tns, before->tns, "%.3f"), change(now.whs, before->whs, "%.3f"), change(now.ths, before->ths, "%.3f"),
                              change(now.failing, before->failing, "%.0f")});
                rows.push_back(as.back());
            }
            md += put("Timing", rows, std::move(as)) + "\n";
        } else if (now.failing) {
            md += std::to_string(now.failing) + (now.failing == 1 ? " timing error\n\n" : " timing errors\n\n");
        }
        if (!now.clocks.empty()) {
            const bool slack = std::ranges::any_of(now.clocks, &FpgaClock::slack);
            std::vector<std::vector<std::string>> rows;
            rows.push_back(slack ? std::vector<std::string>{"Clock", "WNS (ns)", "TNS (ns)", "WHS (ns)", "MHz asked", "Change"}
                                 : std::vector<std::string>{"Clock", "Fmax (MHz)", "MHz asked", "Slack (ns)", "Change"});
            std::vector<std::vector<std::string>> as = rows;
            for (const FpgaClock& c : now.clocks) {
                const FpgaClock* was = clock_in(before, c.name);
                const std::string asked = c.wanted > 0 ? fmt("%.3f", c.wanted) : std::string();
                if (slack) {
                    std::string d;
                    if (was && was->slack)
                        if (const std::string w = change(c.wns, was->wns, "%.3f"); !w.empty()) d = "WNS " + w;
                    rows.push_back({c.name, c.slack ? fmt("%+.3f", c.wns) : std::string(), c.slack ? fmt("%+.3f", c.tns) : std::string(), c.slack ? fmt("%+.3f", c.whs) : std::string(), asked, d});
                } else {
                    std::string d;
                    if (was && was->mhz > 0 && c.mhz > 0)
                        if (const std::string w = change(c.mhz, was->mhz, "%.2f"); !w.empty()) d = w + " MHz";
                    rows.push_back({c.name, c.mhz > 0 ? fmt("%.2f", c.mhz) : std::string(), asked, fmt("%+.2f", fpga_clock_slack(c).value_or(kUnknown)), d});
                }
                as.push_back(rows.back());
                std::vector<std::string>& shown = rows.back();
                const std::string row = std::to_string(rows.size() - 1);
                shown[1] = entry(shown[1], "setup:" + c.name, "setup:" + row);
                if (slack) shown[3] = entry(shown[3], "hold:" + c.name, "hold:" + row);
            }
            md += put("Clocks", rows, std::move(as)) + "\n";
        }
    }
    // What it used: every resource with any used, or one the run before used, or a main kind.
    if (!now.use.empty()) {
        md += "## Resources\n\n";
        const bool avail = std::ranges::any_of(now.use, [](const FpgaUse& u) { return u.available > 0; });
        std::vector<std::vector<std::string>> rows;
        rows.push_back(avail ? std::vector<std::string>{"Resource", "Used", "Available", "%", "Before", "Change"} : std::vector<std::string>{"Cell", "Used", "Before", "Change"});
        std::vector<std::vector<std::string>> as = rows;
        for (const FpgaUse& u : now.use) {
            const FpgaUse* was = same_in(before, u);
            const bool main = u.kind == "LUT" || u.kind == "FF" || u.kind == "BRAM" || u.kind == "DSP";
            if (u.used == 0 && !main && !(was && was->used != 0)) continue;
            const std::string b = was ? count(was->used) : std::string(), d = was ? change(u.used, was->used, "%.0f") : std::string();
            if (avail) rows.push_back({u.name, count(u.used), u.available > 0 ? count(u.available) : std::string(), pct_of(u), b, d});
            else rows.push_back({u.name, count(u.used), b, d});
            as.push_back(rows.back());
            if (u.used != 0 && !u.kind.empty()) rows.back()[1] = entry(rows.back()[1], "use:" + u.kind);
        }
        // (those the run before used that this one has none of)
        if (before)
            for (const FpgaUse& w : before->use)
                if (w.used != 0 && !same_in(&now, w)) {
                    if (avail) rows.push_back({w.name, "0", w.available > 0 ? count(w.available) : std::string(), "0%", count(w.used), change(0, w.used, "%.0f")});
                    else rows.push_back({w.name, "0", count(w.used), change(0, w.used, "%.0f")});
                    as.push_back(rows.back());
                }
        md += put("Resources", rows, std::move(as)) + "\n";
    }
    if (now.power) {
        md += "## Power\n\n";
        if (!now.activity.empty()) {  // ("tb/dut in tb.vcd, 0 ps to 125 ns", or the file alone; the names as code: _ in them is no emphasis)
            const size_t in = now.activity.find(" in "), file = in == std::string::npos ? 0 : in + 4;
            const size_t end = std::min(now.activity.find(", ", file), now.activity.size());
            md += "With the activity of " + (file ? "`" + now.activity.substr(0, in) + "` in " : std::string()) + "`" + now.activity.substr(file, end - file) + "`" + now.activity.substr(end);
            md += (now.annotated.empty() ? std::string() : ", which had " + now.annotated) + ".\n\n";
        }
        const auto [unit, times] = power_unit(now.watts);
        // (A leakage far under the rest: each said in its own unit.)
        const bool own = times != 1 && std::ranges::any_of(std::array{now.dynamic, now.device_static}, [&](double w) { return w > 0 && w * times < 0.001; });
        const std::string in = own ? std::string() : std::string(" (") + unit + ")";
        auto row = [&](const char* what, auto&& cell) {
            std::vector<std::string> cells{what, cell(&FpgaResults::watts), cell(&FpgaResults::dynamic), cell(&FpgaResults::device_static)};
            if (now.junction != 0) cells.push_back(cell(&FpgaResults::junction));
            return cells;
        };
        std::vector<std::vector<std::string>> rows{{"", (now.tool == "Vivado" ? "On-chip" : "Total") + in, "Dynamic" + in, "Static" + in}};
        if (now.junction != 0) rows[0].push_back("Junction (C)");
        rows.push_back(row("Now", [&](double FpgaResults::* v) {
            if (v == &FpgaResults::junction) return fmt("%.1f", now.*v);
            return own ? power_text(now.*v) : fmt("%.3f", now.*v * times);
        }));
        if (before && before->power)
            rows.push_back(row("Change", [&](double FpgaResults::* v) {
                if (v == &FpgaResults::junction) return change(now.*v, before->*v, "%.1f");
                const std::string d = change(now.*v * times, before->*v * times, "%.3f");
                return own && !d.empty() ? d + " " + unit : d;
            }));
        md += put("Power", rows) + "\n";
        auto parts = [&](const char* what, const std::vector<FpgaPower>& of, const std::vector<FpgaPower>* was) {
            std::vector<std::vector<std::string>> t{{what, "Power", "%", "Change"}}, as{{what, "Power (W)", "%", std::string("Change (") + unit + ")"}};
            for (const FpgaPower& p : of) {
                if (p.watts == 0) continue;
                std::string d;
                if (was)
                    if (const auto it = std::ranges::find(*was, p.name, &FpgaPower::name); it != was->end() && !p.less && !it->less) d = change(p.watts * times, it->watts * times, "%.3f");
                t.push_back({std::string_view(what) == "Instance" ? entry("`" + p.name + "`", "module:" + p.name, "module:" + std::to_string(t.size())) : p.name, (p.less ? "<" : "") + power_text(p.watts), p.less || now.watts <= 0 ? std::string() : pct(100 * p.watts / now.watts), d});
                as.push_back({p.name, (p.less ? "<" : "") + fmt("%.6g", p.watts), t.back()[2], d});
            }
            if (t.size() > 1) md += put(std::string("Power by ") + (std::string_view(what) == "Instance" ? "instance" : "part"), t, std::move(as)) + "\n";
        };
        parts("Part", now.power_kinds, before && before->power ? &before->power_kinds : nullptr);
        parts("Instance", now.power_instances, before && before->power ? &before->power_instances : nullptr);
        if (!now.confidence.empty())
            md += "Vivado's confidence in it: " + now.confidence + (now.confidence == "Low" && now.activity.empty() ? " (no switching activity given: \"Estimate power from activity\" gives it a simulation's)" : "") + ".\n\n";
    }
    auto checks = [&](const char* heading, const std::vector<FpgaCheck>& v, bool has, const std::vector<FpgaCheck>* was, const char* none) {
        if (!has) return;
        md += std::string("## ") + heading + "\n\n";
        if (v.empty()) {
            md += std::string(none) + "\n\n";
            return;
        }
        std::vector<std::vector<std::string>> rows{{"Rule", "Severity", "What", "Count", "Change"}};
        std::vector<std::vector<std::string>> as = rows;
        for (const FpgaCheck& c : v) {
            std::string d;
            if (was) {
                const auto it = std::ranges::find(*was, c.id, &FpgaCheck::id);
                d = change(c.count, it == was->end() ? 0 : it->count, "%.0f");
            }
            as.push_back({c.id, c.severity, c.what, std::to_string(c.count), d});
            rows.push_back(as.back());
            rows.back()[0] = entry(c.id, "rule:" + c.id);
        }
        md += put(heading, rows, std::move(as)) + "\n";
    };
    checks("Clock domain crossings", now.cdc, now.has_cdc, before && before->has_cdc ? &before->cdc : nullptr, "No crossings that need looking at.");
    checks("Methodology", now.methodology, now.has_methodology, before && before->has_methodology ? &before->methodology : nullptr, "No methodology rules broken.");
    checks("Design rule checks", now.drc, now.has_drc, before && before->has_drc ? &before->drc : nullptr, "No design rules broken.");
    // The run's problems.
    md += "## Problems\n\n";
    auto said = [](u32 n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); };
    const std::string errors = said(now.errors, "error", "errors"), warnings = said(now.warnings, "warning", "warnings");
    std::string p = (now.errors ? entry(errors, "errors") : errors) + ", " + (now.warnings ? entry(warnings, "warnings") : warnings);
    if (before && (before->errors != now.errors || before->warnings != now.warnings))
        p += " (the run before: " + said(before->errors, "error", "errors") + ", " + said(before->warnings, "warning", "warnings") + ")";
    md += p + "; the Problems tab has them.\n\n";
    if (!now.from.empty()) {
        md += "## Read from\n\n";
        for (const std::string& f : now.from) md += "- " + f + "\n";
    }
    return md;
}

namespace {

// Whether what is at [at, at + n) of the text is a cell or a word of its own there, not a part of another's.
bool said_there(std::string_view text, size_t at, size_t n) {
    size_t a = at, b = at + n;
    while (a > 0 && (text[a - 1] == ' ' || text[a - 1] == '\t')) --a;
    const bool first = a == 0 || std::string_view("\n|\"':;").find(text[a - 1]) != std::string_view::npos;
    if (b < text.size() && text[b] == '*') ++b;  // (Vivado's "Slice LUTs*": a footnote's)
    const bool apart = b >= text.size() || std::string_view(" \t|\"':;$\r\n").find(text[b]) != std::string_view::npos;
    while (b < text.size() && (text[b] == ' ' || text[b] == '\t')) ++b;
    // (a word that more words follow is the start of another name: "Clocks" of "Clocks used")
    const bool last = b >= text.size() || b > at + n + 1 || !std::isalpha(static_cast<unsigned char>(text[b]));
    return first && apart && last;
}

// The line a rule's first message is on: "TIMING-18#1 Warning" (report_methodology's and report_drc's), or
// its first row under "Row  ID  Severity" (report_cdc -details').
std::optional<u32> first_message(std::string_view text, std::string_view id) {
    u32 line = 0;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        const std::string_view l = text.substr(at, nl - at);
        at = nl + 1, ++line;
        if (l.starts_with(id) && l.substr(id.size()).starts_with("#1") && (l.size() == id.size() + 2 || !std::isdigit(static_cast<unsigned char>(l[id.size() + 2])))) return line;
        const std::vector<std::string_view> w = str_words(l.substr(0, 64));
        if (w.size() > 2 && w[1] == id && std::ranges::all_of(w[0], [](unsigned char c) { return std::isdigit(c) != 0; })) return line;
    }
    return {};
}

}  // namespace

void fpga_results_places(std::string_view name, std::string_view text, const FpgaResults& r, std::map<std::string, FpgaPlace>* places) {
    FpgaResults own;
    if (!fpga_results_take(name, text, &own)) return;
    const auto place = [&](const std::string& key, std::string_view word) {
        if (word.empty()) return;
        for (size_t at = text.find(word); at != std::string_view::npos; at = text.find(word, at + 1))
            if (said_there(text, at, word.size())) {
                (*places)[key] = {std::string(name), static_cast<u32>(std::ranges::count(text.substr(0, at), '\n')) + 1};
                return;
            }
    };
    // (An earlier stage's figures, which a later one's stand in place of, are not those on the page.)
    if (own.timing_rank >= r.timing_rank) {
        if (own.timing) place("Design", "Design Timing Summary");
        for (const FpgaClock& c : own.clocks) place(c.name, c.name);  // (nextpnr's name of it goes on: "clk$SB_IO_IN_$glb_clk")
    }
    if (own.use_rank >= r.use_rank)
        for (const FpgaUse& u : own.use) place(u.name, u.name);
    if (own.power) place("Now", "Total On-Chip Power (W)");
    for (const std::vector<FpgaPower>* v : {&own.power_kinds, &own.power_instances})
        for (const FpgaPower& p : *v) place(p.name, p.name);
    for (const std::vector<FpgaCheck>* v : {&own.cdc, &own.methodology, &own.drc})
        for (const FpgaCheck& c : *v) {
            place(c.id, c.id);
            if (const std::optional<u32> line = first_message(text, c.id)) (*places)["rule:" + c.id] = {std::string(name), *line};
        }
}

std::string fpga_results_json(const FpgaResults& r) {
    json::Writer w;
    w.begin_object();
    w.key("tool").value(r.tool).key("device").value(r.device).key("state").value(r.state);
    w.key("timing").value(r.timing);
    // (A slack that is not known is left out.)
    const auto slacks = [&](const auto& of) {
        for (const auto& [key, v] : {std::pair{"wns", of.wns}, std::pair{"tns", of.tns}, std::pair{"whs", of.whs}, std::pair{"ths", of.ths}})
            if (!std::isnan(v)) w.key(key).value(v);
    };
    if (r.timing) slacks(r);
    w.key("failing").value(r.failing).key("errors").value(r.errors).key("warnings").value(r.warnings).key("when").value(r.when);
    w.key("clocks").begin_array();
    for (const FpgaClock& c : r.clocks) {
        w.begin_object().key("name").value(c.name).key("mhz").value(c.mhz).key("wanted").value(c.wanted);
        if (c.opposite) w.key("opposite").value(true);
        if (c.slack) slacks(c);
        w.end_object();
    }
    w.end_array();
    w.key("use").begin_array();
    for (const FpgaUse& u : r.use) w.begin_object().key("name").value(u.name).key("kind").value(u.kind).key("used").value(u.used).key("available").value(u.available).end_object();
    w.end_array();
    if (r.power)
        w.key("power").begin_object().key("watts").value(r.watts).key("dynamic").value(r.dynamic).key("static").value(r.device_static).key("junction").value(r.junction)
            .key("confidence").value(r.confidence).key("activity").value(r.activity).key("annotated").value(r.annotated);
    if (r.power)
        for (const auto& [key, v] : {std::pair{"kinds", &r.power_kinds}, std::pair{"instances", &r.power_instances}}) {
            w.key(key).begin_array();
            for (const FpgaPower& p : *v) w.begin_object().key("name").value(p.name).key("watts").value(p.watts).key("less").value(p.less).end_object();
            w.end_array();
        }
    if (r.power) w.end_object();
    for (const auto& [key, v, has] : {std::tuple{"methodology", &r.methodology, r.has_methodology}, std::tuple{"drc", &r.drc, r.has_drc}, std::tuple{"cdc", &r.cdc, r.has_cdc}}) {
        if (!has) continue;
        w.key(key).begin_array();
        for (const FpgaCheck& c : *v) w.begin_object().key("id").value(c.id).key("severity").value(c.severity).key("what").value(c.what).key("count").value(c.count).end_object();
        w.end_array();
    }
    w.key("from").begin_array();
    for (const std::string& f : r.from) w.value(f);
    w.end_array();
    w.end_object();
    return w.out;
}

bool fpga_results_parse(std::string_view text, FpgaResults* r) {
    json::Doc d;
    if (!d.parse(std::string(text)) || !d.root().is_object()) return false;
    const json::Value v = d.root();
    *r = {};
    r->tool = std::string(v["tool"].str());
    r->device = std::string(v["device"].str());
    r->state = std::string(v["state"].str());
    r->timing = v["timing"].boolean();
    const auto slacks = [](const json::Value& from, auto* to) { to->wns = from["wns"].number(kUnknown), to->tns = from["tns"].number(kUnknown), to->whs = from["whs"].number(kUnknown), to->ths = from["ths"].number(kUnknown); };
    if (r->timing) slacks(v, r);
    r->failing = static_cast<u32>(v["failing"].integer());
    r->errors = static_cast<u32>(v["errors"].integer());
    r->warnings = static_cast<u32>(v["warnings"].integer());
    r->when = v["when"].integer();
    for (const json::Value c : v["clocks"]) {
        FpgaClock k;
        k.name = std::string(c["name"].str());
        k.mhz = c["mhz"].number(), k.wanted = c["wanted"].number();
        k.slack = c["wns"].exists();
        k.opposite = c["opposite"].boolean();
        if (k.slack) slacks(c, &k);
        r->clocks.push_back(std::move(k));
    }
    for (const json::Value u : v["use"]) r->use.push_back({std::string(u["name"].str()), std::string(u["kind"].str()), u["used"].number(), u["available"].number()});
    if (const json::Value p = v["power"]; p.is_object()) {
        r->power = true;
        r->watts = p["watts"].number(), r->dynamic = p["dynamic"].number(), r->device_static = p["static"].number(), r->junction = p["junction"].number();
        r->confidence = std::string(p["confidence"].str()), r->activity = std::string(p["activity"].str()), r->annotated = std::string(p["annotated"].str());
        for (const auto& [key, into] : {std::pair{"kinds", &r->power_kinds}, std::pair{"instances", &r->power_instances}})
            for (const json::Value k : p[key]) into->push_back({std::string(k["name"].str()), k["watts"].number(), k["less"].boolean()});
    }
    for (const auto& [key, out, has] : {std::tuple{"methodology", &r->methodology, &r->has_methodology}, std::tuple{"drc", &r->drc, &r->has_drc}, std::tuple{"cdc", &r->cdc, &r->has_cdc}}) {
        const json::Value a = v[key];
        if (!a.exists()) continue;
        *has = true;
        for (const json::Value c : a) out->push_back({std::string(c["id"].str()), std::string(c["severity"].str()), std::string(c["what"].str()), static_cast<u32>(c["count"].integer())});
    }
    for (const json::Value f : v["from"]) r->from.emplace_back(f.str());
    return true;
}

std::vector<FeedMetric> fpga_results_metrics(const FpgaResults& r, std::string_view task) {
    std::vector<FeedMetric> m;
    const std::string pre = std::string(task.empty() ? std::string_view("fpga") : task) + ": ";
    for (const FpgaUse& u : r.use) m.push_back({pre + u.name, u.used, ""});
    if (r.timing) {
        if (!std::isnan(r.wns)) m.push_back({pre + "WNS", r.wns, "ns"});
        if (!std::isnan(r.whs)) m.push_back({pre + "WHS", r.whs, "ns"});
    }
    for (const FpgaClock& c : r.clocks)
        if (c.mhz > 0) m.push_back({pre + "Fmax " + c.name, c.mhz, "MHz"});
    if (r.power) m.push_back({pre + "power", r.watts, "W"});
    return m;
}

}  // namespace blit
