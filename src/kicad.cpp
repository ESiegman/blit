// (kicad.hpp)
#include "kicad.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <set>
#include <tuple>

namespace blit {

const std::string& Sx::head() const {
    static const std::string none;
    return is_list && !list.empty() && !list[0].is_list ? list[0].atom : none;
}

const Sx* Sx::get(std::string_view key) const {
    for (const Sx& e : list)
        if (e.is_list && e.head() == key) return &e;
    return nullptr;
}

std::vector<const Sx*> Sx::all(std::string_view key) const {
    std::vector<const Sx*> out;
    for (const Sx& e : list)
        if (e.is_list && e.head() == key) out.push_back(&e);
    return out;
}

std::string Sx::str(size_t i) const { return i < list.size() && !list[i].is_list ? list[i].atom : std::string(); }
double Sx::num(size_t i) const { return std::strtod(str(i).c_str(), nullptr); }

Sx sx_parse(std::string_view t) {
    std::vector<Sx> stack(1);
    stack[0].is_list = true;
    u32 line = 1;
    for (size_t i = 0; i < t.size();) {
        const char c = t[i];
        if (c == '\n') ++line;
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            ++i;
            continue;
        }
        if (c == '(') {
            Sx l;
            l.is_list = true, l.line = line;
            stack.push_back(std::move(l));
            ++i;
        } else if (c == ')') {
            if (stack.size() > 1) {
                Sx l = std::move(stack.back());
                stack.pop_back();
                stack.back().list.push_back(std::move(l));
            }
            ++i;
        } else {
            Sx a;
            a.line = line;
            if (c == '"') {
                for (++i; i < t.size() && t[i] != '"'; ++i) {
                    if (t[i] == '\\' && i + 1 < t.size()) {
                        ++i;
                        a.atom += t[i] == 'n' ? '\n' : t[i];
                    } else {
                        if (t[i] == '\n') ++line;
                        a.atom += t[i];
                    }
                }
                ++i;
            } else {
                const size_t s = i;
                while (i < t.size() && t[i] != '(' && t[i] != ')' && t[i] != ' ' && t[i] != '\t' && t[i] != '\n' && t[i] != '\r' && t[i] != '"') ++i;
                a.atom = std::string(t.substr(s, i - s));
            }
            stack.back().list.push_back(std::move(a));
        }
    }
    while (stack.size() > 1) {  // (an unclosed list: closed here)
        Sx l = std::move(stack.back());
        stack.pop_back();
        stack.back().list.push_back(std::move(l));
    }
    if (stack[0].list.size() == 1 && stack[0].list[0].is_list) return std::move(stack[0].list[0]);
    return std::move(stack[0]);
}

std::string kicad_port_pin(std::string_view n) {
    if (n.size() < 3 || n[0] != 'P' || n[1] < 'A' || n[1] > 'K') return {};
    size_t i = 2;
    while (i < n.size() && i < 4 && n[i] >= '0' && n[i] <= '9') ++i;
    if (i == 2 || (i < n.size() && ((n[i] >= '0' && n[i] <= '9') || (n[i] >= 'A' && n[i] <= 'Z') || (n[i] >= 'a' && n[i] <= 'z')))) return {};
    return std::string(n.substr(0, i));
}

namespace {

// "R2" before "R10"; "2" before "10".
bool natural_less(std::string_view a, std::string_view b) {
    size_t i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        const bool da = a[i] >= '0' && a[i] <= '9', db = b[j] >= '0' && b[j] <= '9';
        if (da && db) {
            size_t ie = i, je = j;
            while (ie < a.size() && a[ie] >= '0' && a[ie] <= '9') ++ie;
            while (je < b.size() && b[je] >= '0' && b[je] <= '9') ++je;
            const unsigned long long x = std::strtoull(std::string(a.substr(i, ie - i)).c_str(), nullptr, 10), y = std::strtoull(std::string(b.substr(j, je - j)).c_str(), nullptr, 10);
            if (x != y) return x < y;
            i = ie, j = je;
            continue;
        }
        if (a[i] != b[j]) return a[i] < b[j];
        ++i, ++j;
    }
    return a.size() - i < b.size() - j;
}

