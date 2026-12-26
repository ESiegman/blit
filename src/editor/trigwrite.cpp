#include "trigwrite.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <map>

namespace blit {

namespace {

std::string of(size_t n, size_t most, std::string_view what) { return std::to_string(n) + " of " + std::to_string(most) + " " + std::string(what); }

// The probe a term is of, bound to its width; its name as the analyser has it.
bool probe_of(const TrigTerm& t, const std::vector<TrigSignal>& probes, bool own, std::string* name, IlaCompare* c, std::string* why) {
    const int at = trig_signal(probes, t.name, why);
    if (at < 0) return false;
    const TrigSignal& p = probes[static_cast<size_t>(at)];
    *name = std::string(trig_bare(own ? p.name : t.name));
    return trig_bind(t, p.width, c, why);
}

bool sound(const TrigSequence& s, std::string* why) {
    const std::vector<std::string> faults = trig_faults(s);
    if (!faults.empty()) *why = faults[0];
    return faults.empty();
}

// ---------------------------------------------------------------- Vivado's ILA

// Its trigger state machine language (UG908, "Trigger State Machine Language
// Description"): 16 states, each an if, an elseif and an else at most; four
// 16-bit counters, each compared with == or != and with one value only, one
// of them in a state's conditions, joined once to comparisons that are all
// && or all ||.
constexpr size_t kTsmStates = 16, kTsmCounters = 4;
constexpr u64 kTsmCount = 65535;

struct TsmWriter {
    const std::vector<TrigSignal>& probes;
    bool own;
    std::vector<std::string> counters;
    std::map<std::string, u64> compared;                     // each counter's one value
    std::map<std::string, std::vector<std::string>> values;  // each probe's comparisons
    std::string why;

    std::string counter(const std::string& n) const { return "$counter" + std::to_string(std::ranges::find(counters, n) - counters.begin()); }

    bool probe(const TrigTerm& t, std::string* out) {
        std::string name;
        IlaCompare c;
        if (!probe_of(t, probes, own, &name, &c, &why)) return false;
        static constexpr std::string_view kSym[] = {"==", "!=", "<", "<=", ">", ">="};
        const std::string_view op = c.op <= IlaOp::kGtEq ? kSym[static_cast<size_t>(c.op)] : "==";
        const std::string text = ila_compare_text(c);  // ("eq8'h40", "eq1'bR")
        *out = name + " " + std::string(op) + " " + text.substr(static_cast<size_t>(std::ranges::find_if(text, [](char ch) { return std::isdigit(static_cast<unsigned char>(ch)); }) - text.begin()));
        std::vector<std::string>& had = values[name];
        if (std::ranges::find(had, *out) == had.end()) had.push_back(*out);
        return true;
    }

