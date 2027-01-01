#include "dtpins.hpp"

#include <algorithm>
#include <cctype>
#include <map>
#include <set>

#include "strutil.hpp"

namespace blit {

namespace {

bool digit(char c) { return c >= '0' && c <= '9'; }
bool alpha(char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0; }
bool word_char(char c) { return alpha(c) || digit(c) || c == '_'; }
char up(char c) { return static_cast<char>(std::toupper(static_cast<unsigned char>(c))); }
bool number(std::string_view s) { return !s.empty() && std::ranges::all_of(s, digit); }
std::string bare(std::string_view n) {  // (without its zeros in front)
    while (n.size() > 1 && n.front() == '0') n.remove_prefix(1);
    return std::string(n);
}

// A pin's name in one word: "PA9", "PTB16", "PA9A" (a SAM's, with the
// function's letter), "GPIO21", "IO4", "P22"; "" for a word that is none.
std::string pin_word(std::string_view w) {
    for (const std::string_view p : {"GPIO", "IO", "GP"})
        if (w.starts_with(p) && number(w.substr(p.size())) && w.size() - p.size() <= 3) return std::string(w);
    if (w.size() < 2 || w[0] != 'P') return {};
    if (number(w.substr(1)) && w.size() <= 4) return std::string(w);
    std::string_view r = w.substr(w[1] == 'T' && w.size() > 3 && alpha(w[2]) ? 2 : 1);
    if (r.size() < 2 || !alpha(r[0])) return {};
    r.remove_prefix(1);
    size_t n = 0;
    while (n < r.size() && digit(r[n])) ++n;
    if (!n || n > 2 || r.size() - n > 1) return {};
    return std::string(w.substr(0, w.size() - (r.size() - n)));
}
// The pin a macro or a label names ("UART0_TX_PTA1", "p5_1_scb5_uart_tx"), and the words without it.
std::string pin_in(const std::vector<std::string>& words, std::vector<std::string>* rest) {
    std::string pin;
    for (size_t i = 0; i < words.size(); ++i) {
        if (const std::string p = pin.empty() ? pin_word(words[i]) : std::string(); !p.empty()) {
            pin = p;
            // (P0_6: a port and a pin.)
            if (p[0] == 'P' && number(std::string_view(p).substr(1)) && i + 1 < words.size() && number(words[i + 1])) pin += "." + words[++i];
            continue;
        }
        rest->push_back(words[i]);
    }
    return pin;
}

// ---- what the sources call it

// A pin as a source has it: a macro, one with arguments, or a reference.
struct Item {
    std::string name;               // "NRF_PSEL", "UART0_TX_GPIO1", "iomuxc_gpio_ad_b0_12_lpuart1_tx"
    std::vector<std::string> args;  // the names among its arguments
};
// Those on a line, each where a value could be.
std::vector<Item> items_on(std::string_view line, std::string* comment) {
    std::vector<Item> out;
    int deep = 0;
    for (size_t i = 0; i < line.size();) {
        const char c = line[i];
        if (c == '/' && i + 1 < line.size() && (line[i + 1] == '*' || line[i + 1] == '/')) {
            const size_t e = line[i + 1] == '*' ? line.find("*/", i + 2) : std::string_view::npos;
            *comment = std::string(str_trim(line.substr(i + 2, e == std::string_view::npos ? e : e - i - 2)));
            if (e == std::string_view::npos) break;
            i = e + 2;
        } else if (c == '"') {
            const size_t e = line.find('"', i + 1);
            if (e == std::string_view::npos) break;
            i = e + 1;
        } else if (c == '=') {
            out.clear(), ++i;  // (what was before it was the property)
        } else if (alpha(c) || c == '_') {
            size_t e = i;
            while (e < line.size() && word_char(line[e])) ++e;
            const std::string w(line.substr(i, e - i));
            if (!deep) out.push_back({w, {}});
            else if (!out.empty()) out.back().args.push_back(w);
            i = e;
        } else if (digit(c)) {
            while (i < line.size() && word_char(line[i])) ++i;
        } else {
            deep += c == '(' ? 1 : c == ')' && deep ? -1 : 0;
            ++i;
        }
    }
    return out;
}

bool has_role(const std::vector<std::string>& words) {
    return std::ranges::any_of(words, [](const std::string& w) { return !dt_pin_role(w).empty(); });
}
std::string joined(const std::vector<std::string>& words) {
    std::string out;
    for (const std::string& w : words) out += (out.empty() ? "" : "_") + w;
    return out;
}
// The signal a name says, "" where it says none.
std::string signal_in(std::string_view name, bool pins_too = false) {
    std::vector<std::string> rest = dt_words(name);
    if (std::vector<std::string> others; !pins_too && !pin_in(rest, &others).empty()) rest = std::move(others);
    std::erase_if(rest, [](const std::string& w) { return w == "PINMUX" || w == "FUNC" || w == "PIN" || w == "PAD" || w == "MUX" || w == "DEFAULT" || w == "GRP" || w == "PINS" || w == "PINCTRL"; });
    const bool numbered = rest.size() > 1 && std::ranges::any_of(rest, [](const std::string& w) { return digit(w.back()) && !number(w); });
    return has_role(rest) || numbered ? joined(rest) : std::string();
}
// "..._GPIO2_IO10": a pad used as a GPIO.
bool ends_as_gpio(std::string_view name) {
    const std::vector<std::string> w = dt_words(name);
    if (w.size() < 2 || !w[w.size() - 2].starts_with("GPIO")) return false;
    const std::string_view n = w.back();
    return number(n.starts_with("IO") ? n.substr(2) : n);
}
// "I2C1_SCL_I2C1_SCL" (a pad with its function, which is the same): once.
std::string once(const std::string& name) {
    const std::vector<std::string> w = dt_words(name);
    if (w.empty() || w.size() % 2) return name;
    const auto same = [](const std::string& a, const std::string& b) { return !dt_name_less(a, b) && !dt_name_less(b, a); };
    for (size_t i = 0; i < w.size() / 2; ++i)
        if (!same(w[i], w[i + w.size() / 2])) return name;
    return joined({w.begin(), w.begin() + static_cast<i64>(w.size() / 2)});
}

// ---- the expressions

class PinScope : public ChipScope {
public:
    PinScope(const DtTree& t, const DtPinRule& r, std::vector<int> of) : t_(t), r_(r), of_(std::move(of)) {}
    std::vector<u64> cells;
    std::optional<u64> n, bank;
    ChipValue name(std::string_view w) override {
        if (w == "n" && n) return {*n};
        if (w == "bank" && bank) return {*bank};
        if (w.size() > 1 && w[0] == 'c' && number(w.substr(1)) && w.size() < 4) {
            const size_t i = static_cast<size_t>(std::atoi(std::string(w.substr(1)).c_str()));
            return i < cells.size() ? ChipValue{cells[i]} : ChipValue{0, ChipValue::kFailed};
        }
        std::string_view prop = w;
        for (const auto& [as, is] : r_.with)
            if (as == w) prop = is;
        for (const int node : of_)
            if (node >= 0)
                if (const DtProp* p = t_.nodes[static_cast<size_t>(node)].prop(prop); p && !p->cells().empty()) return {p->cells().front().v};
        return {0, ChipValue::kFailed};
    }
    ChipValue word(u64) override { return {0, ChipValue::kFailed}; }
    ChipValue core(const std::string&) override { return {0, ChipValue::kFailed}; }
    bool has_register(u64) override { return false; }

private:
    const DtTree& t_;
    const DtPinRule& r_;
    std::vector<int> of_;  // (the nodes a property is looked for in)
};

std::string said(const DtPinName& name, PinScope& scope) {
    std::string out;
    for (const DtPinName::Part& p : name.parts) {
        out += p.text;
        if (p.value.empty()) continue;
        const ChipValue v = p.value.eval(scope);
        if (!v.known()) return {};
        if (p.letter) {
            if (v.v > 25) return {};
            out += static_cast<char>('A' + v.v);
        } else {
            out += std::to_string(v.v);
        }
    }
    return out;
}

// The letter or number a GPIO controller's label ends with, where the label
// is no more than that ("gpioa", "gpio2", "pioC", "ioport4").
std::optional<u64> bank_of(const DtNode& n, bool* letter) {
    for (const std::string& l : n.labels) {
        std::string_view s = l;
        for (const std::string_view p : {"gpio", "pio", "ioport", "port"})
            if (s.starts_with(p)) {
                s.remove_prefix(p.size());
                break;
            }
        if (s.starts_with('_')) s.remove_prefix(1);
        if (s.size() == l.size()) continue;
        if (s.size() == 1 && alpha(s[0])) return *letter = true, static_cast<u64>(up(s[0]) - 'A');
        if (number(s) && s.size() < 3) return *letter = false, static_cast<u64>(std::atoi(std::string(s).c_str()));
    }
    return std::nullopt;
}

class PinReader {
public:
    PinReader(const DtTree& t, const std::vector<const DtPinRule*>& rules, const std::function<const std::vector<std::string>*(int)>& lines) : t_(t), rules_(rules), lines_(lines) {}

