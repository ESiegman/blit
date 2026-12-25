#include "coretrace.hpp"

#include <algorithm>
#include <set>
#include <unordered_map>

#include "waveflow.hpp"
#include "wavevirtual.hpp"

namespace blit {

namespace {

// The signals that say it by convention, as the specifications and the
// cores have them, all in one scope (a member of a struct after a dot).
const std::vector<InsnWatchText>& known_watches() {
    static const std::vector<InsnWatchText> kWatches = {
        // RISC-V Formal Interface (YosysHQ's riscv-formal): most open RISC-V cores.
        {.name = "RVFI", .insn = "rvfi_insn", .pc = "rvfi_pc_rdata", .retired = "rvfi_valid", .enters = "rvfi_intr"},
        // PicoRV32's Pico Co-Processor Interface.
        {.name = "PCPI", .insn = "pcpi_insn", .start = "pcpi_valid", .done = "pcpi_ready"},
        // OpenHW's Core-V eXtension Interface.
        {.name = "CV-X-IF", .insn = "issue_req.instr", .start = "issue_valid && issue_ready", .start_id = "issue_req.id", .done = "result_valid && result_ready", .done_id = "result.id"},
        // VexRiscv's last stage.
        {.name = "VexRiscv", .insn = "lastStageInstruction", .pc = "lastStagePc", .retired = "lastStageIsFiring"},
        // mor1kx's trace port (OpenRISC).
        {.name = "mor1kx", .insn = "traceport_exec_insn_o", .pc = "traceport_exec_pc_o", .retired = "traceport_exec_valid_o"},
    };
    return kWatches;
}

using Member = WaveSampled CoreWatch::*;
constexpr std::pair<std::string InsnWatchText::*, Member> kParts[] = {
    {&InsnWatchText::insn, &CoreWatch::insn},       {&InsnWatchText::pc, &CoreWatch::pc},
    {&InsnWatchText::start, &CoreWatch::start},     {&InsnWatchText::start_id, &CoreWatch::start_id},
    {&InsnWatchText::done, &CoreWatch::done},       {&InsnWatchText::done_id, &CoreWatch::done_id},
    {&InsnWatchText::retired, &CoreWatch::retired}, {&InsnWatchText::enters, &CoreWatch::enters},
    {&InsnWatchText::unless, &CoreWatch::unless},
};

// The names a row needs in one scope (what it can do without: "enters").
std::vector<std::string> needs(const InsnWatchText& t) {
    std::vector<std::string> out;
    for (const auto& [text, member] : kParts) {
        HdlExpr e;
        std::string why;
        if ((t.*text).empty() || text == &InsnWatchText::enters || !e.parse(t.*text, &why)) continue;
        for (const std::string& n : e.names())
            if (std::ranges::find(out, n) == out.end()) out.push_back(n);
    }
    return out;
}

bool find_clock(const Wave& w, const std::string& named, const std::string& scope, u32* out, std::string* why) {
    const i64 c = named.empty() ? wave_clock_near(w, scope) : wave_resolve(w, named, scope);
    if (c < 0) return *why = named.empty() ? "no clock in the dump (a signal named clk)" : "no clock " + named + " in the dump", false;
    return *out = static_cast<u32>(c), true;
}

bool open_watch(const Wave& w, const InsnWatchText& t, const std::string& scope, CoreWatch* out, std::string* why) {
    out->name = t.name, out->scope = scope;
    for (const auto& [text, member] : kParts)
        if (!(t.*text).empty() && !(out->*member).read(w, t.*text, scope, why)) {
            if (text == &InsnWatchText::enters && !scope.empty()) continue;
            return false;
        }
    return find_clock(w, t.clock, scope, &out->clock, why);
}

}  // namespace

// ---------------------------------------------------------------- an expression at the edges

bool WaveSampled::read(const Wave& w, const std::string& text, const std::string& scope, std::string* why) {
    std::string err;
    if (!expr_.parse(text, &err)) return *why = "not an expression (" + err + "): " + text, false;
    vars_.clear();
    wave_ = &w;
    for (const std::string& n : expr_.names()) {
        const i64 whole = scope.empty() ? -1 : w.find(scope + "." + n);
        const i64 var = whole >= 0 ? whole : wave_resolve(w, n, scope);
        if (var < 0) return *why = "no signal " + n + " in the dump", false;
        const Lane& l = w.lanes[w.vars[static_cast<size_t>(var)].lane];
        if (l.kind() != LaneKind::kBits) return *why = n + " is not a signal of bits", false;
        vars_.emplace_back(n, static_cast<u32>(var));
    }
    if (std::string no; !expr_.selects_there([&](const std::string& n, HdlBits* v) { return wave_bits(w, std::ranges::find(vars_, n, &std::pair<std::string, u32>::first)->second, ~0ull, v); }, &no)) return *why = no, false;
    return there_ = true;
}

bool WaveSampled::at(u64 t, u64* value) {
    if (!t) return false;
    const u64 when = t - 1;
    if (when < from_ || when >= until_) {
        from_ = 0, until_ = ~0ull;
        std::vector<std::pair<bool, HdlBits>> now(vars_.size());
        for (size_t i = 0; i < vars_.size(); ++i) {
            const Lane& l = wave_->lanes[wave_->vars[vars_[i].second].lane];
            const u64 k = l.size() ? l.at(when) : ~0ull;
            const bool any = k < l.size();
            const u64 next = any ? k + 1 : 0;
            if (any) from_ = std::max(from_, l.time(k));
            if (next < l.size()) until_ = std::min(until_, l.time(next));
            now[i].first = wave_bits(*wave_, vars_[i].second, any ? k : ~0ull, &now[i].second);
        }
        HdlBits is;
        known_ = expr_.eval_bits(
            [&](const std::string& n, HdlBits* v) {
                for (size_t i = 0; i < vars_.size(); ++i)
                    if (vars_[i].first == n) return *v = now[i].second, now[i].first;
                return false;
            },
            &is);
        value_ = is.low, true_ = is.any();
    }
    return *value = value_, known_;
}

// ---------------------------------------------------------------- the places

bool core_watches(const Wave& w, const std::vector<InsnWatchText>& own, std::vector<CoreWatch>* out, std::string* why) {
    out->clear();
    bool good = true;
    for (size_t i = 0; i < own.size(); ++i) {
        const InsnWatchText& t = own[i];
        const std::string who = t.name.empty() ? "watch " + std::to_string(i + 1) : "\"" + t.name + "\"";
        CoreWatch c;
        std::string no;
        const bool spans = !t.start.empty() && !t.done.empty();
        if (!spans && t.retired.empty()) no = "it says neither when an instruction is \"retired\" nor its \"start\" and \"done\"";
        else if (t.insn.empty() && t.pc.empty()) no = "it says neither the instruction (\"insn\") nor where it is (\"pc\")";
        else if (open_watch(w, t, {}, &c, &no)) {
            if (c.name.empty()) c.name = "watch " + std::to_string(i + 1);
            out->push_back(std::move(c));
            continue;
        }
        if (good) *why = who + ": " + no, good = false;
    }
    // (Looked up by whole paths, not by scopes: a simulator that is told
    // each signal to dump may open its scope again for each.)
    std::unordered_map<std::string, u32> by_path;
    for (u32 v = 0; v < w.vars.size(); ++v) by_path.emplace(w.path(v), v);
    // (The same signals pass through several scopes: the outermost is said.)
    std::set<std::vector<u32>> seen;
    for (const InsnWatchText& t : known_watches()) {
        const std::vector<std::string> names = needs(t);
        for (u32 v = 0; v < w.vars.size(); ++v) {
            const std::string p = w.path(v);
            if (!p.ends_with(names[0]) || (p.size() > names[0].size() && p[p.size() - names[0].size() - 1] != '.')) continue;
            const std::string scope = p.size() > names[0].size() ? p.substr(0, p.size() - names[0].size() - 1) : std::string();
            std::vector<u32> lanes;
            for (const std::string& n : names)
                if (const auto x = by_path.find(scope.empty() ? n : scope + "." + n); x != by_path.end()) lanes.push_back(w.vars[x->second].lane);
            if (lanes.size() != names.size() || !seen.insert(lanes).second) continue;
            CoreWatch c;
            std::string no;
            if (open_watch(w, t, scope, &c, &no)) out->push_back(std::move(c));
        }
    }
    return good;
}

// ---------------------------------------------------------------- the cycles

void InsnTimes::add(u64 cycles, u64 when) {
    least = count ? std::min(least, cycles) : cycles;
    if (!count || cycles > most) most = cycles, most_at = when;
    ++count, sum += cycles, ++took[cycles];
}

u64 InsnTimes::median() const {
    u64 before = 0;
    for (const auto& [cycles, n] : took)
        if (before += n; before * 2 >= count) return cycles;
    return 0;
}

InsnTiming insn_timing(const Wave& w, const InsnBook& book, CoreWatch& watch, u16 machine, bool little, const CodeAt& code, u64 t0, u64 t1, const std::function<bool()>& stop) {
    InsnTiming out;
    out.name = watch.name, out.scope = watch.scope, out.spans = watch.spans();
    const auto custom = [&](u64 t, u64* pc, bool* placed) -> const CustomInsn* {
        *placed = watch.pc.there() && watch.pc.at(t, pc);
        u64 word = 0;
        if (watch.insn.there()) return watch.insn.at(t, &word) ? book.find(machine, word) : nullptr;
        return *placed && code ? book.find(machine, little, code(*pc), &word) : nullptr;
    };
    const auto add = [&](const CustomInsn* c, bool placed, u64 pc, u64 cycles, u64 when) {
        const u32 n = static_cast<u32>(c - book.insns().data());
        out.insns[n].add(cycles, when);
        if (placed) out.at[{n, pc}].add(cycles, when), out.places = true;
    };
    // What is under way, by its tag (none: 0, and one at a time).
    struct Going {
        const CustomInsn* insn = nullptr;  // (null: one of the set's own)
        bool placed = false;
        u64 pc = 0, cycle = 0, when = 0;
    };
    std::map<u64, Going> going;
    bool was = false, before = false;
    u64 last = 0;
    const bool tagged = watch.start_id.there() && watch.done_id.there();
    for (const u64 t : wave_edges(w, watch.clock)) {
        if (t < t0) continue;
        const u64 cycle = out.cycles;
        if (t > t1 || (!(cycle & 0xffff) && stop && stop())) break;
        ++out.cycles;
        if (watch.unless.is(t)) {
            going.clear(), was = before = false;
            continue;
        }
        if (!out.spans) {
            if (!watch.retired.is(t)) continue;
            ++out.all;
            Going g;
            if (const CustomInsn* c = custom(t, &g.pc, &g.placed); c && before) add(c, g.placed, g.pc, cycle - last, t);
            before = true, last = cycle;
            continue;
        }
        const bool starts = watch.start.is(t);
        u64 tag = 0;
        if (starts && tagged) (void)watch.start_id.at(t, &tag);
        // (Held until it is done, or for one cycle: a new one begins when none is under way, or as it rises again.)
        if (starts && (tagged ? !going.contains(tag) : going.empty() || !was)) {
            if (const auto g = going.find(tag); g != going.end() && g->second.insn) ++out.cut;
            Going g{.cycle = cycle, .when = t};
            g.insn = custom(t, &g.pc, &g.placed);
            going[tag] = g, ++out.all;
        }
        was = starts;
        if (watch.done.is(t)) {
            u64 of = 0;
            if (tagged) (void)watch.done_id.at(t, &of);
            if (const auto g = going.find(of); g != going.end()) {
                if (g->second.insn) add(g->second.insn, g->second.placed, g->second.pc, cycle - g->second.cycle + 1, g->second.when);
                going.erase(g);
            }
            was = false;
        }
    }
    for (const auto& [tag, g] : going) out.cut += g.insn != nullptr;
    return out;
}

InsnTiming insn_timing(const InsnBook& book, const WavePipe& pipe, u16 machine, bool little, const CodeAt& code) {
    InsnTiming out;
    out.name = "The pipeline", out.spans = out.places = true;
    out.cycles = pipe.times.size(), out.all = pipe.insns.size();
    for (const WavePipeInsn& i : pipe.insns) {
        u64 word = 0;
        const CustomInsn* c = code ? book.find(machine, little, code(i.id), &word) : nullptr;
        if (!c) continue;
        if (!i.retired) {
            ++out.cut;
            continue;
        }
        const u32 n = static_cast<u32>(c - book.insns().data());
        out.insns[n].add(i.stage.size(), pipe.times[i.first]), out.at[{n, i.id}].add(i.stage.size(), pipe.times[i.first]);
    }
    return out;
}

}  // namespace blit
