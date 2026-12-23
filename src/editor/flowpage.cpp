#include "flowpage.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <utility>

namespace blit {

std::string flow_cut(std::string_view s, size_t most) {
    size_t letters = 0;
    for (size_t i = 0; i < s.size(); ++i)
        if ((s[i] & 0xC0) != 0x80 && letters++ == most) return std::string(s.substr(0, i)) + "\xE2\x80\xA6";
    return std::string(s);
}

std::string flow_label(std::string_view s) {
    std::string out;
    for (const char c : s) {
        if (std::string_view("#\"<>&`;\\|").find(c) != std::string_view::npos) out += "#" + std::to_string(static_cast<int>(c)) + ";";
        else out += static_cast<u8>(c) < ' ' ? ' ' : c;
    }
    return out;
}

std::string flow_cell(std::string_view s) {
    std::string out;
    for (const char c : s) {
        if (std::string_view("|*_[]<`\\").find(c) != std::string_view::npos) out += '\\';
        out += c == '\n' || c == '\r' ? ' ' : c;
    }
    return out;
}

std::string flow_link(const std::string& shown, const std::string& file, u32 line) {
    if (file.empty()) return flow_cell(shown);
    return "[" + flow_cell(shown) + (line ? ":" + std::to_string(line) : "") + "](" + file + (line ? "#L" + std::to_string(line) : "") + ")";
}

std::string flow_count(size_t n, std::string_view one, std::string_view many) { return std::to_string(n) + " " + std::string(n == 1 ? one : many); }

namespace {

constexpr size_t kMostAway = 12;  // boxes that stand for what is elsewhere, on one diagram

struct Pages {
    DiagramPage* page;
    const std::vector<FlowBox>& boxes;
    const std::vector<FlowLine>& lines;
    const std::string& many;
    int chosen;
    std::vector<std::vector<size_t>> of;  // each box's lines

    // A box of a diagram: one of the graph's, or several put away.
    struct Shown {
        std::vector<size_t> holds;
        std::string name;
    };

    // How boxes too many for one diagram are put away: by the next step of
    // their groups' paths; those of no further step (or all of one) in runs.
    std::vector<Shown> split(const std::vector<size_t>& all, size_t skip, size_t* deeper) const {
        // (The steps all of them share are passed over.)
        auto step = [&](size_t box, size_t at) { return boxes[box].group.substr(at, boxes[box].group.find('/', at) == std::string::npos ? std::string::npos : boxes[box].group.find('/', at) - at); };
        for (;;) {
            const std::string first = skip < boxes[all[0]].group.size() ? step(all[0], skip) : std::string();
            if (first.empty() || std::ranges::any_of(all, [&](size_t b) { return skip >= boxes[b].group.size() || step(b, skip) != first; })) break;
            skip += first.size() + 1;
        }
        *deeper = skip;
        std::vector<Shown> out;
        std::map<std::string, size_t> at;
        std::vector<size_t> own;
        for (const size_t b : all) {
            const std::string s = skip < boxes[b].group.size() ? step(b, skip) : std::string();
            if (s.empty()) {
                own.push_back(b);
                continue;
            }
            const auto [it, fresh] = at.try_emplace(s, out.size());
            if (fresh) out.push_back({{}, s});
            out[it->second].holds.push_back(b);
        }
        auto in_runs = [&](std::vector<Shown> v) {  // (of what is one after another, so many at a time)
            std::vector<Shown> runs;
            const size_t each = std::max(kFlowMost, (v.size() + kFlowMost - 1) / kFlowMost);
            for (size_t k = 0; k < v.size(); k += each) {
                Shown r;
                const size_t end = std::min(v.size(), k + each);
                r.name = end - k == 1 ? v[k].name : v[k].name + " to " + v[end - 1].name;
                for (size_t j = k; j < end; ++j) r.holds.insert(r.holds.end(), v[j].holds.begin(), v[j].holds.end());
                runs.push_back(std::move(r));
            }
            return runs;
        };
        std::vector<Shown> single;
        for (const size_t b : own) single.push_back({{b}, boxes[b].name});
        if (single.size() + out.size() > kFlowMost && single.size() > 1) single = in_runs(std::move(single));
        if (out.size() > kFlowMost) out = in_runs(std::move(out));
        out.insert(out.begin(), std::make_move_iterator(single.begin()), std::make_move_iterator(single.end()));
        return out;
    }

