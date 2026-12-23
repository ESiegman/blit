// Yosys's side of moduleuse.hpp: a netlist's cells counted by instance, and
// stat's by module. What a cell is, a LUT or a register, is told by its
// type's name, whichever family's (fpga_use_kind).
//
// In a design flattened before it was written, each instance that was there
// has left a $scopeinfo cell ("u_fir.u_mac0", with its module and its place
// in the source; a yosys before 0.37 only the hdlname of its signals). A
// cell with a name of its own ("u_fir.u_mac0.acc_SB_DFF_Q") is of the
// deepest instance its name starts with, unless its line in the source is
// another module's (yosys names a cell after either end of a port). One
// yosys named itself ("$abc$1772$auto$blifparse...") is of the instance
// whose signals it reads and drives.
#include <algorithm>
#include <charconv>
#include <unordered_map>

#include "fpgaresults.hpp"
#include "json.hpp"
#include "moduleuse.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kMostNodes = 200'000;
constexpr int kDeepest = 64;
constexpr u32 kNone = ~0u;

// What a cell of a type counts as (how many of which; false: none of those counted).
bool cell_kind(std::string_view type, size_t* kind, double* each) {
    const std::string k = fpga_use_kind(type);
    for (size_t i = 0; i < kUseKinds; ++i)
        if (use_kind_name(static_cast<UseKind>(i)) == k) {
            *kind = i;
            *each = type.starts_with("RAMB18") ? 0.5 : 1;  // (as Vivado counts them: halves of a RAMB36)
            return true;
        }
    return false;
}

// A module's name as its source has it: "\mac" and "$paramod$1f0c\mac" are
// mac, "$paramod\mac\W=s32'00000000000000000000000000001000" is mac #(W=8).
std::string module_name(std::string_view s) {
    if (!s.starts_with("$paramod")) return std::string(s.starts_with('\\') ? s.substr(1) : s);
    const std::vector<std::string_view> part = str_split(s, '\\');
    if (part.size() < 2) return std::string(s);
    std::string out(part[1]), with;
    for (size_t i = 2; i < part.size(); ++i) {
        const size_t eq = part[i].find('=');
        if (eq == std::string_view::npos) continue;
        std::string_view v = part[i].substr(eq + 1);
        std::string value(v);
        if (const size_t q = v.find('\''); q != std::string_view::npos) {
            const std::string_view bits = v.substr(q + 1);
            u64 n = 0;
            const auto [end, bad] = std::from_chars(bits.data(), bits.data() + bits.size(), n, 2);
            if (bad == std::errc() && end == bits.data() + bits.size()) value = std::to_string(n);
        }
        with += (with.empty() ? "" : ", ") + std::string(part[i].substr(0, eq)) + "=" + value;
    }
    return with.empty() ? out : out + " #(" + with + ")";
}

// "top.v:4.1-9.10" (of several, parted by |, the first): the file and its lines.
struct Place {
    std::string_view file;
    u32 first = 0, last = 0;
};
Place place_of(std::string_view src) {
    Place p;
    src = src.substr(0, src.find('|'));
    const size_t colon = src.rfind(':');
    if (colon == std::string_view::npos) return p;
    p.file = src.substr(0, colon);
    const std::string_view at = src.substr(colon + 1);
    std::from_chars(at.data(), at.data() + at.size(), p.first);
    p.last = p.first;
    if (const size_t dash = at.find('-'); dash != std::string_view::npos) std::from_chars(at.data() + dash + 1, at.data() + at.size(), p.last);
    return p;
}

bool is_true(json::Value attribute) {
    if (attribute.is_number()) return attribute.number() != 0;
    return attribute.str().find('1') != std::string_view::npos;
}

struct Netlist {
    json::Value modules;
    std::unordered_map<std::string_view, json::Value> design;  // its own modules, not a library's cells
    ModuleUse* out;

    // One module's cells counted into node `at`, and the modules it holds under it.
    void take(const json::Value& m, u32 at, int depth);
};

