#include "tbreplay.hpp"

#include <algorithm>
#include <cstdlib>
#include <cctype>
#include <span>

#include "hdlexpr.hpp"
#include "wave.hpp"

namespace blit {

namespace {

constexpr u64 kLongestGap = 1u << 30;  // (VHDL's integers have 32 bits: a longer wait is several steps)

std::string lower(std::string_view s) {
    std::string o(s);
    for (char& c : o) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return o;
}

// A port's variable in a scope (VHDL's names in any case), or -1.
i64 port_var(const Wave& w, u32 scope, const std::string& name, bool vhdl) {
    for (const u32 v : w.scopes[scope].vars)
        if (w.vars[v].name == name || (vhdl && lower(w.vars[v].name) == name)) return v;
    return -1;
}

// Bits side by side, 64 a word, the lowest first.
struct Bits {
    std::vector<u64> words;
    u32 n;
    explicit Bits(u32 bits) : words((bits + 63) / 64), n(bits) {}
    void put(u32 at, u32 count, u64 v) {  // (count: 64 at most)
        const u64 mask = count == 64 ? ~0ull : (1ull << count) - 1;
        v &= mask;
        const u32 k = at / 64, s = at % 64;
        words[k] = (words[k] & ~(mask << s)) | (v << s);
        if (s + count > 64) words[k + 1] = (words[k + 1] & ~(mask >> (64 - s))) | (v >> (64 - s));
    }
    void hex(std::string* out) const {
        static constexpr char kHex[] = "0123456789abcdef";
        for (u32 d = std::max(1u, (n + 3) / 4); d-- > 0;) *out += kHex[(d / 16 < words.size() ? words[d / 16] >> (4 * (d % 16)) : 0) & 15];
    }
};

// A lane walked through its changes in order: which is in force at each time asked, later each time.
struct Walk {
    const Lane* lane;
    std::vector<u64> times;
    u64 next = 0;  // the first change after the time last asked
    explicit Walk(const Lane& l) : lane(&l), times(l.size()) { times.resize(l.times(0, times)); }
    bool to(u64 t) {  // (whether its value changed)
        const u64 was = next;
        while (next < times.size() && times[next] <= t) ++next;
        return next != was;
    }
};

std::string unit_text(u32 mult, i32 exp, bool spaced) {
    static constexpr const char* kUnits[] = {"s", "ms", "us", "ns", "ps", "fs"};
    int k = (-exp + 2) / 3;  // (10 ps is -11: 10 of 10^-12)
    for (i32 e = exp; e > -3 * k; --e) mult *= 10;
    k = std::clamp(k, 0, 5);
    return std::to_string(mult) + (spaced ? " " : "") + kUnits[k];
}

// A parameter's value as text that stands alone ("" where it needs names of the module around the instance).
std::string literal_value(const std::string& value, bool vhdl) {
    if (value.empty()) return {};
    if (value[0] == '"' || (value[0] == '\'' && value.size() == 3)) return value;
    if (vhdl && (lower(value) == "true" || lower(value) == "false")) return lower(value);
    u64 x = 0;
    if (!HdlExpr::literal(value, &x)) {
        // (a real: 1.5)
        const bool real = std::ranges::all_of(value, [](unsigned char c) { return std::isdigit(c) || c == '.' || c == 'e' || c == '-'; });
        return real ? value : std::string();
    }
    if (static_cast<i64>(x) < 0) return std::to_string(static_cast<i64>(x));  // (worked out below 0)
    if (!vhdl && x > 0x7fffffff) return "64'd" + std::to_string(x);
    return std::to_string(x);
}

// How a VHDL port's type takes bits and gives them; false: one it does not.
bool vhdl_convert(const ReplayPort& p, std::string* type, std::string* from, std::string* to) {
    const std::string t = lower(p.port.type), base = t.substr(0, t.find_first_of("( "));
    const std::string size = "(" + std::to_string(p.width - 1) + " downto 0)";
    const std::string slice = "tb_step(" + std::to_string(p.at + p.width - 1) + " downto " + std::to_string(p.at) + ")", bit = "tb_step(" + std::to_string(p.at) + ")", n = p.port.name;
    if ((base == "std_logic" || base == "std_ulogic") && p.width == 1) return *type = base, *from = bit, *to = "std_logic(" + n + ")", true;
    if (base == "bit" && p.width == 1) return *type = "bit", *from = "to_bit(" + bit + ")", *to = "to_stdulogic(" + n + ")", true;
    if (base == "std_logic_vector" || base == "std_ulogic_vector") return *type = base + size, *from = slice, *to = "std_logic_vector(" + n + ")", true;
    if (base == "unsigned" || base == "signed") return *type = base + size, *from = base + "(" + slice + ")", *to = "std_logic_vector(" + n + ")", true;
    if (base == "bit_vector") return *type = base + size, *from = "to_bitvector(" + slice + ")", *to = "to_stdlogicvector(" + n + ")", true;
    if (base == "boolean" && p.width == 1) return *type = "boolean", *from = bit + " = '1'", *to = "tb_bit(" + n + ")", true;
    if ((base == "integer" || base == "natural" || base == "positive") && p.width <= 32)
        return *type = t, *from = "to_integer(signed(" + slice + "))", *to = "std_logic_vector(to_signed(" + n + ", " + std::to_string(p.width) + "))", true;
    return false;
}

}  // namespace

std::vector<ReplayInstance> replay_instances(const Wave& w, const HdlIndex& ix) {
    std::vector<ReplayInstance> out;
    std::vector<size_t> guessed;
    std::vector<std::string> path(w.scopes.size());
    for (u32 s = 1; s < w.scopes.size(); ++s) {  // (a scope comes after the one it is in)
        const WaveScope& sc = w.scopes[s];
        path[s] = (sc.parent ? path[sc.parent] + "." : "") + sc.name;
        if (sc.vars.empty()) continue;
        std::string port;
        if (const HdlModule* m = hdl_path_signal(ix, path[s] + ".x", &port)) {
            if (std::ranges::all_of(m->ports, [&](const HdlPort& p) { return p.dir != "input" || port_var(w, s, p.name, m->vhdl) >= 0; }) &&
                std::ranges::any_of(m->ports, [&](const HdlPort& p) { return p.dir == "output" && port_var(w, s, p.name, m->vhdl) >= 0; }))
                out.push_back({s, path[s], m->name});
            continue;
        }
        // (Below a testbench the project's file list does not have: by its
        // ports, all there. Of the modules that fit, those with the most.)
        size_t most = 1;
        std::vector<const HdlModule*> fit;
        for (const auto& [name, c] : ix.modules) {
            if (c.ports.size() < most || std::ranges::none_of(c.ports, [](const HdlPort& p) { return p.dir == "input"; }) ||
                std::ranges::none_of(c.ports, [](const HdlPort& p) { return p.dir == "output"; }) ||
                !std::ranges::all_of(c.ports, [&](const HdlPort& p) { return port_var(w, s, p.name, c.vhdl) >= 0; }))
                continue;
            if (c.ports.size() > most) fit.clear(), most = c.ports.size();
            fit.push_back(&c);
        }
        for (const HdlModule* c : fit) out.push_back({s, path[s], c->name}), guessed.push_back(out.size() - 1);
    }
    // (The testbench itself has signals of those names: not it, where one in it fits.)
    std::set<size_t> around;
    for (const size_t g : guessed)
        for (const ReplayInstance& in : out)
            if (in.module == out[g].module && in.path.starts_with(out[g].path + ".")) around.insert(g);
    std::vector<ReplayInstance> kept;
    for (size_t i = 0; i < out.size(); ++i)
        if (!around.contains(i)) kept.push_back(std::move(out[i]));
    return kept;
}

i64 replay_instance_of(const std::vector<ReplayInstance>& all, const Wave& w, u32 var) {
    if (var >= w.vars.size()) return -1;
    for (u32 s = w.vars[var].scope; s; s = w.scopes[s].parent)
        for (size_t i = 0; i < all.size(); ++i)
            if (all[i].scope == s) return static_cast<i64>(i);
    return -1;
}

std::vector<u32> replay_lanes(const Wave& w, const ReplayInstance& in, const TbPlan& p) {
    std::vector<u32> out;
    for (const HdlPort& x : p.ports)
        if (const i64 v = port_var(w, in.scope, x.name, p.vhdl); v >= 0) out.push_back(w.vars[static_cast<size_t>(v)].lane);
    for (const HdlParam& x : p.params)
        if (const i64 v = port_var(w, in.scope, x.name, p.vhdl); v >= 0) out.push_back(w.vars[static_cast<size_t>(v)].lane);
    return out;
}

bool replay_make(const Wave& w, const HdlIndex& ix, const ReplayInstance& in, const TbPlan& p, u64 from, u64 to, u64 most, Replay* out, std::string* why, const std::function<bool()>& stop) {
    Replay& r = *out;
    r = {};
    r.module = p.module, r.instance = in.path, r.vhdl = p.vhdl, r.imports = p.imports;
    r.unit_mult = w.unit_mult, r.unit_exp = w.unit_exp;
    if (w.samples) return *why = "an ILA's capture says no times and not how the design got there: it cannot be replayed", false;
    if (!p.interface.empty()) return *why = p.module + "'s port " + p.interface + " is an interface: a testbench cannot give it bits", false;
    if (!p.inouts.empty()) return *why = p.module + "'s port " + p.inouts[0].name + " is an inout: a dump does not say who drives it", false;

    // ---- its ports in the dump
    std::vector<Walk> ins, outs;
    for (const HdlPort& x : p.ports) {
        const bool input = x.dir == "input";
        const i64 v = port_var(w, in.scope, x.name, p.vhdl);
        const Lane* lane = v < 0 ? nullptr : &w.lanes[w.vars[static_cast<size_t>(v)].lane];
        if (!lane || lane->kind() != LaneKind::kBits || lane->width() == 0 || !x.array.empty()) {
            if (input) return *why = in.path + "'s input " + x.name + (lane ? " is not a signal of bits: it cannot be replayed" : " is not in the dump"), false;
            r.not_in_dump.push_back(x.name);
            continue;
        }
        ReplayPort port;
        port.port = x, port.lane = w.vars[static_cast<size_t>(v)].lane, port.width = lane->width();
        if (std::string type, give, take; p.vhdl && !vhdl_convert(port, &type, &give, &take)) {
            if (input) return *why = p.module + "'s input " + x.name + " is a " + x.type + ": a dump's bits do not make one", false;
            r.not_in_dump.push_back(x.name);
            continue;
        }
        port.clock = std::ranges::find(p.clocks, x.name) != p.clocks.end();
        (input ? r.in_bits : r.out_bits) += port.width;
        (input ? r.in : r.out).push_back(std::move(port));
        (input ? ins : outs).emplace_back(*lane);
    }
    if (r.out.empty()) return *why = "none of " + in.path + "'s outputs are in the dump: there would be nothing to check", false;
    for (auto [ports, bits] : {std::pair{&r.in, r.in_bits}, std::pair{&r.out, r.out_bits}})
        for (ReplayPort& x : *ports) x.at = bits - x.width, bits -= x.width;

    // ---- its parameters: as the dump has them, else as the sources work them out down to it
    std::vector<std::pair<const HdlModule*, const HdlInstance*>> down;
    std::string last;
    const HdlModule* m = hdl_path_signal(ix, in.path + ".x", &last, &down);
    std::map<std::string, std::string> outer;
    std::vector<HdlParamValue> given;
    if (m) {
        for (const HdlParamValue& v : down.empty() ? std::vector<HdlParamValue>{} : hdl_param_values(*down[0].first, nullptr, {})) outer[v.name] = v.value;
        for (size_t i = 0; i < down.size(); ++i) {
            const HdlModule& child = i + 1 < down.size() ? *down[i + 1].first : *m;
            // (its localparams too: an instance is given them as often)
            for (const HdlParam& l : down[i].first->params) {
                HdlExpr e;
                u64 x = 0;
                if (l.local && !l.value.empty() && e.parse(l.value, nullptr) && e.eval([&](const std::string& n, u64* y) { const auto it = outer.find(n); return it != outer.end() && HdlExpr::literal(it->second, y); }, &x))
                    outer.try_emplace(l.name, std::to_string(x));
            }
            given = hdl_param_values(child, down[i].second, outer);
            outer.clear();
            for (const HdlParamValue& v : given) outer[v.name] = v.value;
        }
    }
    for (const HdlParam& x : p.params) {
        if (x.local) continue;
        const auto g = std::ranges::find(given, x.name, &HdlParamValue::name);
        if (const i64 v = port_var(w, in.scope, x.name, p.vhdl); v >= 0) {
            const Lane& lane = w.lanes[w.vars[static_cast<size_t>(v)].lane];
            if (lane.kind() == LaneKind::kBits && lane.size() == 1 && lane.width() <= 64 && lane.xz(0, 0, lane.width()) == 0) {
                const u32 n = lane.width();
                u64 value = lane.bits(0, 0, n);
                if (n == 32 && value >> 31) value |= ~0ull << 32;  // (an int's sign)
                r.params.emplace_back(x.name, literal_value(std::to_string(value), p.vhdl));
                continue;
            }
        }
        if (g == given.end() || !g->given) continue;  // (its default)
        const std::string value = x.type ? g->value : literal_value(g->value, p.vhdl);
        if (value.empty()) return *why = in.path + " is given " + x.name + " = " + g->value + ", which blit cannot work out from the sources", false;
        r.params.emplace_back(x.name, value);
    }

    // (An instance known by its ports only, and a dump without its
    // parameters: they are the defaults if its ports are as wide as those make them.)
    if (const auto self = ix.modules.find(p.module); !m && self != ix.modules.end()) {
        std::map<std::string, std::string> values;
        for (const HdlParamValue& v : hdl_param_values(self->second, nullptr, {})) values[v.name] = v.value;
        for (const auto& [n, v] : r.params) values[n] = v;
        auto number = [&](const std::string& text, i64* n_out) {
            HdlExpr e;
            u64 x = 0;
            const bool ok = e.parse(text, nullptr) && e.eval([&](const std::string& n, u64* y) { const auto it = values.find(n); return it != values.end() && HdlExpr::literal(it->second, y); }, &x);
            *n_out = static_cast<i32>(x);
            return ok;
        };
        for (const auto* ports : {&r.in, &r.out})
            for (const ReplayPort& x : *ports) {
                const std::string& range = x.port.range;
                const size_t colon = range.find(':');
                i64 high = 0, low = 0;
                if (p.vhdl || range.size() < 5 || range.find('[', 1) != std::string::npos || colon == std::string::npos || !number(range.substr(1, colon - 1), &high) ||
                    !number(range.substr(colon + 1, range.size() - colon - 2), &low) || static_cast<u64>(std::abs(high - low)) + 1 == x.width)
                    continue;
                return *why = x.port.name + " has " + std::to_string(x.width) + " bits in the dump and " + std::to_string(std::abs(high - low) + 1) + " in " + p.module + " with its default parameters: the testbench that sets them has to be in the project's file list", false;
            }
    }

    // ---- when it begins, and its steps' times
    if (to <= from) return *why = "the stretch is empty", false;
    r.from = from, r.to = to, r.begin = std::min(w.start, from);
    r.late = w.start > 0;
    auto times_from = [&](u64 begin, std::vector<u64>* times) {
        times->clear();
        times->push_back(begin);
        times->push_back(from);
        for (const Walk& l : ins) {
            const auto a = std::ranges::upper_bound(l.times, begin), b = std::ranges::lower_bound(l.times, to);
            if (a < b) times->insert(times->end(), a, b);
        }
        for (const Walk& l : outs) {
            const auto a = std::ranges::upper_bound(l.times, from), b = std::ranges::lower_bound(l.times, to);
            if (a < b) times->insert(times->end(), a, b);
        }
        std::ranges::sort(*times);
        times->erase(std::ranges::unique(*times).begin(), times->end());
    };
    std::vector<u64> times;
    times_from(r.begin, &times);
    if (times.size() > most) {
        // (the last time a reset was asserted before the stretch)
        u64 reset = ~0ull;
        for (size_t i = 0; i < r.in.size(); ++i)
            for (const TbReset& rs : p.resets) {
                if (rs.name != r.in[i].port.name) continue;
                const Lane& lane = *ins[i].lane;
                for (u64 k = lane.count_through(from); k-- > 0;)
                    if (lane.bit(k, 0) == (rs.high ? Bit::k1 : Bit::k0)) {
                        const u64 t = lane.time(k);
                        if (reset == ~0ull || t > reset) reset = t;
                        break;
                    }
            }
        if (reset != ~0ull && reset > r.begin) r.begin = reset, r.from_reset = true, times_from(reset, &times);
        if (times.size() > most)
            return *why = std::to_string(times.size()) + " steps lead there from " + (r.from_reset ? "the last reset" : "the start of the dump") + ", more than the " + std::to_string(most) + " a replay takes: choose an earlier or a shorter stretch", false;
    }
    for (const auto& [a, b] : w.off)
        if (a < to && b > r.begin) return *why = "the dump is off ($dumpoff) from " + w.time_text(a) + ": what went in then is not known", false;

    // ---- the steps
    Bits v(r.in_bits), u(r.in_bits), want(r.out_bits), care(r.out_bits);
    std::vector<u8> ever(r.out.size());
    auto put = [](const Walk& l, const ReplayPort& x, Bits* val, Bits* unk) {
        for (u32 k = 0; k < x.width; k += 64) {
            const u32 n = std::min(64u, x.width - k);
            const u64 z = l.next ? l.lane->xz(l.next - 1, k, n) : ~0ull;
            val->put(x.at + k, n, l.next ? l.lane->bits(l.next - 1, k, n) & ~z : 0);
            unk->put(x.at + k, n, z);
        }
    };
    Bits hidden(r.out_bits);  // (the outputs' X and Z)
    const std::string none = [&] {
        std::string s;
        Bits(r.out_bits).hex(&s);
        return s;
    }();
    r.vectors.reserve(times.size() * (16 + r.in_bits / 2 + r.out_bits / 2));
    for (size_t s = 0; s < times.size(); ++s) {
        if ((s & 0xffff) == 0 && stop && stop()) return *why = "stopped", false;
        const u64 t = times[s];
        bool clock = false, data = false;
        for (size_t i = 0; i < ins.size(); ++i)
            if (ins[i].to(t) || s == 0) {
                put(ins[i], r.in[i], &v, &u);
                (r.in[i].clock ? clock : data) = true;
                if (s == 0) {
                    r.in[i].start = std::string(r.in[i].width, 'x');
                    if (ins[i].next)
                        for (u32 b = 0; b < r.in[i].width; ++b) {
                            const Bit at = ins[i].lane->bit(ins[i].next - 1, b);
                            r.in[i].start[r.in[i].width - 1 - b] = at == Bit::k0 ? '0' : at == Bit::k1 ? '1' : 'x';
                        }
                }
            }
        r.with_clock += s > 0 && clock && data;
        const bool checked = t >= from;
        if (checked)
            for (size_t i = 0; i < outs.size(); ++i) {
                (void)outs[i].to(t);
                put(outs[i], r.out[i], &want, &hidden);
                for (u32 k = 0; k < r.out[i].width; k += 64) {
                    const u32 n = std::min(64u, r.out[i].width - k);
                    const u64 z = outs[i].next ? outs[i].lane->xz(outs[i].next - 1, k, n) : ~0ull;
                    care.put(r.out[i].at + k, n, ~z);
                    if (n < 64 ? (~z & ((1ull << n) - 1)) != 0 : ~z != 0) ever[i] = 1;
                }
            }
        std::string rest = " ";
        v.hex(&rest);
        rest += ' ';
        u.hex(&rest);
        rest += ' ';
        if (checked) want.hex(&rest), rest += ' ', care.hex(&rest);
        else rest += none + " " + none;
        rest += '\n';
        for (u64 gap = (s + 1 < times.size() ? times[s + 1] : to) - t; gap > 0;) {
            const u64 now = std::min(gap, kLongestGap);
            r.vectors += std::to_string(now) + rest;
            gap -= now;
            ++r.steps;
        }
    }
    for (size_t i = 0; i < r.out.size(); ++i)
        if (!ever[i]) r.unknown.push_back(r.out[i].port.name);
    if (r.unknown.size() == r.out.size()) return *why = "every output of " + in.path + " is X or Z all through the stretch: there would be nothing to check", false;
    return true;
}

// ---------------------------------------------------------------- the testbench

namespace {

std::string joined(const std::vector<std::string>& v) {
    std::string s;
    for (const std::string& x : v) s += (s.empty() ? "" : ", ") + x;
    return s;
}

// What it is, in comments.
std::string header(const Replay& r, const std::string& c) {
    auto when = [&](u64 t) {
        Wave w;
        w.unit_mult = r.unit_mult, w.unit_exp = r.unit_exp;
        return w.time_text(t);
    };
    std::string s = c + " " + r.instance + " (" + r.module + ") replayed from " + r.dump + " (written by blit): its inputs as they were from\n" + c + " " + when(r.begin) +
                    (r.from_reset ? " (its last reset before the stretch)" : "") + ", its outputs compared from " + when(r.from) + " to " + when(r.to) + ".\n";
    if (r.late) s += c + " The dump begins at " + when(r.begin) + ": what the design had done by then is not in it.\n";
    if (!r.not_in_dump.empty()) s += c + " Not in the dump as bits, so not compared: " + joined(r.not_in_dump) + ".\n";
    if (!r.unknown.empty()) s += c + " X or Z all through it, so not compared: " + joined(r.unknown) + ".\n";
    s += c + " An output X here where the dump has a value is a mismatch once it has been known.\n";
    return s;
}

// The two orders of a clock's edge and the inputs that change with it: both
// are run, each by an instance of the design of its own, and the first that
// differs from the dump is dropped. (The dump has one time for both, and
// testbenches do it either way: a nonblocking assignment after the edge in
// one simulator is before it in another.)
constexpr std::string_view kBenchSv = R"SV(`timescale @UNIT@ / @UNIT@
module @NAME@;
    // The steps: beside this file, or where +vectors=PATH says.
    integer      tb_file, tb_got, tb_k, tb_errors = 0;
    string       tb_path;
    longint      tb_gap, tb_half, tb_compared = 0;
    logic @IN@ tb_value, tb_unknown;
    logic @STEP@ tb_step = @FIRST@;  // (the top bit: another step)
    logic @OUT@ tb_want, tb_checked;
    wire  @OUT@ tb_is [0:@LAST@];
    bit   @OUT@ tb_known, tb_seen [0:@LAST@], tb_wrong [0:@LAST@];
    bit          tb_order = 0;

@RUNS@
    // An output's mismatch, with its time in the dump.
    task tb_differs(input string port, input logic @OUT@ is_now, input logic @OUT@ was);
        if (tb_errors < 20) $display("ERROR: at %0d @SCALE@: %s is %0h, and was %0h", @TIME@, port, is_now, was);
        tb_errors = tb_errors + 1;
    endtask

