// A devicetree as a board of Renode's (simboard.hpp): which row stands for
// each device, where it is on the bus, whose interrupts it raises, and the
// platform description that says so.
#include "simboard.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <set>

namespace blit {

namespace {

std::string hex(u64 v) {
    char b[24];
    std::snprintf(b, sizeof b, "0x%llX", static_cast<unsigned long long>(v));
    return b;
}

// Numbers of `n` cells from `at` on, as one.
u64 joined(const std::vector<DtCell>& cells, size_t at, u32 n) {
    u64 v = 0;
    for (u32 i = 0; i < n; ++i) v = v << 32 | (at + i < cells.size() ? cells[at + i].v & 0xffffffffu : 0);
    return v;
}

bool versions_ok(std::string_view have, std::string_view since) {
    if (have.empty() || since.empty()) return true;
    while (!have.empty() || !since.empty()) {
        const auto next = [](std::string_view* s) {
            u64 n = 0;
            while (!s->empty() && s->front() >= '0' && s->front() <= '9') n = n * 10 + static_cast<u64>(s->front() - '0'), s->remove_prefix(1);
            s->remove_prefix(s->empty() ? 0 : 1);
            return n;
        };
        const u64 a = next(&have), b = next(&since);
        if (a != b) return a > b;
    }
    return true;
}

// What a board is called by its own tree: the root's, its SoC's (a bus
// under the root) and its processors' `compatible`.
std::vector<std::string> own_names(const DtTree& t) {
    std::vector<std::string> out;
    const auto take = [&](int n) {
        if (const DtProp* p = t.nodes[static_cast<size_t>(n)].prop("compatible"))
            for (std::string& s : p->strings()) out.push_back(std::move(s));
    };
    if (t.nodes.empty()) return out;
    take(0);
    for (const int n : t.nodes[0].children) {
        const DtNode& at = t.nodes[static_cast<size_t>(n)];
        if (at.gone) continue;
        if (at.name == "soc" || at.name.starts_with("soc@")) take(n);
        if (at.name == "cpus")
            for (const int c : at.children)
                if (t.on(c)) {
                    take(c);  // (the first that is on: the one that runs)
                    break;
                }
    }
    return out;
}

bool any_fits(const std::vector<std::string>& names, const std::vector<std::string>& patterns) {
    return std::ranges::any_of(names, [&](const std::string& n) { return std::ranges::any_of(patterns, [&](const std::string& p) { return dt_fits(n, p); }); });
}

bool when_ok(const DtTree& t, int node, const std::vector<std::pair<std::string, std::string>>& when) {
    const DtNode& n = t.nodes[static_cast<size_t>(node)];
    for (const auto& [name, want] : when) {
        if (name == "size") {
            const std::vector<DtReg> regs = dt_regs(t, node);
            if (regs.empty() || std::to_string(regs[0].size) != want) return false;
            continue;
        }
        const DtProp* p = n.prop(name);
        if (!p) return false;
        if (want == "*") continue;
        const std::vector<DtCell> cells = p->cells();
        const std::vector<std::string> texts = p->strings();
        const bool number = !cells.empty() && std::to_string(cells[0].v) == want;
        if (!number && std::ranges::none_of(texts, [&](const std::string& s) { return dt_fits(s, want); })) return false;
    }
    return true;
}

const SimModel* find_model(const DtTree& t, int node, const std::vector<std::string>& own, const std::vector<const SimModels*>& rows, std::string_view version) {
    const DtNode& n = t.nodes[static_cast<size_t>(node)];
    for (const SimModels* set : rows)
        for (const SimModel& m : set->models) {
            const bool fits = std::ranges::any_of(m.devices, [&](const std::string& d) { return d == "*" || (n.prop("compatible") && t.is(node, d)); });
            if (fits && versions_ok(version, m.since) && (m.chips.empty() || any_fits(own, m.chips)) && when_ok(t, node, m.when)) return &m;
        }
    return nullptr;
}

struct Irq {
    int controller = -1;
    u64 line = 0;
};
// The interrupts a node raises, in their order.
std::vector<Irq> irqs_of(const DtTree& t, int node, const std::vector<std::string>& own, const std::vector<const SimModels*>& rows, std::string_view version) {
    std::vector<Irq> out;
    const auto cells_of = [&](int controller) { return static_cast<u32>(std::max<u64>(1, t.number(controller, "#interrupt-cells", 1))); };
    const auto line_cell = [&](int controller) {
        const SimModel* m = find_model(t, controller, own, rows, version);
        return m ? m->cell : 0u;
    };
    const DtNode& n = t.nodes[static_cast<size_t>(node)];
    if (const DtProp* p = n.prop("interrupts-extended")) {
        const std::vector<DtCell> c = p->cells();
        for (size_t i = 0; i < c.size();) {
            const int to = t.target(c[i]);
            if (to < 0) break;
            const u32 w = cells_of(to), at = std::min(line_cell(to), w - 1);
            if (i + 1 + at < c.size()) out.push_back({to, c[i + 1 + at].v});
            i += 1 + w;
        }
        return out;
    }
    const DtProp* p = n.prop("interrupts");
    if (!p) return out;
    int controller = -1;
    for (int at = node; at >= 0 && controller < 0;) {
        if (const DtProp* q = t.nodes[static_cast<size_t>(at)].prop("interrupt-parent")) {
            const std::vector<DtCell> c = q->cells();
            controller = c.empty() ? -1 : t.target(c[0]);
            break;
        }
        at = t.nodes[static_cast<size_t>(at)].parent;
        if (at >= 0 && t.nodes[static_cast<size_t>(at)].prop("interrupt-controller")) controller = at;
    }
    if (controller < 0) return out;
    const std::vector<DtCell> c = p->cells();
    const u32 w = cells_of(controller), at = std::min(line_cell(controller), w - 1);
    for (size_t i = 0; i + w <= c.size(); i += w) out.push_back({controller, c[i + at].v});
    return out;
}

// A RISC-V processor's instruction set as Renode takes it: the letters and
// extensions it knows (one it does not is an error there).
std::string isa_of(const DtTree& t, int cpu, bool* wide) {
    std::vector<std::string> words;
    std::string base = "rv32i";
    const DtNode& n = t.nodes[static_cast<size_t>(cpu)];
    const auto lower = [](std::string s) {
        for (char& ch : s)
            if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
        return s;
    };
    if (const DtProp* p = n.prop("riscv,isa-base")) {
        base = lower(p->string());
        if (const DtProp* x = n.prop("riscv,isa-extensions"))
            for (const std::string& e : x->strings()) words.push_back(lower(e));
    } else if (const DtProp* q = n.prop("riscv,isa")) {
        std::string s = lower(q->string());
        const size_t bar = std::min(s.find('_'), s.size());
        base = s.substr(0, bar);
        for (size_t at = bar; at < s.size();) {
            const size_t end = std::min(s.find('_', at + 1), s.size());
            words.push_back(s.substr(at + 1, end - at - 1));
            at = end;
        }
    } else {
        words.push_back("m");
    }
    *wide = base.starts_with("rv64");
    std::set<char> letters;
    std::set<std::string> longer;
    for (size_t i = 4; i < base.size(); ++i) letters.insert(base[i]);
    for (const std::string& w : words) {
        if (w.size() == 1) letters.insert(w[0]);
        else longer.insert(w);
    }
    if (letters.erase('g')) letters.insert({'i', 'm', 'a', 'f', 'd'});
    if (!letters.contains('e')) letters.insert('i');
    std::string out = *wide ? "rv64" : "rv32";
    for (const char ch : std::string_view("iemafdcv"))
        if (letters.contains(ch) && !(ch == 'e' && letters.contains('i'))) out += ch;
    // (A string that names no extension means those two were there before they had names.)
    out += "_zicsr_zifencei";
    static constexpr std::string_view kKnown[] = {"zba", "zbb", "zbc", "zbs", "zfh"};
    for (const std::string_view k : kKnown)
        if (longer.contains(std::string(k))) out += "_" + std::string(k);
    return out;
}

struct Maker {
    const DtTree& t;
    const std::vector<const SimModels*>& rows;
    std::string version;
    SimBoard out;
    std::vector<std::string> own;
    int cpu = -1;
    const SimModel* cpu_model = nullptr;
    std::string isa;

