#include "slxpage.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <set>

#include "markdown.hpp"
#include "strutil.hpp"
#include "utf8.hpp"

namespace blit {

namespace {

constexpr size_t kNone = ~size_t{0};
constexpr const char* kDot = " \xC2\xB7 ";
constexpr const char* kRed = "#e5484d";

// The outlines of the rates (red is a loop's): continuous, then the fastest first.
constexpr const char* kRates[] = {"#4c8dff", "#a371f7", "#2fb6a8", "#d29922", "#7fb03f", "#d6619e"};

std::string label(const std::string& s) {
    std::string t;
    for (const char c : slx_one_line(s)) t += c == '"' ? '\'' : c;
    return t;
}

std::string cell(const std::string& s) {
    std::string t;
    for (const char c : s) {
        if (c == '|') t += "\\|";
        else if (c == '\n') t += ' ';
        else t += c;
    }
    const std::string_view shown = utf8_head(t, 80);
    return shown.size() < t.size() ? std::string(shown) + "\xE2\x80\xA6" : t;
}

std::string count(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

// (Its sample time is said beside them.)
std::string params_of(const SlxBlock& b, bool table) {
    std::string ps;
    for (const auto& [k, v] : b.params)
        if (k != "SampleTime") ps += (ps.empty() ? "" : "; ") + (table ? cell(k) + " = " + cell(v) : k + " = " + v);
    return ps;
}

std::string link(const GenPlace& p) {
    const std::string base = p.file.substr(p.file.rfind('/') + 1) + ":" + std::to_string(p.from);
    return md_link(base, p.file + "#L" + std::to_string(p.from));
}

// A line of points a plot can draw: where there are more than it has room
// for, the least and the most of each stretch.
DiagramPlot::Line plotted(std::string name, const std::vector<double>& x, const std::vector<double>& y, bool step) {
    constexpr size_t kStretches = 1500;
    DiagramPlot::Line l;
    l.name = std::move(name), l.step = step;
    const size_t n = std::min(x.size(), y.size());
    if (n <= 2 * kStretches) {
        l.x.assign(x.begin(), x.begin() + static_cast<std::ptrdiff_t>(n)), l.y.assign(y.begin(), y.begin() + static_cast<std::ptrdiff_t>(n));
        return l;
    }
    for (size_t k = 0; k < kStretches; ++k) {
        const size_t from = k * n / kStretches, to = (k + 1) * n / kStretches;
        size_t lo = from, hi = from;
        for (size_t i = from; i < to; ++i) {
            if (y[i] < y[lo] || std::isnan(y[lo])) lo = i;
            if (y[i] > y[hi] || std::isnan(y[hi])) hi = i;
        }
        for (const size_t i : {std::min(lo, hi), std::max(lo, hi)})
            if (l.x.empty() || x[i] > l.x.back()) l.x.push_back(x[i]), l.y.push_back(y[i]);
    }
    return l;
}

void plots_of(const FixSignal& s, const FixResult& r, const std::string& title, std::vector<DiagramPlot>* out) {
    if (!r.points) return;
    const std::string time = s.counted ? "row" : "time (s)";
    DiagramPlot both;
    both.title = title, both.x = time;
    both.lines.push_back(plotted("floating point", s.ft, s.fv, false));
    both.lines.push_back(plotted(s.type.empty() ? "fixed point" : s.type, s.t, s.v, true));
    DiagramPlot error;
    error.title = "Error (fixed less floating)", error.x = time;
    error.lines.push_back(plotted("error", r.t, r.error, true));
    if (r.may > 0 && r.may < 20 * r.worst) error.rules = {{r.may, "allowed", false}, {-r.may, {}, false}};
    if (r.how != FixResult::kWithin) error.rules.push_back({r.first_t, "too far from here", true});
    out->push_back(std::move(both)), out->push_back(std::move(error));
}

std::string signal_name(const FixSignal& s, const std::string& block) {
    if (!s.name.empty()) return s.name;
    return s.port > 1 ? block + ":" + std::to_string(s.port) : block;
}

std::string compared_table(const SlxCompared& c, const std::vector<std::string>& names, const std::vector<size_t>& first) {
    std::string md = "## Fixed point against floating point\n\nFrom " + c.what + ".\n\n| Signal | Type | Largest error | Allowed | |\n|---|---|---|---|---|\n";
    auto number = [](double v) {
        char b[40];
        std::snprintf(b, sizeof b, "%.4g", v);
        return std::string(b);
    };
    for (size_t k = 0; k < c.signals.size(); ++k) {
        const FixResult& r = c.results[k];
        md += "| " + cell(names[k]) + " | " + cell(c.signals[k].type) + " | " + (r.points ? number(r.worst) : std::string()) + " | " + (r.points ? number(r.may) : std::string()) + " | " +
              cell(fix_said(c.signals[k], r)) + (std::ranges::count(first, k) ? " (they come apart here)" : "") + " |\n";
    }
    return md + "\n";
}

}  // namespace

std::string slx_node_id(const std::string& s) {
    std::string id = "b";
    for (const char c : s) id += std::isalnum(static_cast<unsigned char>(c)) ? c : '_';
    return id;
}

SlxCompared slx_compare(std::vector<FixSignal> signals, const FixTolerance& tol, std::string what) {
    SlxCompared c;
    c.what = std::move(what), c.signals = std::move(signals);
    for (const FixSignal& s : c.signals) c.results.push_back(fix_compare(s, tol));
    return c;
}

std::vector<size_t> slx_signal_blocks(const SlxModel& m, const SlxFlow& flow, const std::vector<FixSignal>& signals) {
    std::map<std::string, size_t> by_sid;
    std::map<std::string, std::vector<size_t>> by_name;  // a block's name, and each longer end of its path
    for (size_t k = 0; k < flow.blocks.size(); ++k) {
        by_sid[m.systems[flow.blocks[k].system].blocks[flow.blocks[k].block].sid] = k;
        const std::string path = slx_path(m, flow.blocks[k]);
        for (size_t at = path.rfind('/'); at != std::string::npos; at = at ? path.rfind('/', at - 1) : std::string::npos) by_name[path.substr(at + 1)].push_back(k);
        by_name[path].push_back(k);
    }
    std::vector<size_t> out;
    for (const FixSignal& s : signals) {
        size_t k = kNone;
        if (!s.sid.empty()) {
            if (const auto it = by_sid.find(s.sid); it != by_sid.end()) k = it->second;
        } else {
            std::string name = slx_one_line(s.name);
            auto it = by_name.find(name);
            if (const size_t colon = name.rfind(':'); it == by_name.end() && colon != std::string::npos) it = by_name.find(name.substr(0, colon));
            if (it != by_name.end() && it->second.size() == 1) k = it->second[0];
        }
        out.push_back(k);
    }
    return out;
}

std::vector<size_t> slx_first_apart(const SlxFlow& flow, const SlxCompared& c, const std::vector<size_t>& blocks) {
    std::map<size_t, std::vector<size_t>> of;  // a block: its signals that are too far apart
    for (size_t k = 0; k < c.signals.size(); ++k)
        if (c.results[k].how != FixResult::kWithin && blocks[k] != kNone) of[blocks[k]].push_back(k);
    std::map<size_t, std::vector<size_t>> fed;
    for (const SlxEdge& e : flow.edges)
        if (!e.atomic) fed[e.to].push_back(e.from);
    std::vector<size_t> out;
    for (size_t k = 0; k < c.signals.size(); ++k) {
        if (c.results[k].how == FixResult::kWithin) continue;
        bool from_before = false;
        // (Upstream as far as there is something: a block with no signal of its own is looked through.)
        std::set<size_t> seen = {blocks[k]};
        std::vector<size_t> todo = {blocks[k]};
        while (!todo.empty() && !from_before && blocks[k] != kNone) {
            const size_t b = todo.back();
            todo.pop_back();
            for (const size_t up : fed[b]) {
                if (!seen.insert(up).second) continue;
                if (const auto it = of.find(up); it != of.end()) from_before = from_before || std::ranges::any_of(it->second, [&](size_t u) { return c.results[u].first_t <= c.results[k].first_t; });
                else todo.push_back(up);
            }
        }
        if (!from_before) out.push_back(k);
    }
    // (All of a ring at once: none is before the others, and the first listed stands for them.)
    if (out.empty())
        for (size_t k = 0; k < c.signals.size(); ++k)
            if (c.results[k].how != FixResult::kWithin && (out.empty() || c.results[k].first_t < c.results[out[0]].first_t)) out = {k};
    return out;
}

std::string fix_summary(const SlxCompared& c, const std::vector<std::string>& names, const std::vector<size_t>& first) {
    const size_t apart = static_cast<size_t>(std::ranges::count_if(c.results, [](const FixResult& r) { return r.how != FixResult::kWithin; }));
    if (!apart) return "fixed point agrees with floating point in all " + count(c.signals.size(), "signal", "signals");
    std::string out = std::to_string(apart) + " of " + count(c.signals.size(), "signal", "signals") + " too far apart";
    if (!first.empty()) out += ", first " + names[first[0]] + ", which " + fix_said(c.signals[first[0]], c.results[first[0]]);
    return out;
}

DiagramPage slx_page(const SlxModel& m, const SlxFlow& flow, const GenLinks& links, const SlxCompared* compared, const std::string& path, size_t chosen) {
    DiagramPage page;
    page.title = "Simulink: " + m.name;
    page.heading = "Simulink model " + m.name;
    std::string& md = page.details;
    md = "# Simulink model " + m.name + "\n\n" + count(m.systems.size(), "system, ", "systems, ") + count(flow.blocks.size(), "block", "blocks") + ", read from " + path.substr(path.rfind('/') + 1) +
         " (Simulink not needed to read it; to run it, \"Run the Simulink model (sim)\").\n\n";
    std::map<std::string, int> part_of;  // a system's id -> its diagram
    for (size_t k = 0; k < m.systems.size(); ++k) part_of[m.systems[k].id] = static_cast<int>(k);

    const std::vector<SlxRate> kinds = flow.kinds();
    auto name_of = [&](size_t k) { return slx_one_line(m.systems[flow.blocks[k].system].blocks[flow.blocks[k].block].name); };
    auto ring_said = [&](const SlxLoop& l) {
        std::string s;
        for (const size_t b : l.ring) s += name_of(b) + " \xE2\x86\x92 ";
        return s + (l.ring.empty() ? "" : name_of(l.ring[0]));
    };

    // The comparison's signals, by the block each leaves.
    std::vector<size_t> blocks, first;
    std::map<size_t, std::vector<size_t>> signals;
    std::vector<std::string> names;
    if (compared) {
        blocks = slx_signal_blocks(m, flow, compared->signals), first = slx_first_apart(flow, *compared, blocks);
        for (size_t k = 0; k < blocks.size(); ++k) {
            if (blocks[k] != kNone) signals[blocks[k]].push_back(k);
            names.push_back(signal_name(compared->signals[k], blocks[k] == kNone ? "?" : slx_path(m, flow.blocks[blocks[k]])));
        }
        page.said = fix_summary(*compared, names, first);
        md += compared_table(*compared, names, first);
    }
    if (!flow.loops.empty()) {
        md += "## Algebraic loops\n\n| Loop | Through | |\n|---|---|---|\n";
        for (size_t k = 0; k < flow.loops.size(); ++k) {
            const SlxLoop& l = flow.loops[k];
            std::string why = "each needs the next one's value of the same step: a delay (Unit Delay, Memory) in it breaks it";
            if (l.atomic != kNone) why = "only because " + name_of(l.atomic) + " is atomic: as one that is not, or with Minimize algebraic loop occurrences set, it has none";
            else if (l.possible) why = "possible: whether a block in it passes its input on in the same step is not in the file";
            md += "| " + std::to_string(k + 1) + " | " + cell(ring_said(l)) + " | " + why + " |\n";
        }
        md += "\n";
    }

    std::vector<std::pair<size_t, std::vector<size_t>>> charts;  // a block (or none), its signals: drawn after the systems
    for (size_t si = 0; si < m.systems.size(); ++si) {
        const SlxSystem& s = m.systems[si];
        DiagramPart part;
        part.name = s.path;
        md += "## " + s.path + "\n\n";
        if (s.blocks.empty()) {
            part.why = "No blocks.";
            page.diagrams.push_back(std::move(part));
            md += "No blocks.\n\n";
            continue;
        }
        std::map<std::string, size_t> by_sid;
        for (size_t b = 0; b < s.blocks.size(); ++b) by_sid[s.blocks[b].sid] = b;

        // What is under its name: its sample times, and the loops that pass through it.
        std::vector<SlxRate> here;
        std::set<int> loops;
        for (const size_t k : flow.at[si]) {
            if (flow.loop_of[k] >= 0) loops.insert(flow.loop_of[k]);
            if (std::ranges::count(kinds, flow.rates[k]) && !std::ranges::count(here, flow.rates[k])) here.push_back(flow.rates[k]);
        }
        std::ranges::sort(here, {}, [&](const SlxRate& r) { return std::ranges::find(kinds, r) - kinds.begin(); });
        for (const SlxRate& r : here) part.about += (part.about.empty() ? "Sample times: " : ", ") + slx_rate_text(r);
        for (const int l : loops) {
            const SlxLoop& loop = flow.loops[static_cast<size_t>(l)];
            part.about += std::string(part.about.empty() ? "" : "\n") + (loop.possible ? "Possible algebraic loop: " : "Algebraic loop: ") + ring_said(loop);
        }

        if (s.blocks.size() <= 60) {
            part.source = "graph LR\n";
            std::map<std::string, std::string> look;  // a style: its blocks
            for (size_t b = 0; b < s.blocks.size(); ++b) {
                const SlxBlock& k = s.blocks[b];
                const size_t at = flow.at[si][b];
                const SlxRate& rate = flow.rates[at];
                const std::string text = label(k.name) + "<br/>" + label(k.type) + (rate.kind == SlxRate::kUnknown ? std::string() : kDot + label(slx_rate_text(rate)));
                part.source += "  " + slx_node_id(k.sid) + (k.system.empty() ? "[\"" + text + "\"]" : "[[\"" + text + "\"]]") + "\n";
                std::string style;
                if (compared) {
                    const auto it = signals.find(at);
                    if (it == signals.end()) continue;
                    const bool starts = std::ranges::any_of(it->second, [&](size_t x) { return std::ranges::count(first, x) > 0; });
                    const bool apart = std::ranges::any_of(it->second, [&](size_t x) { return compared->results[x].how != FixResult::kWithin; });
                    style = starts ? std::string("stroke:") + kRed + ",stroke-width:3px" : apart ? "stroke:#d29922,stroke-width:3px" : "stroke:#3fb950,stroke-width:2px";
                } else if (flow.loop_of[at] >= 0) {
                    style = std::string("stroke:") + kRed + ",stroke-width:3px";
                } else if (const auto r = std::ranges::find(kinds, rate); r != kinds.end() && kinds.size() > 1) {
                    if (rate.kind == SlxRate::kConstant) style = "stroke-dasharray:4 3";
                    else if (rate.kind == SlxRate::kTriggered) style = "stroke-dasharray:1 3,stroke-width:2px";
                    else style = std::string("stroke:") + kRates[static_cast<size_t>(r - kinds.begin()) % std::size(kRates)] + ",stroke-width:2px";
                }
                if (!style.empty()) look[style] += (look[style].empty() ? "" : ",") + slx_node_id(k.sid);
            }
            std::string red;
            size_t drawn = 0;
            for (const SlxLine& l : s.lines) {
                const std::string a = l.src.substr(0, l.src.find('#')), b = l.dst.substr(0, l.dst.find('#'));
                if (!by_sid.contains(a) || !by_sid.contains(b)) continue;
                const size_t pa = l.src.find(':'), pb = l.dst.find(':');
                const std::string ports = (pa == std::string::npos ? "" : l.src.substr(pa + 1)) + "\xE2\x86\x92" + (pb == std::string::npos ? "" : l.dst.substr(pb + 1));
                part.source += "  " + slx_node_id(a) + " -->|" + ports + "| " + slx_node_id(b) + "\n";
                if (!compared && flow.looped(m, si, l)) red += (red.empty() ? "" : ",") + std::to_string(drawn);
                ++drawn;
            }
            if (!red.empty()) part.source += "  linkStyle " + red + " stroke:" + kRed + ",stroke-width:2px\n";
            size_t n = 0;
            for (const auto& [style, all] : look) {
                part.source += "  classDef k" + std::to_string(n) + " " + style + "\n  class " + all + " k" + std::to_string(n) + "\n";
                ++n;
            }
        } else {
            part.why = "Too many blocks to draw (" + std::to_string(s.blocks.size()) + "): its blocks are in its tables (t).";
        }

        md += "| Block | Type | Sample time | Generated code | Parameters |\n|---|---|---|---|---|\n";
        for (size_t b = 0; b < s.blocks.size(); ++b) {
            const SlxBlock& k = s.blocks[b];
            const size_t at = flow.at[si][b];
            const SlxRate& rate = flow.rates[at];
            const std::string ps = params_of(k, false);
            DiagramNode node;
            node.diagram = si, node.id = slx_node_id(k.sid);
            node.about = slx_one_line(k.name) + ": " + k.type + (ps.empty() ? std::string() : kDot + ps);
            const auto mine = signals.find(at);
            if (mine != signals.end())
                for (const size_t x : mine->second) node.about += kDot + (mine->second.size() > 1 ? "output " + std::to_string(compared->signals[x].port) + " " : std::string()) + fix_said(compared->signals[x], compared->results[x]);
            if (rate.kind != SlxRate::kUnknown) node.about += kDot + slx_rate_text(rate);
            if (flow.loop_of[at] >= 0) node.about += std::string(kDot) + (flow.loops[static_cast<size_t>(flow.loop_of[at])].possible ? "in a possible algebraic loop" : "in an algebraic loop");
            const auto into = k.system.empty() ? part_of.end() : part_of.find(k.system);
            node.into = into == part_of.end() ? -1 : into->second;
            if (mine != signals.end() && node.into < 0) node.into = static_cast<int>(m.systems.size() + charts.size()), charts.emplace_back(at, mine->second);
            std::string made;
            if (const auto it = links.of.find(at); it != links.of.end())
                for (const GenPlace& p : it->second) {
                    node.code.push_back({p.file, p.from, p.to, (p.line ? "line " + std::to_string(p.line) + " of its code: " : std::string()) + p.text});
                    if (node.code.size() <= 4) made += (made.empty() ? "" : ", ") + link(p);
                    else if (node.code.size() == 5) made += ", \xE2\x80\xA6";
                }
            if (at == chosen) page.chosen = static_cast<int>(page.nodes.size());
            page.nodes.push_back(std::move(node));
            md += "| " + cell(slx_one_line(k.name)) + " | " + cell(k.type) + (k.system.empty() ? "" : " (below)") + " | " + (rate.kind == SlxRate::kUnknown ? "" : cell(slx_rate_text(rate))) + " | " + made + " | " +
                  params_of(k, true) + " |\n";
        }
        page.diagrams.push_back(std::move(part));
        md += "\n";
    }

    // Each compared block's two runs, on a diagram of its own; what is no block's together on the last.
    std::vector<size_t> others;
    for (size_t k = 0; k < blocks.size(); ++k)
        if (blocks[k] == kNone) others.push_back(k);
    if (!others.empty()) charts.emplace_back(kNone, others);
    for (const auto& [block, all] : charts) {
        DiagramPart part;
        part.name = block == kNone ? "Signals that are no block's" : slx_path(m, flow.blocks[block]) + ": fixed point against floating point";
        if (block != kNone) part.up = static_cast<int>(flow.blocks[block].system);
        auto plots = std::make_shared<std::vector<DiagramPlot>>();
        for (const size_t k : all) {
            part.about += (part.about.empty() ? "" : "\n") + names[k] + " " + fix_said(compared->signals[k], compared->results[k]);
            if (plots->size() < 16) plots_of(compared->signals[k], compared->results[k], names[k], plots.get());
        }
        if (plots->empty()) part.why = "Nothing of it is in both runs.";
        else part.plots = std::move(plots);
        page.diagrams.push_back(std::move(part));
    }
    return page;
}

DiagramPage fix_page(const SlxCompared& c) {
    DiagramPage page;
    page.title = "Fixed against floating point";
    page.heading = page.title;
    std::vector<size_t> first;
    for (size_t k = 0; k < c.signals.size(); ++k)
        if (c.results[k].how != FixResult::kWithin && (first.empty() || c.results[k].first_t < c.results[first[0]].first_t)) first = {k};
    std::vector<std::string> names;
    for (const FixSignal& s : c.signals) names.push_back(signal_name(s, "?"));
    page.said = fix_summary(c, names, first);
    DiagramPart all;
    all.name = "Signals", all.about = "From " + c.what + ".";
    all.source = "graph LR\n";
    std::vector<DiagramPart> parts;
    for (size_t k = 0; k < c.signals.size(); ++k) {
        const FixResult& r = c.results[k];
        const bool starts = std::ranges::count(first, k) > 0;
        const std::string id = "s" + std::to_string(k), said = fix_said(c.signals[k], r);
        all.source += "  " + id + "[\"" + label(names[k]) + "\"]\n";
        all.source += "  style " + id + " stroke:" + (r.how == FixResult::kWithin ? "#3fb950" : starts ? kRed : "#d29922") + ",stroke-width:2px\n";
        DiagramPart one;
        one.name = names[k], one.about = names[k] + " " + said, one.up = 0;
        auto plots = std::make_shared<std::vector<DiagramPlot>>();
        plots_of(c.signals[k], r, names[k], plots.get());
        if (plots->empty()) one.why = "Nothing of it is in both runs.";
        else one.plots = std::move(plots);
        parts.push_back(std::move(one));
        page.nodes.push_back({0, id, names[k] + " " + said, {}, 0, static_cast<int>(k) + 1});
    }
    page.diagrams.push_back(std::move(all));
    std::ranges::move(parts, std::back_inserter(page.diagrams));
    page.details = "# " + page.title + "\n\n" + compared_table(c, names, first);
    return page;
}

}  // namespace blit
