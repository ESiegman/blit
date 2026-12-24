#include "signalchain.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <map>
#include <set>

#include "flowpage.hpp"
#include "fwpins.hpp"

namespace blit {

namespace {

constexpr int kDeepest = 6;          // parts in a row
constexpr size_t kMostOnNet = 24;    // pins of one net shown
constexpr size_t kMostSteps = 160;

std::string upper(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return out;
}
std::string letters(const std::string& ref) {
    size_t n = 0;
    while (n < ref.size() && std::isalpha(static_cast<unsigned char>(ref[n]))) ++n;
    return ref.substr(0, n);
}
const KicadPart* part_of(const KicadDesign& d, const std::string& ref) {
    const auto it = std::ranges::find(d.parts, ref, &KicadPart::ref);
    return it == d.parts.end() ? nullptr : &*it;
}
bool can_signal(const KicadNode& k) { return !k.type.starts_with("power") && k.type != "passive" && !k.type.starts_with("no_connect"); }

// How many letters two part names have in common from their start ("xc7a35t...", "XC7A35T-CPG236").
size_t same_start(std::string_view a, std::string_view b) {
    size_t n = 0;
    while (n < a.size() && n < b.size() && a[n] == b[n]) ++n;
    return n;
}

struct PartPin {
    const KicadNode* node = nullptr;
    const KicadNet* net = nullptr;
};
using PinMap = std::map<std::string, std::vector<PartPin>>;  // by part
PinMap pins_by_part(const KicadDesign& d) {
    PinMap out;
    for (const KicadNet& n : d.nets)
        for (const KicadNode& k : n.nodes) out[k.ref].push_back({&k, &n});
    return out;
}

bool is_pin(const KicadNode& k, const ChainSource& s, const ChainSignal& g) {
    return std::ranges::any_of(g.pins, [&](const std::string& p) { return s.by_number ? k.pin == p : fw_pin_is(k.name, p); });
}

// The pin a signal passing a part comes out at (null: it ends there): the other
// of two, or a resistor pack's ("R1.1" and "R1.2", "A1" and "B1" have no rule).
const PartPin* through(const std::vector<PartPin>& pins, const KicadNode& in) {
    if (pins.size() == 2) return pins[0].node == &in ? &pins[1] : &pins[0];
    const size_t dot = in.name.rfind('.');
    if (dot == std::string::npos || dot == 0) return nullptr;
    const PartPin* other = nullptr;
    for (const PartPin& p : pins)
        if (p.node != &in && p.node->name.size() > dot && p.node->name.compare(0, dot + 1, in.name, 0, dot + 1) == 0) {
            if (other) return nullptr;
            other = &p;
        }
    return other;
}

std::string short_net(const std::string& n) { return n.starts_with("unconnected-") ? "not connected" : n; }

struct Walk {
    const ChainBoard& b;
    const PinMap pins;
    SignalChain out;
    std::map<const KicadNet*, size_t> net_step;
    std::map<const KicadNode*, size_t> pin_step;
    std::map<std::string, size_t> part_step;
    std::set<std::string> said;

    explicit Walk(const ChainBoard& of) : b(of), pins(pins_by_part(*of.design)) {}

    void note(const std::string& s) {
        if (said.insert(s).second) out.notes.push_back(s);
    }
    size_t add(ChainStep s) {
        out.steps.push_back(std::move(s));
        return out.steps.size() - 1;
    }
    void link(size_t from, size_t to, std::string label = {}) {
        for (const ChainLink& l : out.links)
            if ((l.from == from && l.to == to) || (l.from == to && l.to == from)) return;
        out.links.push_back({from, to, std::move(label)});
    }

    size_t signal(size_t source, size_t at) {
        const ChainSource& s = b.sources[source];
        const ChainSignal& g = s.signals[at];
        ChainStep t;
        t.kind = ChainStep::kSignal, t.name = g.name, t.file = g.file, t.line = g.line;
        t.what = s.name + (g.detail.empty() ? "" : ", " + g.detail);
        if (t.file.empty()) t.file = g.set_file, t.line = g.set_line;
        return add(std::move(t));
    }