    struct Entry {
        int node = -1;
        const SimModel* model = nullptr;
        std::string name, type, on;       // "usart1", "UART...", "sysbus 0x40013800"
        std::string about;                // a comment above it
        std::vector<std::string> lines;   // its parameters
        std::vector<std::pair<std::string, std::vector<std::string>>> outputs;  // "IRQ": "nvic@37"...
        std::vector<std::string> tail;    // what follows them, as it is
    };
    std::vector<Entry> entries;
    std::vector<std::pair<std::string, DtReg>> tags;
    std::set<std::string> names{"cpu", "sysbus", "none", "using", "as", "local", "init", "reset", "new", "empty", "true", "false", "prefix"};
    std::vector<DtReg> taken;
    std::map<int, std::string> name_of;  // each entry's, by its node

    const DtNode& node(int n) const { return t.nodes[static_cast<size_t>(n)]; }

    std::string name_for(int n) {
        std::string s = t.title(n);
        s = s.substr(0, s.find('@'));
        for (char& ch : s)
            if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9'))) ch = '_';
        if (s.empty() || (s[0] >= '0' && s[0] <= '9')) s = "x" + s;
        std::string one = s;
        for (int i = 2; !names.insert(one).second; ++i) one = s + "_" + std::to_string(i);
        return one;
    }
    std::string title(int n) const {
        const DtProp* c = node(n).prop("compatible");
        return t.title(n) + (c ? " (" + c->string() + ")" : "");
    }
    bool free(const DtReg& r) const {
        return std::ranges::none_of(taken, [&](const DtReg& o) { return r.base < o.base + o.size && o.base < r.base + r.size; });
    }