bool node_less(const KicadNode& a, const KicadNode& b) {
    if (a.ref != b.ref) return natural_less(a.ref, b.ref);
    return natural_less(a.pin, b.pin);
}

void finish(KicadDesign& d) {
    for (KicadNet& n : d.nets) std::sort(n.nodes.begin(), n.nodes.end(), node_less);
    std::sort(d.nets.begin(), d.nets.end(), [](const KicadNet& a, const KicadNet& b) { return a.name < b.name; });
    std::sort(d.parts.begin(), d.parts.end(), [](const KicadPart& a, const KicadPart& b) { return natural_less(a.ref, b.ref); });
}

}  // namespace

bool kicad_unconnected(const KicadNet& n) { return n.nodes.size() <= 1 && n.name.starts_with("unconnected-"); }

KicadDesign kicad_netlist(std::string_view text) {
    KicadDesign d;
    const Sx root = sx_parse(text);
    if (const Sx* comps = root.get("components"))
        for (const Sx* c : comps->all("comp")) {
            KicadPart p;
            p.ref = c->get("ref") ? c->get("ref")->str(1) : "";
            if (p.ref.empty() || p.ref[0] == '#') continue;
            p.value = c->get("value") ? c->get("value")->str(1) : "";
            p.footprint = c->get("footprint") ? c->get("footprint")->str(1) : "";
            if (const Sx* ls = c->get("libsource")) p.lib = (ls->get("lib") ? ls->get("lib")->str(1) : "") + ":" + (ls->get("part") ? ls->get("part")->str(1) : "");
            if (const Sx* sp = c->get("sheetpath")) p.sheet = sp->get("names") ? sp->get("names")->str(1) : "";
            d.parts.push_back(std::move(p));
        }
    if (const Sx* nets = root.get("nets"))
        for (const Sx* n : nets->all("net")) {
            KicadNet net;
            net.name = n->get("name") ? n->get("name")->str(1) : "";
            for (const Sx* x : n->all("node")) {
                KicadNode k;
                k.ref = x->get("ref") ? x->get("ref")->str(1) : "";
                k.pin = x->get("pin") ? x->get("pin")->str(1) : "";
                k.name = x->get("pinfunction") ? x->get("pinfunction")->str(1) : "";
                k.type = x->get("pintype") ? x->get("pintype")->str(1) : "";
                if (k.type.ends_with("+no_connect")) k.type.resize(k.type.size() - 11);
                if (!k.ref.empty() && k.ref[0] != '#') net.nodes.push_back(std::move(k));
            }
            if (!net.nodes.empty()) d.nets.push_back(std::move(net));
        }
    finish(d);
    return d;
}

namespace {

struct LibPin {
    std::string number, name, type;
    double x = 0, y = 0;
    int unit = 0, style = 0;
};
struct LibSym {
    std::vector<LibPin> pins;
    bool power = false;
};

i64 grid(double mm) { return static_cast<i64>(std::llround(mm * 10000)); }

struct Seg {
    i64 ax, ay, bx, by;
    u32 node;
};

bool on_middle(const Seg& s, i64 x, i64 y) {
    if ((x == s.ax && y == s.ay) || (x == s.bx && y == s.by)) return false;
    if (x < std::min(s.ax, s.bx) || x > std::max(s.ax, s.bx) || y < std::min(s.ay, s.by) || y > std::max(s.ay, s.by)) return false;
    return (s.bx - s.ax) * (y - s.ay) - (s.by - s.ay) * (x - s.ax) == 0;
}

struct Reader {
    const std::function<std::string(const std::string&)>& read;
    std::vector<u32> parent;
    std::map<std::tuple<u32, i64, i64>, u32> points;
    std::map<std::string, u32> names;
    struct Naming {
        int rank;
        std::string name;
        u32 node;
    };
    std::vector<Naming> namings;
    struct PinAt {
        KicadNode node;
        u32 at;
    };
    std::vector<PinAt> pins;
    std::set<std::string> refs;
    KicadDesign out;
    u32 insts = 0;
    bool told_bus = false;