    DtPins read() {
        for (size_t i = 0; i < t_.nodes.size(); ++i) {
            const int n = static_cast<int>(i);
            if (t_.nodes[i].gone || !t_.on(n) || !reached(n)) continue;
            muxed(n);
            taken(n);
        }
        named();
        std::ranges::stable_sort(out_.uses, [](const DtPinUse& a, const DtPinUse& b) { return a.key != b.key ? dt_name_less(a.name, b.name) || (!dt_name_less(b.name, a.name) && a.key < b.key) : false; });
        clashes();
        return std::move(out_);
    }

    std::vector<DtGpioPin> gpios() const {
        std::vector<DtGpioPin> out;
        for (size_t i = 0; i < t_.nodes.size(); ++i) {
            const int n = static_cast<int>(i);
            if (t_.nodes[i].gone || t_.nodes[i].labels.empty() || !t_.nodes[i].prop("gpio-controller") || !reached(n)) continue;
            // (One with no "ngpios" has up to 32: those named as the next port's are not its own.)
            const auto port = [](const std::string& name) { return name.substr(0, name.find_last_not_of("0123456789") + 1); };
            std::string first;
            const u32 count = static_cast<u32>(std::min<u64>(t_.number(n, "ngpios", 32), 256));
            for (u32 k = 0; k < count; ++k) {
                DtPinUse u;
                gpio_named(&u, Line{n, {k, 0}});
                if (u.name.empty() || u.key.contains('#')) break;  // (an expander's, which is not the chip's)
                if (!k) first = port(u.name);
                if (port(u.name) != first) break;
                out.push_back({u.key, u.name, n, k});
            }
        }
        return out;
    }

private:
    const DtNode& node(int n) const { return t_.nodes[static_cast<size_t>(n)]; }
    bool reached(int n) const {
        for (; n > 0; n = node(n).parent)
            if (node(n).gone || std::ranges::find(node(node(n).parent).children, n) == node(node(n).parent).children.end()) return false;
        return true;
    }
    const DtPinRule* rule_of(int controller) const {
        for (const DtPinRule* r : rules_)
            for (const std::string& c : r->controllers)
                if (t_.is(controller, c)) return r;
        return nullptr;
    }
    DtPlace turned_on(int n) const {
        const DtProp* const p = t_.status(n);
        return p ? p->at : DtPlace{};
    }
    static DtPlace at_line(DtPlace p, u32 line) {
        if (line) p.line = line;
        return p;
    }
    void unread(const std::string& what) {
        if (out_.unread.size() < 100 && std::ranges::find(out_.unread, what) == out_.unread.end()) out_.unread.push_back(what);
    }