    // A pin of a chip or of a connector, as a step; the signals on it before
    // it where it is the way in (`start`), else after it.
    size_t pin(const KicadNode& k, bool start) {
        if (const auto it = pin_step.find(&k); it != pin_step.end()) return it->second;
        const KicadPart* p = part_of(*b.design, k.ref);
        const bool connector = chain_connector(*b.design, k.ref);
        ChainStep t;
        t.kind = connector ? ChainStep::kConnector : ChainStep::kPin;
        t.name = k.ref + " pin " + k.pin;
        t.what = k.name.empty() || k.name == "~" || k.name.starts_with("Pin_") ? std::string() : k.name;
        if (p && !p->value.empty()) t.what += (t.what.empty() ? "" : ", ") + p->value;
        t.pick = {{}, k.ref, k.pin};
        std::vector<size_t> on;
        auto signals = [&] {
            for (size_t s = 0; s < b.sources.size(); ++s)
                for (size_t g = 0; g < b.sources[s].signals.size() && b.chips[s].ref == k.ref; ++g)
                    if (is_pin(k, b.sources[s], b.sources[s].signals[g])) on.push_back(signal(s, g));
        };
        if (start) signals();
        const size_t me = add(std::move(t));
        pin_step.emplace(&k, me);
        if (!start) signals();
        for (const size_t s : on) start ? link(s, me) : link(me, s);
        return me;
    }

    // The layout, asked whether it has this net's pins together.
    std::string layout(const KicadNet& n) {
        if (!b.layout || kicad_unconnected(n)) return {};
        std::string on;
        const KicadNode* first = nullptr;
        for (const KicadNode& k : n.nodes) {
            bool there = false;
            const std::string net = b.layout->net_at(k.ref, k.pin, &there);
            if (!b.layout->part(k.ref)) {
                note(k.ref + " is not on the layout yet: update the board from the schematic");
            } else if (!there) {
                note(k.ref + " has no pad " + k.pin + " on the layout: its footprint does not match its symbol");
            } else if (net.empty()) {
                note(k.ref + " pad " + k.pin + " is on no net on the layout, on " + n.name + " in the schematic: update the board from the schematic");
            } else if (!first) {
                first = &k, on = net;
            } else if (net != on) {
                note(k.ref + " pad " + k.pin + " and " + first->ref + " pad " + first->pin + " are one net in the schematic (" + n.name + "), two on the layout (" + net + ", " + on + "): update the board from the schematic");
            }
        }
        const KicadCopper* c = on.empty() ? nullptr : b.layout->net(on);
        return c ? kicad_copper_words(*c) : std::string();
    }