// The instances a flattened module had: their names, whole ("u_fir.u_mac0"), and their nodes.
struct Scopes {
    std::unordered_map<std::string, u32> by_name;
    std::vector<Place> source;  // by node, from the first of them
    Place whole;                // the flattened module's own

    // The deepest instance a name is in: "u_fir.u_mac0.acc_LUT" is u_fir.u_mac0's.
    u32 of(std::string_view name, u32 top) const {
        std::string s(name);
        for (size_t dot; (dot = s.rfind('.')) != std::string::npos;) {
            s.resize(dot);
            if (const auto it = by_name.find(s); it != by_name.end()) return it->second;
        }
        return top;
    }
};

// A name with dots, from an hdlname attribute's words, or as flattening
// made it ("$flatten\u_fir.\u_mac0.$procdff$12").
std::string plain(std::string_view s) {
    if (s.starts_with("$flatten")) s.remove_prefix(8);
    std::string out;
    for (const char c : s)
        if (c != '\\') out += c == ' ' ? '.' : c;
    return out;
}

void Netlist::take(const json::Value& m, u32 at, int depth) {
    const json::Value cells = m["cells"], nets = m["netnames"];
    ModuleUse& u = *out;
    Scopes scopes;
    const u32 first = static_cast<u32>(u.nodes.size());
    scopes.whole = place_of(m["attributes"]["src"].str());
    // An instance by its whole name, and those above it made as they are come to.
    auto scope = [&](const std::string& name) {
        u32 in = at;
        for (size_t from = 0; from <= name.size();) {
            const size_t dot = std::min(name.find('.', from), name.size());
            const std::string upto = name.substr(0, dot);
            const auto [it, fresh] = scopes.by_name.try_emplace(upto, 0);
            if (fresh) it->second = u.add(in, name.substr(from, dot - from), {}), scopes.source.emplace_back();
            in = it->second;
            from = dot + 1;
        }
        return in;
    };
    for (const json::Value c : cells) {
        if (c["type"].str() != "$scopeinfo") continue;
        const json::Value a = c["attributes"];
        const std::string_view hdl = a["hdlname"].str();
        const u32 n = scope(plain(hdl.empty() ? c.key() : hdl));
        u.nodes[n].type = module_name(a["module"].str());
        const Place p = place_of(a["module_src"].str());
        u.nodes[n].file = p.file, u.nodes[n].line = p.first;
        scopes.source[n - first] = p;
    }
    if (scopes.by_name.empty())
        for (const json::Value n : nets)
            if (const std::string name = plain(n["attributes"]["hdlname"].str()); name.find('.') != std::string::npos) (void)scope(name.substr(0, name.rfind('.')));
    const u32 end = static_cast<u32>(u.nodes.size());
    // Whether a line of the source is in an instance's module.
    auto within = [&](const Place& src, u32 node) {
        const Place& p = node == at ? scopes.whole : scopes.source[node - first];
        return src.first && p.first && p.file == src.file && p.first <= src.first && src.first <= p.last;
    };
    std::unordered_map<std::string_view, bool> lines;  // (each place in the source asked about: cells share them)
    auto of_design = [&](std::string_view src) {
        const auto [it, fresh] = lines.try_emplace(src, false);
        if (fresh) {
            const Place p = place_of(src);
            it->second = within(p, at);
            for (u32 n = first; n < end && !it->second; ++n) it->second = within(p, n);
        }
        return it->second;
    };

    struct Loose {
        json::Value cell;
        size_t kind;
        double each;
        u32 named;  // the instance its name says (kNone: none)
    };
    std::vector<Loose> loose;  // told by their signals
    std::vector<std::pair<json::Value, u32>> held;
    for (const json::Value c : cells) {
        const std::string_view type = c["type"].str();
        const bool flat = end > first;
        if (const auto it = design.find(type); it != design.end()) {
            const std::string name = plain(c.key());
            const u32 in = flat ? scopes.of(name, at) : at;
            const size_t dot = flat && in != at ? name.rfind('.') : std::string::npos;
            const u32 n = u.add(in, dot == std::string::npos ? name : name.substr(dot + 1), module_name(type));
            const Place p = place_of(it->second["attributes"]["src"].str());
            u.nodes[n].file = p.file, u.nodes[n].line = p.first;
            held.emplace_back(it->second, n);
            continue;
        }
        size_t kind = 0;
        double each = 1;
        if (!cell_kind(type, &kind, &each)) continue;
        if (!flat) {
            u.nodes[at].own[kind] += each;
            continue;
        }
        const std::string_view name = c.key();
        const u32 named = !name.starts_with('$') || name.starts_with("$flatten") ? scopes.of(plain(name), at) : kNone;
        const std::string_view src = c["attributes"]["src"].str();
        if (named != kNone && (within(place_of(src), named) || !of_design(src))) u.nodes[named].own[kind] += each;
        else loose.push_back({c, kind, each, named});
    }

    if (!loose.empty()) {
        // Each bit's signals' instances (the same bit is a signal of two where it goes through a port).
        std::unordered_map<i64, std::vector<u32>> of_bit;
        for (const json::Value n : nets) {
            if (n["hide_name"].integer()) continue;
            const std::string_view hdl = n["attributes"]["hdlname"].str();
            const u32 in = scopes.of(plain(hdl.empty() ? n.key() : hdl), at);
            for (const json::Value b : n["bits"])
                if (b.is_number()) {
                    std::vector<u32>& v = of_bit[b.integer()];
                    if (std::ranges::find(v, in) == v.end()) v.push_back(in);
                }
        }
        std::unordered_map<i64, u32> driven;  // (a bit no named signal has: its driver's instance)
        std::vector<char> put(loose.size(), 0);
        for (int pass = 0; pass < 4; ++pass) {
            bool again = false;
            for (size_t i = 0; i < loose.size(); ++i) {
                if (put[i]) continue;
                std::unordered_map<u32, u32> drives, reads;
                const json::Value dir = loose[i].cell["port_directions"];
                for (const json::Value port : loose[i].cell["connections"]) {
                    const bool output = dir[port.key()].str() == "output";
                    for (const json::Value b : port) {
                        if (!b.is_number()) continue;
                        if (const auto it = of_bit.find(b.integer()); it != of_bit.end())
                            for (const u32 s : it->second) ++(output ? drives : reads)[s];
                        else if (const auto d = driven.find(b.integer()); !output && d != driven.end()) ++reads[d->second];
                    }
                }
                // Where its source line is in one of their modules, that one;
                // else, of those it drives, the one it reads most of; else,
                // of all, the one it reads most of. The deeper where they tie.
                const Place src = place_of(loose[i].cell["attributes"]["src"].str());
                u32 best = kNone;
                u32 score = 0;
                auto weigh = [&](u32 s, u32 n) {
                    if (best == kNone || n > score || (n == score && s > best)) best = s, score = n;
                };
                for (const auto* some : {&drives, &reads})
                    for (const auto& [s, n] : *some)
                        if (within(src, s)) weigh(s, n + (some == &drives ? 1u << 20 : 0u));
                if (best == kNone) best = loose[i].named;
                if (best == kNone)
                    for (const auto& [s, n] : drives) weigh(s, reads.contains(s) ? reads[s] : 0);
                if (best == kNone)
                    for (const auto& [s, n] : reads) weigh(s, n);
                if (best == kNone) {
                    if (pass < 3) {
                        again = true;
                        continue;
                    }
                    best = at;
                }
                put[i] = 1;
                u.nodes[best].own[loose[i].kind] += loose[i].each;
                for (const json::Value port : loose[i].cell["connections"])
                    if (dir[port.key()].str() == "output")
                        for (const json::Value b : port)
                            if (b.is_number()) driven[b.integer()] = best;
            }
            if (!again) break;
        }
    }
    if (depth < kDeepest)
        for (const auto& [mod, n] : held)
            if (u.nodes.size() < kMostNodes) take(mod, n, depth + 1);
}