    bool condition(const TrigWhen& any, std::string* out, std::string* used) {
        // The counter's part: in every way for the row to hold, or a way of its own.
        const TrigTerm* n = nullptr;
        size_t with = 0;
        for (const auto& all : any) {
            size_t here = 0;
            for (const TrigTerm& t : all)
                if (t.counter) {
                    if (n && !(*n == t)) return why = "one counter is compared in a condition, not two", false;
                    n = &t, ++here;
                }
            with += here != 0;
        }
        std::string count;
        if (n) {
            if (n->op != IlaOp::kEq && n->op != IlaOp::kNeq) return why = "a counter is compared with == or !=, no other way: $" + n->name, false;
            if (n->count > kTsmCount) return why = "a counter goes to " + std::to_string(kTsmCount) + ", not " + std::to_string(n->count), false;
            const auto [had, isnew] = compared.try_emplace(n->name, n->count);
            if (!isnew && had->second != n->count) return why = "$" + n->name + " is compared with " + std::to_string(had->second) + " and with " + std::to_string(n->count) + ": a counter has one value it is compared with, so use another counter", false;
            if (!used->empty() && *used != n->name) return why = "a state's conditions compare one counter, not both $" + *used + " and $" + n->name, false;
            *used = n->name;
            count = counter(n->name) + (n->op == IlaOp::kEq ? " == 'u" : " != 'u") + std::to_string(n->count);
        }
        const bool every = n && with == any.size();
        TrigWhen rest;
        bool always = false;
        for (const auto& all : any) {
            std::vector<TrigTerm> probes_only;
            std::ranges::copy_if(all, std::back_inserter(probes_only), [](const TrigTerm& t) { return !t.counter; });
            const bool had = probes_only.size() != all.size();
            if (!every && had && !probes_only.empty()) return why = "a counter is joined to the whole of a condition, not to a part of it", false;
            if (probes_only.empty()) always |= every;
            else rest.push_back(std::move(probes_only));
        }
        if (always) rest.clear();
        const bool ors = rest.size() > 1;
        std::string text;
        size_t terms = 0;
        for (const auto& all : rest) {
            if (ors && all.size() > 1) return why = "a condition's comparisons are joined all with && or all with ||", false;
            for (const TrigTerm& t : all) {
                std::string one;
                if (!probe(t, &one)) return false;
                text += (text.empty() ? "" : ors ? " || " : " && ") + one;
                ++terms;
            }
        }
        if (text.empty()) *out = count;
        else if (count.empty()) *out = text;
        else *out = (terms > 1 ? "(" + text + ")" : text) + (every ? " && " : " || ") + count;
        return true;
    }

    std::string actions(const TrigRow& r, const std::string& state, const std::string& in) const {
        std::string out;
        for (const std::string& n : r.reset) out += in + "reset_counter " + counter(n) + ";\n";
        for (const std::string& n : r.count) out += in + "increment_counter " + counter(n) + ";\n";
        return out + in + (r.then == TrigRow::kTrigger ? "trigger;\n" : "goto " + (r.then == TrigRow::kGoto ? r.to : state) + ";\n");
    }
};

bool tsm_write(const TrigSequence& s, std::string_view name, const std::vector<TrigSignal>& probes, bool own, TrigForm* out, std::string* why) {
    if (!sound(s, why)) return false;
    if (s.states.size() > kTsmStates) return *why = "it takes " + std::to_string(kTsmStates) + " states, not " + std::to_string(s.states.size()), false;
    TsmWriter w{.probes = probes, .own = own, .counters = s.counters(), .compared = {}, .values = {}, .why = {}};
    if (w.counters.size() > kTsmCounters) return *why = "it has " + std::to_string(kTsmCounters) + " counters, not " + std::to_string(w.counters.size()), false;
    TrigForm f;
    f.text = "# " + std::string(name) + ": a trigger state machine for Vivado's ILA, written by blit\n";
    for (size_t i = 0; i < w.counters.size(); ++i) f.text += "# $counter" + std::to_string(i) + ": " + w.counters[i] + "\n";
    for (const TrigState& st : s.states) {
        const auto wrong = [&] { return *why = "In " + st.name + ": " + w.why, false; };
        f.text += "state " + st.name + ":\n";
        std::string used;
        size_t ifs = 0;
        const TrigRow* last = nullptr;
        for (const TrigRow& r : st.rows) {
            if (r.any.empty()) {
                last = &r;
                break;
            }
            if (++ifs > 2) return w.why = "a state has two conditions and an else, not " + std::to_string(st.rows.size()) + " rows", wrong();
            std::string cond;
            if (!w.condition(r.any, &cond, &used)) return wrong();
            f.text += std::string(ifs == 1 ? "  if" : "  elseif") + " (" + cond + ") then\n" + w.actions(r, st.name, "    ");
        }
        const TrigRow stay;
        if (!last) last = &stay;
        if (!ifs) f.text += w.actions(*last, st.name, "  ");
        else f.text += "  else\n" + w.actions(*last, st.name, "    ") + "  endif\n";
    }
    f.uses = of(s.states.size(), kTsmStates, "states") + ", " + of(w.counters.size(), kTsmCounters, "counters");
    for (const auto& [probe, had] : w.values) {
        // (Vivado says "Unable to fit compare values" of a second one, == and != of one value too.)
        std::string none;
        const int its = trig_signal(probes, probe, &none);
        const u32 has = its < 0 ? 0 : probes[static_cast<size_t>(its)].comparators;
        if (has && had.size() > has)
            return *why = probe + " is compared " + std::to_string(had.size()) + " ways, and this ILA has " + (has == 1 ? "one comparator" : std::to_string(has) + " comparators") + " for it (Number of Comparators in the IP's settings)", false;
        if (had.size() > 1 && !has) f.notes.push_back(probe + " is compared " + std::to_string(had.size()) + " ways: the ILA needs that many comparators for it");
    }
    *out = std::move(f);
    return true;
}

bool tsm_run(const TrigSequence& s, const TrigForm&, const TrigSamples& on, TrigRun* out, std::string* why) { return trig_run(s, on, out, why); }

// ---------------------------------------------------------------- LiteScope

// Its trigger is a list of 16 matches (mask and value over all its probes),
// met one after another, a sample each at most: no counters, no jumps
// (_Trigger in litescope/core.py; an edge is two matches). A sequence whose
// states and counters, followed from the start, have one way on at each
// step is such a list: counters are worked out here, not in the FPGA.
constexpr size_t kLiteMatches = 16;

using Bits = std::map<std::string, std::string>;  // a probe's bits, x for any

struct LiteWriter {
    const TrigSequence& s;
    const std::vector<TrigSignal>& probes;
    bool own;
    std::string why;