    // ---- pinctrl

    struct State {
        int device = 0;
        std::string by, name;
        DtPlace taken;
        std::string label;  // the state's own name
    };

    void muxed(int n) {
        const DtNode& d = node(n);
        const DtProp* const names = d.prop("pinctrl-names");
        const std::vector<std::string> said = names ? names->strings() : std::vector<std::string>();
        for (const DtProp& p : d.props) {
            if (p.gone || !p.name.starts_with("pinctrl-") || !number(std::string_view(p.name).substr(8))) continue;
            const size_t which = static_cast<size_t>(std::atoi(p.name.c_str() + 8));
            for (const DtCell& c : p.cells()) {
                const int s = t_.target(c);
                if (s < 0) continue;
                // The pin controller: the nearest above it with a rule, else with a name.
                int controller = -1;
                const DtPinRule* rule = nullptr;
                for (int up = node(s).parent; up > 0 && !rule; up = node(up).parent) {
                    if (!node(up).prop("compatible")) continue;
                    if (controller < 0) controller = up;
                    if ((rule = rule_of(up))) controller = up;
                }
                found_ = false;
                State st{n, p.name, which < said.size() ? said[which] : std::string(), at_line(p.at, c.line), t_.title(s)};
                bool pins = false;
                group(s, controller, rule, st, 0, &pins);
                if (!found_ && !rule) by_label(s, st);
                if ((pins || !rule) && !found_) unread(t_.title(n) + "'s " + t_.title(s) + (controller >= 0 ? " (" + node(controller).prop("compatible")->string() + ")" : ""));
            }
        }
    }

    // A state's pins: its own, and those of the groups in it.
    void group(int g, int controller, const DtPinRule* rule, const State& st, int deep, bool* pins) {
        if (deep > 4) return;
        const DtNode& n = node(g);
        for (const DtProp& p : n.props) {
            if (p.gone) continue;
            const DtPinRule::Read* read = nullptr;
            if (rule)
                for (const DtPinRule::Read& r : rule->reads)
                    if (r.property == p.name) read = &r;
            const std::string_view end = p.name;
            const bool likely = end == "pins" || end == "pin" || end == "psels" || end == "mux" || end.ends_with("pinmux") || end.ends_with(",pins");
            if (read || likely) *pins = true;
            if (read) by_rule(p, g, controller, *rule, *read, st);
            else if (likely && !p.strings().empty()) by_name(p, g, controller, rule, st);
            else if (likely) by_words(p, g, st);
        }
        for (const int c : n.children)
            if (!node(c).gone) group(c, controller, rule, st, deep + 1, pins);
    }

    DtPinUse use_of(const State& st, const DtProp& p, u32 line) const {
        DtPinUse u;
        u.node = st.device, u.by = st.by, u.state = st.name, u.mux = true;
        u.pin = at_line(p.at, line), u.taken = st.taken, u.on = turned_on(st.device);
        return u;
    }
    void add(DtPinUse u) {
        found_ = true;
        // (A pin set again by a second state of the same device, or by a second group of it, is one use.)
        for (const DtPinUse& had : out_.uses)
            if (had.key == u.key && had.node == u.node && had.mux == u.mux && (u.mux || had.by == u.by)) return;
        out_.uses.push_back(std::move(u));
    }

