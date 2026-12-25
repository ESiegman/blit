#include "energy.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <utility>

#include "amount.hpp"

namespace blit {

namespace {

std::string fixed(double v, int places) {
    char b[64];
    std::snprintf(b, sizeof b, "%.*f", places, v);
    return b;
}

// An energy in µJ as people read it.
std::string energy_words(double uj) {
    if (std::fabs(uj) >= 1e6) return fixed(uj / 1e6, 3) + " J";
    if (std::fabs(uj) >= 1e3) return fixed(uj / 1e3, 3) + " mJ";
    return fixed(uj, 1) + " \xC2\xB5J";
}

}  // namespace

EnergyReader::EnergyReader(double mv, std::array<std::string, 8> names) : names_(std::move(names)) { r_.mv = mv; }

bool EnergyReader::feed(std::string_view part) {
    while (!part.empty() && r_.why.empty()) {
        const size_t nl = part.find('\n');
        if (nl == std::string_view::npos) return rest_ += part, true;
        if (rest_.empty()) {
            take(part.substr(0, nl));
        } else {
            rest_ += part.substr(0, nl);
            take(rest_);
            rest_.clear();
        }
        part.remove_prefix(nl + 1);
    }
    return r_.why.empty();
}

void EnergyReader::take(std::string_view line) {
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.remove_suffix(1);
    if (line.empty()) return;
    if (header_) {
        if (line.starts_with("$comment")) {  // ("$comment blit ppk2 mode=ampere mv=3300 $end")
            if (const size_t m = line.find("mv="); m != std::string_view::npos) {
                const double said = std::atof(std::string(line.substr(m + 3)).c_str());
                if (said > 0) r_.mv = said, r_.mv_said = true;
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
                if (w[4] == "current_uA") current_ = std::string(w[3]);
                else if (w[4].size() == 2 && w[4][0] == 'D' && w[4][1] >= '0' && w[4][1] <= '7') ids_[static_cast<size_t>(w[4][1] - '0')] = std::string(w[3]);
            }
        } else if (line.starts_with("$enddefinitions")) {
            header_ = false;
            if (current_.empty()) {
                r_.why = "not a PPK2 recording (no current_uA in it)";
                return;
            }
        }
        return;
    }
    if (line[0] == '#') {
        t_ = std::atof(std::string(line.substr(1)).c_str());
    } else if ((line[0] == 'r' || line[0] == 'R') && line.size() > 2) {
        const size_t sp = line.find(' ');
        if (sp == std::string_view::npos || line.substr(sp + 1) != current_) return;
        const double ua = std::atof(std::string(line.substr(1, sp - 1)).c_str());
        const double dt = t_ - last_current_t_;
        if (dt <= 0) return;
        const double uj = ua * r_.mv / 1000.0 * dt / 1e6;  // µA × V × s = µJ
        r_.uj += uj;
        r_.span_us += dt;
        // Each input's part of the bin: the bin's samples are those after
        // the time before, to this one, each kSampleUs long; an input's
        // high spans (those that ended in the bin, and one under way) are
        // from the first sample with it high to the first with it low.
        const double b0 = last_current_t_ + kSampleUs, b1 = t_ + kSampleUs;
        std::vector<std::pair<double, double>> high;  // (when any input was)
        for (size_t k = 0; k < 8; ++k) {
            if (closed_[k].empty() && !level_[k]) continue;
            double ended = 0, going = 0;
            const auto within = [&](double from, double to) {
                from = std::max(from, b0), to = std::min(to, b1);
                if (to > from) high.emplace_back(from, to);
                return std::max(0.0, to - from);
            };
            for (const auto& [x, y] : closed_[k]) ended += within(x, y);
            if (level_[k]) going = within(rose_[k], b1);
            const bool any_ended = !closed_[k].empty();
            closed_[k].clear();
            double part = ended + going;
            if (any_ended) passes_uj_[k] += open_uj_[k], open_uj_[k] = 0;  // (the pass that was under way ended)
            if (part <= 0) continue;
            EnergyRegion* g = nullptr;
            for (EnergyRegion& e : r_.regions)
                if (e.channel == static_cast<int>(k)) g = &e;
            if (!g) {
                r_.regions.push_back({});
                g = &r_.regions.back();
                g->channel = static_cast<int>(k);
                g->name = names_[k].empty() ? "D" + std::to_string(k) : names_[k];
            }
            const double scale = std::min(part, dt) / part;
            part = std::min(part, dt);
            g->uj += uj * part / dt;
            passes_uj_[k] += uj * ended * scale / dt;
            open_uj_[k] += uj * going * scale / dt;
            g->high_us += part;
        }
        // What of the bin no input was high in is outside them all.
        std::ranges::sort(high);
        double covered = 0, upto = b0;
        for (const auto& [from, to] : high)
            if (to > upto) covered += to - std::max(from, upto), upto = to;
        if (const double left = dt - covered; left > dt * 1e-9) r_.outside_uj += uj * left / dt, r_.outside_us += left;
        last_current_t_ = t_;
    } else if ((line[0] == '0' || line[0] == '1') && line.size() > 1) {
        const std::string_view id = line.substr(1);
        for (size_t k = 0; k < 8; ++k) {
            if (ids_[k] != id) continue;
            const int v = line[0] - '0';
            if (v && !level_[k]) rose_[k] = t_;
            if (!v && level_[k]) {  // a pass ended: its length (counted once its region is made, at the bin)
                closed_[k].emplace_back(rose_[k], t_);
                const double len = t_ - rose_[k];
                ++passes_[k];
                longest_[k] = std::max(longest_[k], len);
                shortest_[k] = passes_[k] == 1 ? len : std::min(shortest_[k], len);
            }
            level_[k] = v;
        }
    }
}

EnergyReport EnergyReader::report() {
    if (r_.why.empty()) take(std::exchange(rest_, {}));
    if (!r_.why.empty()) return r_;
    if (header_) r_.why = "not a PPK2 recording (no $enddefinitions)";
    else if (r_.span_us <= 0) r_.why = "nothing recorded yet";
    for (EnergyRegion& g : r_.regions) {
        const size_t k = static_cast<size_t>(g.channel);
        g.passes = passes_[k], g.longest_us = longest_[k], g.shortest_us = shortest_[k];
        g.passes_uj = passes_uj_[k];
    }
    std::ranges::sort(r_.regions, [](const EnergyRegion& a, const EnergyRegion& b) { return a.channel < b.channel; });
    return r_;
}

EnergyReport energy_regions(std::string_view vcd, double mv, const std::array<std::string, 8>& names) {
    EnergyReader r(mv, names);
    r.feed(vcd);
    return r.report();
}

std::string energy_markdown(const EnergyReport& r, const std::string& what) {
    std::string md = "# Energy per region\n\n" + what + "\n\n";
    if (!r.why.empty()) return md + r.why + "\n";
    md += "At " + fixed(r.mv / 1000.0, 2) + " V" + (r.mv_said ? "" : " (assumed: the recording doesn't say)") + ", over " + time_text(r.span_us * 1e3) + ": " + energy_words(r.uj) +
          " in all, " + fixed(r.span_us > 0 ? r.uj / (r.mv / 1000.0) / (r.span_us / 1e6) : 0, 1) + " \xC2\xB5" "A on average.\n\n";
    if (r.regions.empty()) {
        md += "No logic input went high, so there are no regions. Drive a GPIO high around the code to measure and wire it to one of the PPK2's D0 to D7.\n";
        return md;
    }
    md += "| Region | Input | Passes | Each (mean) | Time high | Energy | Share | Mean current |\n|---|---|---:|---:|---:|---:|---:|---:|\n";
    for (const EnergyRegion& g : r.regions) {
        const double each = g.passes ? g.passes_uj / g.passes : g.uj;
        const double ua = g.high_us > 0 ? g.uj / (r.mv / 1000.0) / (g.high_us / 1e6) : 0;
        md += "| " + g.name + " | D" + std::to_string(g.channel) + " | " + std::to_string(g.passes) + " | " + energy_words(each) + (g.passes ? "" : " (still high)") + " | " + time_text(g.high_us * 1e3) + " | " +
              energy_words(g.uj) + " | " + fixed(r.uj > 0 ? 100.0 * g.uj / r.uj : 0, 1) + "% | " + fixed(ua, 1) + " \xC2\xB5" "A |\n";
    }
    const double out_ua = r.outside_us > 0 ? r.outside_uj / (r.mv / 1000.0) / (r.outside_us / 1e6) : 0;
    md += "| (in no region) | | | | " + time_text(r.outside_us * 1e3) + " | " + energy_words(r.outside_uj) + " | " + fixed(r.uj > 0 ? 100.0 * r.outside_uj / r.uj : 0, 1) + "% | " + fixed(out_ua, 1) +
          " \xC2\xB5" "A |\n\n";
    md += "Regions that overlap each count the time they share. A pass's length, shortest to longest:";
    for (const EnergyRegion& g : r.regions)
        if (g.passes) md += " " + g.name + " " + time_text(g.shortest_us * 1e3) + " to " + time_text(g.longest_us * 1e3) + ";";
    if (md.back() == ';') md.back() = '.';
    md += "\n";
    return md;
}

}  // namespace blit
