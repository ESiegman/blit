// (spice.hpp)
#include "spice.hpp"
#include "strutil.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace blit {

namespace {

std::string_view trim(std::string_view s) { return str_trim(s, " \t\r"); }

// An engineer's number: 3.3 V, 1.59 kHz, 2.5 mA.
std::string eng(double v, const char* unit) {
    if (v == 0) return std::string("0 ") + unit;
    static const char* pre[] = {"f", "p", "n", "\xC2\xB5", "m", "", "k", "M", "G"};
    int e = static_cast<int>(std::floor(std::log10(std::fabs(v)) / 3));
    e = std::clamp(e, -5, 3);
    char b[48];
    std::snprintf(b, sizeof b, "%.4g %s%s", v / std::pow(10.0, 3 * e), pre[e + 5], unit);
    return b;
}

const char* unit_of(const std::string& type) { return type == "voltage" ? "V" : type == "current" ? "A" : type == "frequency" ? "Hz" : type == "time" ? "s" : ""; }

}  // namespace

bool spice_path(std::string_view p) {
    for (const std::string_view e : {".cir", ".sp", ".spice", ".net", ".ckt", ".spi"})
        if (p.ends_with(e)) return true;
    return false;
}

std::vector<SpicePlot> spice_raw(std::string_view text) {
    std::vector<SpicePlot> out;
    std::vector<std::string_view> lines;
    for (size_t at = 0; at <= text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        lines.push_back(text.substr(at, nl - at));
        at = nl + 1;
    }
    std::string title;
    for (size_t i = 0; i < lines.size(); ++i) {
        const std::string_view l = trim(lines[i]);
        if (l.starts_with("Title:")) title = std::string(trim(l.substr(6)));
        if (!l.starts_with("Plotname:")) continue;
        SpicePlot p;
        p.title = title, p.name = std::string(trim(l.substr(9)));
        size_t nvars = 0, npoints = 0;
        for (++i; i < lines.size(); ++i) {
            const std::string_view h = trim(lines[i]);
            if (h.starts_with("Flags:")) p.complex = h.find("complex") != std::string_view::npos;
            else if (h.starts_with("No. Variables:")) nvars = std::strtoul(std::string(trim(h.substr(14))).c_str(), nullptr, 10);
            else if (h.starts_with("No. Points:")) npoints = std::strtoul(std::string(trim(h.substr(11))).c_str(), nullptr, 10);
            else if (h.starts_with("Variables:")) {
                for (size_t k = 0; k < nvars && i + 1 < lines.size(); ++k) {
                    const std::string_view v = trim(lines[++i]);
                    // "0	time	time" (and "grid=3" after, at times)
                    std::vector<std::string> w;
                    size_t s = 0;
                    while (s < v.size()) {
                        while (s < v.size() && (v[s] == ' ' || v[s] == '\t')) ++s;
                        const size_t e = std::min(v.find_first_of(" \t", s), v.size());
                        if (e > s) w.emplace_back(v.substr(s, e - s));
                        s = e;
                    }
                    if (w.size() >= 3) p.vars.emplace_back(w[1], w[2]);
                }
            } else if (h.starts_with("Values:")) {
                // Each point: its number, then a value a line (the first on its number's line).
                std::vector<double> re, im;
                auto take = [&](std::string_view v) {
                    v = trim(v);
                    const size_t comma = v.find(',');
                    re.push_back(std::strtod(std::string(v.substr(0, comma)).c_str(), nullptr));
                    im.push_back(comma == std::string_view::npos ? 0 : std::strtod(std::string(v.substr(comma + 1)).c_str(), nullptr));
                };
                for (size_t pt = 0; pt < npoints && i + 1 < lines.size(); ++pt) {
                    re.clear(), im.clear();
                    std::string_view first = trim(lines[++i]);
                    const size_t sep = first.find_first_of(" \t");
                    if (sep == std::string_view::npos) break;
                    take(first.substr(sep));
                    while (re.size() < p.vars.size() && i + 1 < lines.size()) take(lines[++i]);
                    p.re.push_back(re);
                    if (p.complex) p.im.push_back(im);
                }
                break;
            } else if (h.starts_with("Plotname:")) {
                --i;
                break;
            }
        }
        out.push_back(std::move(p));
    }
    return out;
}

std::string spice_vcd(const SpicePlot& p) {
    if (p.vars.empty() || p.vars[0].second != "time" || p.complex) return {};
    std::string v = "$comment " + p.title + ", " + p.name + " (ngspice) $end\n$timescale 1fs $end\n";
    auto id = [](size_t k) {
        std::string s;
        do {
            s += static_cast<char>(33 + k % 94);
            k /= 94;
        } while (k);
        return s;
    };
    for (const char* scope : {"voltage", "current", "other"}) {
        bool any = false;
        for (size_t k = 1; k < p.vars.size(); ++k) {
            const std::string& t = p.vars[k].second;
            const bool here = std::string_view(scope) == "other" ? t != "voltage" && t != "current" : t == scope;
            if (!here) continue;
            if (!any) v += std::string("$scope module ") + (std::string_view(scope) == "voltage" ? "voltages" : std::string_view(scope) == "current" ? "currents" : "other") + " $end\n";
            any = true;
            std::string name = p.vars[k].first;
            std::ranges::replace(name, ' ', '_');
            v += "$var real 64 " + id(k) + " " + name + " $end\n";
        }
        if (any) v += "$upscope $end\n";
    }
    v += "$enddefinitions $end\n";
    std::vector<double> last(p.vars.size(), NAN);
    i64 prev = -1;
    char b[64];
    for (const std::vector<double>& row : p.re) {
        if (row.size() < p.vars.size()) break;
        const i64 t = static_cast<i64>(std::llround(row[0] * 1e15));
        if (t <= prev && prev >= 0) continue;  // (a step back or a repeated time: VCD's times only go on)
        std::string changes;
        for (size_t k = 1; k < p.vars.size(); ++k) {
            if (row[k] == last[k]) continue;
            last[k] = row[k];
            std::snprintf(b, sizeof b, "r%.10g ", row[k]);
            changes += b + id(k) + "\n";
        }
        if (changes.empty() && prev >= 0) continue;
        v += "#" + std::to_string(t) + "\n" + changes;
        prev = t;
    }
    return v;
}