    explicit Reader(const std::function<std::string(const std::string&)>& r) : read(r) {}
    u32 add() {
        parent.push_back(static_cast<u32>(parent.size()));
        return static_cast<u32>(parent.size() - 1);
    }
    u32 find(u32 a) {
        while (parent[a] != a) a = parent[a] = parent[parent[a]];
        return a;
    }
    void join(u32 a, u32 b) {
        a = find(a), b = find(b);
        if (a != b) parent[std::max(a, b)] = std::min(a, b);
    }
    u32 point(u32 inst, i64 x, i64 y) {
        auto [it, fresh] = points.try_emplace({inst, x, y}, 0);
        if (fresh) it->second = add();
        return it->second;
    }
    u32 named(const std::string& key) {
        auto [it, fresh] = names.try_emplace(key, 0);
        if (fresh) it->second = add();
        return it->second;
    }

    void sheet(const Sx& s, const std::string& path, const std::string& sheet_names, u32 inst, int depth) {
        std::map<std::string, LibSym> lib;
        if (const Sx* ls = s.get("lib_symbols"))
            for (const Sx* sym : ls->all("symbol")) {
                LibSym& L = lib[sym->str(1)];
                L.power = sym->get("power") != nullptr;
                for (const Sx* u : sym->all("symbol")) {
                    // "Name_U_B": its unit (0: every unit's) and body style (0: both).
                    const std::string un = u->str(1);
                    const size_t b = un.rfind('_'), a = b == std::string::npos || b == 0 ? std::string::npos : un.rfind('_', b - 1);
                    const int unit = a == std::string::npos ? 0 : std::atoi(un.c_str() + a + 1), style = b == std::string::npos ? 0 : std::atoi(un.c_str() + b + 1);
                    for (const Sx* p : u->all("pin")) {
                        LibPin lp;
                        lp.type = p->str(1);
                        if (const Sx* at = p->get("at")) lp.x = at->num(1), lp.y = at->num(2);
                        lp.name = p->get("name") ? p->get("name")->str(1) : "";
                        lp.number = p->get("number") ? p->get("number")->str(1) : "";
                        lp.unit = unit, lp.style = style;
                        L.pins.push_back(std::move(lp));
                    }
                }
            }
        std::vector<Seg> segs;
        for (const Sx* w : s.all("wire")) {
            const Sx* pts = w->get("pts");
            if (!pts) continue;
            const std::vector<const Sx*> xy = pts->all("xy");
            for (size_t k = 0; k + 1 < xy.size(); ++k) {
                Seg g{grid(xy[k]->num(1)), grid(xy[k]->num(2)), grid(xy[k + 1]->num(1)), grid(xy[k + 1]->num(2)), 0};
                g.node = point(inst, g.ax, g.ay);
                join(g.node, point(inst, g.bx, g.by));
                segs.push_back(g);
            }
        }
        if (!told_bus && (s.get("bus") || s.get("bus_entry"))) {
            out.notes.push_back("buses are not followed: a net carried on a bus is split where it enters it");
            told_bus = true;
        }
        // A junction or a label on a wire's middle joins it (a pin there does not, nor a wire's end: as KiCad has it).
        auto touch = [&](i64 x, i64 y) {
            const u32 n = point(inst, x, y);
            for (const Seg& g : segs)
                if (on_middle(g, x, y)) join(n, g.node);
            return n;
        };
        for (const Sx* j : s.all("junction"))
            if (const Sx* at = j->get("at")) touch(grid(at->num(1)), grid(at->num(2)));
        const std::string in = std::to_string(inst);
        for (const char* kind : {"label", "global_label", "hierarchical_label"})
            for (const Sx* l : s.all(kind)) {
                const Sx* at = l->get("at");
                if (!at) continue;
                const std::string name = l->str(1);
                const u32 n = touch(grid(at->num(1)), grid(at->num(2)));
                const std::string_view k = kind;
                const std::string key = k == "label" ? "L:" + in + ":" + name : k == "global_label" ? "G:" + name : "H:" + in + ":" + name;
                join(n, named(key));
                namings.push_back({k == "global_label" ? 1 : k == "label" ? 2 : 3 + depth, k == "global_label" ? name : sheet_names + name, n});
            }
        for (const Sx* sym : s.all("symbol")) {
            const Sx* at = sym->get("at");
            if (!at) continue;
            std::string id = sym->get("lib_name") ? sym->get("lib_name")->str(1) : "";
            if (id.empty() && sym->get("lib_id")) id = sym->get("lib_id")->str(1);
            const auto L = lib.find(id);
            if (L == lib.end()) {
                out.notes.push_back(id + ": not in the schematic's own library, its pins not read");
                continue;
            }
            std::string ref, value, footprint;
            for (const Sx* p : sym->all("property")) {
                if (p->str(1) == "Reference") ref = p->str(2);
                else if (p->str(1) == "Value") value = p->str(2);
                else if (p->str(1) == "Footprint") footprint = p->str(2);
            }
            if (const Sx* insts_ = sym->get("instances"))
                for (const Sx* proj : insts_->all("project"))
                    for (const Sx* pp : proj->all("path"))
                        if (pp->str(1) == path && pp->get("reference")) ref = pp->get("reference")->str(1);
            const int unit = sym->get("unit") ? std::atoi(sym->get("unit")->str(1).c_str()) : 1;
            const Sx* bs = sym->get("body_style") ? sym->get("body_style") : sym->get("convert");
            const int style = bs ? std::atoi(bs->str(1).c_str()) : 1;
            const double X = at->num(1), Y = at->num(2), rot = at->num(3) * M_PI / 180;
            const std::string mirror = sym->get("mirror") ? sym->get("mirror")->str(1) : "";
            for (const LibPin& p : L->second.pins) {
                if ((p.unit != 0 && p.unit != unit) || (p.style != 0 && p.style != style)) continue;
                // Turned (anticlockwise, the library's y up), then mirrored; the sheet's y is down.
                double rx = p.x * std::cos(rot) - p.y * std::sin(rot), ry = p.x * std::sin(rot) + p.y * std::cos(rot);
                if (mirror == "x") ry = -ry;
                if (mirror == "y") rx = -rx;
                const u32 n = point(inst, grid(X + rx), grid(Y - ry));
                if (L->second.power) {
                    join(n, named("G:" + value));
                    namings.push_back({0, value, n});
                    continue;
                }
                pins.push_back({{ref, p.number, p.name, p.type}, n});
            }
            if (!L->second.power && !ref.empty() && ref[0] != '#' && refs.insert(ref).second) {
                std::string lib_id = sym->get("lib_id") ? sym->get("lib_id")->str(1) : id;
                out.parts.push_back({ref, value, lib_id, footprint, sheet_names});
            }
        }
        for (const Sx* sh : s.all("sheet")) {
            std::string file, name;
            for (const Sx* p : sh->all("property")) {
                if (p->str(1) == "Sheetfile" || p->str(1) == "Sheet file") file = p->str(2);
                else if (p->str(1) == "Sheetname" || p->str(1) == "Sheet name") name = p->str(2);
            }
            const std::string uuid = sh->get("uuid") ? sh->get("uuid")->str(1) : name;
            const u32 child = ++insts;
            const std::string cin = std::to_string(child);
            for (const Sx* p : sh->all("pin")) {
                const Sx* pat = p->get("at");
                if (!pat) continue;
                join(touch(grid(pat->num(1)), grid(pat->num(2))), named("H:" + cin + ":" + p->str(1)));
            }
            if (depth > 16) continue;
            const std::string text = file.empty() ? std::string() : read(file);
            if (text.empty()) {
                out.notes.push_back("sheet " + name + ": " + (file.empty() ? "no file named" : file + " not found") + ", not followed");
                continue;
            }
            sheet(sx_parse(text), path + "/" + uuid, sheet_names + name + "/", child, depth + 1);
        }
    }
};

}  // namespace

