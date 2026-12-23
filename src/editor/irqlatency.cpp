#include "irqlatency.hpp"

#include <algorithm>
#include <cstdlib>
#include <set>

#include "json.hpp"
#include "strutil.hpp"
#include "waveflow.hpp"
#include "wavevirtual.hpp"

namespace blit {

namespace {

constexpr size_t kMostBuses = 32;  // of those found by their names

// A bus found by its signals' names: what a master's port has in common
// after its own start ("m0_"), and what they say. ~ is that start.
struct BusNames {
    std::vector<std::string_view> ends;
    std::string_view request, done;
};
const std::vector<BusNames>& bus_names() {
    static const std::vector<BusNames> kBuses = {
        {{"cyc", "stb", "ack"}, "~cyc && ~stb", "~ack"},                  // Wishbone
        {{"htrans", "hready"}, "~htrans > 1", "~hready"},                 // AHB
        {{"psel", "penable", "pready"}, "~psel", "~penable && ~pready"},  // APB
        {{"read", "write", "waitrequest"}, "~read || ~write", "!~waitrequest"},  // Avalon
        {{"req", "gnt"}, "~req", "~gnt"},                                 // OBI, and most arbiters
        {{"valid", "ready"}, "~valid", "~ready"},                         // AXI, and every valid/ready
    };
    return kBuses;
}

std::string all_of(std::string_view text, const std::map<std::string_view, std::string>& names) {
    std::string out;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '~') {
            out += text[i];
            continue;
        }
        size_t j = i + 1;
        while (j < text.size() && text[j] >= 'a' && text[j] <= 'z') ++j;
        out += names.at(text.substr(i + 1, j - i - 1));
        i = j - 1;
    }
    return out;
}

// "wb_stb_o" is wb_stb: a port's direction is no part of its name.
std::string bare(const std::string& name) {
    std::string n = str_lower(name);
    if (n.ends_with("_i") || n.ends_with("_o")) n.resize(n.size() - 2);
    return n;
}

std::vector<IrqSpec::Bus> buses_in(const Wave& w) {
    std::vector<IrqSpec::Bus> out;
    std::set<std::vector<u32>> seen;
    // (By their scope's name: a dump may open one again for each signal in it.)
    std::map<std::string, std::map<std::string, u32>> scopes;
    for (u32 v = 0; v < w.vars.size(); ++v)
        if (w.lanes[w.vars[v].lane].kind() == LaneKind::kBits) {
            std::string at = w.path(v);
            at.resize(at.size() - w.vars[v].name.size());
            scopes[at].try_emplace(bare(w.vars[v].name), v);
        }
    for (const auto& [scope, by] : scopes) {
        for (const BusNames& b : bus_names())
            for (const auto& [name, v] : by) {
                if (!name.ends_with(b.ends[0])) continue;
                const std::string start = name.substr(0, name.size() - b.ends[0].size());
                std::vector<u32> lanes;
                std::map<std::string_view, std::string> names;
                for (const std::string_view e : b.ends)
                    if (const auto it = by.find(start + std::string(e)); it != by.end()) lanes.push_back(w.vars[it->second].lane), names[e] = w.path(it->second);
                // (A signal of two kinds of bus is the first's.)
                if (names.size() != b.ends.size() || out.size() >= kMostBuses || !seen.insert(lanes).second) continue;
                std::string said = w.path(v);
                said.resize(said.size() - w.vars[v].name.size() + start.size());
                while (said.ends_with('_') || said.ends_with('.')) said.pop_back();
                const bool other = str_lower(said).contains("dma");  // (what else asks is mostly one)
                out.push_back({said.empty() ? std::string(b.ends[0]) : said, all_of(b.request, names), all_of(b.done, names), other});
            }
    }
    return out;
}

u32 line_of(std::string_view text, size_t at) { return 1 + static_cast<u32>(std::ranges::count(text.substr(0, at), '\n')); }

}  // namespace

