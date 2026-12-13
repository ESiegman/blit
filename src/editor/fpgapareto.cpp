#include "fpgapareto.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace blit {

std::vector<bool> pareto_front(const std::vector<std::vector<double>>& minimize) {
    const size_t n = minimize.size();
    std::vector<bool> front(n, true);
    for (size_t i = 0; i < n; ++i) {
        if (minimize[i].empty()) {
            front[i] = false;
            continue;
        }
        for (size_t j = 0; j < n && front[i]; ++j) {
            if (i == j || minimize[j].size() != minimize[i].size()) continue;
            bool all = true, one = false;
            for (size_t k = 0; k < minimize[i].size(); ++k) {
                const double a = minimize[j][k], b = minimize[i][k];
                if (!(a <= b)) all = false;
                if (a < b) one = true;
            }
            if (all && one) front[i] = false;
        }
    }
    return front;
}

ParetoTable fpga_pareto(const std::vector<ParetoPoint>& pts) {
    ParetoTable t;
    for (const char* k : {"LUT", "FF", "BRAM", "URAM", "DSP"})
        for (const ParetoPoint& p : pts)
            if (p.built && std::ranges::any_of(p.fpga.use, [&](const FpgaUse& u) { return u.kind == k; })) {
                t.kinds.push_back(k);
                break;
            }
    const bool wns = std::ranges::any_of(pts, [](const ParetoPoint& p) { return p.built && p.fpga.timing; });
    const bool fmax = !wns && std::ranges::any_of(pts, [](const ParetoPoint& p) { return p.built && std::ranges::any_of(p.fpga.clocks, [](const FpgaClock& c) { return c.mhz > 0; }); });
    t.timing = wns ? "WNS (ns)" : fmax ? "Fmax (MHz)" : "";
    std::vector<std::vector<double>> cost;
    for (const ParetoPoint& p : pts) {
        std::vector<double> used;
        for (const std::string& k : t.kinds) {
            double sum = 0;
            for (const FpgaUse& u : p.fpga.use)
                if (u.kind == k) sum += u.used;
            used.push_back(sum);
        }
        double time = NAN;
        if (p.built && wns && p.fpga.timing) time = p.fpga.wns;
        if (p.built && fmax)
            for (const FpgaClock& c : p.fpga.clocks)
                if (c.mhz > 0) time = std::isnan(time) ? c.mhz : std::min(time, c.mhz);
        t.used.push_back(used);
        t.time.push_back(time);
        std::vector<double> c = used;
        if (!t.timing.empty()) c.push_back(std::isnan(time) ? INFINITY : -time);  // (more is better: less of its negative)
        cost.push_back(p.built ? c : std::vector<double>{});
    }
    t.front = pareto_front(cost);
    return t;
}

namespace {
std::string num(double v) {
    if (std::isnan(v)) return {};
    char b[48];
    if (v == std::floor(v) && std::fabs(v) < 1e12) std::snprintf(b, sizeof b, "%.0f", v);
    else std::snprintf(b, sizeof b, "%.3f", v);
    return b;
}
std::string csv_cell(const std::string& s) {
    if (s.find_first_of(",\"\n") == std::string::npos) return s;
    std::string q = "\"";
    for (const char c : s) q += c == '"' ? std::string("\"\"") : std::string(1, c);
    return q + "\"";
}
}  // namespace

std::string fpga_pareto_csv(const std::vector<std::string>& params, const std::vector<ParetoPoint>& pts, const ParetoTable& t) {
    std::string out;
    for (const std::string& p : params) out += csv_cell(p) + ",";
    for (const std::string& k : t.kinds) out += k + ",";
    if (!t.timing.empty()) out += csv_cell(t.timing) + "," + csv_cell("front: " + t.timing) + ",";
    out += "front\n";
    for (size_t i = 0; i < pts.size(); ++i) {
        for (size_t k = 0; k < params.size(); ++k) out += csv_cell(k < pts[i].point.size() ? pts[i].point[k] : std::string()) + ",";
        for (size_t k = 0; k < t.kinds.size(); ++k) out += (pts[i].built ? num(t.used[i][k]) : std::string()) + ",";
        if (!t.timing.empty()) out += num(t.time[i]) + "," + (t.front[i] ? num(t.time[i]) : std::string()) + ",";
        out += t.front[i] ? "1\n" : "0\n";
    }
    return out;
}

std::string fpga_pareto_markdown(const std::string& command, const std::vector<std::string>& params, const std::vector<ParetoPoint>& pts, const ParetoTable& t) {
    std::string md = "# The sweep's trade-offs\n\n`" + command + "`, " + std::to_string(pts.size()) + " points. ";
    if (t.kinds.empty() && t.timing.empty()) return md + "No run said what it used or how its timing came out (no utilization or timing report in its output or in the files it wrote).\n";
    md += "The front (\xE2\x98\x85) is the points no other beats: no other point uses no more of each resource" + (t.timing.empty() ? std::string("") : ", has as good a " + t.timing.substr(0, t.timing.find(' ')) + ",") +
          " and does better on one. The table beside it plots " + (t.kinds.empty() ? std::string("its timing") : t.kinds[0] + " against " + (t.timing.empty() ? std::string("the next resource") : t.timing)) +
          ", the front a series of its own.\n\n| |";
    for (const std::string& p : params) md += " " + p + " |";
    for (const std::string& k : t.kinds) md += " " + k + " |";
    if (!t.timing.empty()) md += " " + t.timing + " |";
    md += " Reports |\n|---|";
    for (size_t k = 0; k < params.size() + t.kinds.size() + (t.timing.empty() ? 0 : 1) + 1; ++k) md += "---|";
    md += "\n";
    std::vector<size_t> order(pts.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::ranges::stable_sort(order, [&](size_t a, size_t b) { return t.front[a] > t.front[b]; });
    for (const size_t i : order) {
        md += std::string("| ") + (t.front[i] ? "\xE2\x98\x85" : "") + " |";
        for (size_t k = 0; k < params.size(); ++k) md += " " + (k < pts[i].point.size() ? pts[i].point[k] : std::string()) + " |";
        for (size_t k = 0; k < t.kinds.size(); ++k) md += " " + (pts[i].built ? num(t.used[i][k]) : std::string("\xE2\x80\x94")) + " |";
        if (!t.timing.empty()) md += " " + (std::isnan(t.time[i]) ? std::string("\xE2\x80\x94") : num(t.time[i])) + " |";
        md += " " + (pts[i].report.empty() ? std::string(pts[i].built ? "" : "not built") : "[results](" + pts[i].report + ")") + " |\n";
    }
    return md;
}

}  // namespace blit
