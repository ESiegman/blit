#include "fsm.hpp"

#include <algorithm>
#include <cstdlib>
#include <map>

namespace blit {

namespace {

std::string param(const NlCell& c, std::string_view name) {
    for (const auto& [k, v] : c.params)
        if (k == name) return v;
    return {};
}

long num(const std::string& s) { return std::strtol(s.c_str(), nullptr, s.find_first_not_of("01") == std::string::npos && s.size() > 12 ? 2 : 10); }

// A parameter of `bits` bits as a string of them, most significant first:
// written as a number (-compat-int), or as its bits.
std::string bits_of(const std::string& v, size_t bits) {
    std::string out;
    if (v.find_first_not_of("01-xz") == std::string::npos && v.size() >= bits) {
        out = v.substr(v.size() - bits);
        return out;
    }
    unsigned long long n = std::strtoull(v.c_str(), nullptr, 10);
    out.assign(bits, '0');
    for (size_t i = 0; i < bits && i < 64; ++i, n >>= 1) out[bits - 1 - i] = (n & 1) ? '1' : '0';
    return out;
}

std::string strip(std::string s) {
    if (s.starts_with('\\')) s.erase(0, 1);
    return s;
}

bool ident(std::string_view s) {
    if (s.empty() || std::isdigit(static_cast<unsigned char>(s[0]))) return false;
    return std::ranges::all_of(s, [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; });
}

}  // namespace

std::vector<Fsm> fsm_from_netlist(const NlModule& m, const std::function<std::string(const std::string&)>& source) {
    std::vector<Fsm> out;
    for (const NlCell& c : m.cells) {
        if (c.type != "$fsm") continue;
        Fsm f;
        f.module = m.name;
        f.signal = strip(param(c, "NAME"));
        f.src = c.src;
        const size_t sbits = static_cast<size_t>(num(param(c, "STATE_BITS")));
        const size_t snum = static_cast<size_t>(num(param(c, "STATE_NUM")));
        const size_t slog = static_cast<size_t>(num(param(c, "STATE_NUM_LOG2")));
        const size_t ciw = static_cast<size_t>(num(param(c, "CTRL_IN_WIDTH")));
        const size_t cow = static_cast<size_t>(num(param(c, "CTRL_OUT_WIDTH")));
        const size_t tnum = static_cast<size_t>(num(param(c, "TRANS_NUM")));
        f.reset = static_cast<int>(num(param(c, "STATE_RST")));
        if (!sbits || !snum || snum > 4096) continue;
        // The states' codes: state i at bits [i * sbits, (i + 1) * sbits).
        const std::string table = bits_of(param(c, "STATE_TABLE"), sbits * snum);
        // The enum's names, on the cell (or the state signal's net).
        std::map<std::string, std::string> names;
        auto take = [&](const std::map<std::string, std::string>& attrs) {
            for (const auto& [k, v] : attrs)
                if (k.starts_with("enum_value_")) names.try_emplace(k.substr(11), strip(v));
        };
        take(c.attrs);
        for (const NlNet& n : m.nets)
            if (n.name == f.signal) {
                take(n.attrs);
                if (f.src.empty()) f.src = n.src;
            }
        for (size_t i = 0; i < snum; ++i) {
            const size_t from = table.size() - (i + 1) * sbits;
            FsmState s;
            s.code = table.substr(from, sbits);
            const auto it = names.find(s.code);
            s.name = it != names.end() && ident(it->second) ? it->second : "S" + s.code;
            f.states.push_back(std::move(s));
        }
        // The inputs, least significant first: a net's name, else what drives it.
        std::vector<i64> ins;
        for (const NlConn& k : c.conns)
            if (k.port == "CTRL_IN") ins = k.bits;
        std::vector<std::string> in_name(ciw);
        for (size_t b = 0; b < ciw && b < ins.size(); ++b) {
            const NlNet* n = m.net_of(ins[b]);
            if (n && !n->hidden) {
                in_name[b] = n->name;
                if (n->bits.size() > 1)
                    for (size_t k = 0; k < n->bits.size(); ++k)
                        if (n->bits[k] == ins[b]) in_name[b] += "[" + std::to_string(k) + "]";
                continue;
            }
            for (const NlCell& d : m.cells) {
                for (const NlConn& k : d.conns)
                    if (k.dir == NlDir::kOut && std::ranges::find(k.bits, ins[b]) != k.bits.end()) {
                        std::string text = source ? source(d.src) : std::string();
                        in_name[b] = !text.empty() ? text : d.type.substr(d.type.starts_with('$') ? 1 : 0);
                    }
                if (!in_name[b].empty()) break;
            }
            if (in_name[b].empty()) in_name[b] = "in" + std::to_string(b);
        }
        // The transitions, the first at the end: state in, inputs (most
        // significant first, - for either), state out, outputs.
        const std::string tt = param(c, "TRANS_TABLE");
        const size_t w = slog + ciw + slog + cow;
        struct T {
            int from, to;
            std::string cube;  // (inputs, most significant first)
        };
        std::vector<T> ts;
        for (size_t i = 0; i < tnum && w && (i + 1) * w <= tt.size(); ++i) {
            const std::string e = tt.substr(tt.size() - (i + 1) * w, w);
            T t;
            t.from = static_cast<int>(std::strtol(e.substr(0, slog).c_str(), nullptr, 2));
            t.cube = e.substr(slog, ciw);
            t.to = static_cast<int>(std::strtol(e.substr(slog + ciw, slog).c_str(), nullptr, 2));
            if (t.from >= 0 && static_cast<size_t>(t.from) < snum && t.to >= 0 && static_cast<size_t>(t.to) < snum) ts.push_back(std::move(t));
        }
        // The reset: an input that, set, goes to the reset state from every
        // state whatever else is so, and nowhere else.
        int reset_bit = -1;
        for (size_t b = 0; b < ciw && reset_bit < 0; ++b) {
            const size_t at = ciw - 1 - b;  // (its place in a cube)
            std::vector<bool> from(snum, false);
            bool only = true;
            for (const T& t : ts) {
                if (t.cube[at] != '1') continue;
                if (t.to != f.reset) only = false;
                bool rest = true;
                for (size_t k = 0; k < ciw; ++k)
                    if (k != at && t.cube[k] != '-') rest = false;
                if (rest) from[static_cast<size_t>(t.from)] = true;
            }
            if (only && std::ranges::all_of(from, [](bool x) { return x; })) reset_bit = static_cast<int>(b);
        }
        if (reset_bit >= 0) f.reset_input = in_name[static_cast<size_t>(reset_bit)];
        // Each transition's condition, the reset's left out; each pair of states once.
        std::map<std::pair<int, int>, std::vector<std::string>> conds;
        std::vector<std::pair<int, int>> order;
        for (const T& t : ts) {
            const size_t rat = reset_bit >= 0 ? ciw - 1 - static_cast<size_t>(reset_bit) : ciw;
            if (rat < ciw && t.cube[rat] == '1') continue;
            if (t.from == t.to) continue;  // (it stays: not drawn)
            std::string cond;
            for (size_t k = 0; k < ciw; ++k) {
                if (k == rat || t.cube[k] == '-') continue;
                const std::string& n = in_name[ciw - 1 - k];
                const bool plain = ident(n) || (n.find(' ') == std::string::npos && n.find('[') != std::string::npos);
                const std::string lit = t.cube[k] == '1' ? n : "!" + (plain ? n : "(" + n + ")");
                cond += (cond.empty() ? "" : " & ") + lit;
            }
            const std::pair<int, int> key{t.from, t.to};
            if (!conds.contains(key)) order.push_back(key);
            conds[key].push_back(cond);
        }
        for (const auto& key : order) {
            const std::vector<std::string>& cs = conds[key];
            std::string cond;
            bool always = false;
            for (const std::string& s : cs) {
                if (s.empty()) always = true;
                if (std::ranges::find(cs, s) != cs.begin() + (&s - cs.data())) continue;  // (each once)
                cond += (cond.empty() ? "" : " | ") + s;
            }
            f.trans.push_back({key.first, key.second, always ? std::string() : cond});
        }
        out.push_back(std::move(f));
    }
    return out;
}

std::string fsm_mermaid(const Fsm& f, int lit, const std::string& lit_fill, const std::string& lit_stroke) {
    std::string s = "stateDiagram-v2\n";
    if (!f.states.empty()) s += "    [*] --> " + f.states[static_cast<size_t>(std::clamp(f.reset, 0, static_cast<int>(f.states.size()) - 1))].name + (f.reset_input.empty() ? "" : " : " + f.reset_input) + "\n";
    for (const FsmState& st : f.states) s += "    " + st.name + "\n";  // (each, though one no transition reaches)
    for (const FsmTrans& t : f.trans) {
        std::string cond = t.cond;
        for (char& c : cond)
            if (c == ':') c = ' ';  // (Mermaid's label separator)
        s += "    " + f.states[static_cast<size_t>(t.from)].name + " --> " + f.states[static_cast<size_t>(t.to)].name + (cond.empty() ? "" : " : " + cond) + "\n";
    }
    if (lit >= 0 && static_cast<size_t>(lit) < f.states.size()) s += "    style " + f.states[static_cast<size_t>(lit)].name + " fill:" + lit_fill + ",stroke:" + lit_stroke + "\n";
    return s;
}

}  // namespace blit
