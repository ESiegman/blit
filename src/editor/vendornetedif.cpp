// An EDIF 2 0 0 netlist as a Netlist (vendornet.hpp): its libraries' cells,
// each a module where it has contents, a primitive where it has only an
// interface. A name is the one it was renamed from ((rename q_3_ "q[3]")
// is q[3]). A port's array is said from its most significant bit, so its
// member 0 is the last of NlPort::bits.
#include <algorithm>
#include <cctype>

#include "vendornet.hpp"

namespace blit {

namespace {

bool same(std::string_view a, std::string_view lower) {
    if (a.size() != lower.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(a[i])) != lower[i]) return false;
    return true;
}

// The text's parentheses, names and strings, one after another.
class Lisp {
public:
    enum Kind : u8 { kEnd, kOpen, kClose, kWord, kString };
    explicit Lisp(std::string_view t) : t_(t) { next(); }

    Kind kind = kEnd;
    std::string_view word;  // (a string's: between its quotes)

    void next() {
        while (at_ < t_.size() && std::isspace(static_cast<unsigned char>(t_[at_]))) ++at_;
        if (at_ >= t_.size()) return void(kind = kEnd);
        const char c = t_[at_];
        if (c == '(' || c == ')') {
            kind = c == '(' ? kOpen : kClose;
            ++at_;
            return;
        }
        if (c == '"') {
            const size_t end = std::min(t_.find('"', at_ + 1), t_.size());
            kind = kString;
            word = t_.substr(at_ + 1, end - at_ - 1);
            at_ = std::min(end + 1, t_.size());
            return;
        }
        const size_t from = at_;
        while (at_ < t_.size() && !std::isspace(static_cast<unsigned char>(t_[at_])) && t_[at_] != '(' && t_[at_] != ')' && t_[at_] != '"') ++at_;
        kind = kWord;
        word = t_.substr(from, at_ - from);
    }
    // At a "(": into it, its first word the form's name ("" where it has none).
    std::string_view enter() {
        next();
        if (kind != kWord) return {};
        const std::string_view w = word;
        next();
        return w;
    }
    // Past the rest of the form it is in, and its ")".
    void leave() {
        for (int depth = 1; kind != kEnd;) {
            if (kind == kOpen) ++depth;
            const bool closed = kind == kClose && --depth == 0;
            next();
            if (closed) return;
        }
    }
    size_t line() const { return 1 + static_cast<size_t>(std::ranges::count(t_.substr(0, at_), '\n')); }

private:
    std::string_view t_;
    size_t at_ = 0;
};

struct Name {
    std::string_view id;  // as the rest of the file refers to it
    std::string shown;    // as the design does
};

// A string's %34% and the like, as the character it is.
std::string unescape(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%') {
            size_t j = i + 1;
            int n = 0;
            while (j < s.size() && j < i + 4 && std::isdigit(static_cast<unsigned char>(s[j]))) n = n * 10 + (s[j++] - '0');
            if (j > i + 1 && j < s.size() && s[j] == '%' && n >= 32 && n < 127) {
                out += static_cast<char>(n);
                i = j;
                continue;
            }
        }
        out += s[i];
    }
    return out;
}

// A name, renamed or not.
Name read_name(Lisp& l) {
    Name n;
    if (l.kind == Lisp::kWord) {
        n.id = l.word;
        n.shown = l.word.starts_with('&') ? l.word.substr(1) : l.word;
        l.next();
    } else if (l.kind == Lisp::kOpen) {
        const std::string_view form = l.enter();
        if (same(form, "rename")) {
            if (l.kind == Lisp::kWord) n.id = l.word, l.next();
            if (l.kind == Lisp::kString || l.kind == Lisp::kWord) n.shown = unescape(l.word);
        }
        if (n.shown.empty()) n.shown = n.id;
        l.leave();
    }
    return n;
}

struct Port {
    std::string_view id;
    std::string name;
    NlDir dir = NlDir::kIn;
    bool known = false;
    u32 width = 1;
    i64 offset = 0;
    bool upto = false;
};

struct Ref {
    std::string_view port, inst;  // (inst "": the cell's own port)
    u32 member = 0;
};

struct Net {
    std::string name;
    std::string src;
    u32 first = 0, count = 0;  // its refs
};

struct Inst {
    std::string_view id, cell, lib;
    NlCell out;
};

struct Cell {
    std::string_view id, lib;
    std::string name;
    std::vector<Port> ports;
    std::vector<Inst> insts;
    std::vector<Net> nets;
    std::vector<Ref> refs;
    std::string src;
    bool contents = false;
};