KicadDesign kicad_schematic(std::string_view root_text, const std::function<std::string(const std::string&)>& read_sheet) {
    Reader r(read_sheet);
    const Sx root = sx_parse(root_text);
    const std::string uuid = root.get("uuid") ? root.get("uuid")->str(1) : "";
    r.sheet(root, "/" + uuid, "/", 0, 0);
    std::map<u32, KicadNet> nets;
    for (const Reader::PinAt& p : r.pins) nets[r.find(p.at)].nodes.push_back(p.node);
    std::map<u32, const Reader::Naming*> best;
    for (const Reader::Naming& n : r.namings) {
        const Reader::Naming*& b = best[r.find(n.node)];
        if (!b || n.rank < b->rank || (n.rank == b->rank && n.name < b->name)) b = &n;
    }
    for (auto& [root_node, net] : nets) {
        std::sort(net.nodes.begin(), net.nodes.end(), node_less);
        if (const auto b = best.find(root_node); b != best.end()) net.name = b->second->name;
        else {
            // KiCad's own names: a pin with a name first, then by reference.
            const KicadNode* n = &net.nodes[0];
            for (const KicadNode& k : net.nodes)
                if (k.name != "~" && !k.name.empty() && (n->name == "~" || n->name.empty() || node_less(k, *n))) n = &k;
            const bool named_pin = n->name != "~" && !n->name.empty();
            net.name = net.nodes.size() == 1 ? "unconnected-(" + n->ref + "-" + (named_pin ? n->name + "-" : std::string()) + "Pad" + n->pin + ")"
                                             : "Net-(" + n->ref + "-" + (named_pin ? n->name : "Pad" + n->pin) + ")";
        }
        r.out.nets.push_back(std::move(net));
    }
    finish(r.out);
    return std::move(r.out);
}

