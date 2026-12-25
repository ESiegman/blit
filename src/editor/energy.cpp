#include "energy.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace blit {

namespace {

constexpr double kSampleUs = 10;  // (the PPK2 samples at 100 kHz)

std::string fixed(double v, int places) {
    char b[64];
    std::snprintf(b, sizeof b, "%.*f", places, v);
    return b;
}

// A time in µs as people read it.
std::string span_words(double us) {
    if (us >= 1e6) return fixed(us / 1e6, 2) + " s";
    if (us >= 1e3) return fixed(us / 1e3, 2) + " ms";
    return fixed(us, 0) + " \xC2\xB5s";
}

// An energy in µJ as people read it.
std::string energy_words(double uj) {
    if (std::fabs(uj) >= 1e6) return fixed(uj / 1e6, 3) + " J";
    if (std::fabs(uj) >= 1e3) return fixed(uj / 1e3, 3) + " mJ";
    return fixed(uj, 1) + " \xC2\xB5J";
}

}  // namespace

EnergyReport energy_regions(std::string_view vcd, double mv, const std::array<std::string, 8>& names) {
    EnergyReport r;
    r.mv = mv;
    // The inputs' ids (the helper's: d..k), and the current's (a).
    std::array<std::string, 8> ids;
    std::string current;
    bool header = true;
    double t = 0, last_current_t = -kSampleUs;  // (the helper's first sample is at 0)
    std::array<int, 8> level{};
    std::array<double, 8> rose{};
    std::array<std::vector<std::pair<double, double>>, 8> closed;  // (high spans ended since the bin before)
    std::array<u32, 8> passes{};
    std::array<double, 8> longest{}, shortest{};
    // Energy of the passes that ended, and of the one under way so far: a
    // pass the recording stops in is not one of each's (mean) passes.
    std::array<double, 8> passes_uj{}, open_uj{};
    for (size_t at = 0; at < vcd.size();) {
        size_t nl = vcd.find('\n', at);
        if (nl == std::string_view::npos) nl = vcd.size();
        std::string_view line = vcd.substr(at, nl - at);
        at = nl + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.remove_suffix(1);
        if (line.empty()) continue;
        if (header) {
            if (line.starts_with("$comment")) {  // ("$comment blit ppk2 mode=ampere mv=3300 $end")
                if (const size_t m = line.find("mv="); m != std::string_view::npos) {
                    const double said = std::atof(std::string(line.substr(m + 3)).c_str());
                    if (said > 0) r.mv = said, r.mv_said = true;
                }
            } else if (line.starts_with("$var")) {  // $var real 64 a current_uA $end
                std::vector<std::string_view> w;
                for (size_t i = 0; i < line.size();) {
                    while (i < line.size() && line[i] == ' ') ++i;
                    size_t e = i;
                    while (e < line.size() && line[e] != ' ') ++e;
                    if (e > i) w.push_back(line.substr(i, e - i));
                    i = e;
                }
                if (w.size() >= 5) {
                    if (w[4] == "current_uA") current = std::string(w[3]);
                    else if (w[4].size() == 2 && w[4][0] == 'D' && w[4][1] >= '0' && w[4][1] <= '7') ids[static_cast<size_t>(w[4][1] - '0')] = std::string(w[3]);
                }
            } else if (line.starts_with("$enddefinitions")) {
                header = false;
                if (current.empty()) {
                    r.why = "not a PPK2 recording (no current_uA in it)";
                    return r;
                }
            }
            continue;
        }
        if (line[0] == '#') {
            t = std::atof(std::string(line.substr(1)).c_str());
        } else if ((line[0] == 'r' || line[0] == 'R') && line.size() > 2) {
            const size_t sp = line.find(' ');
            if (sp == std::string_view::npos || line.substr(sp + 1) != current) continue;
            const double ua = std::atof(std::string(line.substr(1, sp - 1)).c_str());
            const double dt = t - last_current_t;
            if (dt <= 0) continue;
            const double uj = ua * r.mv / 1000.0 * dt / 1e6;  // µA × V × s = µJ
            r.uj += uj;
            r.span_us += dt;
            // Each input's part of the bin: the bin's samples are those after
            // the time before, to this one, each kSampleUs long; an input's
            // high spans (those that ended in the bin, and one under way) are
            // from the first sample with it high to the first with it low.
            const double b0 = last_current_t + kSampleUs, b1 = t + kSampleUs;
            std::vector<std::pair<double, double>> high;  // (when any input was)
            for (size_t k = 0; k < 8; ++k) {
                if (closed[k].empty() && !level[k]) continue;
                double ended = 0, going = 0;
                const auto within = [&](double from, double to) {
                    from = std::max(from, b0), to = std::min(to, b1);
                    if (to > from) high.emplace_back(from, to);
                    return std::max(0.0, to - from);
                };
                for (const auto& [x, y] : closed[k]) ended += within(x, y);
                if (level[k]) going = within(rose[k], b1);
                const bool any_ended = !closed[k].empty();
                closed[k].clear();
                double part = ended + going;
                if (any_ended) passes_uj[k] += open_uj[k], open_uj[k] = 0;  // (the pass that was under way ended)
                if (part <= 0) continue;
                EnergyRegion* g = nullptr;
                for (EnergyRegion& e : r.regions)
                    if (e.channel == static_cast<int>(k)) g = &e;
                if (!g) {
                    r.regions.push_back({});
                    g = &r.regions.back();
                    g->channel = static_cast<int>(k);
                    g->name = names[k].empty() ? "D" + std::to_string(k) : names[k];
                }
                const double scale = std::min(part, dt) / part;
                part = std::min(part, dt);
                g->uj += uj * part / dt;
                passes_uj[k] += uj * ended * scale / dt;
                open_uj[k] += uj * going * scale / dt;
                g->high_us += part;
            }
            // What of the bin no input was high in is outside them all.
            std::ranges::sort(high);
            double covered = 0, upto = b0;
            for (const auto& [from, to] : high)
                if (to > upto) covered += to - std::max(from, upto), upto = to;
            if (const double left = dt - covered; left > dt * 1e-9) r.outside_uj += uj * left / dt, r.outside_us += left;
            last_current_t = t;
        } else if ((line[0] == '0' || line[0] == '1') && line.size() > 1) {
            const std::string_view id = line.substr(1);
            for (size_t k = 0; k < 8; ++k) {
                if (ids[k] != id) continue;
                const int v = line[0] - '0';
                if (v && !level[k]) rose[k] = t;
                if (!v && level[k]) {  // a pass ended: its length (counted once its region is made, at the bin)
                    closed[k].emplace_back(rose[k], t);
                    const double len = t - rose[k];
                    ++passes[k];
                    longest[k] = std::max(longest[k], len);
                    shortest[k] = passes[k] == 1 ? len : std::min(shortest[k], len);
                }
                level[k] = v;
            }
        }
    }
    if (header) r.why = "not a PPK2 recording (no $enddefinitions)";
    else if (r.span_us <= 0) r.why = "nothing recorded yet";
    for (EnergyRegion& g : r.regions) {
        const size_t k = static_cast<size_t>(g.channel);
        g.passes = passes[k], g.longest_us = longest[k], g.shortest_us = shortest[k];
        g.passes_uj = passes_uj[k];
    }
    std::ranges::sort(r.regions, [](const EnergyRegion& a, const EnergyRegion& b) { return a.channel < b.channel; });
    return r;
}