    // What a clock runs at: its own word, or that of the one it is made from.
    u64 clock_of(int n, int depth = 0) const {
        if (n < 0 || depth > 6) return 0;
        if (const u64 f = t.number(n, "clock-frequency", 0); f && (depth || n == cpu)) return f;
        const DtProp* p = node(n).prop("clocks");
        if (!p) return 0;
        const std::vector<DtCell> c = p->cells();
        return c.empty() ? 0 : clock_of(t.target(c[0]), depth + 1);
    }
    void find_clock() {
        out.clock = clock_of(cpu);
        if (!out.clock)
            if (const int uart = dt_named(t, "zephyr,console"); uart >= 0) out.clock = clock_of(uart);
        if (!out.clock)
            for (size_t i = 0; i < t.nodes.size() && !out.clock; ++i)
                if (t.on(static_cast<int>(i)) && t.is(static_cast<int>(i), "*-rcc")) out.clock = t.number(static_cast<int>(i), "clock-frequency", 0);
        for (const std::string_view word : {"core", "cpu", "sys"})
            for (size_t i = 0; i < t.nodes.size() && !out.clock; ++i)
                if (t.on(static_cast<int>(i)) && t.is(static_cast<int>(i), "fixed-clock") && t.title(static_cast<int>(i)).find(word) != std::string::npos)
                    out.clock = t.number(static_cast<int>(i), "clock-frequency", 0);
        if (!out.clock) out.clock = 64'000'000;
    }

    // One of "with"'s values, written ("": it is left out).
    std::string value(const std::string& v, int n) {
        if (v == "clock") return std::to_string(out.clock);
        if (v == "isa") return "\"" + isa + "\"";
        if (v == "interrupts") return std::to_string(std::max<size_t>(1, irqs_of(t, n, own, rows, version).size()));
        if (v.starts_with('\'')) return "\"" + v.substr(1) + "\"";
        if (v.starts_with('$')) {
            const size_t bar = v.find('|'), eq = v.find('='), most = v.find('<');
            const std::string prop = v.substr(1, std::min({bar, eq, most}) - 1);
            // (What a processor's timer counts at stands beside the processors.)
            int at = n;
            for (const int also : {cpu, cpu >= 0 ? node(cpu).parent : -1})
                if (!node(at).prop(prop) && also >= 0 && prop == "timebase-frequency") at = also;
            const DtProp* p = node(at).prop(prop);
            if (eq != std::string::npos) return p && std::to_string(t.number(at, prop, 0)) == v.substr(eq + 1) ? "true" : "false";
            if (p && !p->cells().empty()) return std::to_string(std::min<u64>(t.number(at, prop, 0), most == std::string::npos ? ~u64{0} : std::strtoull(v.c_str() + most + 1, nullptr, 0)));
            return bar == std::string::npos ? std::string() : value(v.substr(bar + 1), n);
        }
        if (v.starts_with('&')) {
            const size_t hash = v.find('#');
            const std::string compat = v.substr(1, hash == std::string::npos ? hash : hash - 1);
            int nth = hash == std::string::npos ? 0 : std::atoi(v.c_str() + hash + 1);
            for (const Entry& e : entries)
                if (e.node >= 0 && t.is(e.node, compat) && nth-- == 0) return e.name;
            return {};
        }
        return v;
    }

    void memory(int n, const std::string& name, DtReg r, bool keeps) {
        if (!r.size) return;
        // (Only whole pages can be run from.)
        const bool whole = r.base % 0x1000 == 0;
        DtReg grown = r;
        grown.size = (r.size + 0xfff) & ~u64{0xfff};
        if (whole && free(grown)) r = grown;
        if (!free(r)) return;
        taken.push_back(r);
        Entry e;
        e.node = n, e.name = name, e.type = r.base % 0x1000 || r.size % 0x1000 ? "Memory.ArrayMemory" : "Memory.MappedMemory";
        e.on = "sysbus " + hex(r.base), e.about = t.path(n) + ", " + hex(r.size) + " bytes";
        e.lines.push_back("size: " + hex(r.size));
        entries.push_back(std::move(e));
        out.memories.push_back({name, r.base, r.size, keeps});
    }

    static std::string stub_script(const SimStub& s) {
        // (Renode 1.17 writes the request's names with a capital.)
        std::string p = "new = hasattr(request, 'IsInit')\nif (request.IsInit if new else request.isInit):\n    regs = {";
        for (const auto& [reg, v] : s.start) p += hex(reg) + ": " + hex(v) + ", ";
        p += "}\nelse:\n    at = int(request.Offset if new else request.offset)\n    if (request.IsWrite if new else request.isWrite):\n"
             "        regs[at] = int(request.Value if new else request.value)\n    else:\n        v = regs.get(at, regs.get(at & ~3, 0) >> 8 * (at & 3))\n";
        for (const SimStub::Follow& f : s.ready) {
            const u64 mask = ((u64{1} << (f.high - f.low + 1)) - 1);
            p += "        if at == " + hex(f.reg) + ": v = v & ~" + hex(mask << f.low) + " | (";
            if (f.from_high < 0) p += hex(f.from & mask);
            else p += "regs.get(" + hex(f.from) + ", 0) >> " + std::to_string(f.from_low) + " & " + hex(((u64{1} << (f.from_high - f.from_low + 1)) - 1) & mask);
            p += ") << " + std::to_string(f.low) + "\n";
        }
        return p + "        if new: request.Value = v\n        else: request.value = v\n";
    }

