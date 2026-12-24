#include "axicompose.hpp"

#include <algorithm>
#include <bit>
#include <cctype>
#include <format>
#include <map>
#include <set>
#include <utility>

#include "compat.hpp"  // (BLIT_HAS_EMBED)
#include "hdlexpr.hpp"
#include "hdltokens.hpp"
#include "regspace.hpp"
#include "rtlwidth.hpp"
#include "sysblocks.hpp"
#include "tbgen.hpp"

namespace blit {

namespace {

#if BLIT_HAS_EMBED
constexpr char kCrossbar[] = {
#embed "axi/crossbar.v" suffix(, )
    0};
constexpr char kLite[] = {
#embed "axi/lite.v" suffix(, )
    0};
#else
constexpr char kCrossbar[] = {
#include "embed/crossbar.v.inc"
    0};
constexpr char kLite[] = {
#include "embed/lite.v.inc"
    0};
#endif

constexpr std::string_view kWrote = "Written by blit from ";

// ---------------------------------------------------------------- the buses

enum Kind : u8 { kNone = 0, kLiteBus = 1, kFullBus = 2, kStream = 4 };
constexpr u8 kBoth = kLiteBus | kFullBus;

// The kinds a type's name may be of (sysblocks.hpp's sys_bridged has the first two's).
constexpr std::pair<std::string_view, Kind> kKinds[] = {
    {"axi4", kFullBus}, {"axi", kFullBus}, {"axil", kLiteBus}, {"axi4lite", kLiteBus}, {"axilite", kLiteBus}, {"axis", kStream},
};

// How wide a signal is: a number of bits, or one of these.
enum Wide : int { kAddr = -1, kData = -2, kBytes = -3, kId = -4, kUser = -5 };

// What a signal is where the end that drives it has none.
enum class Else : u8 {
    kNeeded,  // there is no other: a module without it is not one of this bus
    kZero,
    kOnes,
    kWhole,   // (a beat of all the data: its size)
    kNext,    // (INCR)
    kNormal,  // (cache: bufferable, modifiable)
};

struct Signal {
    std::string_view name;
    char way;         // 'w' writes', 'r' reads', 't' a stream's
    bool from_master;
    int wide;
    u8 of;            // the kinds that have it
    Else other;
    bool carried = true;  // (false: one the interconnect does not pass on)
};

constexpr Signal kSignals[] = {
    {"awvalid", 'w', true, 1, kBoth, Else::kNeeded},
    {"awready", 'w', false, 1, kBoth, Else::kNeeded},
    {"awid", 'w', true, kId, kFullBus, Else::kZero},
    {"awaddr", 'w', true, kAddr, kBoth, Else::kNeeded},
    {"awlen", 'w', true, 8, kFullBus, Else::kNeeded},
    {"awsize", 'w', true, 3, kFullBus, Else::kWhole},
    {"awburst", 'w', true, 2, kFullBus, Else::kNext},
    {"awcache", 'w', true, 4, kFullBus, Else::kNormal},
    {"awprot", 'w', true, 3, kBoth, Else::kZero},
    {"awqos", 'w', true, 4, kFullBus, Else::kZero},
    {"awlock", 'w', true, 1, kFullBus, Else::kZero, false},
    {"awregion", 'w', true, 4, kFullBus, Else::kZero, false},
    {"awuser", 'w', true, kUser, kFullBus, Else::kZero, false},
    {"wvalid", 'w', true, 1, kBoth, Else::kNeeded},
    {"wready", 'w', false, 1, kBoth, Else::kNeeded},
    {"wid", 'w', true, kId, kFullBus, Else::kZero, false},
    {"wdata", 'w', true, kData, kBoth, Else::kNeeded},
    {"wstrb", 'w', true, kBytes, kBoth, Else::kOnes},
    {"wlast", 'w', true, 1, kFullBus, Else::kNeeded},
    {"wuser", 'w', true, kUser, kFullBus, Else::kZero, false},
    {"bvalid", 'w', false, 1, kBoth, Else::kNeeded},
    {"bready", 'w', true, 1, kBoth, Else::kNeeded},
    {"bid", 'w', false, kId, kFullBus, Else::kZero},
    {"bresp", 'w', false, 2, kBoth, Else::kZero},
    {"buser", 'w', false, kUser, kFullBus, Else::kZero, false},
    {"arvalid", 'r', true, 1, kBoth, Else::kNeeded},
    {"arready", 'r', false, 1, kBoth, Else::kNeeded},
    {"arid", 'r', true, kId, kFullBus, Else::kZero},
    {"araddr", 'r', true, kAddr, kBoth, Else::kNeeded},
    {"arlen", 'r', true, 8, kFullBus, Else::kNeeded},
    {"arsize", 'r', true, 3, kFullBus, Else::kWhole},
    {"arburst", 'r', true, 2, kFullBus, Else::kNext},
    {"arcache", 'r', true, 4, kFullBus, Else::kNormal},
    {"arprot", 'r', true, 3, kBoth, Else::kZero},
    {"arqos", 'r', true, 4, kFullBus, Else::kZero},
    {"arlock", 'r', true, 1, kFullBus, Else::kZero, false},
    {"arregion", 'r', true, 4, kFullBus, Else::kZero, false},
    {"aruser", 'r', true, kUser, kFullBus, Else::kZero, false},
    {"rvalid", 'r', false, 1, kBoth, Else::kNeeded},
    {"rready", 'r', true, 1, kBoth, Else::kNeeded},
    {"rid", 'r', false, kId, kFullBus, Else::kZero},
    {"rdata", 'r', false, kData, kBoth, Else::kNeeded},
    {"rresp", 'r', false, 2, kBoth, Else::kZero},
    {"rlast", 'r', false, 1, kFullBus, Else::kNeeded},
    {"ruser", 'r', false, kUser, kFullBus, Else::kZero, false},
    {"tvalid", 't', true, 1, kStream, Else::kNeeded},
    {"tready", 't', false, 1, kStream, Else::kOnes},
    {"tdata", 't', true, kData, kStream, Else::kNeeded},
    {"tkeep", 't', true, kBytes, kStream, Else::kOnes},
    {"tlast", 't', true, 1, kStream, Else::kOnes},
    {"tuser", 't', true, kUser, kStream, Else::kZero},
    {"tstrb", 't', true, kBytes, kStream, Else::kOnes, false},
    {"tid", 't', true, kId, kStream, Else::kZero, false},
    {"tdest", 't', true, kUser, kStream, Else::kZero, false},
};

Kind kind_of(const SysType& t) {
    const auto it = std::ranges::find(kKinds, t.name, &std::pair<std::string_view, Kind>::first);
    return it == std::end(kKinds) ? kNone : it->second;
}
bool clock_type(const SysType& t) { return t.name == "clock"; }
bool reset_type(const SysType& t) { return t.name == "reset"; }

// ---------------------------------------------------------------- words

std::string lower(std::string_view s) {
    std::string o(s);
    for (char& c : o) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return o;
}
std::string upper(std::string_view s) {
    std::string o;
    for (const char c : s) o += std::isalnum(static_cast<unsigned char>(c)) ? static_cast<char>(std::toupper(static_cast<unsigned char>(c))) : '_';
    return o;
}
// A port's name without its case, its "_"s and its _i or _o: S_AXI_AWADDR,
// s_axi_aw_addr_i and s_axi_awaddr are one signal of one bus.
std::string squashed(std::string_view name) {
    std::string s = lower(name), o;
    if (s.ends_with("_i") || s.ends_with("_o")) s.resize(s.size() - 2);
    for (const char c : s)
        if (c != '_') o += c;
    return o;
}
bool ident_ok(std::string_view s) {
    return !s.empty() && !std::isdigit(static_cast<unsigned char>(s[0])) && std::ranges::all_of(s, [](unsigned char c) { return std::isalnum(c) || c == '_'; }) && !verilog_keyword(std::string(s));
}
std::string range(u32 bits) { return bits > 1 ? std::format("[{}:0] ", bits - 1) : std::string(); }
std::string zeros(u32 bits) { return std::format("{}'d0", bits); }
std::string replaced(std::string_view text, std::string_view what, std::string_view with) {
    std::string o;
    for (size_t at = 0;;) {
        const size_t k = text.find(what, at);
        o += text.substr(at, k == std::string_view::npos ? k : k - at);
        if (k == std::string_view::npos) return o;
        o += with, at = k + what.size();
    }
}
// Values side by side, the first the lowest.
std::string joined(const std::vector<std::string>& v) {
    if (v.size() == 1) return v[0];
    std::string o;
    for (size_t k = v.size(); k-- > 0;) o += (o.empty() ? "{" : ", ") + v[k];
    return o + "}";
}

// ---------------------------------------------------------------- the system as it is made

// A block's bus or stream.
struct Bus {
    SysEnd at;
    std::string name;    // "cpu_m_axi": its signals' beginning, in the top module
    std::string port;    // and in its wrapper: "m_axi"
    Kind kind = kNone;
    bool master = false;
    bool external = false;
    u32 line = 0;
    u32 data = 0, id = 0, user = 0, addr = 0;  // bits (addr: a module's own, 0: not known)
    bool writes = true, reads = true;
    u64 base = 0, size = 0;
    std::map<std::string_view, const HdlPort*> has;  // the module's port for each signal
    std::string net;     // a stream's: the end its signals are named by
};

// One interconnect: the masters and slaves that are wired to each other.
struct Group {
    std::vector<Bus*> masters, slaves;
    std::set<std::pair<const Bus*, const Bus*>> reach;
    std::string module;
    bool full = false;
    u32 addr = 32, data = 0;
};

// A plain port, and the net it is on.
struct Pin {
    SysEnd at;
    std::string name, net;
    SysDir dir = SysDir::kIn;
    bool external = false;
    u32 line = 0, bits = 0;
};

struct Part {  // a block
    const SysBlock* block = nullptr;
    const HdlModule* module = nullptr;  // (null: external)
    std::vector<HdlParamValue> values;
    std::string wrapper;
    std::set<std::string> used;  // the module's ports already spoken for
    std::vector<std::pair<const HdlPort*, std::string>> ties;  // its clocks, resets and what is left: each with what it is wired to
};

struct Compose {
    const ComposeAsk& ask;
    SysDesign d;
    Composed out;
    std::vector<Part> parts;  // (a block each)
    std::vector<Bus> buses;
    std::vector<Pin> pins;
    std::vector<Group> groups;
    std::string head;

