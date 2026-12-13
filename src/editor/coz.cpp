#include "coz.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>

#include "json.hpp"

namespace blit {

namespace {

// One line of the profile, either format, as key and value text.
struct Entry {
    std::string type;
    std::map<std::string, std::string, std::less<>> kv;
    std::string get(std::string_view k) const {
        const auto it = kv.find(k);
        return it == kv.end() ? std::string() : it->second;
    }
    double num(std::string_view k) const { return std::atof(get(k).c_str()); }
};

bool parse_line(std::string_view s, Entry* e) {
    if (s.empty()) return false;
    if (s[0] == '{') {
        json::Doc d;
        if (!d.parse(std::string(s)) || !d.root().is_object()) return false;
        for (json::Value m : d.root()) {
            std::string v;
            if (m.is_string()) v = std::string(m.str());
            else if (m.is_number()) {
                char b[48];
                std::snprintf(b, sizeof b, "%.17g", m.number());
                v = b;
            }
            if (m.key() == "type") e->type = v;
            else e->kv[std::string(m.key())] = v;
        }
        // (selected_samples in JSON, selected-samples in the other.)
        return !e->type.empty();
    }
    size_t at = 0;
    bool first = true;
    while (at <= s.size()) {
        size_t tab = s.find('\t', at);
        if (tab == std::string_view::npos) tab = s.size();
        const std::string_view part = s.substr(at, tab - at);
        if (first) e->type = std::string(part);
        else if (const size_t eq = part.find('='); eq != std::string_view::npos) {
            std::string key(part.substr(0, eq));
            if (key == "type" && e->type == "progress-point") key = "point-type";
            e->kv[key] = std::string(part.substr(eq + 1));
        }
        first = false;
        at = tab + 1;
    }
    return !e->type.empty();
}

// The measurements of one line, one progress point, one speedup, summed.
struct Acc {
    bool latency = false;
    double delta = 0, duration = 0;          // throughput
    double arrivals = 0, departures = 0, difference = 0;  // latency
};

// The viewer's getDataPoint: time per visit, or the mean latency (Little's law).
double data_point(const Acc& a) {
    if (a.duration < 0) return NAN;
    if (!a.latency) return a.duration / a.delta;
    const double rate = a.arrivals / a.duration;
    return a.difference / rate;
}

bool enough(const Acc& a) { return (a.latency ? a.arrivals : a.delta) >= 5; }  // (MIN_DELTA)

bool valid(double v) { return std::isfinite(v); }

// The viewer's max_normalized_area: the area under the curve so far,
// over the speedup so far, at its largest.
double impact_of(const std::vector<CozCurve>& curves) {
    double best = 0;
    for (const CozCurve& c : curves) {
        double area = 0;
        for (size_t j = 1; j < c.m.size(); ++j) {
            const CozMeasure &a = c.m[j - 1], &b = c.m[j];
            area += (a.progress + b.progress) / 2 * (b.speedup - a.speedup);
            if (b.speedup > 0) best = std::max(best, area / b.speedup);
        }
    }
    return best;
}

std::string esc(std::string_view s) {
    std::string o;
    for (const char c : s) {
        if (c == '\\' || c == '*' || c == '_' || c == '[' || c == ']' || c == '|' || c == '<' || c == '>' || c == '`') o += '\\';
        o += c;
    }
    return o;
}

std::string pct(double v, bool sign = true) {
    char b[32];
    std::snprintf(b, sizeof b, sign ? "%+.0f%%" : "%.0f%%", v * 100);
    return b;
}

}  // namespace

CozProfile coz_read(std::string_view text, int min_points) {
    CozProfile p;
    // selected -> point -> speedup (in hundredths) -> the sums.
    std::map<std::string, std::map<std::string, std::map<int, Acc>>> data;
    std::map<std::string, u64> samples;
    bool in_experiment = false;
    std::string selected;
    int speedup = 0;
    double duration = 0;
    double runtime_ns = 0;
    size_t at = 0;
    while (at < text.size()) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        std::string_view line = text.substr(at, nl - at);
        at = nl + 1;
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        Entry e;
        if (!parse_line(line, &e)) continue;
        if (e.type == "experiment") {
            selected = e.get("selected");
            // (Experiments on coz.h's own instrumentation are left out, as the viewer does.)
            in_experiment = selected.find("/coz.h:") == std::string::npos && !selected.empty();
            speedup = static_cast<int>(std::lround(e.num("speedup") * 100));
            duration = e.num("duration");
            if (in_experiment) ++p.experiments;
        } else if (e.type == "throughput-point" || e.type == "throughput_point" || e.type == "progress-point") {
            if (!in_experiment) continue;
            Acc& a = data[selected][e.get("name")][speedup];
            a.delta += e.num("delta");
            a.duration += duration;
        } else if (e.type == "latency-point" || e.type == "latency_point") {
            if (!in_experiment) continue;
            Acc& a = data[selected][e.get("name")][speedup];
            a.latency = true;
            a.arrivals += e.num("arrivals");
            a.departures += e.num("departures");
            // (The difference averaged over the experiments, weighted by their time.)
            if (a.duration == 0) a.difference = e.num("difference");
            else {
                const double total = a.duration + duration;
                a.difference = a.difference * (a.duration / total) + e.num("difference") * duration / total;
            }
            a.duration += duration;
        } else if (e.type == "samples") {
            samples[e.get("location")] += static_cast<u64>(e.num("count"));
        } else if (e.type == "runtime") {
            runtime_ns += e.num("time");
        }
    }
    p.runtime_s = runtime_ns / 1e9;
    for (const auto& [sel, pts] : data)
        for (const auto& [pt, by] : pts)
            if (std::ranges::find(p.points, pt) == p.points.end()) p.points.push_back(pt);
    std::ranges::sort(p.points);
    if (data.empty()) {
        p.error = text.empty() ? "the profile is empty" : "the profile has no experiments: the program reached no progress point (COZ_PROGRESS), or ran too briefly, or has no debug information";
        return p;
    }
    // The curves, asking for fewer measurements until some line has one.
    for (int need = std::max(0, min_points); need >= 0; --need) {
        p.lines.clear();
        p.min_points = need;
        for (const auto& [sel, pts] : data) {
            CozLine l;
            l.where = sel;
            for (const auto& [pt, by] : pts) {
                const auto base = by.find(0);
                if (base == by.end() || !enough(base->second)) continue;
                const double b = data_point(base->second);
                if (!valid(b) || b == 0) continue;
                CozCurve c;
                c.point = pt;
                c.latency = base->second.latency;
                for (const auto& [s, acc] : by) {
                    if (!enough(acc)) continue;
                    const double v = data_point(acc);
                    if (!valid(v)) continue;
                    double prog = (b - v) / b;
                    if (c.latency) prog = -prog;
                    if (prog >= -1 && prog <= 2) c.m.push_back({s / 100.0, prog});
                }
                if (static_cast<int>(c.m.size()) >= need && !c.m.empty()) l.curves.push_back(std::move(c));
            }
            if (l.curves.empty()) continue;
            l.impact = impact_of(l.curves);
            for (const CozCurve& c : l.curves)
                for (const CozMeasure& m : c.m) l.best = std::max(l.best, m.progress), l.worst = std::min(l.worst, m.progress);
            if (const auto it = samples.find(sel); it != samples.end()) l.samples = it->second;
            p.lines.push_back(std::move(l));
        }
        if (!p.lines.empty()) break;
    }
    std::ranges::stable_sort(p.lines, [](const CozLine& a, const CozLine& b) {
        if (a.impact != b.impact) return a.impact > b.impact;
        return a.best > b.best;
    });
    if (p.lines.empty()) p.error = "no line has a measurement at its baseline (no speedup) with enough visits of a progress point: run it longer";
    return p;
}