    // A net, and all it goes to from there.
    size_t net(const KicadNet& n, int deep) {
        if (const auto it = net_step.find(&n); it != net_step.end()) return it->second;
        ChainStep t;
        t.kind = ChainStep::kNet, t.name = short_net(n.name), t.pick.net = n.name;
        t.power = chain_power(n);
        t.what = t.power ? flow_count(n.nodes.size(), "pin", "pins") : layout(n);
        const bool power = t.power;
        const size_t me = add(std::move(t));
        net_step.emplace(&n, me);
        out.nets.push_back(n.name);
        if (power) return me;  // (all the board is on it)
        size_t shown = 0;
        for (const KicadNode& k : n.nodes) {
            if (pin_step.contains(&k)) {
                link(pin_step.at(&k), me);
                continue;
            }
            if (++shown > kMostOnNet || out.steps.size() > kMostSteps) {
                note(n.name + " goes to " + flow_count(n.nodes.size(), "pin", "pins") + ": the first ones are shown");
                break;
            }
            const std::vector<PartPin>& of = pins.at(k.ref);
            const bool connector = chain_connector(*b.design, k.ref);
            const PartPin* on = connector ? nullptr : through(of, k);
            if (!on) {
                link(me, pin(k, false));
                continue;
            }
            // Through it, once.
            const std::string key = k.ref + (of.size() > 2 ? "." + k.name.substr(0, k.name.rfind('.')) : "");
            if (const auto it = part_step.find(key); it != part_step.end()) {
                link(it->second, me, "pin " + k.pin);
                continue;
            }
            const KicadPart* p = part_of(*b.design, k.ref);
            ChainStep s;
            s.kind = ChainStep::kPart, s.name = k.ref, s.what = p ? p->value : std::string(), s.pick.part = k.ref;
            const size_t at = add(std::move(s));
            part_step.emplace(key, at);
            link(me, at, "pin " + k.pin);
            if (deep >= kDeepest) {
                note(k.ref + " goes on from here");
                continue;
            }
            const size_t next = net(*on->net, deep + 1);
            link(at, next, "pin " + on->node->pin);
        }
        return me;
    }
};

}  // namespace

bool chain_connector(const KicadDesign& d, const std::string& ref) {
    static const std::set<std::string> kRefs{"J", "P", "CN", "CON", "X", "TP", "JP", "H"};
    const KicadPart* p = part_of(d, ref);
    if (p && (p->lib.starts_with("Connector") || p->footprint.starts_with("Connector") || p->lib.starts_with("TestPoint") || p->footprint.starts_with("TestPoint"))) return true;
    const std::string l = letters(ref);
    // (X is a crystal's too, JP a jumper's, which a signal goes through.)
    if (l == "JP") return false;
    if (l == "X" && p && (upper(p->lib).find("CRYSTAL") != std::string::npos || upper(p->footprint).find("CRYSTAL") != std::string::npos)) return false;
    return kRefs.contains(l);
}

bool chain_power(const KicadNet& n) {
    const std::string name = upper(n.name.substr(n.name.rfind('/') == std::string::npos ? 0 : n.name.rfind('/') + 1));
    if (name == "GND" || name.starts_with("GND") || name.ends_with("GND") || name == "VSS" || name == "VDD" || name == "VCC" || name == "VBUS" || name == "VBAT") return true;
    if (name.size() > 1 && (name[0] == '+' || name[0] == '-') && std::isdigit(static_cast<unsigned char>(name[1]))) return true;
    return std::ranges::any_of(n.nodes, [](const KicadNode& k) { return k.type == "power_in" || k.type == "power_out"; });
}

const KicadNode* chain_pin(const KicadDesign& d, const ChainChip& chip, const ChainSource& s, const ChainSignal& g, const KicadNet** net) {
    if (chip.ref.empty() || g.pins.empty()) return nullptr;
    for (const KicadNet& n : d.nets)
        for (const KicadNode& k : n.nodes)
            if (k.ref == chip.ref && is_pin(k, s, g)) return *net = &n, &k;
    return nullptr;
}

ChainChip chain_chip(const KicadDesign& d, const ChainSource& s, const std::vector<std::string>& taken) {
    ChainChip best;
    std::vector<const ChainSignal*> set;
    for (const ChainSignal& g : s.signals)
        if (!g.pins.empty()) set.push_back(&g);
    best.asked = set.size();
    if (set.empty()) return best.why = "no signal of " + s.name + " has a pin set", best;
    double top = 0;
    std::string rival;
    const std::string wanted = upper(s.part);
    for (const auto& [ref, pins] : pins_by_part(d)) {
        if (chain_connector(d, ref) || pins.size() < 3) continue;
        double score = 0;
        size_t found = 0;
        for (const ChainSignal* g : set)
            for (const PartPin& p : pins) {
                if (!is_pin(*p.node, s, *g)) continue;
                ++found;
                score += can_signal(*p.node) ? 4 : p.node->type.starts_with("power") ? 0 : 1;
                // (The net has the signal's name: two of the same chip are told apart by it.)
                std::string bare = g->name.substr(0, g->name.find('['));
                if (!bare.empty() && upper(p.net->name).find(upper(bare)) != std::string::npos) score += 1;
                break;
            }
        if (!found) continue;
        const KicadPart* p = part_of(d, ref);
        size_t same = 0;
        if (p && !wanted.empty())
            for (const std::string& words : {p->value, p->lib.substr(p->lib.find(':') == std::string::npos ? 0 : p->lib.find(':') + 1)}) same = std::max(same, same_start(wanted, upper(words)));
        // (The part the project is for counts most: its family, and more.)
        if (same >= 5) score += 1000 * static_cast<double>(same);
        if (std::ranges::find(taken, ref) != taken.end()) score /= 4;
        if (score > top) top = score, best.ref = ref, best.found = found, rival.clear();
        else if (score == top) rival = ref;
    }
    if (best.ref.empty() || top <= 0) {
        best.ref.clear();
        best.why = "no chip on the board has " + s.name + "'s pins (" + set.front()->pins.front() + (set.size() > 1 ? ", " + set[1]->pins.front() : "") + (set.size() > 2 ? ", ..." : "") + ")";
    } else if (!rival.empty()) {
        best.why = rival + " has " + s.name + "'s pins as well as " + best.ref;
    }
    return best;
}

ChainBoard chain_board(const KicadDesign& d, const KicadBoard* layout, std::vector<ChainSource> sources) {
    ChainBoard b;
    b.design = &d, b.layout = layout, b.sources = std::move(sources);
    // (Pins said by name are one chip's; a package's numbers may fit many: those last, another chip's before one taken.)
    std::vector<std::string> taken;
    b.chips.resize(b.sources.size());
    for (const bool by_number : {false, true})
        for (size_t i = 0; i < b.sources.size(); ++i) {
            if (b.sources[i].by_number != by_number) continue;
            b.chips[i] = chain_chip(d, b.sources[i], taken);
            if (!b.chips[i].ref.empty()) taken.push_back(b.chips[i].ref);
        }
    return b;
}

SignalChain chain_signals(const ChainBoard& b, size_t source, const std::vector<size_t>& signals) {
    Walk w(b);
    const ChainSource& s = b.sources[source];
    const ChainChip& chip = b.chips[source];
    if (!chip.why.empty()) w.note(chip.why);
    for (const size_t i : signals) {
        const ChainSignal& g = s.signals[i];
        if (w.out.name.empty()) w.out.name = signals.size() > 1 ? g.name.substr(0, g.name.find('[')) : g.name;
        const KicadNet* n = nullptr;
        const KicadNode* k = chain_pin(*b.design, chip, s, g, &n);
        if (!k) {
            (void)w.signal(source, i);
            if (g.pins.empty()) w.note(g.name + " has no pin set");
            else if (!chip.ref.empty()) w.note(chip.ref + " has no pin " + g.pins.front() + ", which " + g.name + " is on");
            continue;
        }
        const size_t p = w.pin(*k, true);
        if (kicad_unconnected(*n)) {
            w.note(chip.ref + " pin " + k->pin + ", " + g.name + "'s, is connected to nothing on the board");
            continue;
        }
        w.link(p, w.net(*n, 0));
    }
    return std::move(w.out);
}

SignalChain chain_net(const ChainBoard& b, const std::string& net) {
    Walk w(b);
    w.out.name = net;
    const KicadNet* n = kicad_net_named(*b.design, net);
    if (!n) return w.out.why = "No net " + net + " in the schematic", std::move(w.out);
    // The chips the sources are for first, as where it starts.
    const auto start = std::ranges::find_if(n->nodes, [&](const KicadNode& k) { return std::ranges::any_of(b.chips, [&](const ChainChip& c) { return c.ref == k.ref; }); });
    if (start != n->nodes.end() && !chain_power(*n)) {
        const size_t p = w.pin(*start, true);
        w.link(p, w.net(*n, 0));
    } else {
        (void)w.net(*n, 0);
    }
    return std::move(w.out);
}

std::vector<std::pair<size_t, size_t>> chain_on_net(const ChainBoard& b, const KicadNet& net) {
    std::vector<std::pair<size_t, size_t>> out;
    for (size_t s = 0; s < b.sources.size(); ++s)
        for (const KicadNode& k : net.nodes) {
            if (k.ref != b.chips[s].ref) continue;
            for (size_t g = 0; g < b.sources[s].signals.size(); ++g)
                if (is_pin(k, b.sources[s], b.sources[s].signals[g])) out.emplace_back(s, g);
        }
    return out;
}

DiagramPage chain_page(const SignalChain& c, const std::string& board, const std::string& root) {
    DiagramPage page;
    page.title = "Signal: " + c.name;
    page.heading = c.name + " on " + board;
    static constexpr const char* kKinds[] = {"Signal", "Pin", "Net", "Through", "Connector"};
    std::vector<FlowBox> boxes;
    std::vector<FlowLine> lines;
    page.details = "# " + flow_cell(c.name) + " on " + flow_cell(board) + "\n\n";
    if (!c.notes.empty()) {
        for (const std::string& n : c.notes) page.details += "- " + flow_cell(n) + "\n";
        page.details += "\n";
    }
    page.details += "| Step | | |\n|---|---|---|\n";
    for (const ChainStep& s : c.steps) {
        FlowBox x;
        x.look = s.kind == ChainStep::kNet ? FlowBox::kRound : s.kind == ChainStep::kSignal ? FlowBox::kFile : FlowBox::kPlain;
        x.name = s.name, x.what = flow_cut(s.what, 40);
        x.node.about = std::string(kKinds[s.kind]) + " " + s.name + (s.what.empty() ? "" : ": " + s.what);
        x.node.file = s.file, x.node.line = s.line;
        std::string where = flow_cell(s.what);
        if (!s.file.empty()) {
            const std::string shown = s.file.starts_with(root + "/") ? s.file.substr(root.size() + 1) : s.file;
            where += (where.empty() ? "" : ", ") + flow_link(shown, s.file, s.line);
        }
        page.details += std::string("| ") + kKinds[s.kind] + " | " + flow_cell(s.name) + " | " + where + " |\n";
        boxes.push_back(std::move(x));
    }
    for (const ChainLink& l : c.links) lines.push_back({l.from, l.to, l.label, false, false});
    // (What does not agree is outlined where it names a step.)
    for (const std::string& n : c.notes)
        for (size_t i = 0; i < boxes.size(); ++i)
            if (c.steps[i].kind != ChainStep::kPart && n.starts_with(c.steps[i].name + " ")) boxes[i].mark = FlowBox::kWarn;
    const size_t first = flow_page(&page, c.name, boxes, lines, -1, "steps");
    if (first < page.diagrams.size() && !c.notes.empty()) {
        page.diagrams[first].about = c.notes.front();
        if (c.notes.size() > 1) page.diagrams[first].about += " (and " + std::to_string(c.notes.size() - 1) + " more: t)";
    }
    return page;
}

}  // namespace blit