// ---------------------------------------------------------------- stat

// Each module's cells by type, as stat counts them; those that are modules
// of the design among them.
struct Counted {
    std::string name;
    std::vector<std::pair<std::string, double>> cells;
};

bool tree_of(const std::vector<Counted>& mods, ModuleUse* out, std::string* why) {
    std::unordered_map<std::string_view, size_t> by_name;
    for (size_t i = 0; i < mods.size(); ++i) by_name.emplace(mods[i].name, i);
    std::vector<char> held(mods.size(), 0);
    for (size_t i = 0; i < mods.size(); ++i)
        for (const auto& [type, n] : mods[i].cells)
            if (const auto it = by_name.find(type); it != by_name.end() && it->second != i) held[it->second] = 1;
    // (The top: the module in none, the last if several, as stat lists the top after what it holds.)
    size_t top = mods.size();
    for (size_t i = 0; i < mods.size(); ++i)
        if (!held[i] && (top == mods.size() || mods[i].cells.size() >= mods[top].cells.size())) top = i;
    if (top == mods.size()) return *why = "no module's cells in it", false;
    *out = {};
    out->tool = "yosys", out->rank = 1, out->by_type = true;
    struct Todo {
        size_t mod;
        u32 node;
        int depth;
        double times;
    };
    std::vector<Todo> todo{{top, out->add(0, module_name(mods[top].name), module_name(mods[top].name)), 0, 1}};
    for (size_t t = 0; t < todo.size() && out->nodes.size() < kMostNodes; ++t) {
        const Todo x = todo[t];
        for (const auto& [type, n] : mods[x.mod].cells) {
            size_t kind = 0;
            double each = 1;
            if (const auto it = by_name.find(type); it != by_name.end() && it->second != x.mod && n > 0) {
                if (x.depth >= kDeepest) continue;
                const u32 node = out->add(x.node, module_name(type), module_name(type));
                out->nodes[node].count = static_cast<u32>(n);
                todo.push_back({it->second, node, x.depth + 1, x.times * n});
            } else if (cell_kind(type, &kind, &each)) {
                out->nodes[x.node].own[kind] += n * each * x.times;
            }
        }
    }
    module_use_total(out);
    return true;
}