    // One way for a row to hold: its probes' bits (an edge: the bit it goes
    // to, and which way). ok false: it never does.
    struct Way {
        Bits bits;
        std::string edge;  // the probe
        size_t terms = 0;
        bool never = false;
    };

    static size_t known(std::string_view b) { return static_cast<size_t>(std::ranges::count_if(b, [](char c) { return c != 'x'; })); }
    static void flip(std::string* b) {
        for (char& c : *b) c = c == '0' ? '1' : c == '1' ? '0' : c;
    }
    static bool add(Bits* to, const std::string& probe, const std::string& bits) {  // (false: they cannot both hold)
        const auto [it, isnew] = to->try_emplace(probe, bits);
        if (isnew) return true;
        for (size_t i = 0; i < bits.size(); ++i) {
            if (bits[i] == 'x') continue;
            if (it->second[i] != 'x' && it->second[i] != bits[i]) return false;
            it->second[i] = bits[i];
        }
        return true;
    }

    bool way(const std::vector<TrigTerm>& all, Way* w) {
        for (const TrigTerm& t : all) {
            if (t.counter) continue;
            std::string name;
            IlaCompare c;
            if (!probe_of(t, probes, own, &name, &c, &why)) return false;
            std::string bits;
            if (c.op == IlaOp::kEither) return why = name + ": either edge is two ways at once, and it matches one", false;
            if (c.op == IlaOp::kRising || c.op == IlaOp::kFalling) {
                bits = c.op == IlaOp::kRising ? "1" : "0";
                w->edge = name;
            } else {
                if (c.op != IlaOp::kEq && c.op != IlaOp::kNeq) return why = name + ": it compares with == and don't-care bits only", false;
                bits = trig_bits(c);
                if (c.op == IlaOp::kNeq) {
                    if (known(bits) == 0) w->never = true;
                    else if (known(bits) > 1) return why = name + ": != is only for one bit, as it compares with == only", false;
                    else flip(&bits);
                }
            }
            if (!add(&w->bits, name, bits)) w->never = true;
            ++w->terms;
        }
        return true;
    }

    // Whether `first` holds whenever `then` does: tried before it, it leaves it nothing.
    static bool covers(const Way& first, const Way& then) {
        if (!first.edge.empty() && first.edge != then.edge) return false;
        return std::ranges::all_of(first.bits, [&](const auto& b) {
            const auto it = then.bits.find(b.first);
            if (it == then.bits.end()) return known(b.second) == 0;
            for (size_t i = 0; i < b.second.size(); ++i)
                if (b.second[i] != 'x' && b.second[i] != it->second[i]) return false;
            return true;
        });
    }