namespace {

std::vector<std::string> tokens(std::string_view s) {
    std::vector<std::string> out;
    std::string w;
    for (const char c : s) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) w += static_cast<char>(c >= 'a' && c <= 'z' ? c - 32 : c);
        else if (!w.empty()) out.push_back(std::move(w)), w.clear();
    }
    if (!w.empty()) out.push_back(std::move(w));
    return out;
}

bool has(const std::vector<std::string>& v, std::string_view w) { return std::find(v.begin(), v.end(), w) != v.end(); }

bool net_named(const std::string& n) { return !n.empty() && !n.starts_with("Net-(") && !n.starts_with("unconnected-"); }

bool port_less(const std::string& a, const std::string& b) {
    if (a.size() < 2 || b.size() < 2 || a[1] != b[1]) return a < b;
    return std::atoi(a.c_str() + 2) < std::atoi(b.c_str() + 2);
}

}  // namespace

KicadIocCheck kicad_check_ioc(const KicadDesign& d, const std::vector<IocPin>& ioc_pins, const std::string& part) {
    KicadIocCheck c;
    // The MCU: the part with the most port pins (one whose value or library names the .ioc's part, first).
    std::map<std::string, int> ports;
    for (const KicadNet& n : d.nets)
        for (const KicadNode& k : n.nodes)
            if (!kicad_port_pin(k.name).empty()) ++ports[k.ref];
    const std::string stem = part.substr(0, std::min<size_t>(part.size(), 9));
    int best = -1;
    for (const KicadPart& p : d.parts) {
        const auto it = ports.find(p.ref);
        if (it == ports.end() || it->second < 4) continue;
        const bool named = !stem.empty() && (p.value.find(stem) != std::string::npos || p.lib.find(stem) != std::string::npos);
        const int score = it->second + (named ? 100000 : 0);
        if (score > best) best = score, c.mcu = p.ref, c.value = p.value;
    }
    if (c.mcu.empty()) {
        c.why = "no part in the schematic has port pins (PA0, PB1, ...): no STM32 to check";
        return c;
    }
    std::map<std::string, const IocPin*> by_port;
    for (const IocPin& p : ioc_pins)
        if (!p.virt && !p.signal.empty())
            if (const std::string k = kicad_port_pin(p.name); !k.empty()) by_port[k] = &p;
    std::map<std::string, KicadPinCheck> rows;
    for (const KicadNet& n : d.nets)
        for (const KicadNode& k : n.nodes) {
            if (k.ref != c.mcu) continue;
            const std::string port = kicad_port_pin(k.name);
            if (port.empty() || rows.count(port)) continue;
            KicadPinCheck r;
            r.pin = port, r.number = k.pin;
            if (net_named(n.name)) r.net = n.name;
            for (const KicadNode& o : n.nodes)
                if (o.ref != c.mcu) r.to.push_back(o.ref + " pin " + o.pin + (o.name.empty() || o.name == "~" || o.name.starts_with("Pin_") ? "" : " (" + o.name + ")"));
            if (const auto it = by_port.find(port); it != by_port.end()) r.signal = it->second->signal, r.label = it->second->label;
            const bool wired = !r.to.empty() || !r.net.empty();
            if (r.signal.empty() && !wired) continue;
            const std::string where = !r.net.empty() ? "net " + r.net : r.to.empty() ? std::string() : r.to.front();
            if (!r.signal.empty() && !wired) r.severity = 2, r.note = "the .ioc makes it " + r.signal + ", the schematic connects it to nothing";
            else if (r.signal.empty()) r.severity = 2, r.note = "wired to " + (r.to.empty() ? "net " + r.net + " (no other pin)" : r.to.front() + (r.net.empty() ? "" : " (net " + r.net + ")")) + ", free in the .ioc";
            else if (!r.net.empty()) {
                const std::vector<std::string> nt = tokens(r.net.substr(r.net.rfind('/') == std::string::npos ? 0 : r.net.rfind('/') + 1));
                const std::string role = r.signal.substr(r.signal.rfind('_') + 1);
                static const std::pair<const char*, const char*> crossed[] = {{"SDA", "SCL"}, {"SCL", "SDA"}, {"MOSI", "MISO"}, {"MISO", "MOSI"}};
                for (const auto& [a, b] : crossed)
                    if (role == a && has(nt, b) && !has(nt, a)) r.severity = 2, r.note = where + " on " + r.signal + ": " + a + " and " + b + " crossed?";
                if (!r.severity && ((role == "TX" && has(nt, "RX") && !has(nt, "TX")) || (role == "RX" && has(nt, "TX") && !has(nt, "RX"))))
                    r.severity = 3, r.note = where + " on " + r.signal + ": named from the other end, or crossed?";
                if (!r.severity && !r.label.empty()) {
                    bool all = true;
                    for (const std::string& w : tokens(r.label)) all = all && has(nt, w);
                    if (!all) r.severity = 3, r.note = "named " + r.label + " in the .ioc, " + r.net + " in the schematic";
                }
            }
            rows[port] = std::move(r);
        }
    for (const auto& [port, p] : by_port)
        if (!rows.count(port)) {
            bool on = false;
            for (const KicadNet& n : d.nets)
                for (const KicadNode& k : n.nodes) on = on || (k.ref == c.mcu && kicad_port_pin(k.name) == port);
            if (on) continue;  // (a pin found above, fine, or not wired and free)
            KicadPinCheck r;
            r.pin = port, r.signal = p->signal, r.label = p->label, r.severity = 2;
            r.note = "not a pin of " + c.mcu + "'s symbol (another package?)";
            rows[port] = std::move(r);
        }
    for (auto& [port, r] : rows) c.pins.push_back(std::move(r));
    std::sort(c.pins.begin(), c.pins.end(), [](const KicadPinCheck& a, const KicadPinCheck& b) { return port_less(a.pin, b.pin); });
    return c;
}