    // A device on the processor's own bus.
    void device(int n, const SimModel& m) {
        const std::vector<DtReg> regs = dt_regs(t, n);
        for (const int i : m.memory)
            if (static_cast<size_t>(i) < regs.size()) memory(n, i == m.reg && m.type.empty() ? note_name(n) : name_for(n), regs[static_cast<size_t>(i)], m.keeps);
        if (m.type.empty() && !m.stub.on) return;
        if (static_cast<size_t>(m.reg) >= regs.size() || !regs[static_cast<size_t>(m.reg)].size) return;
        DtReg r = regs[static_cast<size_t>(m.reg)];
        r.base += static_cast<u64>(m.base);
        r.size = m.room ? m.room : r.size + static_cast<u64>(m.base < 0 ? -m.base : 0);
        // (A device over another's registers is part of it: nRF's clock and its power.)
        if (!free(r)) return;
        taken.push_back(r);
        Entry e;
        e.node = n, e.model = &m, e.name = note_name(n);
        e.about = t.path(n) + ", " + hex(r.size) + " bytes";
        if (m.stub.on) {
            e.type = "Python.PythonPeripheral", e.on = "sysbus " + hex(r.base);
            u64 size = r.size;
            for (const auto& [reg, v] : m.stub.start) size = std::max(size, (reg + 4 + 0xff) & ~u64{0xff});
            for (const SimStub::Follow& f : m.stub.ready) size = std::max(size, (f.reg + 4 + 0xff) & ~u64{0xff});
            e.lines = {"size: " + hex(size), "initable: true", "script: '''\n" + stub_script(m.stub) + "'''"};
        } else {
            e.type = m.type;
            e.on = m.room ? "sysbus <" + hex(r.base) + ", +" + hex(m.room) + ">" : "sysbus " + hex(r.base);
        }
        SimPart p;
        p.node = n, p.model = &m, p.name = e.name, p.path = "sysbus." + e.name, p.base = r.base, p.size = r.size;
        out.parts.push_back(std::move(p));
        entries.push_back(std::move(e));
    }
    std::string note_name(int n) {
        const auto had = name_of.find(n);
        if (had != name_of.end()) return had->second;
        return name_of[n] = name_for(n);
    }

    // What sits on a bus whose controller there is.
    void on_bus(int n, const SimPart& bus) {
        const int bus_node = bus.node;
        const bool spi = bus.model->kind == SimModel::kSpi;
        const DtProp* reg = node(n).prop("reg");
        if (!node(n).prop("compatible") || !reg || reg->cells().empty()) return;
        const SimModel* m = find_model(t, n, own, rows, version);
        if (m && m->kind != SimModel::kSensor) m = nullptr;
        if (spi && !(m && m->spi && !m->type.empty())) {
            out.missing.push_back(title(n));
            return;
        }
        const std::string bus_name = bus.name;
        if (spi && std::ranges::any_of(out.parts, [&](const SimPart& p) { return p.bus == bus_node; })) {
            out.notes.push_back(title(n) + ": Renode has one device on an SPI bus, and " + bus_name + " has one");
            return;
        }
        SimPart p;
        p.node = n, p.model = m, p.name = note_name(n), p.path = "sysbus." + bus_name + "." + p.name, p.bus = bus_node;
        p.address = static_cast<int>(reg->cells()[0].v);
        Entry e;
        e.node = n, e.model = m, e.name = p.name;
        e.about = t.path(n);
        // (One blit has no model of still answers, and what it says a script can set.)
        e.type = m && !m->type.empty() ? m->type : "Mocks.DummyI2CSlave";
        if (!m) out.missing.push_back(title(n));
        e.on = spi ? bus_name : bus_name + " " + hex(static_cast<u64>(p.address));
        entries.push_back(std::move(e));
        out.parts.push_back(std::move(p));
    }

    // The line of a controller as the platform writes it ("": it goes nowhere here).
    std::string line_of(const Irq& q) {
        const SimModel* m = find_model(t, q.controller, own, rows, version);
        if (!m) return {};
        if (m->kind == SimModel::kCpuLines) {
            const int in = node(q.controller).parent;
            const bool others = find_kind(in) == SimModel::kProcessor && in != cpu;
            return others || q.line > 63 ? std::string() : "cpu@" + std::to_string(q.line);
        }
        const auto name = name_of.find(q.controller);
        if (m->kind != SimModel::kController || name == name_of.end()) return {};
        return name->second + "@" + std::to_string(q.line);
    }
    SimModel::Kind find_kind(int n) {
        const SimModel* m = n < 0 ? nullptr : find_model(t, n, own, rows, version);
        return m ? m->kind : SimModel::kDevice;
    }