std::string coz_report(const CozProfile& p, const std::string& title, const std::string& dir) {
    std::string md = "# " + esc(title) + "\n\n";
    if (!p.error.empty()) return md + "Nothing to show: " + p.error + ".\n";
    auto place = [&](const std::string& where) {
        const size_t colon = where.rfind(':');
        std::string file = colon == std::string::npos ? where : where.substr(0, colon);
        const std::string line = colon == std::string::npos ? std::string() : where.substr(colon + 1);
        std::string shown = file;
        if (!dir.empty() && file.starts_with(dir + "/")) shown = file.substr(dir.size() + 1);
        if (!file.empty() && file[0] != '/' && !dir.empty()) file = dir + "/" + file;
        return "[" + esc(shown + (line.empty() ? "" : ":" + line)) + "](" + file + (line.empty() ? "" : "#L" + line) + ")";
    };
    char b[160];
    md += "Causal profile: how much faster the program goes if a line is made faster (Coz slows everything else down instead, so it can measure that). " +
          std::to_string(p.lines.size()) + (p.lines.size() == 1 ? " line" : " lines") + " measured in " + std::to_string(p.experiments) +
          (p.experiments == 1 ? " experiment" : " experiments") + ", against " + std::to_string(p.points.size()) + (p.points.size() == 1 ? " progress point" : " progress points") + " (";
    for (size_t k = 0; k < p.points.size(); ++k) md += (k ? ", " : "") + esc(p.points[k]);
    md += ")";
    if (p.runtime_s > 0) {
        std::snprintf(b, sizeof b, "; the program ran %.1f s", p.runtime_s);
        md += b;
    }
    md += ".";
    if (p.min_points < 10) md += " (Few measurements: a curve with " + std::to_string(p.min_points) + " or more is shown; a longer run makes them surer.)";
    md += "\n\n";
    const CozLine& top = p.lines.front();
    if (top.impact > 0.005) md += "**Optimize first: " + place(top.where) + "**, where making it faster speeds the program up most (impact " + pct(top.impact, false) + ").\n\n";
    else md += "No line speeds the program up when made faster: its time is spent waiting, or the run was too short to tell.\n\n";
    md += "| Line | Impact | Best measured | Samples |\n|---|---|---|---|\n";
    const size_t shown = std::min<size_t>(p.lines.size(), 25);
    for (size_t k = 0; k < shown; ++k) {
        const CozLine& l = p.lines[k];
        md += "| " + place(l.where) + " | " + pct(l.impact, false) + " | " + pct(l.best) + (l.worst < -0.05 ? " (down to " + pct(l.worst) + ")" : "") + " | " + std::to_string(l.samples) + " |\n";
    }
    if (shown < p.lines.size()) md += "\n(" + std::to_string(p.lines.size() - shown) + " more lines with smaller impact.)\n";
    md += "\n## Curves\n\nEach line made so much faster (left) and the program's progress at each point then (right).\n";
    static const char* bars[] = {"\xE2\x96\x81", "\xE2\x96\x82", "\xE2\x96\x83", "\xE2\x96\x84", "\xE2\x96\x85", "\xE2\x96\x86", "\xE2\x96\x87", "\xE2\x96\x88"};
    for (size_t k = 0; k < std::min<size_t>(shown, 10); ++k) {
        const CozLine& l = p.lines[k];
        md += "\n### " + place(l.where) + "\n\n";
        for (const CozCurve& c : l.curves) {
            // A sparkline of the curve, from its line's lowest (or none) to its highest.
            const double lo = std::min(0.0, l.worst), hi = std::max(0.05, l.best);
            std::string spark;
            for (const CozMeasure& m : c.m) {
                const double t = std::clamp((m.progress - lo) / (hi - lo), 0.0, 1.0);
                spark += bars[static_cast<int>(std::lround(t * 7))];
            }
            md += "- " + esc(c.point) + (c.latency ? " (latency)" : "") + ": " + spark + "  ";
            for (size_t j = 0; j < c.m.size(); ++j) md += (j ? ", " : "") + pct(c.m[j].speedup, false) + " \xE2\x86\x92 " + pct(c.m[j].progress);
            md += "\n";
        }
    }
    return md;
}

}  // namespace blit