std::string kicad_check_markdown(const KicadIocCheck& c, const std::string& schematic, const std::string& ioc) {
    std::string md = "# " + schematic + " against " + ioc + "\n\n";
    if (c.mcu.empty()) return md + c.why + ".\n";
    size_t warn = 0, note = 0;
    for (const KicadPinCheck& p : c.pins) warn += p.severity == 2, note += p.severity == 3;
    md += "The MCU is " + c.mcu + " (" + c.value + "). " + std::to_string(c.pins.size()) + (c.pins.size() == 1 ? " pin is" : " pins are") + " assigned in the .ioc or wired in the schematic: ";
    md += warn == 0 && note == 0 ? "they agree.\n\n" : std::to_string(warn) + (warn == 1 ? " disagrees" : " disagree") + (note ? ", " + std::to_string(note) + " to look at" : std::string()) + ".\n\n";
    md += "| Pin | Number | The .ioc | Schematic net | Connected to | Check |\n|---|---:|---|---|---|---|\n";
    auto cell = [](std::string s) {
        for (size_t i = 0; (i = s.find('|', i)) != std::string::npos; i += 2) s.replace(i, 1, "\\|");
        return s.empty() ? std::string("\xE2\x80\x94") : s;
    };
    for (const KicadPinCheck& p : c.pins) {
        std::string to;
        for (const std::string& t : p.to) to += (to.empty() ? "" : ", ") + t;
        const std::string ioc_cell = p.signal + (p.label.empty() ? "" : " (" + p.label + ")");
        md += "| " + p.pin + " | " + cell(p.number) + " | " + cell(ioc_cell) + " | " + cell(p.net) + " | " + cell(to) + " | " +
              (p.severity == 0 ? std::string("\xE2\x9C\x93") : (p.severity == 2 ? "**" + cell(p.note) + "**" : cell(p.note))) + " |\n";
    }
    return md;
}