    // What the source calls the pin that starts at this cell, the `nth` to start on its line.
    std::optional<Item> item(const DtProp& p, u32 line, size_t nth, std::string* comment) const {
        const std::vector<std::string>* const l = lines_ && p.at.there() ? lines_(p.at.file) : nullptr;
        if (!l || !line || line > l->size()) return std::nullopt;
        std::vector<Item> on = items_on((*l)[line - 1], comment);
        if (nth >= on.size()) return std::nullopt;
        return std::move(on[nth]);
    }
    // What the pin is for: the macro's words, those of its arguments, the
    // comment beside it, the pinctrl state's or the group's name.
    std::string signal(const std::optional<Item>& it, const std::string& comment, int g, const State& st) const {
        if (it) {
            for (std::string a : it->args) {
                if (a.starts_with(it->name + "_")) a.erase(0, it->name.size() + 1);
                // (Beside the pin's own numbers a name is the signal's, "QSPI_IO0" too.)
                if (std::string s = signal_in(a, true); !s.empty()) return s;
            }
            if (it->args.empty())
                if (std::string s = signal_in(it->name); !s.empty()) return s;
        }
        if (comment.size() < 60 && has_role(dt_words(comment))) return comment;
        if (std::string s = signal_in(t_.title(g)); !s.empty()) return s;
        return signal_in(st.label);
    }
    std::string after(const DtPinRule& rule, const Item& it) const {
        std::vector<std::string> names = it.args;
        names.insert(names.begin(), it.name);
        for (const std::string& name : names) {
            const std::string w = str_upper(name);
            for (const std::string& s : rule.said)
                if (const size_t at = w.find(s); at != std::string::npos) return once(w.substr(at + s.size()));
        }
        return {};
    }

    void by_rule(const DtProp& p, int g, int controller, const DtPinRule& rule, const DtPinRule::Read& read, const State& st) {
        PinScope scope(t_, rule, {g, controller});
        size_t step = 1;
        if (!read.cells.empty())
            if (const ChipValue v = read.cells.eval(scope); v.known() && v.v && v.v < 64) step = static_cast<size_t>(v.v);
        const std::vector<DtCell> cells = p.cells();
        u32 line = 0;
        size_t nth = 0;
        for (size_t i = 0; i + step <= cells.size(); i += step) {
            nth = cells[i].line == line ? nth + 1 : 0;
            line = cells[i].line;
            scope.cells.clear();
            std::string comment;
            std::optional<Item> it = item(p, line, nth, &comment);
            if (read.refs) {
                const int to = t_.target(cells[i]);
                const DtProp* const there = to < 0 ? nullptr : node(to).prop(read.property);
                if (!there) continue;
                for (const DtCell& c : there->cells()) scope.cells.push_back(c.v);
                it = Item{cells[i].ref.empty() ? t_.title(to) : cells[i].ref, {}};
            } else {
                for (size_t k = 0; k < step; ++k) scope.cells.push_back(cells[i + k].v);
            }
            if (!read.none.empty() && read.none.eval(scope).yes()) {
                found_ = true;
                continue;
            }
            const ChipValue v = read.pin.eval(scope);
            if (!v.known()) continue;
            DtPinUse u = use_of(st, p, line);
            put_name(&u, rule, controller, v.v);
            std::string pad;
            if (it) pad = after(rule, *it);
            if (u.name.empty()) u.name = pad;
            const std::string words = it ? it->name : std::string();
            u.gpio = (!read.gpio.empty() && read.gpio.eval(scope).yes()) || ends_as_gpio(words) || ends_as_gpio(comment);
            u.analog = !u.gpio && !read.analog.empty() && read.analog.eval(scope).yes();
            if (!u.gpio && !u.analog && !read.function.empty())
                if (const ChipValue f = read.function.eval(scope); f.known() && f.v < 64) u.function = static_cast<int>(f.v);
            if (pad.empty()) u.signal = signal(it, comment, g, st);
            else if (!u.gpio) u.signal = has_role(dt_words(pad)) ? pad : signal({}, comment, g, st);
            add(std::move(u));
        }
    }
    void put_name(DtPinUse* u, const DtPinRule& rule, int controller, u64 n) const {
        PinScope scope(t_, rule, {controller});
        scope.n = n;
        u->name = said(rule.named, scope);
        u->key = u->name.empty() ? t_.path(controller) + "#" + std::to_string(n) : dt_pin_key(u->name);
    }

    // pins = "gpio4", "PB8"; function = "uart0".
    void by_name(const DtProp& p, int g, int controller, const DtPinRule* rule, const State& st) {
        const DtProp* f = nullptr;
        for (int at = g, k = 0; at > 0 && at != controller && k < 3 && !f; at = node(at).parent, ++k)
            for (const char* const name : {"function", "allwinner,function", "qcom,function"})
                if (!f) f = node(at).prop(name);
        const std::string function = f ? f->string() : std::string();
        for (const DtValue& v : p.values) {
            if (v.kind != DtValue::kString) continue;
            DtPinUse u = use_of(st, p, v.line);
            u.name = v.text;
            const bool own = !pin_word(str_upper(v.text)).empty() || (rule && !rule->named.parts.empty());
            u.key = own ? dt_pin_key(v.text) : t_.path(controller) + "#" + str_upper(v.text);
            if (own) u.name = str_upper(v.text);
            u.gpio = str_lower(function).starts_with("gpio");
            u.signal = function;
            if (const std::string s = signal_in(t_.title(g)); !s.empty() && has_role(dt_words(s)) && !has_role(dt_words(function))) u.signal = s;
            if (u.signal.empty()) u.signal = signal_in(st.label);
            add(std::move(u));
        }
    }

    // One whose states are a pin each, named for it: &uart0_tx_p2_12, &p9_0_scb2_uart_rx.
    void by_label(int s, const State& st) {
        std::vector<std::string> rest;
        const std::string pin = pin_in(dt_words(t_.title(s)), &rest);
        if (pin.empty()) return;
        DtPinUse u;
        u.node = st.device, u.by = st.by, u.state = st.name, u.mux = true;
        u.pin = u.taken = st.taken, u.on = turned_on(st.device);
        u.name = pin, u.key = dt_pin_key(pin);
        u.signal = signal_in(t_.title(s));
        u.gpio = u.signal.empty() && std::ranges::find(rest, std::string("GPIO")) != rest.end();
        add(std::move(u));
    }