std::string energy_markdown(const EnergyReport& r, const std::string& what) {
    std::string md = "# Energy per region\n\n" + what + "\n\n";
    if (!r.why.empty()) return md + r.why + "\n";
    md += "At " + fixed(r.mv / 1000.0, 2) + " V" + (r.mv_said ? "" : " (assumed: the recording doesn't say)") + ", over " + span_words(r.span_us) + ": " + energy_words(r.uj) +
          " in all, " + fixed(r.span_us > 0 ? r.uj / (r.mv / 1000.0) / (r.span_us / 1e6) : 0, 1) + " \xC2\xB5" "A on average.\n\n";
    if (r.regions.empty()) {
        md += "No logic input went high, so there are no regions. Drive a GPIO high around the code to measure and wire it to one of the PPK2's D0 to D7.\n";
        return md;
    }
    md += "| Region | Input | Passes | Each (mean) | Time high | Energy | Share | Mean current |\n|---|---|---:|---:|---:|---:|---:|---:|\n";
    for (const EnergyRegion& g : r.regions) {
        const double each = g.passes ? g.passes_uj / g.passes : g.uj;
        const double ua = g.high_us > 0 ? g.uj / (r.mv / 1000.0) / (g.high_us / 1e6) : 0;
        md += "| " + g.name + " | D" + std::to_string(g.channel) + " | " + std::to_string(g.passes) + " | " + energy_words(each) + (g.passes ? "" : " (still high)") + " | " + span_words(g.high_us) + " | " +
              energy_words(g.uj) + " | " + fixed(r.uj > 0 ? 100.0 * g.uj / r.uj : 0, 1) + "% | " + fixed(ua, 1) + " \xC2\xB5" "A |\n";
    }
    const double out_ua = r.outside_us > 0 ? r.outside_uj / (r.mv / 1000.0) / (r.outside_us / 1e6) : 0;
    md += "| (in no region) | | | | " + span_words(r.outside_us) + " | " + energy_words(r.outside_uj) + " | " + fixed(r.uj > 0 ? 100.0 * r.outside_uj / r.uj : 0, 1) + "% | " + fixed(out_ua, 1) +
          " \xC2\xB5" "A |\n\n";
    md += "Regions that overlap each count the time they share. A pass's length, shortest to longest:";
    for (const EnergyRegion& g : r.regions)
        if (g.passes) md += " " + g.name + " " + span_words(g.shortest_us) + " to " + span_words(g.longest_us) + ";";
    if (md.back() == ';') md.back() = '.';
    md += "\n";
    return md;
}

}  // namespace blit