bool irq_spec_read(const std::string& text, IrqSpec* out, std::string* why) {
    *out = {};
    json::Doc doc;
    if (!doc.parse(text)) return *why = "not JSON: " + doc.error_where(), false;
    const json::Value root = doc.root();
    size_t from = 0;
    for (const json::Value v : root["interrupts"]) {
        IrqSpec::Interrupt i;
        if (const size_t at = text.find("\"request\"", from); at != std::string::npos) from = at + 1, i.line = line_of(text, at);
        i.name = std::string(v["name"].str()), i.request = std::string(v["request"].str()), i.handler = std::string(v["handler"].str());
        i.most = static_cast<u64>(std::max<i64>(0, v["most"].integer()));
        if (i.request.empty()) return *why = "interrupt " + std::to_string(out->interrupts.size() + 1) + " has no \"request\": the signal that asks for it", false;
        if (i.name.empty()) i.name = i.handler.empty() ? i.request : i.handler;
        out->interrupts.push_back(std::move(i));
    }
    if (out->interrupts.empty()) return *why = "no \"interrupts\": each a { \"request\": its signal, \"handler\": its function }", false;
    for (const json::Value v : root["buses"]) {
        IrqSpec::Bus b{std::string(v["name"].str()), std::string(v["request"].str()), std::string(v["done"].str()), v["other"].boolean()};
        if (b.request.empty() || b.done.empty()) return *why = "bus " + std::to_string(out->buses.size() + 1) + " needs a \"request\" (it is asked for) and a \"done\" (it has answered)", false;
        if (b.name.empty()) b.name = b.request;
        out->buses.push_back(std::move(b));
    }
    const json::Value c = root["core"];
    for (const auto& [key, to] : {std::pair{"name", &out->core.name}, {"clock", &out->core.clock}, {"pc", &out->core.pc}, {"retired", &out->core.retired}, {"enters", &out->core.enters}, {"unless", &out->core.unless}})
        *to = std::string(c[key].str());
    if (c.exists() && (out->core.retired.empty() != out->core.pc.empty())) return *why = "\"core\" needs \"retired\" (an instruction has ended) and \"pc\" (its address)", false;
    out->runs = std::string(root["runs"].str());
    return true;
}

std::string irq_spec_guess(const Wave* w, const std::vector<std::string>& functions) {
    std::vector<std::string> requests, handlers;
    std::set<u32> lanes;
    for (u32 v = 0; w && v < w->vars.size() && requests.size() < 8; ++v) {
        const std::string n = bare(w->vars[v].name);
        if (w->vars[v].width != 1 || w->lanes[w->vars[v].lane].kind() != LaneKind::kBits) continue;
        if ((n == "irq" || n == "int" || n.ends_with("_irq") || n.starts_with("irq_") || n.ends_with("_interrupt") || n.starts_with("interrupt")) && lanes.insert(w->vars[v].lane).second) requests.push_back(w->path(v));
    }
    for (const std::string& f : functions) {
        const std::string l = str_lower(f);
        if (l.ends_with("_isr") || l.starts_with("isr_") || l.ends_with("_irqhandler") || l.ends_with("irq_handler") || l.ends_with("_irq") || l.ends_with("_interrupt")) handlers.push_back(f);
    }
    std::string out = "{\n  \"interrupts\": [\n";
    if (requests.empty()) requests.emplace_back("tb.irq");
    for (size_t i = 0; i < requests.size(); ++i) {
        // (The handler that shares the most of its name's words with the signal's.)
        const std::string leaf = bare(requests[i].substr(requests[i].rfind('.') + 1));
        std::string best = handlers.empty() ? std::string("timer_isr") : handlers[std::min(i, handlers.size() - 1)];
        for (const std::string_view word : str_split(leaf, '_'))
            for (const std::string& h : handlers)
                if (word.size() > 2 && word != "irq" && str_lower(h).contains(word)) best = h;
        out += "    { \"name\": " + json::quoted(leaf) + ", \"request\": " + json::quoted(requests[i]) + ", \"handler\": " + json::quoted(best) + " }" + (i + 1 < requests.size() ? "," : "") + "\n";
    }
    out += "  ]";
    if (const std::vector<IrqSpec::Bus> buses = w ? buses_in(*w) : std::vector<IrqSpec::Bus>(); !buses.empty()) {
        out += ",\n  \"buses\": [\n";
        for (size_t i = 0; i < buses.size(); ++i)
            out += "    { \"name\": " + json::quoted(buses[i].name) + ", \"request\": " + json::quoted(buses[i].request) + ", \"done\": " + json::quoted(buses[i].done) + (buses[i].other ? ", \"other\": true" : "") + " }" + (i + 1 < buses.size() ? "," : "") + "\n";
        out += "  ]";
    }
    return out + "\n}\n";
}