bool a_number(std::string_view s, double* n) {
    const auto [end, bad] = std::from_chars(s.data(), s.data() + s.size(), *n);
    return bad == std::errc() && end == s.data() + s.size();
}

}  // namespace

bool yosys_netlist_is(std::string_view text) {
    const std::string_view head = text.substr(0, 64u << 10);
    return str_trim_left(head).starts_with('{') && head.find("\"creator\": \"Yosys") != std::string_view::npos && head.find("\"num_cells_by_type\"") == std::string_view::npos &&
           head.find("\"modules\"") != std::string_view::npos;
}

bool yosys_netlist_read(std::string_view text, ModuleUse* out, std::string* why) {
    json::Doc d;
    if (!d.parse(std::string(text))) return *why = "not whole JSON: " + d.error_where(), false;
    Netlist n;
    n.modules = d.root()["modules"];
    n.out = out;
    json::Value top;
    std::unordered_map<std::string_view, char> held;
    for (const json::Value m : n.modules) {
        const json::Value a = m["attributes"];
        if (is_true(a["blackbox"]) || is_true(a["whitebox"])) continue;
        n.design.emplace(m.key(), m);
        if (is_true(a["top"])) top = m;
    }
    if (!top.exists()) {  // (written before a top was chosen: the module that is in none, the one with the most cells)
        for (const auto& [name, m] : n.design)
            for (const json::Value c : m["cells"]) held[c["type"].str()] = 1;
        for (const json::Value m : n.modules)
            if (n.design.contains(m.key()) && !held.contains(m.key()) && (!top.exists() || m["cells"].size() > top["cells"].size())) top = m;
    }
    if (!top.exists()) return *why = "no module of the design in it", false;
    *out = {};
    out->tool = "yosys", out->rank = 2;
    out->add(0, module_name(top.key()), module_name(top.key()));
    const Place p = place_of(top["attributes"]["src"].str());
    out->nodes[0].file = p.file, out->nodes[0].line = p.first;
    n.design.erase(top.key());  // (never within itself)
    n.take(top, 0, 0);
    module_use_total(out);
    return true;
}