std::string kicad_design_markdown(const KicadDesign& d, const std::string& schematic) {
    std::string md = "# " + schematic + "\n\n";
    size_t open = 0;
    for (const KicadNet& n : d.nets) open += kicad_unconnected(n);
    md += std::to_string(d.parts.size()) + " parts, " + std::to_string(d.nets.size() - open) + " nets (and " + std::to_string(open) + " pins connected to nothing).\n";
    for (const std::string& n : d.notes) md += "\n> " + n + "\n";
    md += "\n## Parts\n\n| Reference | Value | Symbol | Footprint | Sheet |\n|---|---|---|---|---|\n";
    for (const KicadPart& p : d.parts) md += "| " + p.ref + " | " + p.value + " | " + p.lib + " | " + (p.footprint.empty() ? "\xE2\x80\x94" : p.footprint) + " | " + p.sheet + " |\n";
    md += "\n## Nets\n\n| Net | Pins |\n|---|---|\n";
    for (const KicadNet& n : d.nets) {
        if (kicad_unconnected(n)) continue;
        std::string pins;
        for (const KicadNode& k : n.nodes) pins += (pins.empty() ? "" : ", ") + k.ref + "." + k.pin + (k.name.empty() || k.name == "~" ? "" : " (" + k.name + ")");
        md += "| " + n.name + " | " + pins + " |\n";
    }
    return md;
}

}  // namespace blit