    static bool counts(const TrigTerm& t, const std::map<std::string, u64>& at) {
        const auto it = at.find(t.name);
        const u64 v = it == at.end() ? 0 : it->second;
        switch (t.op) {
            case IlaOp::kEq: return v == t.count;
            case IlaOp::kNeq: return v != t.count;
            case IlaOp::kLt: return v < t.count;
            case IlaOp::kLtEq: return v <= t.count;
            case IlaOp::kGt: return v > t.count;
            default: return v >= t.count;
        }
    }

    bool matches(std::vector<TrigForm::Match>* out, std::vector<std::string>* notes) {
        size_t state = 0;
        std::map<std::string, u64> at;  // (the counters not 0)
        for (;;) {
            const TrigState& st = s.states[state];
            const auto wrong = [&](const std::string& w) { return why = "In " + st.name + ": " + w, false; };
            std::vector<Way> stays;  // what keeps it here, tried before the way on
            std::vector<Way> tried;  // the rows before
            Way on;
            bool have = false, trigger = false;
            size_t next = 0;
            std::map<std::string, u64> then;
            for (const TrigRow& r : st.rows) {
                std::vector<Way> ways;
                bool always = r.any.empty();
                for (const auto& all : r.any) {
                    if (!std::ranges::all_of(all, [&](const TrigTerm& t) { return !t.counter || counts(t, at); })) continue;
                    Way w;
                    if (!way(all, &w)) return wrong(why);
                    if (!w.never) always |= w.terms == 0, ways.push_back(std::move(w));
                }
                if (always) ways = {Way{}};
                std::erase_if(ways, [&](const Way& w) { return std::ranges::any_of(tried, [&](const Way& t) { return covers(t, w); }); });
                if (ways.empty()) continue;
                tried.insert(tried.end(), ways.begin(), ways.end());
                std::map<std::string, u64> after = at;
                for (const std::string& n : r.reset) after.erase(n);
                for (const std::string& n : r.count) ++after[n];
                const size_t to = r.then == TrigRow::kGoto ? static_cast<size_t>(s.state(r.to)) : state;
                if (r.then != TrigRow::kTrigger && to == state && after == at) {
                    stays.insert(stays.end(), ways.begin(), ways.end());
                } else {
                    if (have) return wrong("it can go on in two ways, and LiteScope's matches come one after another with no jumps");
                    if (ways.size() > 1) return wrong("it goes on for either of two conditions, and LiteScope waits for one");
                    on = ways[0], have = true, trigger = r.then == TrigRow::kTrigger, next = to, then = std::move(after);
                    // (What was tried first and keeps it here must not hold.)
                    for (const Way& w : stays) {
                        Bits both = on.bits;
                        if (std::ranges::any_of(w.bits, [&](const auto& b) { return !add(&both, b.first, b.second); })) continue;
                        if (w.terms == 0) return wrong("nothing gets it out of there");
                        if (w.bits.size() != 1 || !w.edge.empty() || known(w.bits.begin()->second) != 1) return wrong("it stays for a condition LiteScope cannot match the opposite of");
                        std::string b = w.bits.begin()->second;
                        flip(&b);
                        (void)add(&on.bits, w.bits.begin()->first, b);
                        ++on.terms;
                    }
                }
                if (always) break;
            }
            if (!have) return wrong("nothing gets it out of there");
            if (!on.edge.empty()) {
                if (on.terms > 1) return wrong("an edge of " + on.edge + " together with anything else: LiteScope matches an edge as two samples, one after the other");
                // Seen at the other level first, where the match before does not say it was.
                std::string other = on.bits.begin()->second;
                flip(&other);
                const std::vector<std::pair<std::string, std::string>> none;
                const auto& before = out->empty() ? none : out->back().bits;
                const auto it = std::ranges::find_if(before, [&](const auto& b) { return b.first == on.edge; });
                const std::string was = it == before.end() ? "x" : it->second;
                if (was != other) {
                    if (was == "x" && !out->empty()) notes->push_back("In " + st.name + ": an edge of " + on.edge + " on the very next sample is missed, as LiteScope sees it at " + other + " first");
                    out->push_back({st.name, {{on.edge, other}}});
                }
            }
            out->push_back({st.name, {on.bits.begin(), on.bits.end()}});
            if (out->size() > kLiteMatches) return why = "it takes more than LiteScope's " + std::to_string(kLiteMatches) + " matches one after another (each count of a counter is one)", false;
            if (trigger) return true;
            state = next, at = std::move(then);
        }
    }
};

std::string py(std::string_view s) {
    std::string out = "\"";
    for (const char c : s) {
        if (c == '"' || c == '\\') out += '\\';
        out += c;
    }
    return out + "\"";
}

constexpr std::string_view kLiteScript = R"PY(import argparse
import sys
import time

p = argparse.ArgumentParser(description="Arm LiteScope with this trigger, and save what it captures.")
p.add_argument("out", nargs="?", default="capture.vcd", help="the capture, as .vcd, .csv, .sr, .json or .py")
p.add_argument("--host", default="localhost", help="where litex_server runs")
p.add_argument("--port", type=int, default=1234, help="its port")
p.add_argument("--csr-csv", default="csr.csv", help="the design's registers")
p.add_argument("--csv", default="analyzer.csv", help="the analyzer's probes")
p.add_argument("--name", default="analyzer", help="the analyzer's name in the design")
p.add_argument("--offset", type=int, default=None, help="samples kept from before the trigger (an eighth of its depth)")
p.add_argument("--wait", type=float, default=60, help="seconds to wait for the trigger")
a = p.parse_args()

from litex import RemoteClient
from litescope import LiteScopeAnalyzerDriver

bus = RemoteClient(host=a.host, port=a.port, csr_csv=a.csr_csv)
bus.open()
try:
    scope = LiteScopeAnalyzerDriver(bus.regs, a.name, config_csv=a.csv)
    names = {n for m in MATCHES for n in m}
    group = next((g for g, had in sorted(scope.layouts.items()) if names <= {n for n, _ in had}), None)
    if group is None:
        sys.exit("No group of the analyzer has all of: " + ", ".join(sorted(names)))
    scope.configure_group(group)
    for m in MATCHES:
        scope.add_trigger(cond=m)
    scope.run(offset=scope.depth // 8 if a.offset is None else a.offset)
    until = time.time() + a.wait
    while not scope.done():
        if time.time() > until:
            scope.clear()
            sys.exit("No trigger in %g s" % a.wait)
        time.sleep(0.05)
    scope.upload()
    scope.save(a.out)
finally:
    bus.close()
print("Captured: " + a.out)
)PY";

bool lite_write(const TrigSequence& s, std::string_view name, const std::vector<TrigSignal>& probes, bool own, TrigForm* out, std::string* why) {
    if (!sound(s, why)) return false;
    LiteWriter w{.s = s, .probes = probes, .own = own, .why = {}};
    TrigForm f;
    if (!w.matches(&f.matches, &f.notes)) return *why = w.why, false;
    f.text = "#!/usr/bin/env python3\n# " + std::string(name) + ": a trigger for LiteScope, written by blit. It needs litex and litescope,\n# and a litex_server that has the board.\n\n# What is waited for, one match after another; an x is any bit.\nMATCHES = [\n";
    for (const TrigForm::Match& m : f.matches) {
        f.text += "    {";
        for (size_t i = 0; i < m.bits.size(); ++i) f.text += (i ? ", " : "") + py(m.bits[i].first) + ": " + py("0b" + m.bits[i].second);
        f.text += "},  # " + m.state + "\n";
    }
    f.text += "]\n\n" + std::string(kLiteScript);
    f.uses = of(f.matches.size(), kLiteMatches, "matches");
    *out = std::move(f);
    return true;
}

bool lite_run(const TrigSequence& s, const TrigForm& form, const TrigSamples& on, TrigRun* out, std::string* why) {
    std::vector<TrigSignal> signals;
    for (const TrigSamples::Signal& g : on.signals) signals.push_back(g.is);
    std::vector<std::pair<int, IlaCompare>> terms;
    std::vector<std::vector<size_t>> matches;
    for (const TrigForm::Match& m : form.matches) {
        std::vector<size_t>& to = matches.emplace_back();
        for (const auto& [name, bits] : m.bits) {
            const int at = trig_signal(signals, name, why);
            if (at < 0) return false;
            to.push_back(terms.size());
            IlaCompare c{.op = IlaOp::kEq, .width = static_cast<u32>(bits.size()), .radix = 'b', .value = bits};
            std::ranges::replace(c.value, 'x', 'X');
            terms.emplace_back(at, std::move(c));
        }
    }
    TrigWalk walk(on, std::move(terms));
    TrigRun run;
    size_t window = 0, met = 0;
    const auto came = [&](u64 sample) {
        if (run.fired || met == matches.size()) return;
        const auto st = static_cast<u32>(std::max(0, s.state(form.matches[met].state)));
        if (run.steps.empty() || run.steps.back().state != st || !met) run.steps.push_back({sample, st});
        if (run.steps.size() > TrigRun::kMost) run.steps.erase(run.steps.begin()), ++run.dropped;
    };
    bool idle = false;
    if (on.count) came(0);
    for (u64 i = 0; i < on.count; ++i) {
        const bool first = i == 0 || (window < on.windows.size() && on.windows[window] == i);
        if (first && i) ++window, met = 0, idle = false, came(i);
        walk.to(i, first);
        if (idle || !std::ranges::all_of(matches[met], [&](size_t t) { return walk.holds(t); })) continue;
        if (++met < matches.size()) {
            came(i + 1);
            continue;
        }
        if (run.fired) ++run.again;
        else run.fired = true, run.at = i;
        met = 0;
        idle = !on.windows.empty();
    }
    *out = std::move(run);
    return true;
}

constexpr TrigAnalyser kAnalysers[] = {
    {"vivado", "Vivado's ILA", ".tsm", tsm_write, tsm_run},
    {"litescope", "LiteScope", "_litescope.py", lite_write, lite_run},
};

}  // namespace

std::span<const TrigAnalyser> trig_analysers() { return kAnalysers; }
const TrigAnalyser* trig_analyser(std::string_view key) {
    const auto* it = std::ranges::find(kAnalysers, key, &TrigAnalyser::key);
    return it == std::end(kAnalysers) ? nullptr : it;
}

std::vector<TrigSignal> litescope_probes(std::string_view csv, u32* depth) {
    std::vector<TrigSignal> out;
    if (depth) *depth = 0;
    for (size_t at = 0; at < csv.size();) {
        const size_t nl = std::min(csv.find('\n', at), csv.size());
        std::string_view line = csv.substr(at, nl - at);
        at = nl + 1;
        std::string_view f[4];
        size_t n = 0;
        for (size_t a = 0; a <= line.size() && n < 4;) {
            const size_t c = std::min(line.find(',', a), line.size());
            f[n++] = line.substr(a, c - a);
            a = c + 1;
        }
        if (n < 4) continue;
        const auto v = static_cast<u32>(std::strtoul(std::string(f[3]).c_str(), nullptr, 10));
        if (f[0] == "config" && f[2] == "depth" && depth) *depth = v;
        // (One in several of its groups is one probe.)
        if (f[0] == "signal" && v && std::ranges::none_of(out, [&](const TrigSignal& s) { return s.name == f[2]; })) out.push_back({std::string(f[2]), v});
    }
    return out;
}

}  // namespace blit