bool yosys_stat_is(std::string_view text) {
    if (str_trim_left(text).starts_with('{')) return text.find("\"num_cells_by_type\"") != std::string_view::npos;
    for (size_t at = text.find("=== "); at != std::string_view::npos; at = text.find("=== ", at + 4)) {
        const std::string_view line = text.substr(at, text.find('\n', at) - at);
        if (str_trim(line).ends_with(" ===") && (at == 0 || text[at - 1] == '\n' || text[at - 1] == ' ')) {
            const std::string_view more = text.substr(at, 4096);
            if (more.find("Number of cells:") != std::string_view::npos || more.find(" cells\n") != std::string_view::npos || more.find(" cells\r") != std::string_view::npos) return true;
        }
    }
    return false;
}

bool yosys_stat_read(std::string_view text, ModuleUse* out, std::string* why) {
    std::vector<Counted> mods;
    if (str_trim_left(text).starts_with('{')) {
        json::Doc d;
        if (!d.parse(std::string(text))) return *why = "not whole JSON: " + d.error_where(), false;
        for (const json::Value m : d.root()["modules"]) {
            const std::string_view name = m.key();
            Counted c{std::string(name.starts_with('\\') ? name.substr(1) : name), {}};
            for (const char* part : {"num_cells_by_type", "num_submodules_by_type"})
                for (const json::Value x : m[part]) c.cells.emplace_back(x.key().starts_with('\\') ? x.key().substr(1) : x.key(), x.number());
            mods.push_back(std::move(c));
        }
        return tree_of(mods, out, why);
    }
    // "=== name ===", then under "25 cells" (or "Number of cells:  25") a
    // line a type, "9   SB_LUT4" (or "SB_LUT4   9"; with an area between);
    // under "2 submodules" the modules in it. The last section, the whole
    // design's, is what the others come to.
    bool counting = false;
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        const std::string_view t = str_trim(text.substr(0, nl));
        text = nl == std::string_view::npos ? std::string_view() : text.substr(nl + 1);
        if (t.starts_with("=== ") && t.ends_with(" ===")) {
            const std::string_view name = str_trim(t.substr(4, t.size() - 8));
            if (name == "design hierarchy") break;
            // (Stat run twice, before and after a pass: the later one's.)
            std::erase_if(mods, [&](const Counted& c) { return c.name == name; });
            mods.push_back({std::string(name), {}});
            counting = false;
            continue;
        }
        if (mods.empty()) continue;
        std::vector<std::string_view> w;
        for (size_t at = 0; (at = t.find_first_not_of(" \t", at)) != std::string_view::npos;) {
            const size_t stop = std::min(t.find_first_of(" \t", at), t.size());
            w.push_back(t.substr(at, stop - at));
            at = stop;
        }
        double n = 0, area = 0;
        if (t.starts_with("Number of cells:") || (w.size() >= 2 && (w.back() == "cells" || w.back() == "submodules") && a_number(w[0], &n))) {
            counting = true;
            continue;
        }
        if (!counting) continue;
        const bool with_area = w.size() == 3 && (a_number(w[1], &area) || w[1] == "-");
        if ((w.size() == 2 || with_area) && a_number(w[0], &n)) mods.back().cells.emplace_back(w.back(), n);
        else if ((w.size() == 2 || (w.size() == 3 && a_number(w[2], &area))) && a_number(w[1], &n)) mods.back().cells.emplace_back(w[0], n);
        else counting = false;
    }
    return tree_of(mods, out, why);
}

}  // namespace blit
