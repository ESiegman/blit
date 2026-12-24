#include "dtschematic.hpp"

#include <algorithm>
#include <set>

#include "fwpins.hpp"
#include "signalchain.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

bool named(const KicadNet& n) { return !n.name.empty() && !n.name.starts_with("Net-(") && !kicad_unconnected(n); }

// The unit a signal is of, and its number: "USART", "2" of USART2_TX.
std::pair<std::string, std::string> unit_of(const std::vector<std::string>& words) {
    for (const std::string& w : words) {
        size_t n = w.size();
        while (n && w[n - 1] >= '0' && w[n - 1] <= '9') --n;
        if (n >= 3 && n < w.size() && dt_pin_role(w).empty()) return {w.substr(0, n), w.substr(n)};
    }
    return {};
}

// A supply's net, not one a pin feeds something small with (whose own pin is a power input).
bool supply(KicadNet n) {
    std::erase_if(n.nodes, [](const KicadNode& k) { return k.type == "power_in"; });
    return chain_power(n);
}

DtWire wire_of(const KicadNet& n, const KicadNode& pin, const std::string& chip) {
    DtWire w;
    w.number = pin.pin;
    if (named(n)) w.net = n.name;
    for (const KicadNode& o : n.nodes)
        if (o.ref != chip) w.to.push_back(o.ref + " pin " + o.pin + (o.name.empty() || o.name == "~" || o.name.starts_with("Pin_") || o.name == o.pin ? "" : " (" + o.name + ")"));
    return w;
}

}  // namespace

std::string dt_net_against(const std::string& signal, const std::string& net, int* severity) {
    const std::vector<std::string> s = dt_words(signal), n = dt_words(net.substr(net.rfind('/') == std::string::npos ? 0 : net.rfind('/') + 1));
    std::set<std::string_view> want, have;
    for (const std::string& w : s)
        if (const std::string_view r = dt_pin_role(w); !r.empty()) want.insert(r);
    for (const std::string& w : n)
        if (const std::string_view r = dt_pin_role(w); !r.empty()) have.insert(r);
    *severity = 0;
    if (!want.empty() && !have.empty() && std::ranges::none_of(want, [&](std::string_view r) { return have.contains(r); })) {
        const std::string a(*want.begin()), b(*have.begin());
        const auto both = [&](std::string_view x, std::string_view y) { return (a == x && b == y) || (a == y && b == x); };
        if (both("TX", "RX") || both("RTS", "CTS")) return *severity = 3, "named from the other end, or crossed?";
        *severity = 2;
        if (both("SDA", "SCL") || both("MOSI", "MISO")) return a + " and " + b + " crossed?";
        return "it is " + b + " there, " + a + " here";
    }
    const auto here = unit_of(s), there = unit_of(n);
    if (!here.first.empty() && here.first == there.first && here.second != there.second && (want.empty() == have.empty())) return *severity = 2, "it is " + there.first + there.second + "'s there, " + here.first + here.second + "'s here";
    return {};
}

DtBoard dt_board(const DtTree& t, const DtPins& pins, const KicadDesign& d) {
    DtBoard b;
    b.uses.resize(pins.uses.size());
    ChainSource s;
    s.name = "the devicetree";
    for (const DtNode& n : t.nodes)  // (the chip, as the tree's own root or its soc says it)
        if (const DtProp* const c = n.prop("compatible"); c && (n.name.empty() || n.name == "soc"))
            for (const std::string& v : c->strings())
                if (const size_t comma = v.find(','); s.part.empty() && n.name == "soc" && comma != std::string::npos) s.part = v.substr(comma + 1);
    for (const DtPinUse& u : pins.uses) {
        ChainSignal g;
        g.name = u.signal.empty() ? t.title(u.node) : u.signal;
        // (An expander's pin is not the chip's.)
        if (!u.name.contains(' ')) g.pins = dt_pin_spellings(u.key, u.name);
        // (A pad's name with its function after it, "UART2_RXD_UART2_DCE_RX": the symbol may have the pad's alone.)
        if (u.key.starts_with('/') && !g.pins.empty())
            for (size_t cut = u.name.rfind('_'); cut != std::string::npos && cut && u.name.substr(0, cut).contains('_'); cut = u.name.rfind('_', cut - 1)) g.pins.push_back(u.name.substr(0, cut));
        s.signals.push_back(std::move(g));
    }
    const ChainChip chip = chain_chip(d, s);
    if (chip.ref.empty()) return b.why = chip.why, b;
    b.ref = chip.ref;
    for (const KicadPart& p : d.parts)
        if (p.ref == b.ref) b.value = p.value;
    std::set<std::string> used;
    for (size_t i = 0; i < pins.uses.size(); ++i) {
        const DtPinUse& u = pins.uses[i];
        DtWire& w = b.uses[i];
        if (s.signals[i].pins.empty()) continue;
        const KicadNet* net = nullptr;
        const KicadNode* const pin = chain_pin(d, chip, s, s.signals[i], &net);
        if (!pin || !net) {
            w.severity = 3, w.note = "no pin of " + b.ref + "'s symbol has this name";
            continue;
        }
        used.insert(pin->pin);
        w = wire_of(*net, *pin, b.ref);
        if (kicad_unconnected(*net) || (w.to.empty() && w.net.empty())) {
            w.severity = 2, w.note = "connected to nothing in the schematic";
        } else if (supply(*net)) {
            w.severity = 2, w.note = "tied to " + net->name + " in the schematic";
        } else if (!w.net.empty()) {
            w.note = dt_net_against(u.signal, w.net, &w.severity);
        }
    }
    for (const KicadNet& n : d.nets) {
        if (kicad_unconnected(n) || supply(n)) continue;
        for (const KicadNode& k : n.nodes) {
            if (k.ref != b.ref || used.contains(k.pin) || k.type.starts_with("power") || k.type == "passive") continue;
            DtWire w = wire_of(n, k, b.ref);
            if (w.to.empty()) continue;
            b.free.push_back({k.name.empty() ? k.pin : k.name, std::move(w)});
        }
    }
    std::ranges::stable_sort(b.free, [](const DtBoard::Free& x, const DtBoard::Free& y) { return dt_name_less(x.pin, y.pin); });
    return b;
}

}  // namespace blit
