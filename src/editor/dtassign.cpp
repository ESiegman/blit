#include "dtassign.hpp"

#include <algorithm>
#include <cctype>
#include <map>

namespace blit {

namespace {

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

// Who has each pin.
std::map<std::string, std::string> users(const DtTree& t, const DtPins& pins) {
    std::map<std::string, std::string> out;
    for (const DtPinUse& u : pins.uses) {
        const std::string who = t.title(u.node);
        out.emplace(u.key, who + (u.signal.empty() || u.signal == who ? "" : " " + u.signal));
    }
    return out;
}

// Whether one of the cells from `at` on is the pin of a GPIO controller (or a connector), and which.
const DtGpioPin* gpio_at(const DtTree& t, const std::vector<DtGpioPin>& gpios, const std::vector<DtCell>& cells, size_t at) {
    if (at + 1 >= cells.size() || !cells[at + 1].ref.empty()) return nullptr;
    const int to = t.target(cells[at]);
    const auto it = std::ranges::find_if(gpios, [&](const DtGpioPin& g) { return g.controller == to && g.number == cells[at + 1].v; });
    return it == gpios.end() ? nullptr : &*it;
}

}  // namespace

DtPinMove dt_pin_move(const DtTree& t, const std::vector<const DtPinRule*>& rules, const DtPins& pins, size_t use) {
    DtPinMove m;
    if (use >= pins.uses.size()) return m.why = "No device takes this pin", m;
    const DtPinUse& u = pins.uses[use];
    m.node = u.node, m.device = t.title(u.node), m.prop = u.by, m.signal = u.signal, m.at = u.mux ? u.taken : u.pin;
    const DtProp* const p = t.nodes[static_cast<size_t>(u.node)].prop(u.by);
    const std::vector<DtCell> cells = p ? p->cells() : std::vector<DtCell>();
    const std::map<std::string, std::string> whose = users(t, pins);
    const auto used = [&](const std::string& key) {
        const auto it = whose.find(key);
        return it == whose.end() ? std::string() : it->second;
    };
    // The cell with the pin.
    size_t at = cells.size();
    std::string signal;
    const std::vector<DtGpioPin> gpios = u.mux ? std::vector<DtGpioPin>() : dt_gpio_pins(t, rules);
    size_t refs = 0, only = 0;
    for (size_t i = 0; i < cells.size() && at == cells.size(); ++i) {
        if (cells[i].ref.empty()) continue;
        ++refs, only = i;
        if (u.mux) {
            if (std::string pin, s; dt_label_pin(cells[i].ref, &pin, &s) && dt_pin_key(pin) == u.key) at = i, signal = s;
        } else if (const DtGpioPin* g = gpio_at(t, gpios, cells, i); g && g->key == u.key) {
            at = i;
        }
    }
    // (A connector's pin, which the connector numbers in its own way: the only one there is.)
    if (!u.mux && at == cells.size() && refs == 1 && u.gpio && !u.by.starts_with("interrupt")) at = only;
    if (at == cells.size()) {
        m.why = u.mux ? u.name + " is written in a group of pins, not in a state of its own: change it at its line" : u.name + " is not written as a GPIO of its own (" + u.by + "): change it at its line";
        return m;
    }
    m.cell = at, m.ref = cells[at].ref;
    for (size_t i = 0; i < at; ++i) m.nth += cells[i].ref == m.ref && cells[i].line == cells[at].line;
    if (u.mux) {
        // (Also those that nothing uses: a chip's file has one for each pin, left out of the tree until one does.)
        std::vector<std::string> labels;
        for (const DtNode& n : t.nodes)
            if (!n.gone || n.left_out) labels.insert(labels.end(), n.labels.begin(), n.labels.end());
        for (const std::string& label : labels)
            if (std::string pin, s; label != m.ref && dt_label_pin(label, &pin, &s) && s == signal && dt_pin_key(pin) != u.key) m.choices.push_back({pin, label, {}, used(dt_pin_key(pin))});
        if (m.choices.empty()) m.why = "The devicetree has no other pin for " + signal;
    } else {
        for (const DtGpioPin& g : gpios)
            if (g.key != u.key) m.choices.push_back({g.name, t.nodes[static_cast<size_t>(g.controller)].labels.front(), std::to_string(g.number), used(g.key), g.number});
        if (m.choices.empty()) m.why = "The devicetree has no other GPIO";
    }
    std::ranges::stable_sort(m.choices, [](const DtPinChoice& a, const DtPinChoice& b) { return dt_name_less(a.pin, b.pin); });
    return m;
}

std::string dt_move_line(std::string_view line, const DtPinMove& m, const DtPinChoice& to) {
    size_t nth = 0;
    const std::string ref = "&" + m.ref;
    for (size_t at = line.find(ref); at != std::string_view::npos; at = line.find(ref, at + 1)) {
        size_t end = at + ref.size();
        if (end < line.size() && word_char(line[end])) continue;  // (a longer name)
        if (nth++ != m.nth) continue;
        std::string out(line.substr(0, at));
        out += "&" + to.ref;
        if (!to.number.empty()) {
            size_t n = end;
            while (n < line.size() && (line[n] == ' ' || line[n] == '\t')) ++n;
            out += line.substr(end, n - end);
            // (Its number: a word, or an expression in ( ).)
            end = n;
            if (end < line.size() && line[end] == '(') {
                int deep = 0;
                do deep += line[end] == '(' ? 1 : line[end] == ')' ? -1 : 0;
                while (++end < line.size() && deep);
                if (deep) return {};
            } else {
                while (end < line.size() && word_char(line[end])) ++end;
            }
            if (end == n) return {};
            out += to.number;
        }
        return out + std::string(line.substr(end));
    }
    return {};
}

std::string dt_move_overlay(const DtTree& t, const DtPinMove& m, const DtPinChoice& to) {
    const DtNode& n = t.nodes[static_cast<size_t>(m.node)];
    const DtProp* const p = n.prop(m.prop);
    if (!p) return {};
    std::vector<DtValue> values = p->values;
    size_t at = 0;
    for (DtValue& v : values)
        for (DtCell& c : v.cells) {
            if (at == m.cell) c.ref = to.ref;
            if (at == m.cell + 1 && !to.number.empty()) c.v = to.value, c.ref.clear(), c.hex = false;
            ++at;
        }
    return "&" + (n.labels.empty() ? "{" + t.path(m.node) + "}" : n.labels.front()) + " {\n\t" + m.prop + " = " + dt_text(values) + ";\n};\n";
}

}  // namespace blit