    // A controller with no rule: the pin named by the macro, or by the node it refers to.
    void by_words(const DtProp& p, int g, const State& st) {
        u32 line = 0;
        size_t nth = 0;
        for (const DtCell& c : p.cells()) {
            nth = c.line == line ? nth + 1 : 0;
            line = c.line;
            std::string comment;
            std::optional<Item> it = item(p, line, nth, &comment);
            if (!c.ref.empty()) it = Item{c.ref, {}};
            if (!it) continue;
            std::vector<std::string> rest;
            const std::string pin = pin_in(dt_words(it->name), &rest);
            if (pin.empty()) continue;
            DtPinUse u = use_of(st, p, line);
            u.name = pin, u.key = dt_pin_key(pin);
            u.signal = signal(it, comment, g, st);
            u.gpio = u.signal.empty() && std::ranges::find(rest, std::string("GPIO")) != rest.end();
            add(std::move(u));
        }
    }

    // ---- GPIOs and interrupts

    struct Line {
        int controller = -1;
        std::vector<u64> cells;
    };
    // A connector's pin, as the pin it is wired to (gpio-map).
    bool wired(Line* l) const {
        for (int k = 0; k < 8; ++k) {
            const DtNode& c = node(l->controller);
            const DtProp* const map = c.prop("gpio-map");
            if (!map) return c.prop("gpio-controller") != nullptr;
            const std::vector<DtCell> m = map->cells();
            const auto cells_of = [&](const char* name) {
                std::vector<u64> v;
                if (const DtProp* p = c.prop(name))
                    for (const DtCell& x : p->cells()) v.push_back(x.v);
                return v;
            };
            const std::vector<u64> mask = cells_of("gpio-map-mask"), pass = cells_of("gpio-map-pass-thru");
            const size_t own = l->cells.size();
            bool found = false;
            for (size_t i = 0; i + own < m.size() && !found;) {
                const int to = t_.target(m[i + own]);
                if (to < 0) return false;
                const size_t there = static_cast<size_t>(std::min<u64>(t_.number(to, "#gpio-cells", 2), 16));
                if (i + own + 1 + there > m.size()) return false;
                bool same = true;
                for (size_t j = 0; j < own; ++j) {
                    const u64 bits = j < mask.size() ? mask[j] : 0xffffffff;
                    same = same && (l->cells[j] & bits) == (m[i + j].v & bits);
                }
                if (same) {
                    Line next{to, {}};
                    for (size_t j = 0; j < there; ++j) {
                        const u64 bits = j < pass.size() ? pass[j] : 0;
                        next.cells.push_back((m[i + own + 1 + j].v & ~bits) | ((j < own ? l->cells[j] : 0) & bits));
                    }
                    *l = std::move(next);
                    found = true;
                }
                i += own + 1 + there;
            }
            if (!found) return false;
        }
        return false;
    }