// "q[7:0]" or "q(0:7)": its name, and which way it counts.
void array_range(Port* p) {
    const std::string& s = p->name;
    if (s.empty() || (s.back() != ']' && s.back() != ')')) return;
    const size_t open = s.rfind(s.back() == ']' ? '[' : '(');
    const size_t colon = open == std::string::npos ? open : s.find(':', open);
    if (colon == std::string::npos || open == 0) return;
    const i64 left = std::atoll(s.c_str() + open + 1), right = std::atoll(s.c_str() + colon + 1);
    p->offset = std::min(left, right), p->upto = left < right;
    p->name.resize(open);
}

class Reader {
public:
    explicit Reader(std::string_view text) : l_(text) {}

    bool read(Netlist* out, std::string* why) {
        if (l_.kind != Lisp::kOpen || !same(l_.enter(), "edif")) return *why = "not an EDIF netlist", false;
        (void)read_name(l_);
        std::string_view top, top_lib;
        while (l_.kind == Lisp::kOpen) {
            const std::string_view form = l_.enter();
            if (same(form, "library") || same(form, "external")) library();
            else if (same(form, "design")) design(&top, &top_lib);
            else if (same(form, "status")) status(out);
            else l_.leave();
        }
        if (l_.kind == Lisp::kEnd) return *why = "it ends in the middle (line " + std::to_string(l_.line()) + "): the tool may still be writing it", false;
        return build(out, top, top_lib, why);
    }

private:
    void status(Netlist* out) {
        // (status (written (timeStamp ...) (program "Vivado" (version "2018.3")) ...))
        for (int depth = 1; l_.kind != Lisp::kEnd && depth > 0;) {
            if (l_.kind == Lisp::kOpen) {
                const std::string_view form = l_.enter();
                ++depth;
                if (same(form, "program") && l_.kind == Lisp::kString) out->creator = l_.word;
                else if (same(form, "version") && l_.kind == Lisp::kString && !out->creator.empty() && out->creator.find(' ') == std::string::npos) out->creator += " " + std::string(l_.word);
            } else {
                if (l_.kind == Lisp::kClose) --depth;
                l_.next();
            }
        }
    }
    void design(std::string_view* top, std::string_view* lib) {
        (void)read_name(l_);
        while (l_.kind == Lisp::kOpen)
            if (same(l_.enter(), "cellref")) cellref(top, lib);
            else l_.leave();
        l_.leave();
    }
    void cellref(std::string_view* cell, std::string_view* lib) {  // (in it)
        if (l_.kind == Lisp::kWord) *cell = l_.word, l_.next();
        while (l_.kind == Lisp::kOpen) {
            if (same(l_.enter(), "libraryref") && l_.kind == Lisp::kWord) *lib = l_.word;
            l_.leave();
        }
        l_.leave();
    }
    void library() {
        const std::string_view lib = read_name(l_).id;
        while (l_.kind == Lisp::kOpen)
            if (same(l_.enter(), "cell")) cell(lib);
            else l_.leave();
        l_.leave();
    }
    void cell(std::string_view lib) {
        Cell c;
        const Name n = read_name(l_);
        c.id = n.id, c.name = n.shown, c.lib = lib;
        while (l_.kind == Lisp::kOpen)
            if (same(l_.enter(), "view")) view(&c);
            else l_.leave();
        l_.leave();
        cells_.push_back(std::move(c));
    }
    void view(Cell* c) {
        (void)read_name(l_);
        while (l_.kind == Lisp::kOpen) {
            const std::string_view form = l_.enter();
            if (same(form, "interface")) {
                while (l_.kind == Lisp::kOpen)
                    if (same(l_.enter(), "port")) port(c);
                    else l_.leave();
                l_.leave();
            } else if (same(form, "contents")) {
                c->contents = true;
                while (l_.kind == Lisp::kOpen) {
                    const std::string_view what = l_.enter();
                    if (same(what, "instance")) instance(c);
                    else if (same(what, "net")) net(c);
                    else l_.leave();
                }
                l_.leave();
            } else {
                l_.leave();
            }
        }
        l_.leave();
    }
    void port(Cell* c) {
        Port p;
        if (l_.kind == Lisp::kOpen) {
            Lisp ahead = l_;
            if (same(ahead.enter(), "array")) {
                l_.enter();
                const Name n = read_name(l_);
                p.id = n.id, p.name = n.shown;
                if (l_.kind == Lisp::kWord) p.width = static_cast<u32>(std::clamp(std::atoll(std::string(l_.word).c_str()), 1ll, 1ll << 20));
                array_range(&p);
                l_.leave();
            }
        }
        if (p.id.empty()) {
            const Name n = read_name(l_);
            p.id = n.id, p.name = n.shown;
        }
        while (l_.kind == Lisp::kOpen) {
            if (same(l_.enter(), "direction") && l_.kind == Lisp::kWord) {
                p.known = true;
                p.dir = same(l_.word, "output") ? NlDir::kOut : same(l_.word, "inout") ? NlDir::kInOut : NlDir::kIn;
            }
            l_.leave();
        }
        l_.leave();
        c->ports.push_back(std::move(p));
    }
    void instance(Cell* c) {
        Inst i;
        const Name n = read_name(l_);
        i.id = n.id, i.out.name = n.shown;
        while (l_.kind == Lisp::kOpen) {
            const std::string_view form = l_.enter();
            if (same(form, "viewref")) {
                (void)read_name(l_);
                while (l_.kind == Lisp::kOpen)
                    if (same(l_.enter(), "cellref")) cellref(&i.cell, &i.lib);
                    else l_.leave();
                l_.leave();
            } else if (same(form, "cellref")) {
                cellref(&i.cell, &i.lib);
            } else if (same(form, "property")) {
                std::string key, value;
                property(&key, &value);
                if (same(key, "src")) i.out.src = std::move(value);
                else i.out.params.emplace_back(std::move(key), std::move(value));
            } else {
                l_.leave();
            }
        }
        l_.leave();
        c->insts.push_back(std::move(i));
    }
    void property(std::string* key, std::string* value) {
        *key = read_name(l_).shown;
        if (l_.kind == Lisp::kOpen) {  // (string "4'h8"), (integer 3), (boolean (true))
            l_.enter();
            if (l_.kind == Lisp::kString) *value = unescape(l_.word);
            else if (l_.kind == Lisp::kWord) *value = l_.word;
            else if (l_.kind == Lisp::kOpen) {
                *value = l_.enter();
                l_.leave();
            }
            l_.leave();
        }
        l_.leave();
    }
    void net(Cell* c) {
        Net n;
        n.name = read_name(l_).shown;
        n.first = static_cast<u32>(c->refs.size());
        while (l_.kind == Lisp::kOpen) {
            const std::string_view form = l_.enter();
            if (same(form, "joined")) {
                while (l_.kind == Lisp::kOpen) {
                    if (!same(l_.enter(), "portref")) {
                        l_.leave();
                        continue;
                    }
                    Ref r;
                    if (l_.kind == Lisp::kWord) {
                        r.port = l_.word;
                        l_.next();
                    } else if (l_.kind == Lisp::kOpen) {  // (member a 0)
                        l_.enter();
                        r.port = read_name(l_).id;
                        if (l_.kind == Lisp::kWord) r.member = static_cast<u32>(std::max(0, std::atoi(std::string(l_.word).c_str())));
                        l_.leave();
                    }
                    while (l_.kind == Lisp::kOpen) {
                        if (same(l_.enter(), "instanceref") && l_.kind == Lisp::kWord) r.inst = l_.word;
                        l_.leave();
                    }
                    l_.leave();
                    c->refs.push_back(r);
                }
                l_.leave();
            } else if (same(form, "property")) {
                std::string key, value;
                property(&key, &value);
                if (same(key, "src")) n.src = std::move(value);
            } else {
                l_.leave();
            }
        }
        l_.leave();
        n.count = static_cast<u32>(c->refs.size()) - n.first;
        c->nets.push_back(std::move(n));
    }