    void wire(Entry* e) {
        const SimModel& m = *e->model;
        const auto to = [&](const std::string& output, const std::string& line) {
            if (line.empty()) return;
            for (auto& [name, lines] : e->outputs)
                if (name == output) {
                    if (std::ranges::find(lines, line) == lines.end()) lines.push_back(line);
                    return;
                }
            e->outputs.push_back({output, {line}});
        };
        const std::vector<Irq> q = irqs_of(t, e->node, own, rows, version);
        if (m.irq == SimModel::kNumbered)
            for (size_t i = 0; i < q.size(); ++i) to(std::to_string(i), line_of(q[i]));
        if (m.irq == SimModel::kLines) {
            const DtProp* p = node(e->node).prop("line-ranges");
            const std::vector<DtCell> c = p ? p->cells() : std::vector<DtCell>();
            for (size_t i = 0; i < q.size(); ++i) {
                if (2 * i + 1 >= c.size()) break;
                for (u64 k = 0; k < std::min<u64>(c[2 * i + 1].v, 32); ++k) to(std::to_string(c[2 * i].v + k), line_of(q[i]));
            }
        }
        if (m.irq == SimModel::kNamed) {
            const DtProp* p = node(e->node).prop("interrupt-names");
            const std::vector<std::string> said = p ? p->strings() : std::vector<std::string>();
            for (size_t i = 0; i < q.size(); ++i) {
                bool any = false;
                for (const auto& [name, output] : m.irqs)
                    if (i < said.size() && !name.empty() && name == said[i]) to(output, line_of(q[i])), any = true;
                // (One with no name, or a name the row has not: the row's own for any.)
                if (!any && i == 0)
                    for (const auto& [name, output] : m.irqs)
                        if (name.empty()) to(output, line_of(q[i]));
                if (!any && said.empty() && i < m.irqs.size() && !m.irqs[i].first.empty()) to(m.irqs[i].second, line_of(q[i]));
            }
        }
        e->tail.insert(e->tail.end(), m.wires.begin(), m.wires.end());
        if (!m.pins_to.empty()) {
            const u64 pins = t.number(e->node, "ngpios", m.pins);
            for (const Entry& o : entries)
                if (o.model && o.model->kind == SimModel::kController && t.is(o.node, m.pins_to)) {
                    const std::string range = "[0-" + std::to_string(pins - 1) + "]";
                    const std::string label = t.title(e->node);
                    const char last = label.empty() ? 'a' : label.back();
                    const std::string port = o.model->by_port ? "#" + std::to_string(last >= 'a' && last <= 'z' ? last - 'a' : 0) : "";
                    e->tail.push_back(range + " -> " + o.name + port + "@" + range);
                    break;
                }
        }
    }

    // A line several outputs go to is high while one of them is: each to an
    // input of its own (Renode keeps the last level it was told).
    void combine() {
        std::map<std::string, std::vector<std::pair<Entry*, size_t>>> into;
        for (Entry& e : entries)
            for (size_t i = 0; i < e.outputs.size(); ++i)
                for (const std::string& line : e.outputs[i].second) into[line].emplace_back(&e, i);
        std::vector<Entry> more;
        for (const auto& [line, from] : into) {
            if (from.size() < 2) continue;
            Entry c;
            std::string name = line;
            std::ranges::replace(name, '@', '_');
            c.name = name + "_any", c.type = "Miscellaneous.CombinedInput", c.on = "none";
            c.lines.push_back("numberOfInputs: " + std::to_string(from.size()));
            c.tail.push_back("-> " + line);
            for (size_t k = 0; k < from.size(); ++k)
                for (std::string& l : from[k].first->outputs[from[k].second].second)
                    if (l == line) l = c.name + "@" + std::to_string(k);
            more.push_back(std::move(c));
        }
        std::ranges::move(more, std::back_inserter(entries));
    }

    std::string written() const {
        std::string r = "// " + out.title + ", made by blit from its devicetree.\n// What stands for each device can be changed in .blit/simboard.json.\n";
        for (const Entry& e : entries) {
            r += "\n";
            if (!e.about.empty()) r += "// " + e.about + "\n";
            r += e.name + ": " + e.type + " @ " + e.on + "\n";
            for (const std::string& l : e.lines) r += "    " + l + "\n";
            for (const auto& [output, lines] : e.outputs) {
                r += "    " + output + " -> ";
                for (size_t i = 0; i < lines.size(); ++i) r += (i ? " | " : "") + lines[i];
                r += "\n";
            }
            for (const std::string& l : e.tail) r += "    " + l + "\n";
        }
        if (!tags.empty()) {
            r += "\n// Devices with no model: their registers read as zero.\nsysbus:\n    init:\n";
            for (const auto& [name, at] : tags) r += "        Tag <" + hex(at.base) + ", " + hex(at.base + at.size - 1) + "> \"" + name + "\"\n";
        }
        return r;
    }