IrqRun irq_measure(const Wave& w, const IrqSpec& spec, const IrqProgram& program, const std::function<bool()>& stop) {
    IrqRun out;
    out.requests.resize(spec.interrupts.size()), out.unserved.resize(spec.interrupts.size());
    const auto fail = [&](const std::string& why) { return out.why = why, out; };
    std::vector<CoreWatch> watches;
    std::string why;
    std::vector<InsnWatchText> own;
    if (!spec.core.retired.empty()) own.push_back(spec.core);
    if (!core_watches(w, own, &watches, &why)) return fail(why);
    const auto found = std::ranges::find_if(watches, [](const CoreWatch& c) { return c.retired.there() && c.pc.there(); });
    if (found == watches.end()) return fail("no core whose instructions blit knows by their signals (RVFI and others): \"core\" in .blit/interrupts.json names them");
    CoreWatch& core = *found;
    out.core = core.scope.empty() ? core.name : core.name + " in " + core.scope, out.clock = w.path(core.clock);

    struct Line {
        WaveSampled request;
        bool named = false;  // (its handler is known by its address)
        u64 handler = 0;
        bool was = false, waiting = false;
        u64 cycle = 0;
        IrqHit hit;
        std::vector<u64> beside;  // (each bus waited for, by each that asked meanwhile)
    };
    std::vector<Line> lines(spec.interrupts.size());
    for (size_t i = 0; i < lines.size(); ++i) {
        const IrqSpec::Interrupt& is = spec.interrupts[i];
        if (!lines[i].request.read(w, is.request, core.scope, &why)) return fail(is.name + ": " + why);
        lines[i].named = !is.handler.empty();
        if (!lines[i].named) {
            if (!core.enters.there()) return fail(is.name + " has no \"handler\", and " + core.name + " does not say when it enters one");
            continue;
        }
        char* end = nullptr;
        lines[i].handler = std::strtoull(is.handler.c_str(), &end, 0);
        if ((!end || *end) && !(program.address && program.address(is.handler, &lines[i].handler)))
            return fail(is.name + ": " + (program.address ? "the program has no function " + is.handler : "no program is built to say where " + is.handler + " is (or give its address)"));
    }
    struct Port {
        WaveSampled request, done;
        bool asks = false, waits = false, other = false;
    };
    const std::vector<IrqSpec::Bus> buses = spec.buses.empty() ? buses_in(w) : spec.buses;
    std::vector<Port> ports(buses.size());
    for (size_t i = 0; i < buses.size(); ++i) {
        if (!ports[i].request.read(w, buses[i].request, core.scope, &why) || !ports[i].done.read(w, buses[i].done, core.scope, &why)) return fail("the bus " + buses[i].name + ": " + why);
        ports[i].other = buses[i].other;
        out.buses.push_back(buses[i].name);
    }

    u64 last_pc = 0;
    bool any_pc = false;
    for (const u64 t : wave_edges(w, core.clock)) {
        const u64 cycle = out.cycles++;
        if (!(cycle & 0xffff) && stop && stop()) return fail("stopped");
        if (core.unless.is(t)) {
            for (Line& l : lines) l.was = l.waiting = false;
            any_pc = false;
            continue;
        }
        bool waiting = false;
        for (size_t i = 0; i < lines.size(); ++i) {
            Line& l = lines[i];
            const bool asks = l.request.is(t);
            if (asks && !l.was) {
                ++out.requests[i];
                // (One more while the last is still waited for is served with it.)
                if (!l.waiting) {
                    l.waiting = true, l.cycle = cycle, l.hit = {};
                    l.hit.interrupt = static_cast<u32>(i), l.hit.at = t, l.hit.waits.resize(ports.size());
                    l.beside.assign(ports.size() * ports.size(), 0);
                }
            }
            l.was = asks, waiting |= l.waiting;
        }
        const bool retired = core.retired.is(t);
        u64 pc = 0;
        const bool placed = retired && core.pc.at(t, &pc);
        const bool enters = retired && core.enters.is(t);
        if (waiting) {
            // The cycles before the handler's first instruction are what it waited.
            for (Port& p : ports) p.asks = p.request.is(t), p.waits = p.asks && !p.other && !p.done.is(t);
            const auto interrupted = [&] { return !any_pc ? std::string() : program.function ? program.function(last_pc) : hex_u64(last_pc); };
            for (Line& l : lines) {
                if (!l.waiting) continue;
                for (size_t i = 0; i < ports.size(); ++i) {
                    if (!ports[i].waits) continue;
                    ++l.hit.waits[i].cycles;
                    bool others = false;
                    for (size_t k = 0; k < ports.size(); ++k)
                        if (k != i && ports[k].asks) others = true, ++l.beside[i * ports.size() + k];
                    l.hit.waits[i].others += others;
                }
                if (l.named ? placed && pc == l.handler : enters) {
                    l.hit.first = t, l.hit.cycles = cycle - l.cycle, l.waiting = false;
                    if (!l.hit.taken) l.hit.during = interrupted();
                    for (size_t i = 0; i < ports.size(); ++i)
                        for (size_t k = 0, most = 0; k < ports.size(); ++k)
                            if (const u64 n = l.beside[i * ports.size() + k]; n > most) most = n, l.hit.waits[i].beside = static_cast<u32>(k);
                    out.hits.push_back(std::move(l.hit));
                } else if (enters && !l.hit.taken) {
                    l.hit.taken = cycle - l.cycle, l.hit.during = interrupted();
                } else if (retired && !l.hit.taken) {
                    l.hit.last = cycle - l.cycle;
                }
            }
        }
        if (placed) last_pc = pc, any_pc = true;
    }
    for (size_t i = 0; i < lines.size(); ++i) out.unserved[i] = lines[i].waiting;
    return out;
}

