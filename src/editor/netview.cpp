#include "netview.hpp"

#include <algorithm>
#include <cctype>
#include <functional>
#include <map>
#include <set>

#include "timingpaths.hpp"

namespace blit {

namespace {

u64 key_of(u32 a, u64 b) { return (static_cast<u64>(a) << 32) ^ b; }

std::string low(std::string_view s) {
    std::string o(s);
    for (char& c : o) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return o;
}

}  // namespace

NetView::NetView(std::shared_ptr<const Netlist> nl, std::unordered_map<std::string, std::string> places) : nl_(std::move(nl)), places_(std::move(places)) {
    index_.resize(nl_->modules.size());
    u32 top = 0;
    for (u32 i = 0; i < nl_->modules.size(); ++i) {
        modules_.try_emplace(nl_->modules[i].name, i);
        if (nl_->modules[i].top) top = i;
    }
    insts_.push_back({0, 0, top, {}, 0});
}

NetView::Index& NetView::index(u32 module) {
    Index& x = index_[module];
    if (x.made) return x;
    x.made = true;
    const NlModule& m = nl_->modules[module];
    for (u32 p = 0; p < m.ports.size(); ++p)
        for (u32 b = 0; b < m.ports[p].bits.size(); ++b)
            if (m.ports[p].bits[b] >= 0) x.pins.push_back({m.ports[p].bits[b], kPort, p, b});
    for (u32 c = 0; c < m.cells.size(); ++c)
        for (u32 k = 0; k < m.cells[c].conns.size(); ++k)
            for (u32 b = 0; b < m.cells[c].conns[k].bits.size(); ++b)
                if (m.cells[c].conns[k].bits[b] >= 0) x.pins.push_back({m.cells[c].conns[k].bits[b], c, k, b});
    std::ranges::stable_sort(x.pins, {}, &Pin::bit);
    for (u32 n = 0; n < m.nets.size(); ++n)
        for (u32 b = 0; b < m.nets[n].bits.size(); ++b)
            if (m.nets[n].bits[b] >= 0) x.nets.push_back({m.nets[n].bits[b], n, b});
    std::ranges::stable_sort(x.nets, {}, &NameAt::bit);
    return x;
}

std::pair<const NetView::Pin*, const NetView::Pin*> NetView::pins_of(u32 module, i64 bit) {
    const std::vector<Pin>& all = index(module).pins;
    const auto r = std::ranges::equal_range(all, bit, {}, &Pin::bit);
    return {all.data() + (r.begin() - all.begin()), all.data() + (r.end() - all.begin())};
}

const std::unordered_map<std::string_view, u32>& NetView::names_of(u32 module) {
    Index& x = index_[module];
    if (!x.named) {
        x.named = true;
        const NlModule& m = nl_->modules[module];
        x.cells.reserve(m.cells.size());
        for (u32 c = 0; c < m.cells.size(); ++c) x.cells.try_emplace(m.cells[c].name, c);
    }
    return x.cells;
}

std::string NetView::name_of(NetCell c) const {
    const std::string& in = insts_[c.inst].path;
    const std::string& own = mod(c.inst).cells[c.cell].name;
    return in.empty() ? own : in + "/" + own;
}

// The instance a cell is (none: a primitive).
std::optional<u32> NetView::child(NetCell c) {
    const NlCell& cell = mod(c.inst).cells[c.cell];
    if (!cell.submodule) return std::nullopt;
    const auto [it, fresh] = children_.try_emplace(key_of(c.inst, c.cell), static_cast<u32>(insts_.size()));
    if (fresh) {
        const auto m = modules_.find(cell.type);
        // (a module that has itself in it, in a damaged file: not gone into)
        if (m == modules_.end() || insts_[c.inst].depth > 200) {
            children_.erase(it);
            return std::nullopt;
        }
        insts_.push_back({c.inst, c.cell, m->second, name_of(c), insts_[c.inst].depth + 1});
    }
    return children_.at(key_of(c.inst, c.cell));
}

// A bit's net's name in its module, its place in a bus after it unless the
// whole bus is meant.
std::string NetView::bit_name(u32 module, i64 bit, bool whole) {
    const std::vector<NameAt>& all = index(module).nets;
    const NlModule& m = nl_->modules[module];
    std::string hidden;
    for (auto it = std::ranges::lower_bound(all, bit, {}, &NameAt::bit); it != all.end() && it->bit == bit; ++it) {
        const NlNet& n = m.nets[it->net];
        std::string name = n.name;
        if (n.bits.size() > 1 && !whole) {
            i64 at = it->at;
            for (const NlPort& p : m.ports)
                if (p.name == n.name && p.bits.size() == n.bits.size()) at = p.upto ? p.offset + static_cast<i64>(p.bits.size()) - 1 - at : p.offset + at;
            name += "[" + std::to_string(at) + "]";
        }
        if (!n.hidden) return name;
        if (hidden.empty()) hidden = std::move(name);
    }
    return hidden;
}

// The net a bit of an instance is, followed up and down the hierarchy.
u32 NetView::net(u32 inst, i64 bit) {
    if (const auto it = net_at_.find(key_of(inst, static_cast<u64>(bit))); it != net_at_.end()) return it->second;
    const u32 id = static_cast<u32>(nets_.size());
    Net n;
    n.inst = inst, n.bit = bit;
    std::vector<std::pair<u32, i64>> todo{{inst, bit}};
    net_at_[key_of(inst, static_cast<u64>(bit))] = id;
    auto also = [&](u32 i, i64 b) {
        if (b < 0) n.constant = b;
        else if (net_at_.try_emplace(key_of(i, static_cast<u64>(b)), id).second) todo.emplace_back(i, b);
    };
    while (!todo.empty()) {
        const auto [i, b] = todo.back();
        todo.pop_back();
        if (insts_[i].depth < insts_[n.inst].depth) n.inst = i, n.bit = b;
        const u32 module = insts_[i].module;
        const NlModule& m = nl_->modules[module];
        const auto [from, to] = pins_of(module, b);
        for (const Pin* p = from; p != to; ++p) {
            if (p->cell == kPort) {
                if (i == 0) {
                    n.pins.emplace_back(0u, *p);
                    continue;
                }
                const u32 up = insts_[i].parent;
                for (const NlConn& k : mod(up).cells[insts_[i].cell].conns)
                    if (k.port == m.ports[p->conn].name && p->at < k.bits.size()) also(up, k.bits[p->at]);
                continue;
            }
            const std::optional<u32> in = child({i, p->cell});
            if (!in) {
                n.pins.emplace_back(i, *p);
                continue;
            }
            for (const NlPort& port : mod(*in).ports)
                if (port.name == m.cells[p->cell].conns[p->conn].port && p->at < port.bits.size()) also(*in, port.bits[p->at]);
        }
    }
    nets_.push_back(std::move(n));
    return id;
}

const NlModule& NetView::module(u32 inst) {
    const std::lock_guard l(mu_);
    return mod(inst);
}
const NlCell& NetView::cell(NetCell c) {
    const std::lock_guard l(mu_);
    return mod(c.inst).cells[c.cell];
}
std::string NetView::path(u32 inst) {
    const std::lock_guard l(mu_);
    return insts_[inst].path;
}
std::string NetView::name(NetCell c) {
    const std::lock_guard l(mu_);
    return name_of(c);
}
u32 NetView::parent(u32 inst) {
    const std::lock_guard l(mu_);
    return insts_[inst].parent;
}
std::optional<u32> NetView::into(NetCell c) {
    const std::lock_guard l(mu_);
    return child(c);
}

std::string NetView::source(NetCell c) {
    const std::lock_guard l(mu_);
    if (const auto it = places_.find(name_of(c)); it != places_.end()) return it->second;
    return mod(c.inst).cells[c.cell].src;
}

u64 NetView::total() {
    std::vector<std::optional<u64>> of(nl_->modules.size());
    const std::function<u64(u32, u32)> count = [&](u32 m, u32 depth) -> u64 {
        if (of[m]) return *of[m];
        if (depth > 200) return 0;
        u64 n = 0;
        for (const NlCell& c : nl_->modules[m].cells) {
            const auto it = c.submodule ? modules_.find(c.type) : modules_.end();
            n += it == modules_.end() ? 1 : count(it->second, depth + 1);
        }
        of[m] = n;
        return n;
    };
    const std::lock_guard l(mu_);
    return count(insts_[0].module, 0);
}

std::optional<NetCell> NetView::find_in(u32 inst, std::string_view rest) {
    const auto& names = names_of(insts_[inst].module);
    if (const auto it = names.find(rest); it != names.end()) return NetCell{inst, it->second};
    for (size_t at = rest.find_first_of("/."); at != std::string_view::npos; at = rest.find_first_of("/.", at + 1)) {
        const auto it = names.find(rest.substr(0, at));
        if (it == names.end()) continue;
        if (const std::optional<u32> in = child({inst, it->second}))
            if (const std::optional<NetCell> found = find_in(*in, rest.substr(at + 1))) return found;
    }
    return std::nullopt;
}

std::optional<NetCell> NetView::find(std::string_view name) {
    const std::lock_guard l(mu_);
    if (name.empty()) return std::nullopt;
    if (const std::optional<NetCell> c = find_in(0, name)) return c;
    // (A placer that packs a cell calls it by the cell and what it is packed
    // into: nextpnr's n_LUT4_O_LC is n_LUT4_O.)
    if (const size_t cut = name.find_last_of("_$"); cut != std::string_view::npos && cut > 0 && cut + 1 < name.size() &&
                                                   std::ranges::none_of(name.substr(cut + 1), [](char c) { return std::islower(static_cast<unsigned char>(c)) || c == ']'; }))
        return find_in(0, name.substr(0, cut));
    return std::nullopt;
}

std::optional<NetCell> NetView::search(std::string_view what, std::optional<NetCell> from) {
    if (const std::optional<NetCell> whole = find(what); whole && whole != from) return whole;
    const std::lock_guard l(mu_);
    const std::string want = low(what);
    std::optional<NetCell> first, next;
    bool past = !from;
    const std::function<void(u32)> look = [&](u32 inst) {
        const std::string in = low(insts_[inst].path);
        const bool all = in.find(want) != std::string::npos;
        const NlModule& m = mod(inst);
        for (u32 c = 0; c < m.cells.size() && !next; ++c) {
            const NetCell at{inst, c};
            if (all || low(in.empty() ? m.cells[c].name : in + "/" + m.cells[c].name).find(want) != std::string::npos) {
                if (past) next = at;
                else if (!first) first = at;
            }
            if (from && at == *from) past = true;
            if (next) return;
            if (const std::optional<u32> sub = child(at)) look(*sub);
        }
    };
    look(0);
    return next ? next : first;
}

std::vector<NetCell> NetView::beside(NetCell c, bool drivers, u32 fanout) {
    std::vector<NetCell> out;
    std::set<NetCell> have{c};
    const NlCell& cell = mod(c.inst).cells[c.cell];
    if (cell.submodule) return out;
    for (const NlConn& k : cell.conns) {
        if ((k.dir == NlDir::kOut) == drivers) continue;
        for (const i64 b : k.bits) {
            if (b < 0) continue;
            const Net& n = nets_[net(c.inst, b)];
            if (n.pins.size() > fanout) continue;
            for (const auto& [inst, p] : n.pins)
                if (p.cell != kPort && (mod(inst).cells[p.cell].conns[p.conn].dir == NlDir::kOut) == drivers && have.insert({inst, p.cell}).second) out.push_back({inst, p.cell});
        }
    }
    return out;
}

std::vector<NetCell> NetView::drivers(NetCell c, u32 fanout) {
    const std::lock_guard l(mu_);
    return beside(c, true, fanout);
}
std::vector<NetCell> NetView::loads(NetCell c, u32 fanout) {
    const std::lock_guard l(mu_);
    return beside(c, false, fanout);
}

std::vector<NetCell> NetView::around(NetCell c, u32 levels, size_t most) {
    const std::lock_guard l(mu_);
    std::vector<NetCell> out{c};
    std::set<NetCell> have{c};
    size_t from = 0;
    for (u32 level = 0; level < levels; ++level) {
        const size_t to = out.size();
        for (size_t i = from; i < to; ++i)
            for (const bool drivers : {true, false})
                for (const NetCell& n : beside(out[i], drivers, 64)) {
                    if (out.size() >= most) return out;
                    if (have.insert(n).second) out.push_back(n);
                }
        from = to;
    }
    return out;
}

std::vector<NetCell> NetView::back(u32 inst, size_t most) {
    const std::lock_guard l(mu_);
    const u32 module = insts_[inst].module;
    const NlModule& m = nl_->modules[module];
    std::vector<NetCell> out;
    std::vector<bool> have(m.cells.size(), false);
    std::vector<i64> bits;
    for (const NlPort& p : m.ports)
        if (p.dir != NlDir::kIn) bits.insert(bits.end(), p.bits.begin(), p.bits.end());
    for (size_t i = 0; i < bits.size() && out.size() < most; ++i) {
        if (bits[i] < 0) continue;
        const auto [from, to] = pins_of(module, bits[i]);
        for (const Pin* p = from; p != to && out.size() < most; ++p) {
            if (p->cell == kPort || have[p->cell] || m.cells[p->cell].conns[p->conn].dir != NlDir::kOut) continue;
            have[p->cell] = true;
            out.push_back({inst, p->cell});
            for (const NlConn& k : m.cells[p->cell].conns)
                if (k.dir != NlDir::kOut) bits.insert(bits.end(), k.bits.begin(), k.bits.end());
        }
    }
    for (u32 c = 0; out.empty() && c < std::min(m.cells.size(), most); ++c) out.push_back({inst, c});  // (it has no outputs: its first)
    return out;
}

std::vector<NetCell> NetView::path_cells(const TimingPath& p, u32* missing) {
    std::vector<NetCell> out;
    std::vector<std::string> names{timing_cell(p.from)};
    for (const TimingHop& h : p.hops)
        if (!h.net) names.push_back(timing_cell(h.name));
    names.push_back(timing_cell(p.to));
    *missing = 0;
    std::string last;
    for (const std::string& n : names) {
        if (n.empty() || n == last) continue;
        last = n;
        const std::optional<NetCell> c = find(n);
        if (!c) {
            // (a path from or to a port of the chip: that is not a cell)
            const std::lock_guard l(mu_);
            const std::string bare = n.substr(0, n.find('['));
            if (std::ranges::none_of(mod(0).ports, [&](const NlPort& port) { return port.name == n || port.name == bare; })) ++*missing;
            continue;
        }
        if (std::ranges::find(out, *c) == out.end()) out.push_back(*c);
    }
    return out;
}

// A cell as it is drawn: its own, its place in the sources with it.
NlCell NetView::copy(NetCell c, bool full_name) {
    NlCell out = mod(c.inst).cells[c.cell];
    const std::string full = name_of(c);
    if (const auto it = places_.find(full); it != places_.end()) out.src = it->second;
    if (full_name) out.name = full;
    if (const auto m = out.submodule ? modules_.find(out.type) : modules_.end(); m != modules_.end()) out.type = nl_->modules[m->second].shown;
    return out;
}

NetPart NetView::part(const NetShown& what) {
    const std::lock_guard l(mu_);
    return what.flat ? flat_part(what) : module_part(what);
}

// One module's cells, or some of them: its nets as they are in it.
NetPart NetView::module_part(const NetShown& what) {
    NetPart out;
    const u32 module = insts_[what.inst].module;
    const NlModule& m = nl_->modules[module];
    NlModule to;
    to.name = m.name, to.shown = m.shown, to.src = m.src, to.top = true;
    to.ports = m.ports;
    std::vector<bool> in(m.cells.size(), what.cells.empty());
    for (const NetCell& c : what.cells)
        if (c.inst == what.inst) in[c.cell] = true;
    std::map<i64, bool> bits;  // (whether what drives it is a bus)
    auto note = [&](const std::vector<i64>& all, bool drives) {
        for (const i64 b : all)
            if (b >= 0) bits[b] = bits[b] || (drives && all.size() > 1);
    };
    std::set<u32> cut;
    for (u32 c = 0; c < m.cells.size(); ++c) {
        if (!in[c]) continue;
        to.cells.push_back(copy({what.inst, c}, false));
        out.cells.push_back({what.inst, c});
        out.drawn.push_back(true);
        for (const NlConn& k : m.cells[c].conns) {
            note(k.bits, k.dir == NlDir::kOut);
            if (k.dir == NlDir::kOut || what.cells.empty()) continue;
            for (const i64 b : k.bits) {
                if (b < 0) continue;
                const auto [from, end] = pins_of(module, b);
                for (const Pin* p = from; p != end; ++p)
                    if (p->cell != kPort && !in[p->cell] && m.cells[p->cell].conns[p->conn].dir == NlDir::kOut) cut.insert(p->cell);
            }
        }
    }
    for (const u32 c : cut) {
        NlCell less;
        less.name = m.cells[c].name, less.type = m.cells[c].type;
        for (const NlConn& k : m.cells[c].conns)
            if (k.dir == NlDir::kOut) less.conns.push_back(k);
        to.cells.push_back(std::move(less));
        out.cells.push_back({what.inst, c});
        out.drawn.push_back(false);
    }
    for (const NlPort& p : m.ports) note(p.bits, p.dir != NlDir::kOut);
    for (const auto& [b, bus] : bits) {
        NlNet n;
        n.name = bit_name(module, b, bus);
        n.hidden = n.name.empty();
        n.bits = {b};
        const auto& at = index(module).nets;
        if (const auto it = std::ranges::lower_bound(at, b, {}, &NameAt::bit); it != at.end() && it->bit == b) n.src = m.nets[it->net].src;
        to.nets.push_back(std::move(n));
    }
    out.netlist.modules.push_back(std::move(to));
    return out;
}

// Cells of any modules, wired as their nets go through the hierarchy: a
// bit is its net's number.
NetPart NetView::flat_part(const NetShown& what) {
    NetPart out;
    NlModule to;
    to.name = to.shown = mod(0).shown, to.top = true;
    std::map<i64, bool> bits;
    std::set<NetCell> in(what.cells.begin(), what.cells.end()), cut;
    auto flatten = [&](u32 inst, std::vector<i64>* all, bool drives) {
        for (i64& b : *all) {
            if (b < 0) continue;
            const u32 id = net(inst, b);
            b = nets_[id].constant < 0 ? nets_[id].constant : static_cast<i64>(id) + 2;
            if (b >= 0) bits[b] = bits[b] || (drives && all->size() > 1);
        }
    };
    for (const NetCell& c : what.cells) {
        if (mod(c.inst).cells[c.cell].submodule) continue;
        NlCell cell = copy(c, true);
        for (NlConn& k : cell.conns) {
            flatten(c.inst, &k.bits, k.dir == NlDir::kOut);
            if (k.dir == NlDir::kOut) continue;
            for (const i64 b : k.bits) {
                if (b < 0) continue;
                for (const auto& [inst, p] : nets_[static_cast<size_t>(b - 2)].pins)
                    if (p.cell != kPort && mod(inst).cells[p.cell].conns[p.conn].dir == NlDir::kOut && !in.contains({inst, p.cell})) cut.insert({inst, p.cell});
            }
        }
        to.cells.push_back(std::move(cell));
        out.cells.push_back(c);
        out.drawn.push_back(true);
    }
    const std::map<i64, bool> used = bits;
    for (const NetCell& c : cut) {
        NlCell less = copy(c, true);
        std::erase_if(less.conns, [](const NlConn& k) { return k.dir != NlDir::kOut; });
        less.params.clear(), less.attrs.clear();
        for (NlConn& k : less.conns) flatten(c.inst, &k.bits, true);
        to.cells.push_back(std::move(less));
        out.cells.push_back(c);
        out.drawn.push_back(false);
    }
    // The chip's ports on those nets.
    std::set<u32> ports;
    for (const auto& [b, bus] : used)
        for (const auto& [inst, p] : nets_[static_cast<size_t>(b - 2)].pins)
            if (p.cell == kPort) ports.insert(p.conn);
    for (const u32 p : ports) {
        NlPort port = mod(0).ports[p];
        flatten(0, &port.bits, port.dir != NlDir::kOut);
        to.ports.push_back(std::move(port));
    }
    for (const auto& [b, bus] : bits) {
        const Net& at = nets_[static_cast<size_t>(b - 2)];
        NlNet n;
        n.name = bit_name(insts_[at.inst].module, at.bit, bus);
        n.hidden = n.name.empty();
        if (!n.hidden && !insts_[at.inst].path.empty()) n.name = insts_[at.inst].path + "/" + n.name;
        n.bits = {b};
        to.nets.push_back(std::move(n));
    }
    out.netlist.modules.push_back(std::move(to));
    return out;
}

}  // namespace blit