    void take(int n, const DtProp& p, Line l, u32 line, const char* what, const std::string& signal) {
        if (!wired(&l) || l.cells.empty()) return;
        DtPinUse u;
        u.node = n, u.by = what, u.gpio = true, u.signal = signal;
        u.pin = u.taken = at_line(p.at, line), u.on = turned_on(n);
        std::string unnamed;
        gpio_named(&u, l, &unnamed);
        if (!unnamed.empty()) unnamed_.emplace(u.key, unnamed);
        add(std::move(u));
    }
    // (`unnamed`: what its GPIO controller calls a pin that has no name.)
    void gpio_named(DtPinUse* u, const Line& l, std::string* unnamed = nullptr) const {
        const DtNode& c = node(l.controller);
        // Which of a pin controller's pins they are, as the tree itself says it.
        if (const DtProp* const ranges = c.prop("gpio-ranges")) {
            const std::vector<DtCell> r = ranges->cells();
            for (size_t i = 0; i + 4 <= r.size(); i += 4) {
                const int to = t_.target(r[i]);
                const DtPinRule* const rule = to < 0 ? nullptr : rule_of(to);
                if (!rule || l.cells[0] < r[i + 1].v || l.cells[0] - r[i + 1].v >= r[i + 3].v) continue;
                put_name(u, *rule, to, r[i + 2].v + l.cells[0] - r[i + 1].v);
                if (u->name.empty() && unnamed) *unnamed = t_.title(l.controller) + " " + std::to_string(l.cells[0]);
                return;
            }
        }
        bool letter = false;
        const std::optional<u64> bank = bank_of(c, &letter);
        for (const DtPinRule* rule : rules_)
            for (const DtPinRule::Gpio& g : rule->gpios) {
                if (std::ranges::none_of(g.controllers, [&](const std::string& x) { return t_.is(l.controller, x); })) continue;
                PinScope scope(t_, *rule, {l.controller});
                scope.cells = l.cells, scope.bank = bank;
                if (!g.through.empty()) {
                    if (through(u, *rule, g, l)) return;
                    continue;
                }
                const ChipValue v = g.pin.eval(scope);
                if (!v.known()) continue;
                put_name(u, *rule, l.controller, v.v);
                if (!u->name.empty()) return;
            }
        const std::string pin = std::to_string(l.cells[0]);
        if (bank) {
            u->name = letter ? std::string("P") + static_cast<char>('A' + *bank) + pin : t_.title(l.controller) + " " + pin;
            u->key = letter ? u->name : "P" + std::to_string(*bank) + "." + pin;
            return;
        }
        // (An expander's, or another chip's.)
        u->name = t_.title(l.controller);
        u->key = t_.path(l.controller);
        const size_t numbers = l.cells.size() > 2 ? l.cells.size() - 1 : 1;
        for (size_t i = 0; i < numbers; ++i) u->name += " " + std::to_string(l.cells[i]), u->key += "#" + std::to_string(l.cells[i]);
    }
    // The GPIO controller lists the pin's node: its cells have the pin.
    bool through(DtPinUse* u, const DtPinRule& rule, const DtPinRule::Gpio& g, const Line& l) const {
        const DtProp* const list = node(l.controller).prop(g.through);
        const DtPinRule::Read* read = nullptr;
        for (const DtPinRule::Read& r : rule.reads)
            if (r.refs) read = &r;
        if (!list || !read) return false;
        // (Those the chip has not are not in the list.)
        u64 at = l.cells[0];
        if (const DtProp* const none = node(l.controller).prop("gpio-reserved-ranges")) {
            const std::vector<DtCell> r = none->cells();
            for (size_t i = 0; i + 2 <= r.size(); i += 2)
                if (r[i].v <= l.cells[0]) at -= std::min(at, std::min(r[i + 1].v, l.cells[0] - r[i].v));
        }
        const std::vector<DtCell> cells = list->cells();
        const int to = at < cells.size() ? t_.target(cells[static_cast<size_t>(at)]) : -1;
        const DtProp* const there = to < 0 ? nullptr : node(to).prop(read->property);
        if (!there) return false;
        PinScope scope(t_, rule, {to});
        for (const DtCell& c : there->cells()) scope.cells.push_back(c.v);
        const ChipValue v = read->pin.eval(scope);
        if (!v.known()) return false;
        // (Keyed as the pin controller's own are, which its node is in or beside.)
        int controller = -1;
        for (size_t i = 0; i < t_.nodes.size() && controller < 0; ++i)
            if (!node(static_cast<int>(i)).gone && rule_of(static_cast<int>(i)) == &rule) controller = static_cast<int>(i);
        put_name(u, rule, controller, v.v);
        if (u->name.empty()) u->name = after(rule, Item{cells[static_cast<size_t>(at)].ref, {}});
        return true;
    }

    static std::string what_for(std::string_view prop) {
        for (const std::string_view end : {"-gpios", "-gpio"})
            if (prop.ends_with(end)) return std::string(prop.substr(0, prop.size() - end.size()));
        return {};
    }

    void taken(int n) {
        const DtNode& d = node(n);
        const DtProp* const hog = d.prop("gpio-hog");
        for (const DtProp& p : d.props) {
            if (p.gone) continue;
            if (p.name == "gpios" || p.name == "gpio" || p.name.ends_with("-gpios") || p.name.ends_with("-gpio")) {
                const std::vector<DtCell> cells = p.cells();
                if (hog && d.parent >= 0) {
                    const size_t each = static_cast<size_t>(std::clamp<u64>(t_.number(d.parent, "#gpio-cells", 2), 1, 16));
                    for (size_t i = 0; i + each <= cells.size(); i += each) {
                        Line l{d.parent, {}};
                        for (size_t j = 0; j < each; ++j) l.cells.push_back(cells[i + j].v);
                        const DtProp* const name = d.prop("line-name");
                        take(n, p, std::move(l), cells[i].line, p.name.c_str(), name ? name->string() : t_.title(n));
                    }
                    continue;
                }
                const std::string signal = what_for(p.name);
                for (size_t i = 0; i < cells.size();) {
                    const int to = t_.target(cells[i]);
                    if (to < 0 || (!node(to).prop("gpio-controller") && !node(to).prop("gpio-map"))) {
                        ++i;  // (a 0 for one it has not)
                        continue;
                    }
                    const size_t each = static_cast<size_t>(std::min<u64>(t_.number(to, "#gpio-cells", 2), 16));
                    if (i + 1 + each > cells.size()) break;
                    Line l{to, {}};
                    for (size_t j = 0; j < each; ++j) l.cells.push_back(cells[i + 1 + j].v);
                    take(n, p, std::move(l), cells[i].line, p.name.c_str(), signal.empty() ? t_.title(n) : signal);
                    i += 1 + each;
                }
            } else if (p.name == "interrupts-extended") {
                const std::vector<DtCell> cells = p.cells();
                for (size_t i = 0; i < cells.size();) {
                    const int to = t_.target(cells[i]);
                    if (to < 0) break;
                    const size_t each = static_cast<size_t>(std::min<u64>(t_.number(to, "#interrupt-cells", 1), 16));
                    if (i + 1 + each > cells.size()) break;
                    interrupt(n, p, to, cells, i + 1, each);
                    i += 1 + each;
                }
            } else if (p.name == "interrupts" && !d.prop("interrupts-extended")) {
                int to = -1;
                for (int up = n; up >= 0 && to < 0; up = node(up).parent) {
                    if (const DtProp* const by = node(up).prop("interrupt-parent"); by && !by->values.empty()) {
                        to = by->cells().empty() ? t_.find(by->values.front().text) : t_.target(by->cells().front());
                        break;
                    }
                    if (up != n && node(up).prop("interrupt-controller")) to = up;
                }
                if (to < 0) continue;
                const std::vector<DtCell> cells = p.cells();
                const size_t each = static_cast<size_t>(std::clamp<u64>(t_.number(to, "#interrupt-cells", 1), 1, 16));
                for (size_t i = 0; i + each <= cells.size(); i += each) interrupt(n, p, to, cells, i, each);
            }
        }
    }
    // One of a GPIO controller's: that pin is taken.
    void interrupt(int n, const DtProp& p, int to, const std::vector<DtCell>& cells, size_t from, size_t each) {
        if (!node(to).prop("gpio-controller") || !each) return;
        Line l{to, {}};
        for (size_t j = 0; j < each; ++j) l.cells.push_back(cells[from + j].v);
        for (const DtPinUse& u : out_.uses)  // (its GPIO, already said)
            if (u.node == n && !u.mux)
                if (DtPinUse same; gpio_named(&same, l), same.key == u.key) return;
        take(n, p, std::move(l), cells[from].line, p.name.c_str(), "interrupt");
    }