std::string spice_markdown(const std::vector<SpicePlot>& plots, const std::string& netlist) {
    std::string md = "# SPICE: " + netlist + "\n\n";
    if (plots.empty()) return md + "ngspice wrote no results (the netlist has no analysis: .tran, .ac, .dc or .op?).\n";
    if (!plots.front().title.empty()) md += plots.front().title + "\n";
    for (const SpicePlot& p : plots) {
        md += "\n## " + p.name + "\n\n";
        if (p.re.empty()) {
            md += "No points.\n";
            continue;
        }
        if (p.name == "Operating Point" || p.re.size() == 1) {
            md += "| Node | Value |\n|---|---:|\n";
            for (size_t k = 0; k < p.vars.size(); ++k) md += "| " + p.vars[k].first + " | " + eng(p.re[0][k], unit_of(p.vars[k].second)) + " |\n";
            continue;
        }
        const std::string& xt = p.vars[0].second;
        md += std::to_string(p.re.size()) + " points, " + p.vars[0].first + " from " + eng(p.re.front()[0], unit_of(xt)) + " to " + eng(p.re.back()[0], unit_of(xt)) + ".\n\n";
        if (p.complex) {
            // Each voltage's gain at the first frequency, its peak, and where it
            // is 3 dB under the peak: above it (a low-pass), below it (a
            // high-pass), or from the one to the other (a band-pass).
            md += "| Signal | Gain at " + eng(p.re.front()[0], "Hz") + " | -3 dB at | Peak | Phase at the end |\n|---|---:|---:|---:|---:|\n";
            for (size_t k = 1; k < p.vars.size(); ++k) {
                if (p.vars[k].second != "voltage") continue;
                auto mag = [&](size_t i) { return std::hypot(p.re[i][k], p.im[i][k]); };
                const double g0 = mag(0);
                size_t top = 0;
                for (size_t i = 1; i < p.re.size(); ++i)
                    if (mag(i) > mag(top)) top = i;
                const double peak = mag(top);
                // (The first point 3 dB under it that way; between it and the one
                // before, on a log scale of frequency. "" if there is none.)
                const auto crossing = [&](int way) -> std::string {
                    constexpr double kDown = -3.0103;
                    const auto under = [&](size_t i) { return std::max(20 * std::log10(mag(i) / peak), -400.0); };
                    for (size_t i = top; peak > 0 && (way > 0 ? i + 1 < p.re.size() : i > 0);) {
                        const size_t was = i;
                        i = way > 0 ? i + 1 : i - 1;
                        const double a = under(was), b2 = under(i);
                        if (b2 > kDown) continue;
                        const double fa = p.re[was][0], fb = p.re[i][0];
                        if (fa <= 0 || fb <= 0) return eng(std::max(fa, fb), "Hz");  // (a linear sweep's from 0 Hz)
                        return eng(std::pow(10.0, std::log10(fa) + (std::log10(fb) - std::log10(fa)) * (kDown - a) / (b2 - a)), "Hz");
                    }
                    return {};
                };
                const std::string low = crossing(-1), high = crossing(1);
                const std::string f3 = low.empty() && high.empty() ? "\xE2\x80\x94" : low.empty() ? high : high.empty() ? low : low + " to " + high;
                char g[32], ph[32];
                const auto decibels = [](char* out, size_t room, double gain) {
                    const double db = gain > 0 ? 20 * std::log10(gain) : -INFINITY;
                    std::snprintf(out, room, "%.2f dB", std::fabs(db) < 0.005 ? 0.0 : db);  // (not "-0.00")
                };
                char most[32];
                decibels(g, sizeof g, g0);
                decibels(most, sizeof most, peak);
                std::snprintf(ph, sizeof ph, "%.1f\xC2\xB0", std::atan2(p.im.back()[k], p.re.back()[k]) * 180 / M_PI);
                md += "| " + p.vars[k].first + " | " + g + " | " + f3 + " | " + most + " at " + eng(p.re[top][0], "Hz") + " | " + ph + " |\n";
            }
            continue;
        }
        md += "| Signal | Least | Greatest | At the end |\n|---|---:|---:|---:|\n";
        for (size_t k = 1; k < p.vars.size(); ++k) {
            double lo = INFINITY, hi = -INFINITY;
            for (const std::vector<double>& row : p.re) lo = std::min(lo, row[k]), hi = std::max(hi, row[k]);
            const char* u = unit_of(p.vars[k].second);
            md += "| " + p.vars[k].first + " | " + eng(lo, u) + " | " + eng(hi, u) + " | " + eng(p.re.back()[k], u) + " |\n";
        }
        if (xt == "time") md += "\nThe wave tab has its signals, as plots.\n";
    }
    return md;
}

}  // namespace blit