    size_t draw(const std::string& name, const std::vector<size_t>& all, size_t skip, int up) {
        const size_t me = page->diagrams.size();
        page->diagrams.push_back({name, {}, {}, {}, up});
        std::vector<Shown> shown;
        size_t deeper = skip;
        if (all.size() > kFlowMost) shown = split(all, skip, &deeper);
        else
            for (const size_t b : all) shown.push_back({{b}, boxes[b].name});
        std::string text = "flowchart LR\n    classDef away stroke-dasharray:4 3\n    classDef bad stroke:#e5484d,stroke-width:2px\n    classDef warn stroke:#d29922,stroke-width:2px\n";
        std::map<size_t, size_t> at;  // which of `shown` a box of the graph is in
        for (size_t s = 0; s < shown.size(); ++s)
            for (const size_t b : shown[s].holds) at[b] = s;
        auto id = [](size_t s) { return "n" + std::to_string(s); };
        for (size_t s = 0; s < shown.size(); ++s) {
            DiagramNode d;
            FlowBox::Mark mark = FlowBox::kNone;
            for (const size_t b : shown[s].holds) {
                const FlowBox::Mark m = boxes[b].mark;
                if (m == FlowBox::kBad || mark == FlowBox::kNone) mark = m;
            }
            std::string words = flow_label(flow_cut(shown[s].name, 48));
            const char *open = "[\"", *close = "\"]";
            if (shown[s].holds.size() == 1) {
                const size_t b = shown[s].holds[0];
                d = boxes[b].node;
                words = flow_label(flow_cut(boxes[b].name, 48));
                if (!boxes[b].what.empty()) words += "<br>" + flow_label(flow_cut(boxes[b].what, 60));
                if (boxes[b].look == FlowBox::kRound) open = "([\"", close = "\"])";
                else if (boxes[b].look == FlowBox::kFile) open = "(\"", close = "\")";
                if (chosen == static_cast<int>(b)) page->chosen = static_cast<int>(page->nodes.size());
            } else {
                open = "[[\"", close = "\"]]";
                words += "<br>" + std::to_string(shown[s].holds.size()) + " " + flow_label(many);
                size_t bad = 0;
                for (const size_t b : shown[s].holds) bad += boxes[b].mark != FlowBox::kNone;
                d.about = shown[s].name + ": " + std::to_string(shown[s].holds.size()) + " " + many + (bad ? ", " + std::to_string(bad) + " to look at" : "");
                // (Its own diagram is made after this one.)
            }
            d.diagram = me, d.id = id(s);
            text += "    " + d.id + open + words + close + (mark == FlowBox::kBad ? ":::bad" : mark == FlowBox::kWarn ? ":::warn" : "") + "\n";
            page->nodes.push_back(std::move(d));
        }
        const size_t first_node = page->nodes.size() - shown.size();
        // The lines, those between the same two boxes one.
        struct Joined {
            std::vector<std::string> labels;
            bool dotted = true, bad = false;
        };
        std::map<std::pair<size_t, size_t>, Joined> joined;
        std::map<size_t, size_t> away;  // (a box of the graph elsewhere: its number here)
        size_t left_out = 0;
        for (const size_t b : all)
            for (const size_t l : of[b]) {
                const FlowLine& w = lines[l];
                auto end = [&](size_t box) -> size_t {
                    if (const auto it = at.find(box); it != at.end()) return it->second;
                    if (const auto it = away.find(box); it != away.end()) return it->second;
                    if (away.size() >= kMostAway) return ~size_t{0};
                    return away[box] = shown.size() + away.size();
                };
                if (at.contains(w.from) && w.from != b) continue;  // (seen from its other end)
                const size_t from = end(w.from), to = end(w.to);
                if (from == ~size_t{0} || to == ~size_t{0}) {
                    ++left_out;
                    continue;
                }
                if (from == to) continue;
                Joined& j = joined[{from, to}];
                j.dotted &= w.dotted, j.bad |= w.bad;
                if (!w.label.empty() && std::ranges::find(j.labels, w.label) == j.labels.end()) j.labels.push_back(w.label);
            }
        for (const auto& [box, n] : away) {
            text += "    " + id(n) + "(\"" + flow_label(flow_cut(boxes[box].name, 48)) + "\"):::away\n";
            DiagramNode d = boxes[box].node;
            d.diagram = me, d.id = id(n);
            page->nodes.push_back(std::move(d));
        }
        std::string red;
        size_t k = 0;
        for (const auto& [ends, j] : joined) {
            std::string label;
            for (size_t i = 0; i < j.labels.size() && i < 2; ++i) label += (i ? ", " : "") + j.labels[i];
            if (j.labels.size() > 2) label += " +" + std::to_string(j.labels.size() - 2);
            text += "    " + id(ends.first) + (j.dotted ? " -.->" : " -->") + (label.empty() ? " " : "|\"" + flow_label(flow_cut(label, 40)) + "\"| ") + id(ends.second) + "\n";
            if (j.bad) red += (red.empty() ? "" : ",") + std::to_string(k);
            ++k;
        }
        if (!red.empty()) text += "    linkStyle " + red + " stroke:#e5484d\n";
        page->diagrams[me].source = std::move(text);
        if (left_out) page->diagrams[me].about = flow_count(left_out, "line", "lines") + " to other " + many + " elsewhere not drawn";
        for (size_t s = 0; s < shown.size(); ++s)
            if (shown[s].holds.size() > 1) {
                const size_t part = draw(shown[s].name, shown[s].holds, deeper, static_cast<int>(me));
                page->nodes[first_node + s].into = static_cast<int>(part);
            }
        return me;
    }
};

}  // namespace

size_t flow_page(DiagramPage* page, const std::string& name, const std::vector<FlowBox>& boxes, const std::vector<FlowLine>& lines, int chosen, const std::string& many) {
    Pages p{page, boxes, lines, many, chosen, std::vector<std::vector<size_t>>(boxes.size())};
    for (size_t l = 0; l < lines.size(); ++l) {
        p.of[lines[l].from].push_back(l);
        if (lines[l].to != lines[l].from) p.of[lines[l].to].push_back(l);
    }
    std::vector<size_t> all(boxes.size());
    for (size_t b = 0; b < all.size(); ++b) all[b] = b;
    return p.draw(name, all, 0, -1);
}

}  // namespace blit