// ---------------------------------------------------------------- the runs together

IrqSpread irq_spread(std::vector<u64> cycles, u64 most) {
    IrqSpread s;
    s.count = cycles.size();
    if (cycles.empty()) return s;
    std::ranges::sort(cycles);
    s.least = cycles.front(), s.most = cycles.back();
    s.median = cycles[(cycles.size() - 1) / 2];
    // (The least that 99 in 100 are no longer than.)
    s.p99 = cycles[(cycles.size() * 99 + 99) / 100 - 1];
    double sum = 0;
    for (const u64 c : cycles) sum += static_cast<double>(c), s.over += most && c > most;
    s.mean = sum / static_cast<double>(cycles.size());
    return s;
}

IrqTotal irq_total(const std::vector<IrqRun>& runs, u32 interrupt, u64 most, size_t longest) {
    IrqTotal out;
    std::vector<u64> all, quiet, waited, contended;
    std::map<std::string, IrqBus> buses;
    for (const IrqRun& r : runs) {
        if (!r.why.empty() || interrupt >= r.requests.size()) continue;  // (not measured, or not yet)
        ++out.runs;
        out.requests += r.requests[interrupt], out.unserved += r.unserved[interrupt];
        for (const IrqHit& h : r.hits) {
            if (h.interrupt != interrupt) continue;
            all.push_back(h.cycles);
            out.longest.push_back(&h);
            bool any = false, others = false;
            for (size_t b = 0; b < h.waits.size(); ++b) {
                const IrqWait& x = h.waits[b];
                if (!x.cycles) continue;
                any = true, others |= x.others > 0;
                IrqBus& bus = buses[r.buses[b]];
                if (x.others) bus.beside[r.buses[x.beside]] += x.others;
                ++bus.waited, bus.cycles += x.cycles, bus.others += x.others, bus.worst = std::max(bus.worst, x.cycles);
            }
            (others ? contended : any ? waited : quiet).push_back(h.cycles);
        }
    }
    out.all = irq_spread(all, most), out.quiet = irq_spread(quiet, most), out.waited = irq_spread(waited, most), out.contended = irq_spread(contended, most);
    for (auto& [name, b] : buses) b.name = name, out.buses.push_back(b);
    std::ranges::stable_sort(out.buses, std::greater<>(), &IrqBus::cycles);
    std::ranges::stable_sort(out.longest, std::greater<>(), &IrqHit::cycles);
    if (out.longest.size() > longest) out.longest.resize(longest);
    if (!all.empty()) {
        constexpr u64 kBars = 16;
        const u64 span = out.all.most - out.all.least + 1, each = (span + kBars - 1) / kBars;
        for (u64 at = out.all.least; at <= out.all.most; at += each) out.bars.push_back({{at, at + each - 1}, 0});
        for (const u64 c : all) ++out.bars[static_cast<size_t>((c - out.all.least) / each)].second;
    }
    return out;
}

}  // namespace blit