    bool build(Netlist* out, std::string_view top, std::string_view top_lib, std::string* why) {
        // (EDIF's names are the same in any case)
        auto low = [](std::string_view s) {
            std::string o(s);
            for (char& c : o) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return o;
        };
        std::unordered_map<std::string, u32> by_lib, by_id;
        for (u32 i = 0; i < cells_.size(); ++i) {
            by_lib[low(cells_[i].lib) + "/" + low(cells_[i].id)] = i;
            const auto [it, fresh] = by_id.try_emplace(low(cells_[i].id), i);
            if (!fresh && cells_[i].contents) it->second = i;
        }
        auto find = [&](std::string_view cell, std::string_view lib) -> const Cell* {
            if (const auto it = by_lib.find(low(lib) + "/" + low(cell)); it != by_lib.end()) return &cells_[it->second];
            const auto it = by_id.find(low(cell));
            return it == by_id.end() ? nullptr : &cells_[it->second];
        };
        // (two libraries may each have a module of one name: the later is told by its library, as a primitive called as a module is)
        std::unordered_map<std::string, u32> taken;
        for (Cell& c : cells_)
            if (c.contents && taken[c.name]++) c.name += " (" + std::string(c.lib) + ")";
        for (Cell& c : cells_)
            if (!c.contents && taken.contains(c.name)) c.name += " (" + std::string(c.lib) + ")";
        std::vector<VendorUnsure> unsure;
        for (Cell& c : cells_) {
            if (!c.contents) continue;
            NlModule m;
            m.name = m.shown = c.name;
            i64 next = 2;
            // Each port's and instance's pins, by their names in the file.
            std::unordered_map<std::string_view, u32> port_at, inst_at;
            for (Port& p : c.ports) {
                port_at[p.id] = static_cast<u32>(m.ports.size());
                NlPort np;
                np.name = p.name, np.dir = p.dir, np.offset = p.offset, np.upto = p.upto;
                np.bits.resize(p.width);
                for (i64& b : np.bits) b = next++;
                m.ports.push_back(std::move(np));
            }
            std::vector<const Cell*> types;
            std::vector<std::vector<int>> conn_of;  // (by the type's ports; by conn where the type is not in the file)
            for (Inst& i : c.insts) {
                inst_at[i.id] = static_cast<u32>(m.cells.size());
                const Cell* t = find(i.cell, i.lib);
                types.push_back(t);
                conn_of.emplace_back(t ? t->ports.size() : 0, -1);
                i.out.type = t ? t->name : std::string(i.cell);
                m.cells.push_back(std::move(i.out));
            }
            std::unordered_map<const Cell*, std::unordered_map<std::string_view, u32>> ports_of;
            auto pin = [&](const Ref& r) -> i64* {
                if (r.inst.empty()) {
                    const auto it = port_at.find(r.port);
                    if (it == port_at.end()) return nullptr;
                    std::vector<i64>& bits = m.ports[it->second].bits;
                    return r.member < bits.size() ? &bits[bits.size() - 1 - r.member] : nullptr;
                }
                const auto at = inst_at.find(r.inst);
                if (at == inst_at.end()) return nullptr;
                NlCell& cell = m.cells[at->second];
                const Cell* t = types[at->second];
                int conn = -1;
                if (t) {
                    auto& names = ports_of[t];
                    if (names.empty())
                        for (u32 k = 0; k < t->ports.size(); ++k) names[t->ports[k].id] = k;
                    const auto it = names.find(r.port);
                    if (it == names.end()) return nullptr;
                    int& slot = conn_of[at->second][it->second];
                    if (slot < 0) {
                        const Port& p = t->ports[it->second];
                        slot = static_cast<int>(cell.conns.size());
                        NlConn k;
                        k.port = p.name, k.dir = p.dir;
                        k.bits.resize(p.width);
                        for (i64& b : k.bits) b = next++;
                        if (!p.known) unsure.push_back({static_cast<u32>(out->modules.size()), at->second, static_cast<u32>(slot)});
                        cell.conns.push_back(std::move(k));
                    }
                    conn = slot;
                } else {  // (its cell is not in the file: a pin as wide as it is wired)
                    for (size_t k = 0; k < cell.conns.size(); ++k)
                        if (cell.conns[k].port == r.port) conn = static_cast<int>(k);
                    if (conn < 0) {
                        conn = static_cast<int>(cell.conns.size());
                        NlConn k;
                        k.port = r.port;
                        unsure.push_back({static_cast<u32>(out->modules.size()), at->second, static_cast<u32>(conn)});
                        cell.conns.push_back(std::move(k));
                    }
                    std::vector<i64>& bits = cell.conns[static_cast<size_t>(conn)].bits;
                    while (bits.size() <= std::min<u32>(r.member, 1u << 16)) bits.insert(bits.begin(), next++);
                }
                std::vector<i64>& bits = cell.conns[static_cast<size_t>(conn)].bits;
                return r.member < bits.size() ? &bits[bits.size() - 1 - r.member] : nullptr;
            };
            for (Net& n : c.nets) {
                const i64 bit = next++;
                for (u32 k = 0; k < n.count; ++k)
                    if (i64* b = pin(c.refs[n.first + k])) *b = bit;
                NlNet nn;
                nn.name = std::move(n.name), nn.src = std::move(n.src);
                nn.bits = {bit};
                m.nets.push_back(std::move(nn));
            }
            m.top = !top.empty() && low(c.id) == low(top) && (top_lib.empty() || low(c.lib) == low(top_lib));
            out->modules.push_back(std::move(m));
        }
        if (out->modules.empty()) return *why = "no cell of it has anything in it", false;
        vendor_finish(out, unsure);
        return true;
    }

    Lisp l_;
    std::vector<Cell> cells_;
};

}  // namespace

bool vendor_read_edif(std::string_view text, Netlist* out, std::string* why) { return Reader(text).read(out, why); }

}  // namespace blit