    // ---- what they say together

    // A pin with no name of its own has that which another use of it has.
    void named() {
        for (DtPinUse& u : out_.uses) {
            if (!u.name.empty()) continue;
            for (const DtPinUse& o : out_.uses)
                if (o.key == u.key && !o.name.empty() && !unnamed_.contains(o.name)) u.name = o.name;
            if (!u.name.empty()) continue;
            const auto gpio = unnamed_.find(u.key);
            u.name = gpio != unnamed_.end() ? gpio->second : "pad " + u.key.substr(u.key.rfind('#') + 1);
        }
        // (One name a pin: the first.)
        std::map<std::string, std::string> first;
        for (DtPinUse& u : out_.uses) u.name = first.emplace(u.key, u.name).first->second;
    }

    bool inside(int n, int in) const {
        for (; n >= 0; n = node(n).parent)
            if (n == in) return true;
        return false;
    }
    bool clash(const DtPinUse& a, const DtPinUse& b) const {
        if (a.node == b.node) return false;
        if (a.mux && b.mux) {
            if (a.gpio && b.gpio) return false;
            // (A timer and the channel in it, set up by the same line.)
            return !(a.pin.order == b.pin.order && a.pin.line == b.pin.line && (inside(a.node, b.node) || inside(b.node, a.node)));
        }
        // (Set up as a GPIO by the one, and taken as one by the other: as it is to be.)
        if (a.mux != b.mux) return !(a.mux ? a.gpio : b.gpio);
        return true;
    }
    static u32 last(const DtPinUse& u) { return std::max({u.pin.order, u.taken.order, u.on.order}); }
    // The line that made it take the pin: the last of those it needs, or,
    // in the same file as that, the one with the pin on it.
    static DtPlace made(const DtPinUse& u) {
        DtPlace p = u.pin;
        for (const DtPlace& x : {u.taken, u.on})
            if (x.order > p.order && x.there()) p = x;
        return p.file == u.pin.file && p.layer == u.pin.layer ? u.pin : p;
    }
    std::string user(const DtPinUse& u) const {
        std::string s = t_.title(u.node);
        if (!u.mux) return s + "'s " + u.by;
        return s + (u.signal.empty() ? "" : " (" + u.signal + ")");
    }
    std::string where(const DtPlace& p) const { return p.there() ? " (" + std::string(path_base(t_.files[static_cast<size_t>(p.file)])) + ":" + std::to_string(p.line) + ")" : std::string(); }

    void clashes() {
        for (size_t i = 0; i < out_.uses.size();) {
            size_t e = i;
            while (e < out_.uses.size() && out_.uses[e].key == out_.uses[i].key) ++e;
            std::vector<size_t> by;
            for (size_t k = i; k < e; ++k) by.push_back(k);
            std::ranges::stable_sort(by, [&](size_t a, size_t b) { return last(out_.uses[a]) < last(out_.uses[b]); });
            std::set<int> told;
            for (size_t k = 1; k < by.size(); ++k)
                for (size_t j = 0; j < k; ++j) {
                    const DtPinUse &a = out_.uses[by[j]], &b = out_.uses[by[k]];
                    if (!clash(a, b) || !told.insert(b.node).second) continue;
                    DtClash c;
                    c.first = by[j], c.second = by[k], c.at = made(b);
                    c.shared = !a.mux && !b.mux && a.by == b.by && a.by != "gpios";
                    c.message = b.name + " is used twice: by " + user(b) + ", and by " + user(a) + where(a.mux ? a.taken : a.pin);
                    out_.clashes.push_back(std::move(c));
                    break;
                }
            i = e;
        }
    }