    void run() {
        if (t.nodes.empty()) {
            out.why = "the devicetree is empty";
            return;
        }
        own = own_names(t);
        const DtProp* model = node(0).prop("model");
        out.title = model && !model->string().empty() ? model->string() : own.empty() ? "a board" : own[0];
        std::string first;
        for (size_t i = 0; i < t.nodes.size(); ++i) {
            const int n = static_cast<int>(i);
            const DtNode& at = t.nodes[i];
            if (at.gone || at.parent < 0 || node(at.parent).name != "cpus" || !at.prop("compatible") || !t.on(n)) continue;
            const SimModel* m = find_model(t, n, own, rows, version);
            if (first.empty()) first = title(n);
            if (!m || m->kind != SimModel::kProcessor || m->type.empty()) continue;
            if (cpu >= 0) {
                out.notes.push_back("one processor runs, " + t.title(cpu) + ": " + title(n) + " is left out");
                continue;
            }
            cpu = n, cpu_model = m;
        }
        if (cpu < 0) {
            out.why = first.empty() ? "the devicetree names no processor (a node in /cpus)" : "blit knows no processor of Renode's for " + first + ": a part in .blit/simboard.json can name one";
            return;
        }
        isa = isa_of(t, cpu, &out.wide);
        find_clock();
        name_of[cpu] = "cpu";

        // What is on the processor's bus, the larger first: a region within
        // another is a part of it. Memory before devices.
        struct At {
            int node = 0;
            const SimModel* model = nullptr;
            u64 size = 0, base = 0;
            int rank = 0;
        };
        std::vector<At> all;
        for (size_t i = 0; i < t.nodes.size(); ++i) {
            const int n = static_cast<int>(i);
            const DtNode& at = t.nodes[i];
            if (at.gone || at.parent < 0 || !at.prop("reg") || (!at.prop("compatible") && !at.prop("device_type")) || !t.on(n) || n == cpu) continue;
            const std::vector<DtReg> regs = dt_regs(t, n);
            if (regs.empty() || !regs[0].size) continue;
            const SimModel* m = find_model(t, n, own, rows, version);
            if (m && (m->kind == SimModel::kProcessor || m->kind == SimModel::kCpuLines)) continue;
            const bool nothing = !m || (m->type.empty() && m->memory.empty() && !m->stub.on);
            if (nothing) {
                // (What only holds others, a pin controller around its ports, is not a device of its own.)
                const bool holds = std::ranges::any_of(at.children, [&](int c) {
                    const std::vector<DtReg> r = node(c).prop("reg") && node(c).prop("compatible") ? dt_regs(t, c) : std::vector<DtReg>();
                    return !r.empty() && r[0].size;
                });
                if (holds) continue;
            }
            all.push_back({n, nothing ? nullptr : m, regs[0].size, regs[0].base, nothing ? 3 : m->kind == SimModel::kController ? 0 : m->type.empty() && !m->stub.on ? 1 : 2});
        }
        std::ranges::stable_sort(all, [](const At& a, const At& b) { return a.rank != b.rank ? a.rank < b.rank : a.size > b.size; });
        for (const At& a : all) {
            if (a.model) {
                device(a.node, *a.model);
                continue;
            }
            DtReg r = dt_regs(t, a.node)[0];
            if (!free(r)) continue;
            taken.push_back(r);
            const std::string name = note_name(a.node);
            out.missing.push_back(title(a.node));
            tags.emplace_back(name, r);
            SimPart p;
            p.node = a.node, p.name = name, p.path = "sysbus." + name, p.base = r.base, p.size = r.size;
            out.parts.push_back(std::move(p));
        }
        const std::vector<SimPart> on_the_bus = out.parts;
        for (const SimPart& p : on_the_bus)
            if (p.model && (p.model->kind == SimModel::kI2c || p.model->kind == SimModel::kSpi))
                for (const int c : node(p.node).children)
                    if (!node(c).gone && t.on(c)) on_bus(c, p);

        Entry c;
        c.node = cpu, c.model = cpu_model, c.name = "cpu", c.type = cpu_model->type, c.on = "sysbus", c.about = t.path(cpu);
        entries.insert(entries.begin(), std::move(c));
        for (Entry& e : entries) {
            if (!e.model || e.type.starts_with("Memory.") || e.type.starts_with("Python.")) continue;
            for (const auto& [name, v] : e.model->with)
                if (const std::string s = value(v, e.node); !s.empty()) e.lines.push_back(name + ": " + s);
            wire(&e);
            if (!e.model->cpu.empty()) {
                std::vector<std::string>& of = entries[0].lines;
                const std::string key = e.model->cpu + ": ";
                if (std::ranges::none_of(of, [&](const std::string& l) { return l.starts_with(key); })) of.push_back(key + e.name);
            }
        }
        combine();
        std::ranges::sort(tags, {}, [](const auto& x) { return x.second.base; });
        out.repl = written();
        if (out.memories.empty()) out.why = "the devicetree names no memory";
    }
};

std::vector<std::string_view> lines_of(std::string_view text) {
    std::vector<std::string_view> out;
    while (!text.empty()) {
        const size_t end = std::min(text.find('\n'), text.size() - 1);
        out.push_back(text.substr(0, end + 1));
        text.remove_prefix(end + 1);
    }
    return out;
}

}  // namespace

const SimPart* SimBoard::of(int node) const {
    const auto it = std::ranges::find(parts, node, &SimPart::node);
    return it == parts.end() ? nullptr : &*it;
}

std::vector<DtReg> dt_regs(const DtTree& t, int node) {
    std::vector<DtReg> out;
    const DtNode& n = t.nodes[static_cast<size_t>(node)];
    const DtProp* p = n.prop("reg");
    if (!p || n.parent < 0) return out;
    const auto cells = [&](int of, const char* name, u64 none) { return static_cast<u32>(std::min<u64>(4, t.number(of, name, none))); };
    const std::vector<DtCell> c = p->cells();
    const u32 aw = cells(n.parent, "#address-cells", 2), sw = cells(n.parent, "#size-cells", 1);
    if (!aw) return out;
    for (size_t i = 0; i + aw + sw <= c.size(); i += aw + sw) {
        DtReg r{joined(c, i, aw), sw ? joined(c, i + aw, sw) : 0};
        // Up to the root, as each bus says where its own addresses are on
        // the one it is on. (Zephyr's trees leave an empty `ranges` out.)
        for (int bus = n.parent; bus > 0; bus = t.nodes[static_cast<size_t>(bus)].parent) {
            const DtProp* ranges = t.nodes[static_cast<size_t>(bus)].prop("ranges");
            const int above = t.nodes[static_cast<size_t>(bus)].parent;
            const std::vector<DtCell> g = ranges ? ranges->cells() : std::vector<DtCell>();
            const u32 ca = cells(bus, "#address-cells", 2), pa = cells(above, "#address-cells", 2), cs = cells(bus, "#size-cells", 1);
            if (ca + pa + cs == 0) continue;
            for (size_t k = 0; k + ca + pa + cs <= g.size(); k += ca + pa + cs) {
                const u64 from = joined(g, k, ca), to = joined(g, k + ca, pa), size = joined(g, k + ca + pa, cs);
                if (r.base >= from && r.base - from < size) {
                    r.base = r.base - from + to;
                    break;
                }
            }
        }
        out.push_back(r);
    }
    return out;
}

int dt_named(const DtTree& t, std::string_view word) {
    std::string kept;
    for (int hops = 0; hops < 8 && !word.empty(); ++hops) {  // (an alias of an alias)
        if (word[0] == '&') word.remove_prefix(1);
        if (const int n = t.find(word); n >= 0) return n;
        std::string next;
        for (const std::string_view table : {"/aliases", "/chosen"}) {
            const int at = t.find(table);
            const DtProp* p = at < 0 ? nullptr : t.nodes[static_cast<size_t>(at)].prop(word);
            if (!p || p->values.empty() || !next.empty()) continue;
            if (const std::vector<DtCell> c = p->cells(); !c.empty()) return t.target(c[0]);
            // ("serial0:115200n8": what follows is how it is used.)
            next = p->values[0].kind == DtValue::kPath ? p->values[0].text : p->string();
            next = next.substr(0, next.find(':'));
        }
        kept = std::move(next), word = kept;
    }
    return -1;
}

const SimModel* sim_model_of(const DtTree& t, int node, const std::vector<const SimModels*>& rows, std::string_view version) {
    return node < 0 ? nullptr : find_model(t, node, own_names(t), rows, version);
}

std::string sim_qemu_machine(const DtTree& t, const std::vector<const SimModels*>& rows) {
    const std::vector<std::string> own = own_names(t);
    for (const SimModels* set : rows)
        for (const SimMachine& m : set->machines)
            if (any_fits(own, m.boards) && (m.chips.empty() || any_fits(own, m.chips))) return m.qemu;
    return {};
}

SimBoard sim_board(const DtTree& t, const std::vector<const SimModels*>& rows, std::string_view version) {
    Maker m{t, rows, std::string(version), {}, {}, -1, nullptr, {}, {}, {}, {"cpu", "sysbus", "none", "using", "as", "local", "init", "reset", "new", "empty", "true", "false", "prefix"}, {}, {}};
    m.run();
    return std::move(m.out);
}

u32 sim_error_line(std::string_view said) {
    // "At /path/board.repl:12:5:" (a path may have colons of its own). Of a
    // parameter its constructor has not, the parameter's own place comes
    // first: "'clockFrequency' with value ... at /path/board.repl:93:5".
    const size_t extra = said.find("attributes left");
    const std::string_view word = extra == std::string_view::npos ? "At " : "' at ";
    for (size_t at = said.find(word, extra == std::string_view::npos ? 0 : extra); at != std::string_view::npos; at = said.find(word, at + 1)) {
        std::string_view line = said.substr(at, said.find_first_of("\r\n", at) - at);
        while (!line.empty() && (line.back() == ':' || line.back() == ' ')) line.remove_suffix(1);
        const size_t column = line.rfind(':');
        const size_t row = column == std::string_view::npos ? column : line.rfind(':', column - 1);
        if (row == std::string_view::npos) continue;
        u32 n = 0;
        const std::string_view digits = line.substr(row + 1, column - row - 1);
        if (digits.empty() || digits.size() > 7 || !std::ranges::all_of(digits, [](char c) { return c >= '0' && c <= '9'; })) continue;
        for (const char c : digits) n = n * 10 + static_cast<u32>(c - '0');
        return n;
    }
    return 0;
}

bool sim_leave_out(std::string* repl, u32 line, std::string* lost) {
    const std::vector<std::string_view> lines = lines_of(*repl);
    if (!line || line > lines.size()) return false;
    const auto blank = [&](size_t i) { return lines[i] == "\n"; };
    size_t first = line - 1, end = line;
    if (blank(first)) return false;
    while (first > 0 && !blank(first - 1)) --first;
    while (end < lines.size() && !blank(end)) ++end;
    size_t head = first;
    while (head < end && lines[head].starts_with("//")) ++head;
    if (head == end) return false;
    const std::string_view entry = lines[head];
    const size_t colon = entry.find(':');
    if (colon == std::string_view::npos || entry.starts_with("sysbus:")) return false;
    const std::string name(entry.substr(0, colon));
    const size_t at_sign = entry.find(" @ ");
    const std::string type(entry.substr(colon + 2, at_sign == std::string_view::npos ? at_sign : at_sign - colon - 2));
    const auto trimmed = [](std::string_view s) {
        while (!s.empty() && (s.front() == ' ' || s.front() == '\n')) s.remove_prefix(1);
        while (!s.empty() && (s.back() == ' ' || s.back() == '\n')) s.remove_suffix(1);
        return std::string(s);
    };
    std::string out;
    // A line of the entry's own: a parameter or an output this Renode's
    // has not. The device stays, without it.
    if (line - 1 > head && !type.starts_with("Python.")) {
        *lost = name + ": " + trimmed(lines[line - 1]);
        for (size_t i = 0; i < lines.size(); ++i)
            if (i != line - 1) out += lines[i];
        *repl = std::move(out);
        return true;
    }
    if (name == "cpu" || type.starts_with("Memory.") || type.starts_with("IRQControllers.NVIC")) return false;
    *lost = name + " (" + type + ")";
    const std::string on = at_sign == std::string_view::npos ? std::string() : trimmed(entry.substr(at_sign + 3));
    // (What it took: the end of the comment above it.)
    std::string size;
    if (head > first) {
        const std::string about = trimmed(lines[head - 1]);
        const size_t comma = about.rfind(", 0x");
        if (comma != std::string::npos && about.ends_with(" bytes")) size = about.substr(comma + 2, about.size() - comma - 8);
    }
    const std::string gone = name + "@";
    for (size_t i = 0; i < lines.size(); ++i) {
        if (i >= head && i < end) {
            if (i > head) continue;
            if (on.starts_with("sysbus ") && !size.empty()) {
                std::string base = on.substr(on[7] == '<' ? 8 : 7);
                base = base.substr(0, base.find(','));
                out += "sysbus:\n    init add:\n        Tag <" + base + ", " + hex(std::strtoull(base.c_str(), nullptr, 0) + std::strtoull(size.c_str(), nullptr, 0) - 1) + "> \"" + name + "\"\n";
            } else if (!on.starts_with("sysbus") && on.find(' ') != std::string::npos && !type.starts_with("Mocks.")) {
                out += name + ": Mocks.DummyI2CSlave @ " + on + "\n";
            }
            continue;
        }
        // What names it goes too: a wire to it, a parameter that is it, what sat on it.
        const std::string_view l = lines[i];
        if (l.starts_with("    ") && !l.starts_with("     ")) {
            if (const size_t arrow = l.find("-> "); arrow != std::string_view::npos) {
                std::string kept;
                std::string_view to = l.substr(arrow + 3);
                while (!to.empty()) {
                    const size_t bar = std::min(to.find(" | "), to.size());
                    const std::string one = trimmed(to.substr(0, bar));
                    to.remove_prefix(std::min(bar + 3, to.size()));
                    if (!one.starts_with(gone) && !one.starts_with(name + "#") && !one.empty()) kept += (kept.empty() ? "" : " | ") + one;
                }
                if (!kept.empty()) out += std::string(l.substr(0, arrow + 3)) + kept + "\n";
                continue;
            }
            const std::string t = trimmed(l);
            if (t.ends_with(": " + name)) continue;
        }
        out += l;
    }
    *repl = std::move(out);
    return true;
}

}  // namespace blit