    explicit Compose(const ComposeAsk& a) : ask(a), d(sys_read(a.text)) {}

    void bad(u32 line, std::string text) { out.mistakes.push_back({line, std::move(text)}); }
    void note(u32 line, std::string text) { out.notes.push_back({line, std::move(text)}); }

    void name_it();
    void find_modules();
    u32 bits_of(const Part& p, const HdlPort& port) const;
    void take_bus(Part& p, const SysPort& port, Bus* b);
    void take_pin(Part& p, const SysPort& port, Pin* pin);
    void take_rest(Part& p);
    void read_ports();
    void group_up();
    void wire_streams();
    void wire_pins();
    void check_names();

    u32 wide(const Signal& s, const Bus& b, u32 addr) const;
    std::vector<const Signal*> signals(const Bus& b) const;
    u32 addr_of(const Bus& b) const;
    std::string otherwise(const Signal& s, const Bus& b, u32 bits) const;
    std::string wrapper(const Part& p) const;
    std::string interconnect(const Group& g) const;
    std::string top() const;
    std::string header();
    bool run();
};

void Compose::name_it() {
    std::string stem = ask.file.substr(ask.file.rfind('/') + 1);
    if (stem.ends_with(".blocks")) stem.resize(stem.size() - 7);
    for (char& c : stem)
        if (!std::isalnum(static_cast<unsigned char>(c))) c = '_';
    out.name = stem;
    if (!ident_ok(stem)) bad(1, "the system's module is named for its file, and \"" + stem + "\" cannot be a module's name");
}

// The module of each block that is not external, and its parameters' values.
void Compose::find_modules() {
    for (const SysBlock& b : d.blocks) {
        Part p;
        p.block = &b;
        p.wrapper = out.name + "_" + b.name;
        if (!ident_ok(b.name)) bad(b.line, b.name + " cannot be a name in Verilog");
        const SysFact *mod = b.fact("module"), *outside = b.fact("external");
        if (outside && mod) bad(mod->line, b.name + " is external, and has no module");
        if (!outside) {
            const std::string want = mod ? mod->value : b.name;
            auto it = ask.index->modules.find(want);
            if (it == ask.index->modules.end()) it = std::ranges::find_if(ask.index->modules, [&](const auto& m) { return m.second.vhdl && lower(m.first) == lower(want); });
            if (it == ask.index->modules.end()) bad(mod ? mod->line : b.line, "the project has no module " + want + (mod ? "" : " (say which with module NAME, or external)"));
            else p.module = &it->second;
        }
        HdlInstance in;
        for (const SysFact& f : b.facts) {
            if (f.what != "param") continue;
            if (outside) {
                u64 v = 0;
                if (f.name != "ID_WIDTH" && f.name != "ADDR_WIDTH") bad(f.line, "an external block's parameters are ID_WIDTH and ADDR_WIDTH, its bus's");
                else if (!HdlExpr::literal(f.value, &v) || v > 64) bad(f.line, f.name + " is a number of bits: " + f.value);
                continue;
            }
            in.params.emplace_back(f.name, f.value);
            if (p.module && std::ranges::none_of(p.module->params, [&](const HdlParam& q) { return !q.local && q.name == (p.module->vhdl ? lower(f.name) : f.name); })) bad(f.line, p.module->name + " has no parameter " + f.name);
        }
        if (p.module) p.values = hdl_param_values(*p.module, &in, {});
        if (p.module && p.module->vhdl) note(b.line, p.module->name + " is VHDL: the system needs a tool that reads both languages");
        parts.push_back(std::move(p));
    }
}

// A module's port's bits, with the parameters it is given (0: not known).
u32 Compose::bits_of(const Part& p, const HdlPort& port) const {
    if (!port.array.empty()) return 0;
    if (port.range.empty()) return port.ranged ? static_cast<u32>(std::abs(port.msb - port.lsb)) + 1 : port.type.empty() || lower(port.type).starts_with("std_") ? 1 : 0;
    const HdlExpr::Lookup value = [&](const std::string& name, u64* v) {
        const auto it = std::ranges::find(p.values, name, &HdlParamValue::name);
        return it != p.values.end() && HdlExpr::literal(it->value, v);
    };
    std::string_view r = port.range;
    if (r.find('[', 1) != std::string_view::npos) return 0;  // (several)
    if (r.starts_with('[') && r.ends_with(']')) r = r.substr(1, r.size() - 2);
    const std::optional<RtlRange> got = rtl_range(r, {}, value);
    return got && got->count() < (1u << 24) ? static_cast<u32>(got->count()) : 0;
}

std::vector<const Signal*> Compose::signals(const Bus& b) const {
    std::vector<const Signal*> v;
    for (const Signal& s : kSignals) {
        if (!(s.of & b.kind) || !s.carried) continue;
        if (s.wide == kId && (b.id == 0 || !b.master)) continue;  // (an ID stays between a master and the interconnect)
        if (s.wide == kUser && b.user == 0) continue;
        v.push_back(&s);
    }
    return v;
}

// A bus's signals among its module's ports: by its name in the file, else
// the only one there is of its kind and direction.
void Compose::take_bus(Part& p, const SysPort& port, Bus* b) {
    const HdlModule& m = *p.module;
    std::map<std::string, const HdlPort*> by;
    for (const HdlPort& q : m.ports) by.emplace(squashed(q.name), &q);
    const std::vector<std::string_view> marks = b->kind == kStream ? std::vector<std::string_view>{"tvalid"} : std::vector<std::string_view>{"awvalid", "arvalid"};
    const std::string out_of = b->master ? "output" : "input";
    auto starts = [&](const std::string& prefix) { return std::ranges::any_of(marks, [&](std::string_view s) { return by.contains(prefix + std::string(s)); }); };
    std::string prefix = squashed(port.name);
    if (!starts(prefix)) {
        std::set<std::string> found, said;  // (their beginnings; and as the module writes them)
        for (const auto& [name, q] : by)
            for (const std::string_view s : marks) {
                if (!name.ends_with(s) || q->dir != out_of || p.used.contains(q->name)) continue;
                const std::string own = name.substr(0, name.size() - s.size());
                if (std::ranges::any_of(p.block->ports, [&](const SysPort& o) { return &o != &port && squashed(o.name) == own; })) continue;
                found.insert(own);
                const size_t cut = lower(q->name).rfind(s.substr(0, 2));
                said.insert(q->name.substr(0, cut));
            }
        if (found.size() != 1) {
            std::string all;
            for (const std::string& s : said) all += (all.empty() ? "" : ", ") + s + "*";
            return bad(port.line, std::format("{} has no {} named {}{}", m.name, b->kind == kStream ? "stream" : b->master ? "AXI master" : "AXI slave", port.name, all.empty() ? "" : ": it has " + all));
        }
        prefix = *found.begin();
    }
    bool ways[2] = {false, false};  // (writes, reads)
    for (const Signal& s : kSignals) {
        const auto it = by.find(prefix + std::string(s.name));
        if (it == by.end() || (b->kind == kStream) != (s.of == kStream)) continue;
        const bool drives = it->second->dir == "output";
        if (drives != (s.from_master == b->master)) return bad(port.line, std::format("{}'s {} is an {}: {} is the {} there", m.name, it->second->name, it->second->dir, port.name, b->master ? "slave" : "master"));
        b->has[s.name] = it->second;
        p.used.insert(it->second->name);
        if (s.way == 'w' || s.way == 'r') ways[s.way == 'r'] = true;
    }
    if (b->kind != kStream) b->writes = ways[0], b->reads = ways[1];
    for (const Signal& s : kSignals) {
        const auto it = b->has.find(s.name);
        if (it == b->has.end()) {
            const bool there = b->kind == kStream || (s.way == 'w' ? b->writes : b->reads);
            if ((s.of & b->kind) && s.other == Else::kNeeded && there)
                bad(port.line, std::format("{} has no {}{}{}", m.name, port.name + "_", s.name, b->kind == kFullBus && (s.name.ends_with("len") || s.name.ends_with("last")) ? ": it may be axil, not axi4" : ""));
            continue;
        }
        const u32 bits = bits_of(p, *it->second);
        auto same = [&](u32* have, u32 now, const char* what) {
            if (*have && now && *have != now) bad(port.line, std::format("{}'s {} has {} bits, and {} {}", m.name, it->second->name, bits, what, *have));
            else if (now) *have = now;
        };
        if (s.wide == kData) same(&b->data, bits, "its data in the system is");
        if (s.wide == kAddr) b->addr = std::max(b->addr, bits);
        if (s.wide == kId && s.carried && b->master) b->id = std::max(b->id, bits);
        if (s.name == "tuser") b->user = bits;
        if (!b->master && s.name.ends_with("len") && bits && bits < 8) bad(port.line, m.name + " takes bursts of " + std::to_string(1u << bits) + " (AXI3's): it needs an AXI4 slave port");
    }
}

void Compose::take_pin(Part& p, const SysPort& port, Pin* pin) {
    const HdlModule& m = *p.module;
    const auto it = std::ranges::find_if(m.ports, [&](const HdlPort& q) { return q.name == port.name || (m.vhdl && lower(q.name) == lower(port.name)); });
    if (it == m.ports.end()) {
        std::string all;
        for (const HdlPort& q : m.ports) all += (all.empty() ? "" : ", ") + q.name;
        return bad(port.line, m.name + " has no port " + port.name + " (" + all + ")");
    }
    const char* const want = port.dir == SysDir::kIn ? "input" : port.dir == SysDir::kOut ? "output" : "inout";
    if (it->dir != want) return bad(port.line, m.name + "'s " + port.name + " is an " + it->dir);
    p.used.insert(it->name);
    const u32 bits = bits_of(p, *it);
    if (clock_type(port.is)) return p.ties.emplace_back(&*it, "aclk"), void();
    if (reset_type(port.is)) {
        bool low = true;
        if (!tb_reset_name(it->name, &low))
            if (const auto r = m.resets.find(it->name); r != m.resets.end()) low = !r->second;
        return p.ties.emplace_back(&*it, low ? "aresetn" : "~aresetn"), void();
    }
    if (pin->bits && bits && pin->bits != bits) bad(port.line, std::format("{}'s {} has {} bits, not {}", m.name, port.name, bits, pin->bits));
    if (bits) pin->bits = bits;
}

// The ports the file does not name: clocks and resets known by their names,
// or by what the module does with them.
void Compose::take_rest(Part& p) {
    const HdlModule& m = *p.module;
    for (const HdlPort& q : m.ports) {
        if (p.used.contains(q.name)) continue;
        if (q.dir != "input") {
            if (q.dir == "inout") bad(p.block->line, m.name + "'s " + q.name + " is not in the block: io " + q.name);
            else note(p.block->line, m.name + "'s output " + q.name + " is not in the block, and goes nowhere");
            p.ties.emplace_back(&q, "");
            continue;
        }
        const bool one = bits_of(p, q) == 1;
        bool low = false;
        if (one && (tb_clock_name(q.name) || m.clocks.contains(q.name))) p.ties.emplace_back(&q, "aclk");
        else if (one && tb_reset_name(q.name, &low)) p.ties.emplace_back(&q, low ? "aresetn" : "~aresetn");
        else if (const auto r = m.resets.find(q.name); one && r != m.resets.end()) p.ties.emplace_back(&q, r->second ? "~aresetn" : "aresetn");
        else bad(p.block->line, m.name + "'s input " + q.name + " is not in the block: in " + q.name + " bits" + (one ? "" : "[" + (bits_of(p, q) ? std::to_string(bits_of(p, q)) : std::string("WIDTH")) + "]"));
    }
}

void Compose::read_ports() {
    for (size_t b = 0; b < parts.size(); ++b) {
        Part& p = parts[b];
        const bool external = p.block->fact("external") != nullptr;
        const size_t before = out.mistakes.size();
        if (!external && !p.module) continue;  // (said)
        for (size_t k = 0; k < p.block->ports.size(); ++k) {
            const SysPort& port = p.block->ports[k];
            const SysEnd at{static_cast<int>(b), static_cast<int>(k)};
            const std::string name = p.block->name + "_" + port.name;
            if (!ident_ok(port.name)) bad(port.line, port.name + " cannot be a name in Verilog");
            const Kind kind = kind_of(port.is);
            if (!port.at.empty() && !(kind & kBoth)) bad(port.line, d.name(at) + " has an address, and is no AXI bus: axil[32] or axi4[32]");
            if (kind == kNone) {
                if (clock_type(port.is) && !external && port.dir == SysDir::kOut) bad(port.line, d.name(at) + ": a system's clock comes from outside it: make " + p.block->name + " external");
                Pin pin{at, name, {}, port.dir, external, port.line, port.is.width};
                if (!external) take_pin(p, port, &pin);
                if (!clock_type(port.is) && !reset_type(port.is)) pins.push_back(std::move(pin));
                continue;
            }
            Bus bus;
            bus.at = at, bus.name = name, bus.port = port.name, bus.kind = kind, bus.external = external, bus.line = port.line;
            bus.master = port.dir == SysDir::kOut, bus.data = port.is.width, bus.base = port.base, bus.size = port.size;
            if (port.dir == SysDir::kIo) {
                bad(port.line, d.name(at) + " is a bus: out where it is the master, in where the slave");
                continue;
            }
            if (external)
                for (const SysFact& f : p.block->facts) {
                    u64 v = 0;
                    if (f.what != "param" || !HdlExpr::literal(f.value, &v)) continue;
                    if (f.name == "ID_WIDTH" && kind == kFullBus) bus.id = static_cast<u32>(v);
                    if (f.name == "ADDR_WIDTH") bus.addr = static_cast<u32>(v);
                }
            else take_bus(p, port, &bus);
            if (bus.data == 0 && out.mistakes.empty()) bad(port.line, d.name(at) + "'s width is not known: say it, " + port.is.name + "[32]");
            buses.push_back(std::move(bus));
        }
        if (p.module && out.mistakes.size() == before) take_rest(p);
    }
}

// The interconnects: masters and slaves together that a wire joins.
void Compose::group_up() {
    std::vector<int> of(buses.size());
    for (size_t k = 0; k < of.size(); ++k) of[k] = static_cast<int>(k);
    auto find = [&](SysEnd e) { return static_cast<size_t>(std::ranges::find(buses, e, &Bus::at) - buses.begin()); };
    std::set<std::pair<const Bus*, const Bus*>> reach;
    for (const SysWire& w : d.wires) {
        const size_t a = find(w.from), b = find(w.to);
        if (a >= buses.size() || b >= buses.size() || !(buses[a].kind & kBoth) || !(buses[b].kind & kBoth)) continue;
        if (buses[b].size == 0) {
            bad(buses[b].line, d.name(w.to) + " has no address: in " + buses[b].port + " " + d.port(w.to).type + " at 0x4000_0000 4K");
            continue;
        }
        reach.emplace(&buses[a], &buses[b]);
        const int from = of[b], to = of[a];
        std::ranges::replace(of, from, to);
    }
    std::map<int, Group> all;
    for (size_t k = 0; k < buses.size(); ++k) {
        Bus& b = buses[k];
        if (!(b.kind & kBoth)) continue;
        if (std::ranges::none_of(reach, [&](const auto& r) { return r.first == &b || r.second == &b; })) {
            if (std::ranges::none_of(d.wires, [&](const SysWire& w) { return w.from == b.at || w.to == b.at; })) bad(b.line, d.name(b.at) + (b.master ? " is wired to no slave" : " is wired to no master"));
            continue;
        }
        Group& g = all[of[k]];
        (b.master ? g.masters : g.slaves).push_back(&b);
        g.full = g.full || b.kind == kFullBus;
    }
    for (auto& [k, g] : all) {
        g.reach = reach;
        g.module = out.name + "_interconnect" + (all.size() > 1 ? "_" + std::to_string(groups.size() + 1) : "");
        const Bus& first = *g.masters[0];
        g.data = first.data;
        std::ranges::sort(g.slaves, {}, &Bus::base);
        for (const std::vector<Bus*>& ends : {g.masters, g.slaves})
            for (const Bus* b : ends) {
                if (b->data != g.data) bad(b->line, std::format("{} has {} bits of data, and {}, on the same interconnect, {}", d.name(b->at), b->data, d.name(first.at), g.data));
                if (b->master) g.addr = std::max(g.addr, b->addr);
                else g.addr = std::max(g.addr, static_cast<u32>(std::bit_width(b->base + (b->size - 1))));
                if (!b->master && g.full && b->size < 4096) bad(b->line, d.name(b->at) + " has less than 4K: with an AXI4 master or slave beside it, a burst could leave it");
            }
        if (g.full ? !std::has_single_bit(g.data) || g.data < 8 || g.data > 1024 : g.data != 32 && g.data != 64)
            bad(first.line, std::format("{}: AXI4{} has no data of {} bits ({})", d.name(first.at), g.full ? "" : "-Lite", g.data, g.full ? "a power of two, 8 to 1024" : "32 or 64"));
        for (const Bus* m : g.masters)
            for (const Bus* s : g.slaves)
                if (g.reach.contains({m, s}) && m->addr && m->addr < static_cast<u32>(std::bit_width(s->base + (s->size - 1))))
                    bad(s->line, std::format("{} has {} address bits, and does not reach {} at {}", d.name(m->at), m->addr, d.name(s->at), sys_address(s->base)));
        out.masters += static_cast<u32>(g.masters.size()), out.slaves += static_cast<u32>(g.slaves.size());
        groups.push_back(std::move(g));
    }
}

// A stream goes from one end to the other: the net is named by the external end, else by its source.
void Compose::wire_streams() {
    for (Bus& b : buses) {
        if (b.kind != kStream) continue;
        std::vector<Bus*> others;
        for (const SysWire& w : d.wires)
            if (w.from == b.at || w.to == b.at)
                if (const auto it = std::ranges::find(buses, w.from == b.at ? w.to : w.from, &Bus::at); it != buses.end()) others.push_back(&*it);
        b.net = b.name;
        if (others.size() > 1) bad(b.line, d.name(b.at) + " is a stream, and goes to one block only");
        if (others.size() != 1) continue;
        Bus& o = *others[0];
        if (b.external && o.external) note(b.line, d.name(b.at) + " and " + d.name(o.at) + " are both outside: nothing is made of the wire");
        if (b.data != o.data && b.master) bad(o.line, std::format("{} has {} bits of data, and {} {}", d.name(o.at), o.data, d.name(b.at), b.data));
        if (!b.external && (o.external || !b.master)) b.net = o.name;
        if (!b.master) b.user = o.user;
        else if (b.user && !b.external && !o.external && !o.has.contains("tuser")) note(o.line, d.name(o.at) + " has no tuser: " + d.name(b.at) + "'s goes nowhere");
    }
}

// The nets of the plain ports. Named by what drives it: a block's own
// output, else the external end (or the first), which the top module has as a port.
void Compose::wire_pins() {
    std::vector<size_t> of(pins.size());
    for (size_t k = 0; k < of.size(); ++k) of[k] = k;
    for (const SysWire& w : d.wires) {
        const size_t a = static_cast<size_t>(std::ranges::find(pins, w.from, &Pin::at) - pins.begin()), b = static_cast<size_t>(std::ranges::find(pins, w.to, &Pin::at) - pins.begin());
        if (a >= pins.size() || b >= pins.size()) continue;
        const size_t was = of[b], now = of[a];
        std::ranges::replace(of, was, now);
    }
    for (size_t g = 0; g < pins.size(); ++g) {
        std::vector<Pin*> net;
        for (size_t k = 0; k < pins.size(); ++k)
            if (of[k] == g) net.push_back(&pins[k]);
        if (net.empty()) continue;
        auto rank = [](const Pin* p) { return p->dir == SysDir::kOut ? (p->external ? 1 : 0) : p->external && p->dir == SysDir::kIo ? 2 : 3; };
        const Pin* const from = *std::ranges::min_element(net, {}, rank);
        u32 bits = 0;
        for (const Pin* p : net) {
            if (bits && p->bits && p->bits != bits) bad(p->line, std::format("{} has {} bits, and {} {}", d.name(p->at), p->bits, d.name(from->at), bits));
            if (p->bits) bits = p->bits;
        }
        const std::string name = from->name;
        for (Pin* p : net) p->net = name, p->bits = std::max(bits, 1u);
        if (std::ranges::count_if(net, [](const Pin* p) { return p->dir == SysDir::kOut; }) > 1) bad(net[0]->line, name + " has two outputs that drive it");
    }
}

// Two ends whose names come to the same, and modules the project has already.
void Compose::check_names() {
    std::map<std::string, u32> seen = {{"aclk", 0}, {"aresetn", 0}};
    auto one = [&](const std::string& n, SysEnd at, u32 line) {
        if (const auto [it, fresh] = seen.emplace(n, line); !fresh) bad(line, d.name(at) + " would be " + n + " in the system, and there is one already");
    };
    for (const Bus& b : buses)
        for (const Signal* s : signals(b)) one(b.name + "_" + std::string(s->name), b.at, b.line);
    for (const Pin& p : pins) one(p.name, p.at, p.line);
    std::vector<std::pair<std::string, u32>> mine = {{out.name, 1}};
    for (const Part& p : parts)
        if (p.module) mine.emplace_back(p.wrapper, p.block->line);
    for (const Group& g : groups) mine.emplace_back(g.module, 1);
    if (!groups.empty()) mine.emplace_back(out.name + "_axi_crossbar", 1), mine.emplace_back(out.name + "_axi_lite_slave", 1);
    for (size_t k = 0; k < mine.size(); ++k) {
        const auto& [name, line] = mine[k];
        const auto it = ask.index->modules.find(name);
        if (it != ask.index->modules.end() && (ask.made_in.empty() || !it->second.at.file.starts_with(ask.made_in + "/"))) bad(line, "the project has a module " + name + " already (" + it->second.at.file + "): the system's would be named the same");
        for (size_t j = 0; j < k; ++j)
            if (mine[j].first == name) bad(line, "two of the system's modules would be named " + name);
    }
    for (const Part& p : parts)  // (a wrapper's own names)
        for (const Bus& b : buses)
            if (b.at.block == static_cast<int>(&p - parts.data()))
                for (const SysPort& o : p.block->ports)
                    if (o.name.starts_with(b.port + "_") && std::ranges::any_of(signals(b), [&](const Signal* s) { return o.name == b.port + "_" + std::string(s->name); })) bad(o.line, o.name + " is a signal of " + b.port + " already");
}

// ---------------------------------------------------------------- Verilog

u32 Compose::addr_of(const Bus& b) const {
    for (const Group& g : groups)
        if (std::ranges::contains(b.master ? g.masters : g.slaves, &b)) return g.addr;
    return 32;
}

u32 Compose::wide(const Signal& s, const Bus& b, u32 addr) const {
    switch (s.wide) {
        case kAddr: return addr;
        case kData: return b.data;
        case kBytes: return std::max(b.data / 8, 1u);
        case kId: return b.id;
        case kUser: return b.user;
        default: return static_cast<u32>(s.wide);
    }
}

std::string Compose::otherwise(const Signal& s, const Bus& b, u32 bits) const {
    switch (s.other) {
        case Else::kOnes: return std::format("{{{}{{1'b1}}}}", bits);
        case Else::kWhole: return std::format("3'd{}", std::bit_width(std::max(b.data / 8, 1u)) - 1);
        case Else::kNext: return "2'b01";
        case Else::kNormal: return "4'b0011";
        case Else::kNeeded:  // (a way the module does not have: it asks for nothing, and is asked nothing)
        case Else::kZero: break;
    }
    return zeros(bits);
}

// A list of ports or connections, a line each, their names lined up.
struct Listed {
    std::vector<std::pair<std::string, std::string>> rows;
    static std::string padded(const std::string& s, size_t w) { return s + std::string(w - s.size(), ' '); }
    std::string conns() const {
        size_t w = 0;
        for (const auto& r : rows) w = std::max(w, r.first.size());
        std::string o;
        for (size_t k = 0; k < rows.size(); ++k) o += std::format("        .{} ({}){}\n", padded(rows[k].first, w), rows[k].second, k + 1 < rows.size() ? "," : "");
        return o;
    }
    std::string ports() const {
        size_t w = 0;
        for (const auto& r : rows) w = std::max(w, r.first.size());
        std::string o;
        for (size_t k = 0; k < rows.size(); ++k) o += std::format("    {}{}{}\n", padded(rows[k].first, w), rows[k].second, k + 1 < rows.size() ? "," : "");
        return o;
    }
};
std::string port_of(const char* dir, u32 bits) { return std::format("{:<6} wire {}", dir, range(bits)); }

// A module inside the names every block has.
std::string Compose::wrapper(const Part& p) const {
    const auto me = static_cast<int>(&p - parts.data());
    const HdlModule& m = *p.module;
    Listed ports, conns;
    std::string more;  // (what the module leaves out)
    ports.rows = {{port_of("input", 1), "aclk"}, {port_of("input", 1), "aresetn"}};
    for (const auto& [port, to] : p.ties) conns.rows.emplace_back(port->name, to);
    // A port of the module on a signal of `bits`: narrower or wider made even.
    auto connect = [&](const HdlPort& q, const std::string& sig, u32 bits) {
        const u32 own = bits_of(p, q);
        std::string to = sig;
        if (own && own < bits) {
            to = own == 1 ? sig + "[0]" : std::format("{}[{}:0]", sig, own - 1);
            if (q.dir != "input") more += std::format("    assign {}[{}:{}] = {};\n", sig, bits - 1, own, zeros(bits - own));
        } else if (own > bits && q.dir == "input") {
            to = std::format("{{{}, {}}}", zeros(own - bits), sig);
        } else if (own > bits) {
            more += std::format("    wire {}{}_more;\n", range(own - bits), sig);
            to = std::format("{{{}_more, {}}}", sig, sig);
        }
        conns.rows.emplace_back(q.name, to);
    };
    for (const Bus& b : buses) {
        if (b.at.block != me) continue;
        const u32 addr = addr_of(b);
        const std::vector<const Signal*> carried = signals(b);
        for (const Signal* s : carried) {
            const std::string sig = b.port + "_" + std::string(s->name);
            const u32 bits = wide(*s, b, addr);
            const bool drives = s->from_master == b.master;
            ports.rows.emplace_back(port_of(drives ? "output" : "input", bits), sig);
            const auto it = b.has.find(s->name);
            if (it != b.has.end()) connect(*it->second, sig, bits);
            else if (drives) more += "    assign " + sig + " = " + otherwise(*s, b, bits) + ";\n";
        }
        for (const Signal& s : kSignals) {  // (what the interconnect does not carry)
            const auto it = b.has.find(s.name);
            if (it == b.has.end() || std::ranges::contains(carried, &s)) continue;
            const u32 own = bits_of(p, *it->second);
            const bool last = s.name.ends_with("last");  // (of a bus with no bursts, every beat is)
            conns.rows.emplace_back(it->second->name, it->second->dir != "input" ? "" : last ? "1'b1" : own ? otherwise(s, b, own) : "0");
        }
    }
    for (const Pin& pin : pins) {
        if (pin.at.block != me) continue;
        const SysPort& port = d.port(pin.at);
        ports.rows.emplace_back(port_of(pin.dir == SysDir::kIn ? "input" : pin.dir == SysDir::kOut ? "output" : "inout", pin.bits), port.name);
        const auto it = std::ranges::find_if(m.ports, [&](const HdlPort& q) { return q.name == port.name || (m.vhdl && lower(q.name) == lower(port.name)); });
        conns.rows.emplace_back(it->name, port.name);
    }
    std::string params;
    for (const SysFact& f : p.block->facts)
        if (f.what == "param") params += (params.empty() ? " #(" : ", ") + std::string(".") + f.name + "(" + f.value + ")";
    return std::format("\n// {}: {}, on the bus by the names every block has it by.\nmodule {} (\n{});\n{}    {}{} u_{} (\n{}    );\nendmodule\n", p.block->label.empty() ? p.block->name : p.block->label, m.name, p.wrapper, ports.ports(), more, m.name,
                       params.empty() ? "" : params + ")", p.block->name, conns.conns());
}

// A group's masters and slaves around the crossbar.
std::string Compose::interconnect(const Group& g) const {
    const size_t ms = g.masters.size(), ss = g.slaves.size();
    Listed ports;
    ports.rows = {{port_of("input", 1), "aclk"}, {port_of("input", 1), "aresetn"}};
    std::string body, about;
    // Each signal of the crossbar's sides: the masters' or the slaves' side by side.
    std::map<std::string, std::vector<std::string>> m, s;
    const char* const kInfo[] = {"prot", "size", "burst", "cache", "qos"};
    const u32 info = g.full ? 16 : 3;
    auto sig = [](const Bus& b, const std::string& n) { return b.name + "_" + n; };
    const std::string whole = std::format("3'd{}", std::bit_width(g.data / 8) - 1);
    auto info_of = [&](const std::string& ch, const std::string& stem, bool full) {
        if (!g.full) return stem + ch + "prot";
        std::vector<std::string> v;
        for (const char* n : kInfo) v.push_back(full || std::string_view(n) == "prot" ? stem + ch + n : std::string_view(n) == "size" ? whole : std::string_view(n) == "burst" ? "2'b01" : std::string_view(n) == "cache" ? "4'b0011" : "4'd0");
        return joined(v);
    };
    for (const Bus* b : g.masters) {
        const bool full = b->kind == kFullBus;
        about += "//   " + d.name(b->at) + ", a master, to";
        std::string to;
        for (const Bus* o : g.slaves)
            if (g.reach.contains({b, o})) to += (to.empty() ? " " : ", ") + d.name(o->at);
        about += to + "\n";
        for (const Signal* x : signals(*b)) ports.rows.emplace_back(port_of(x->from_master ? "input" : "output", wide(*x, *b, g.addr)), sig(*b, std::string(x->name)));
        for (const char* n : {"awvalid", "awready", "awaddr", "wvalid", "wready", "wdata", "wstrb", "bvalid", "bready", "bresp", "arvalid", "arready", "araddr", "rvalid", "rready", "rdata", "rresp"}) m[n].push_back(sig(*b, n));
        m["awlen"].push_back(full ? sig(*b, "awlen") : "8'd0"), m["arlen"].push_back(full ? sig(*b, "arlen") : "8'd0");
        m["wlast"].push_back(full ? sig(*b, "wlast") : "1'b1");
        if (g.full && !full) body += "    wire " + sig(*b, "rlast") + ";\n";
        if (g.full) m["rlast"].push_back(sig(*b, "rlast"));
        for (const char* ch : {"aw", "ar"}) m[std::string(ch) + "info"].push_back(info_of(ch, b->name + "_", full));
        if (!full || b->id == 0) continue;
        for (const auto& [ask_, answer] : {std::pair{"aw", "bid"}, std::pair{"ar", "rid"}})  // (an answer has the ID of the one request under way)
            body += std::format("    reg {0}{1}_{2}id_held;\n    always @(posedge aclk) if ({1}_{2}valid & {1}_{2}ready) {1}_{2}id_held <= {1}_{2}id;\n    assign {1}_{3} = {1}_{2}id_held;\n", range(b->id), b->name, ask_, answer);
    }
    std::vector<std::string> bases, masks, writes, reads;
    const u64 all = g.addr >= 64 ? ~u64{0} : (u64{1} << g.addr) - 1;
    for (const Bus* b : g.slaves) {
        const bool full = b->kind == kFullBus, thin = g.full && !full;
        about += std::format("//   {} to {}  {}\n", sys_address(b->base), sys_address(b->base + (b->size - 1)), d.name(b->at));
        bases.push_back(std::format("{}'h{:x}", g.addr, b->base)), masks.push_back(std::format("{}'h{:x}", g.addr, all & ~(b->size - 1)));
        for (const Signal* x : signals(*b)) ports.rows.emplace_back(port_of(x->from_master ? "output" : "input", wide(*x, *b, g.addr)), sig(*b, std::string(x->name)));
        const std::string stem = thin ? "to_" + b->name + "_" : b->name + "_";
        for (const char* n : {"awvalid", "awready", "awaddr", "wvalid", "wready", "wdata", "wstrb", "bvalid", "bready", "bresp", "arvalid", "arready", "araddr", "rvalid", "rready", "rdata", "rresp"}) s[n].push_back(stem + n);
        for (const char* ch : {"aw", "ar"}) s[std::string(ch) + "info"].push_back(info_of(ch, stem, true));
        if (g.full)
            for (const char* n : {"awlen", "arlen", "wlast", "rlast"}) s[n].push_back(stem + n);
        else s["rlast"].emplace_back("1'b1");
        if (!thin) continue;
        Listed one;
        one.rows = {{"aclk", "aclk"}, {"aresetn", "aresetn"}};
        for (const Signal& x : kSignals) {
            if (!(x.of & kFullBus) || !x.carried || x.wide == kId) continue;
            const std::string n(x.name);
            body += "    wire " + range(wide(x, *b, g.addr)) + stem + n + ";\n";
            if (!n.ends_with("cache") && !n.ends_with("qos")) one.rows.emplace_back("s_" + n, stem + n);
        }
        for (const Signal* x : signals(*b)) one.rows.emplace_back("m_" + std::string(x->name), sig(*b, std::string(x->name)));
        body += std::format("    {}_axi_lite_slave #(.AW({}), .DW({})) u_{} (\n{}    );\n", out.name, g.addr, g.data, b->name, one.conns());
    }
    for (const Bus* a : g.masters)
        for (const Bus* b : g.slaves) {
            const bool there = g.reach.contains({a, b});
            writes.emplace_back(there && a->writes && b->writes ? "1'b1" : "1'b0"), reads.emplace_back(there && a->reads && b->reads ? "1'b1" : "1'b0");
        }
    Listed x;
    x.rows = {{"aclk", "aclk"}, {"aresetn", "aresetn"}};
    const char* const kOrder[] = {"awvalid", "awready", "awaddr", "awlen", "awinfo", "wvalid", "wready", "wdata", "wstrb", "wlast", "bvalid", "bready", "bresp", "arvalid", "arready", "araddr", "arlen", "arinfo", "rvalid", "rready", "rdata", "rresp", "rlast"};
    for (const auto& [side, of] : {std::pair{"m_", &m}, std::pair{"s_", &s}})
        for (const char* n : kOrder) x.rows.emplace_back(std::string(side) + n, of->contains(n) ? joined(of->at(n)) : std::string());
    return std::format("\n// Who reaches what:\n{}module {} (\n{});\n{}    {}_axi_crossbar #(\n        .M({}), .S({}), .AW({}), .DW({}), .IW({}),\n        .BASE({}),\n        .MASK({}),\n        .WRITES({}),\n        .READS({})\n    ) u_crossbar (\n{}    );\nendmodule\n", about, g.module, ports.ports(), body,
                       out.name, ms, ss, g.addr, g.data, info, joined(bases), joined(masks), joined(writes), joined(reads), x.conns());
}

std::string Compose::top() const {
    Listed ports;
    ports.rows = {{port_of("input", 1), "aclk"}, {port_of("input", 1), "aresetn"}};
    std::string wires, assigns, parts_text;
    auto stream_ends = [&](const Bus& b) { return std::ranges::count_if(d.wires, [&](const SysWire& w) { return w.from == b.at || w.to == b.at; }); };
    for (const Bus& b : buses) {
        const u32 addr = addr_of(b);
        const bool lone = b.kind == kStream && stream_ends(b) == 0;  // (not wired: the system's own)
        if (b.kind == kStream && b.external && std::ranges::none_of(buses, [&](const Bus& o) { return !o.external && o.net == b.name; })) continue;
        if (!b.external && !lone && b.kind == kStream && b.net != b.name) continue;
        for (const Signal* s : signals(b)) {
            const std::string n = b.name + "_" + std::string(s->name);
            const bool in = b.external ? s->from_master == b.master : s->from_master != b.master;
            if (b.external || lone) ports.rows.emplace_back(port_of(in ? "input" : "output", wide(*s, b, addr)), n);
            else wires += "    wire " + range(wide(*s, b, addr)) + n + ";\n";
        }
    }
    for (const Pin& p : pins) {
        const bool drives = p.net == p.name;
        const auto alone = std::ranges::count(pins, p.net, &Pin::net) == 1;
        const bool inside = std::ranges::any_of(pins, [&](const Pin& o) { return o.net == p.net && !o.external; });
        if (!inside) continue;  // (between two external blocks, or an external one's not wired)
        if (p.external) {
            if (p.dir == SysDir::kIn) {
                ports.rows.emplace_back(port_of("output", p.bits), p.name);
                if (!drives) assigns += "    assign " + p.name + " = " + p.net + ";\n";
            } else if (drives) {
                ports.rows.emplace_back(port_of(p.dir == SysDir::kOut ? "input" : "inout", p.bits), p.name);
            }
        } else if (drives) {
            const char* const dir = p.dir == SysDir::kOut ? (alone ? "output" : nullptr) : p.dir == SysDir::kIn ? "input" : alone ? "inout" : nullptr;
            if (dir) ports.rows.emplace_back(port_of(dir, p.bits), p.name);
            else wires += "    wire " + range(p.bits) + p.name + ";\n";
        }
    }
    for (const Part& p : parts) {
        if (!p.module) continue;
        const auto me = static_cast<int>(&p - parts.data());
        Listed c;
        c.rows = {{"aclk", "aclk"}, {"aresetn", "aresetn"}};
        for (const Bus& b : buses)
            if (b.at.block == me)
                for (const Signal* s : signals(b)) c.rows.emplace_back(b.port + "_" + std::string(s->name), (b.kind == kStream ? b.net : b.name) + "_" + std::string(s->name));
        for (const Pin& pin : pins)
            if (pin.at.block == me) c.rows.emplace_back(d.port(pin.at).name, pin.net);
        parts_text += std::format("\n    {} u_{} (\n{}    );\n", p.wrapper, p.block->name, c.conns());
    }
    for (const Group& g : groups) {
        Listed c;
        c.rows = {{"aclk", "aclk"}, {"aresetn", "aresetn"}};
        for (const std::vector<Bus*>& ends : {g.masters, g.slaves})
            for (const Bus* b : ends)
                for (const Signal* s : signals(*b)) c.rows.emplace_back(b->name + "_" + std::string(s->name), b->name + "_" + std::string(s->name));
        parts_text += std::format("\n    {} u_{} (\n{}    );\n", g.module, g.module.substr(out.name.size() + 1), c.conns());
    }
    return std::format("\n// {}\nmodule {} (\n{});\n{}{}{}endmodule\n", d.title.empty() ? "The system" : d.title, out.name, ports.ports(), wires, assigns, parts_text);
}

// ---------------------------------------------------------------- C

std::string Compose::header() {
    std::vector<const Bus*> all;
    for (const Group& g : groups) all.insert(all.end(), g.slaves.begin(), g.slaves.end());
    std::ranges::stable_sort(all, {}, &Bus::base);
    const std::string guard = upper(out.name) + "_H";
    std::string o = "/* " + head + " */\n#ifndef " + guard + "\n#define " + guard + "\n";
    std::set<std::string> had = {guard};
    u32 at_line = 0;
    auto define = [&](const std::string& name, const std::string& value) {
        if (!had.insert(name).second) return bad(at_line, "the C header would have two " + name);
        o += std::format("#define {:<40} {}\n", name, value);
    };
    auto number = [](u64 v) { return std::format("0x{:x}{}", v, v >> 32 ? "ull" : "u"); };
    for (const Bus* b : all) {
        const SysBlock& k = *parts[static_cast<size_t>(b->at.block)].block;
        const bool several = std::ranges::count_if(k.ports, [](const SysPort& p) { return p.size != 0; }) > 1;
        const std::string stem = upper(several ? k.name + "_" + b->port : k.name);
        at_line = b->line;
        std::string label = k.label.empty() ? k.name : k.label;
        label = replaced(label, "*/", "* /");
        o += "\n/* " + label + " */\n";
        define(stem + "_BASE", number(b->base));
        define(stem + "_SIZE", number(b->size));
        const SysFact* const regs = k.fact("regs");
        if (!regs) continue;
        at_line = regs->line;
        const std::optional<std::string> text = ask.read ? ask.read(regs->value) : std::nullopt;
        if (!text) {
            bad(regs->line, "no register map " + regs->value + " to read");
            continue;
        }
        const RegSpace space({{regs->value, *text}}, {});
        if (space.empty()) {
            bad(regs->line, regs->value + " is no register map" + (space.notes().empty() ? "" : ": " + space.notes()[0]));
            continue;
        }
        const std::vector<SvdPeripheral>& ps = space.svd()->peripherals;
        const u64 low = std::ranges::min_element(ps, {}, &SvdPeripheral::base)->base;
        for (const SvdPeripheral& p : ps)
            for (const SvdRegister& r : p.registers) {
                const std::string rn = stem + "_" + (ps.size() > 1 ? upper(p.name) + "_" : "") + upper(r.name);
                const u64 offset = r.address - low;
                if (offset + r.size / 8 > b->size) {
                    bad(regs->line, std::format("{}'s {} is at offset {}, past the {} that {} has", regs->value, r.name, sys_address(offset), d.port(b->at).at.substr(d.port(b->at).at.rfind(' ') + 1), d.name(b->at)));
                    break;
                }
                define(rn + "_OFFSET", number(offset));
                define(rn + "_RESET", number(r.reset));
                for (const SvdField& f : r.fields) {
                    define(rn + "_" + upper(f.name) + "_SHIFT", std::to_string(f.lsb) + "u");
                    define(rn + "_" + upper(f.name) + "_MASK", number(f.mask()));
                }
            }
    }
    return o + "\n#endif\n";
}

bool Compose::run() {
    name_it();
    for (const SysMistake& m : d.mistakes) bad(m.line, m.text);
    for (const SysWire& w : d.wires)
        if (!w.wrong.empty()) bad(w.line, d.name(w.from) + " and " + d.name(w.to) + ": " + w.wrong);
    if (d.blocks.empty()) bad(1, "there are no blocks");
    if (!out.mistakes.empty()) return false;
    head = std::string(kWrote) + ask.file + ": change that file and generate this again.";
    find_modules();
    read_ports();
    if (!out.mistakes.empty()) return false;
    if (std::ranges::none_of(parts, [](const Part& p) { return p.module != nullptr; })) return bad(1, "every block is external: there is nothing to make"), false;
    group_up();
    wire_streams();
    wire_pins();
    check_names();
    if (!out.mistakes.empty()) return false;
    const std::string lint = "/* verilator lint_off DECLFILENAME */\n/* verilator lint_off UNUSEDSIGNAL */\n/* verilator lint_off PINCONNECTEMPTY */\n/* verilator lint_off SYNCASYNCNET */\n`default_nettype none\n";
    const std::string end = "`default_nettype wire\n";
    std::string text = "// " + head + "\n" + lint + top();
    for (const Part& p : parts)
        if (p.module) {
            text += wrapper(p);
            if (!std::ranges::contains(out.modules, p.module->name)) out.modules.push_back(p.module->name);
        }
    out.files.push_back({out.name + ".v", text + end});
    if (groups.empty()) return true;
    text = "// " + head + "\n" + lint;
    bool thin = false;
    for (const Group& g : groups) text += interconnect(g), thin = thin || (g.full && std::ranges::any_of(g.slaves, [](const Bus* b) { return b->kind == kLiteBus; }));
    text += replaced(kCrossbar, "SYS_", out.name + "_");
    if (thin) text += replaced(kLite, "SYS_", out.name + "_");
    out.files.push_back({out.name + "_axi.v", text + end});
    out.files.push_back({out.name + ".h", header()});
    return out.mistakes.empty();
}

}  // namespace

Composed axi_compose(const ComposeAsk& ask) {
    static const HdlIndex kNothing;
    ComposeAsk with = ask;
    if (!with.index) with.index = &kNothing;
    Compose c(with);
    if (!c.run()) c.out.files.clear();
    std::ranges::stable_sort(c.out.mistakes, {}, &ComposeNote::line);
    std::ranges::stable_sort(c.out.notes, {}, &ComposeNote::line);
    return std::move(c.out);
}

std::string compose_folder(std::string_view path) {
    if (path.ends_with(".blocks")) path.remove_suffix(7);
    return std::string(path) + "_hdl";
}

bool compose_wrote(std::string_view text) { return text.substr(0, 3 + kWrote.size()).ends_with(kWrote); }

std::string compose_list(const Composed& c, const std::string& file, const std::vector<std::string>& incdirs, const std::vector<std::string>& defines, const std::vector<std::string>& sources) {
    std::string o = "// " + std::string(kWrote) + file + ": change that file and generate this again.\n// Its paths are from this folder: verilator -F, or blit's own file lists.\n";
    for (const std::string& s : defines) o += "+define+" + s + "\n";
    for (const std::string& s : incdirs) o += "+incdir+" + s + "\n";
    for (const std::string& s : sources) o += s + "\n";
    for (const ComposeFile& f : c.files)
        if (f.name.ends_with(".v")) o += f.name + "\n";
    return o;
}

}  // namespace blit