    const DtTree& t_;
    const std::vector<const DtPinRule*>& rules_;
    const std::function<const std::vector<std::string>*(int)>& lines_;
    bool found_ = false;  // (a pin of the state being read)
    std::map<std::string, std::string> unnamed_;  // (a pin's key, as its GPIO controller numbers it)
    DtPins out_;
};

}  // namespace

std::vector<std::string> dt_words(std::string_view s) {
    std::vector<std::string> out;
    std::string w;
    for (const char c : s) {
        if (alpha(c) || digit(c)) {
            w += up(c);
            continue;
        }
        if (!w.empty()) out.push_back(std::move(w));
        w.clear();
    }
    if (!w.empty()) out.push_back(std::move(w));
    return out;
}

std::string_view dt_pin_role(std::string_view word) {
    static constexpr std::pair<std::string_view, std::string_view> kRoles[] = {
        {"TX", "TX"},     {"TXD", "TX"},   {"RX", "RX"},     {"RXD", "RX"},    {"RTS", "RTS"},   {"CTS", "CTS"},   {"SDA", "SDA"},   {"SCL", "SCL"},   {"SCK", "SCK"},
        {"SCLK", "SCK"},  {"CLK", "SCK"},  {"MOSI", "MOSI"}, {"PICO", "MOSI"}, {"COPI", "MOSI"}, {"MISO", "MISO"}, {"POCI", "MISO"}, {"CIPO", "MISO"}, {"CS", "CS"},
        {"NSS", "CS"},    {"NCS", "CS"},   {"CSN", "CS"},    {"SS", "CS"},     {"SWDIO", "SWDIO"}, {"SWCLK", "SWCLK"}, {"SWDCLK", "SWCLK"},
    };
    while (word.size() > 2 && digit(word.back())) word.remove_suffix(1);
    for (const auto& [w, role] : kRoles)
        if (str_upper(word) == w) return role;
    return {};
}

std::string dt_pin_key(std::string_view name) {
    const std::string s = str_upper(name);
    if (s.size() < 2) return s;
    for (const std::string_view p : {"GPIO", "IO", "GP"})
        if (s.starts_with(p) && number(std::string_view(s).substr(p.size()))) return "IO" + bare(std::string_view(s).substr(p.size()));
    if (s[0] != 'P') return s;
    if (const size_t cut = s.find_first_of("._"); cut != std::string::npos && number(std::string_view(s).substr(1, cut - 1)) && number(std::string_view(s).substr(cut + 1)))
        return "P" + bare(std::string_view(s).substr(1, cut - 1)) + "." + bare(std::string_view(s).substr(cut + 1));
    const size_t at = s[1] == 'T' && s.size() > 3 && alpha(s[2]) ? 2 : 1;
    if (alpha(s[at]) && number(std::string_view(s).substr(at + 1))) return std::string("P") + s[at] + bare(std::string_view(s).substr(at + 1));
    return s;
}

std::vector<std::string> dt_pin_spellings(const std::string& key, const std::string& name) {
    std::vector<std::string> out = {name};
    const auto also = [&](std::string s) {
        if (std::ranges::find(out, s) == out.end()) out.push_back(std::move(s));
    };
    if (str_upper(name) != name) also(str_upper(name));
    if (key.starts_with("IO") && number(std::string_view(key).substr(2))) {
        const std::string n = key.substr(2);
        for (const char* const p : {"GPIO", "IO", "GP"}) also(p + n);
        if (n.size() == 1)
            for (const char* const p : {"GPIO0", "IO0", "GP0"}) also(p + n);
    } else if (const size_t dot = key.find('.'); key.starts_with("P") && dot != std::string::npos && number(std::string_view(key).substr(1, dot - 1))) {
        const std::string port = key.substr(0, dot), n = key.substr(dot + 1);
        for (const char* const by : {".", "_"}) {
            also(port + by + n);
            if (n.size() == 1) also(port + by + "0" + n);
        }
    } else if (key.size() > 2 && key[0] == 'P' && alpha(key[1]) && number(std::string_view(key).substr(2))) {
        also(key);
        also("PT" + key.substr(1));
        if (key.size() == 3) also(key.substr(0, 2) + "0" + key.substr(2));
    }
    return out;
}

bool dt_name_less(std::string_view a, std::string_view b) {
    size_t i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        if (digit(a[i]) && digit(b[j])) {
            size_t e = i, f = j;
            while (e < a.size() && digit(a[e])) ++e;
            while (f < b.size() && digit(b[f])) ++f;
            const std::string x = bare(a.substr(i, e - i)), y = bare(b.substr(j, f - j));
            if (x != y) return x.size() != y.size() ? x.size() < y.size() : x < y;
            i = e, j = f;
            continue;
        }
        if (up(a[i]) != up(b[j])) return up(a[i]) < up(b[j]);
        ++i, ++j;
    }
    return a.size() - i < b.size() - j;
}

std::vector<DtGpioPin> dt_gpio_pins(const DtTree& t, const std::vector<const DtPinRule*>& rules) { return PinReader(t, rules, nullptr).gpios(); }

bool dt_label_pin(std::string_view label, std::string* pin, std::string* signal) {
    std::vector<std::string> rest;
    *pin = pin_in(dt_words(label), &rest);
    *signal = signal_in(label);
    return !pin->empty() && !signal->empty();
}

DtPins dt_pins(const DtTree& t, const std::vector<const DtPinRule*>& rules, const std::function<const std::vector<std::string>*(int file)>& lines) { return PinReader(t, rules, lines).read(); }

}  // namespace blit