    // (A bit X or Z here counts once it has been known.)
    task tb_compare;
        if (tb_checked != 0) tb_compared = tb_compared + 1;
        for (tb_k = 0; tb_k <= @LAST@; tb_k = tb_k + 1) begin
            tb_known = ~(tb_is[tb_k] ^ tb_is[tb_k]);
            tb_wrong[tb_k] = tb_is[tb_k] ^ tb_want;
            tb_wrong[tb_k] = tb_checked & ((tb_wrong[tb_k] & tb_known) | (~tb_known & tb_seen[tb_k]));
            tb_seen[tb_k] = tb_seen[tb_k] | tb_known;
        end
@CHOOSE@@DIFFERS@    endtask

    initial begin
        for (tb_k = 0; tb_k <= @LAST@; tb_k = tb_k + 1) tb_seen[tb_k] = 0;
        $dumpfile("build/@NAME@.vcd");
        $dumpvars(0, edge_first@DUMPED@);
        if (!$value$plusargs("vectors=%s", tb_path)) tb_path = {`__FILE__, ".vec"};
        tb_file = $fopen(tb_path, "r");
        if (tb_file == 0) $fatal(1, "cannot open %s", tb_path);
        tb_got = $fscanf(tb_file, "%d %h %h %h %h", tb_gap, tb_value, tb_unknown, tb_want, tb_checked);
        while (tb_got == 5) begin
            tb_step = {~tb_step[@TOP@], tb_value ^ (tb_unknown & {@BITS@{1'bx}})};
            // (compared halfway to the next step, once this one has settled)
            tb_half = tb_gap / 2;
            if (tb_half > 0) begin
                #(tb_half);
                tb_compare;
            end
            #(tb_gap - tb_half);
            tb_got = $fscanf(tb_file, "%d %h %h %h %h", tb_gap, tb_value, tb_unknown, tb_want, tb_checked);
        end
        $fclose(tb_file);
@NEVER@        if (tb_errors != 0) $fatal(1, "FAIL: %0d mismatches with the dump", tb_errors);
        $display("PASS: the outputs are as the dump has them, compared %0d times", tb_compared);
        $finish;
    end
endmodule

// The design, given each step's inputs: a clock's edge and then the rest, or the other way.
module @NAME@_run #(
    parameter bit INPUTS_FIRST = 0
) (
    input  logic @STEP@ tb_step,
    output logic @OUT@ tb_is
);
@IMPORTS@@SIGNALS@    logic tb_second = 0;

    @MODULE@@PARAMS@ dut (
@CONNS@    );

    assign tb_is = {@OUTS@};

    // (Each step turns tb_first over, and tb_second once what is done first has taken effect.)
    wire tb_first = tb_step[@TOP@];
    always @(posedge tb_first or negedge tb_first) tb_second <= tb_first;
@BLOCKS@endmodule
)SV";

// A list of "a", "b", one a line, with commas between.
std::string lines(const std::vector<std::string>& v, const char* ind) {
    std::string s;
    for (size_t i = 0; i < v.size(); ++i) s += ind + v[i] + (i + 1 < v.size() ? ",\n" : "\n");
    return s;
}

std::string padded(const std::string& s, size_t w) { return s + std::string(w - std::min(w, s.size()), ' '); }

size_t widest_name(const Replay& r) {
    size_t w = 0;
    for (const auto* ports : {&r.in, &r.out})
        for (const ReplayPort& p : *ports) w = std::max(w, p.port.name.size());
    for (const std::string& n : r.not_in_dump) w = std::max(w, n.size());
    return w;
}

std::string first_bits(const Replay& r) {
    std::string s;
    for (const ReplayPort& p : r.in) s += p.start;
    return s;
}

std::string bench_sv(const Replay& r, const std::string& name) {
    const bool both = r.with_clock > 0;
    const std::string whole = std::to_string(r.out_bits) + "'";
    auto range = [](u32 bits) { return "[" + std::to_string(bits - 1) + ":0]"; };
    auto slice = [](const ReplayPort& p) { return "[" + (p.width > 1 ? std::to_string(p.at + p.width - 1) + ":" : "") + std::to_string(p.at) + "]"; };
    const std::string spaced = unit_text(r.unit_mult, r.unit_exp, true), many = spaced.substr(0, spaced.find(' '));
    std::string imports, signals, outs, clocks, data, differs, never;
    for (const std::string& i : r.imports) imports += "    import " + i + ";\n";
    size_t w = 5;
    for (const auto* ports : {&r.in, &r.out})
        for (const ReplayPort& p : *ports)
            if (p.width > 1) w = std::max(w, 6 + range(p.width).size());
    std::vector<std::string> conns;
    const size_t wide = widest_name(r);
    auto conn = [&](const std::string& port, const std::string& to) { conns.push_back("." + padded(port, wide) + "(" + to + ")"); };
    for (const ReplayPort& p : r.in) {
        const std::string& n = p.port.name;
        signals += "    " + padded(p.width > 1 ? "logic " + range(p.width) : "logic", w) + " " + n + " = " + std::to_string(p.width) + "'b" + p.start + ";\n";
        (p.clock ? clocks : data) += "        " + n + " <= tb_step" + slice(p) + ";\n";
        // (a type by name: an enumeration takes no plain bits)
        const std::string type = tb_type(p.port);
        const bool named = !p.port.type.empty() && p.port.range.empty() && std::ranges::all_of(type, [](unsigned char c) { return std::isalnum(c) || c == '_' || c == ':'; });
        const bool type_of_own = std::ranges::find(r.params, type, &std::pair<std::string, std::string>::first) != r.params.end();  // (a type parameter's: only bits will do)
        conn(n, named && !type_of_own ? type + "'(" + n + ")" : n);
    }
    for (const ReplayPort& p : r.out) {
        const std::string& n = p.port.name;
        signals += "    " + padded(p.width > 1 ? "logic " + range(p.width) : "logic", w) + " " + n + ";\n";
        conn(n, n);
        outs += (outs.empty() ? "" : ", ") + n;
        differs += "        if (tb_wrong[tb_order]" + slice(p) + " != 0) tb_differs(\"" + n + "\", " + whole + "(tb_is[tb_order]" + slice(p) + "), " + whole + "(tb_want" + slice(p) + "));\n";
        if (std::ranges::find(r.unknown, n) == r.unknown.end()) never += "        if (tb_seen[tb_order]" + slice(p) + " == 0) begin\n            $display(\"ERROR: " + n + " was never known\");\n            tb_errors = tb_errors + 1;\n        end\n";
    }
    for (const std::string& n : r.not_in_dump) conn(n, "");
    std::string params;
    if (!r.params.empty()) {
        std::vector<std::string> v;
        for (const auto& [n, value] : r.params) v.push_back("." + n + "(" + value + ")");
        params = " #(\n" + lines(v, "        ") + "    )";
    }
    auto block = [](const std::string& what, const std::string& when, const std::string& body) {
        const std::string at = "tb_" + what;
        return body.empty() ? std::string() : "\n    wire " + at + " = " + when + ";\n    always @(posedge " + at + " or negedge " + at + ") begin\n" + body + "    end\n";
    };
    std::string runs = "    " + name + "_run edge_first (.tb_step(tb_step), .tb_is(tb_is[0]));\n";
    std::string choose;
    if (both) {
        runs = "    // Inputs change along with a clock, and the dump does not say which came first:\n    // the design is run both ways, and the one that differs from the dump first is out.\n" + runs + "    " + name +
               "_run #(.INPUTS_FIRST(1)) inputs_first (.tb_step(tb_step), .tb_is(tb_is[1]));\n    bit          tb_both = 1;\n";
        choose = "        if (tb_both && (tb_wrong[0] != 0) != (tb_wrong[1] != 0)) begin\n            tb_order = tb_wrong[0] != 0;\n            tb_both = 0;\n        end\n";
    }
    return header(r, "//") + tb_filled(kBenchSv, {{"UNIT", unit_text(r.unit_mult, r.unit_exp, false)},
                                                 {"NAME", name},
                                                 {"IN", range(r.in_bits)},
                                                 {"STEP", range(r.in_bits + 1)},
                                                 {"TOP", std::to_string(r.in_bits)},
                                                 {"BITS", std::to_string(r.in_bits)},
                                                 {"OUT", range(r.out_bits)},
                                                 {"LAST", both ? "1" : "0"},
                                                 {"FIRST", std::to_string(r.in_bits + 1) + "'b0" + first_bits(r)},
                                                 {"RUNS", runs},
                                                 {"DUMPED", both ? ", inputs_first" : ""},
                                                 {"SCALE", spaced.substr(spaced.find(' ') + 1)},
                                                 {"TIME", "($time + 64'd" + std::to_string(r.begin) + ")" + (many == "1" ? "" : " * " + many)},
                                                 {"CHOOSE", choose},
                                                 {"DIFFERS", differs},
                                                 {"NEVER", never},
                                                 {"IMPORTS", imports},
                                                 {"SIGNALS", signals},
                                                 {"MODULE", r.module},
                                                 {"PARAMS", params},
                                                 {"CONNS", lines(conns, "        ")},
                                                 {"OUTS", outs},
                                                 {"BLOCKS", block("clocks", "INPUTS_FIRST ? tb_second : tb_first", clocks) + block("inputs", "INPUTS_FIRST ? tb_first : tb_second", data)}});
}

constexpr std::string_view kBenchVhdl = R"VHDL(library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

-- The design, given each step's inputs: a clock's edge and then the rest, or the other way.
entity @NAME@_run is
    generic (INPUTS_FIRST : boolean);
    port (
        tb_step : in  std_logic_vector(@TOP@ downto 0);  -- (the top bit: another step)
        tb_is   : out std_logic_vector(@OUT@ downto 0)
    );
end entity @NAME@_run;

architecture replay of @NAME@_run is
@SIGNALS@
    function tb_bit(b : boolean) return std_logic is
    begin
        if b then
            return '1';
        end if;
        return '0';
    end function;
begin
    dut : entity work.@MODULE@
@GENERICS@        port map (
@CONNS@        );

    tb_is <= @OUTS@;

    process
    begin
        if INPUTS_FIRST then
@DATA@            wait for 0 ns;
@CLOCKS@        else
@CLOCKS@            wait for 0 ns;
@DATA@        end if;
        wait on tb_step;
    end process;
end architecture replay;

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use std.textio.all;
use std.env.all;

entity @NAME@ is
    generic (VECTORS : string := "@VECTORS@");  -- (from where it is run)
end entity @NAME@;

architecture replay of @NAME@ is
    subtype tb_outputs is std_logic_vector(@OUT@ downto 0);
    type tb_both is array (0 to 1) of tb_outputs;
    signal tb_step : std_logic_vector(@TOP@ downto 0) := "0@FIRST@";
    signal tb_is   : tb_both;
begin
    -- Where inputs change along with a clock, the dump does not say which came first:
    -- the design is run both ways, and the one that differs from the dump first is out.
    edge_first : entity work.@NAME@_run
        generic map (INPUTS_FIRST => false)
        port map (tb_step => tb_step, tb_is => tb_is(0));
    inputs_first : entity work.@NAME@_run
        generic map (INPUTS_FIRST => true)
        port map (tb_step => tb_step, tb_is => tb_is(1));

    process
        file steps             : text;
        variable status        : file_open_status;
        variable l             : line;
        variable gap           : integer;
        variable value, hidden : std_logic_vector(@INHEX@ downto 0);  -- (whole hex digits)
        variable want, checked : std_logic_vector(@OUTHEX@ downto 0);
        variable inputs        : std_logic_vector(@TOP@ downto 0);
        variable seen, wrong   : tb_both := (others => (others => '0'));
        variable order         : natural := 0;
        variable undecided     : boolean := true;
        variable errors, times : natural := 0;

        procedure differs(port_name : string; high, low : natural) is
        begin
            if unsigned(wrong(order)(high downto low)) /= 0 then
                errors := errors + 1;
                if errors <= 20 then
                    report port_name & " is " & to_hstring(tb_is(order)(high downto low)) & ", and was " & to_hstring(want(high downto low)) &
                        ", at " & time'image(now + @BEGIN@) severity error;
                end if;
            end if;
        end procedure;

        procedure ever_known(port_name : string; high, low : natural) is
        begin
            if unsigned(seen(order)(high downto low)) = 0 then
                errors := errors + 1;
                report port_name & " was never known" severity error;
            end if;
        end procedure;
    begin
        file_open(status, steps, VECTORS, read_mode);
        assert status = open_ok report "cannot open " & VECTORS severity failure;
        while not endfile(steps) loop
            readline(steps, l);
            read(l, gap);
            hread(l, value);
            hread(l, hidden);
            hread(l, want);
            hread(l, checked);
            inputs(@TOP@) := not tb_step(@TOP@);
            for i in 0 to @TOP@ - 1 loop
                inputs(i) := value(i);
                if hidden(i) = '1' then
                    inputs(i) := 'X';
                end if;
            end loop;
            tb_step <= inputs;
            wait for (gap / 2) * @UNIT@;
            -- (compared halfway to the next step, once this one has settled; an X counts once a bit has been known)
            if gap >= 2 then
                for k in tb_both'range loop
                    for i in tb_outputs'range loop
                        wrong(k)(i) := '0';
                        if is_x(tb_is(k)(i)) then
                            wrong(k)(i) := checked(i) and seen(k)(i);
                        else
                            seen(k)(i) := '1';
                            if to_x01(tb_is(k)(i)) /= want(i) then
                                wrong(k)(i) := checked(i);
                            end if;
                        end if;
                    end loop;
                end loop;
                if undecided and (unsigned(wrong(0)) = 0) /= (unsigned(wrong(1)) = 0) then
                    undecided := false;
                    if unsigned(wrong(0)) /= 0 then
                        order := 1;
                    end if;
                end if;
                if unsigned(checked) /= 0 then
                    times := times + 1;
                end if;
@DIFFERS@            end if;
            wait for (gap - gap / 2) * @UNIT@;
        end loop;
@NEVER@        assert errors = 0 report "FAIL: " & integer'image(errors) & " mismatches with the dump" severity failure;
        report "PASS: the outputs are as the dump has them, compared " & integer'image(times) & " times";
        finish;
    end process;
end architecture replay;
)VHDL";

std::string bench_vhdl(const Replay& r, const std::string& name, const std::string& vectors) {
    const size_t w = widest_name(r);
    std::string signals, outs, clocks, data, differs, never;
    std::vector<std::string> conns;
    for (const ReplayPort& p : r.in) {
        std::string type, give, take;
        (void)vhdl_convert(p, &type, &give, &take);
        const bool one = type.starts_with("std_") && type.find('(') == std::string::npos;
        std::string init = p.start;
        std::ranges::replace(init, 'x', 'X');
        // (the first step's values from the start: no edge before it)
        const std::string q = one ? "'" : "\"";
        signals += "    signal " + padded(p.port.name, w) + " : " + type + (type.starts_with("std_") || type.starts_with("signed") || type.starts_with("unsigned") ? " := " + q + init + q : std::string()) + ";\n";
        (p.clock ? clocks : data) += "            " + p.port.name + " <= " + give + ";\n";
    }
    for (const ReplayPort& p : r.out) {
        std::string type, give, take;
        (void)vhdl_convert(p, &type, &give, &take);
        signals += "    signal " + padded(p.port.name, w) + " : " + type + ";\n";
        outs += (outs.empty() ? "" : " & ") + take;
        const std::string at = "\"" + p.port.name + "\", " + std::to_string(p.at + p.width - 1) + ", " + std::to_string(p.at) + ");\n";
        differs += "                differs(" + at;
        if (std::ranges::find(r.unknown, p.port.name) == r.unknown.end()) never += "        ever_known(" + at;
    }
    for (const auto* ports : {&r.in, &r.out})
        for (const ReplayPort& p : *ports) conns.push_back(padded(p.port.name, w) + " => " + p.port.name);
    for (const std::string& n : r.not_in_dump) conns.push_back(padded(n, w) + " => open");
    std::string generics;
    if (!r.params.empty()) {
        std::vector<std::string> v;
        for (const auto& [n, value] : r.params) v.push_back(n + " => " + value);
        generics = "        generic map (\n" + lines(v, "            ") + "        )\n";
    }
    std::string first = first_bits(r);
    std::ranges::replace(first, 'x', 'X');
    const std::string unit = unit_text(r.unit_mult, r.unit_exp, true);
    return header(r, "--") + tb_filled(kBenchVhdl, {{"NAME", name},
                                                   {"TOP", std::to_string(r.in_bits)},
                                                   {"OUT", std::to_string(r.out_bits - 1)},
                                                   {"INHEX", std::to_string((r.in_bits + 3) / 4 * 4 - 1)},
                                                   {"OUTHEX", std::to_string((r.out_bits + 3) / 4 * 4 - 1)},
                                                   {"SIGNALS", signals},
                                                   {"MODULE", r.module},
                                                   {"GENERICS", generics},
                                                   {"CONNS", lines(conns, "            ")},
                                                   {"OUTS", outs},
                                                   {"CLOCKS", clocks},
                                                   {"DATA", data},
                                                   {"VECTORS", vectors},
                                                   {"FIRST", first},
                                                   {"UNIT", unit},
                                                   // (an integer of VHDL's has 32 bits)
                                                   {"BEGIN", std::to_string(r.begin / 1000000000) + " * (1000000000 * " + unit + ") + " + std::to_string(r.begin % 1000000000) + " * " + unit},
                                                   {"DIFFERS", differs},
                                                   {"NEVER", never}});
}

}  // namespace

std::string replay_bench(const Replay& r, const std::string& name, const std::string& vectors) { return r.vhdl ? bench_vhdl(r, name, vectors) : bench_sv(r, name); }

}  // namespace blit
