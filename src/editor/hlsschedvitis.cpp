// Vitis HLS's schedules (hlsschedule.hpp has the model): what synthesis
// leaves for each function in its solution's .autopilot/db, as
// NAME.verbose.sched.rpt. Its "FSM state operations" list each state's
// operations: the statement, its C++ line, how far through its cycles it is
// ([3/4]: three to go of four; 2026.2 numbers each of those cycles as an
// operation of its own) and its delay; "FSM state transitions", the
// ways between states; the loops' own numbers are in its "Loop" table and
// its list of pipelines. What a statement needs is in its own text (LLVM's:
// the %names it uses). The run's log says why a loop missed its interval.
#include <algorithm>
#include <cstdlib>
#include <map>
#include <set>
#include <utility>

#include "hlsschedule.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

std::string_view trim(std::string_view s) { return str_trim(s, " \t\r"); }

u32 number(std::string_view s) {
    s = trim(s);
    u32 v = 0;
    for (const char c : s) {
        if (c < '0' || c > '9' || v > 100'000'000) break;
        v = v * 10 + static_cast<u32>(c - '0');
    }
    return v;
}
double real(std::string_view s) { return std::strtod(std::string(trim(s)).c_str(), nullptr); }

// What is between two marks, from `at` on ("" if they are not there).
std::string_view between(std::string_view s, std::string_view a, std::string_view b, size_t at = 0) {
    const size_t i = s.find(a, at);
    if (i == std::string_view::npos) return {};
    const size_t j = s.find(b, i + a.size());
    return j == std::string_view::npos ? std::string_view{} : s.substr(i + a.size(), j - i - a.size());
}

bool digit(char c) { return c >= '0' && c <= '9'; }

// "fir.cpp:9->top.cpp:20" (its own place first, then who it was inlined into).
void place(std::string_view s, std::string* file, u32* line) {
    s = s.substr(0, s.find("->"));
    const size_t colon = s.rfind(':');
    if (colon == std::string_view::npos || colon + 1 >= s.size() || !digit(s[colon + 1])) return;
    *file = std::string(trim(s.substr(0, colon)));
    *line = number(s.substr(colon + 1));
}

std::vector<std::string_view> cells(std::string_view line) {
    std::vector<std::string_view> out;
    line = trim(line);
    if (line.size() < 2 || line.front() != '|') return out;
    line.remove_prefix(1);
    while (!line.empty()) {
        const size_t bar = std::min(line.find('|'), line.size());
        out.push_back(line.substr(0, bar));
        line.remove_prefix(std::min(bar + 1, line.size()));
    }
    return out;
}

// The %names a statement has: the one it makes, those it uses.
struct Names {
    std::string made;
    std::vector<std::string> used;
};
Names names_of(std::string_view s) {
    Names n;
    const auto word = [](char c) { return digit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '.' || c == '-'; };
    for (size_t at = s.find('%'); at != std::string_view::npos; at = s.find('%', at)) {
        size_t end = ++at;
        while (end < s.size() && word(s[end])) ++end;
        const std::string name(s.substr(at, end - at));
        if (at == 1 && trim(s.substr(end)).starts_with("=")) n.made = name;
        else n.used.push_back(name);
        at = end;
    }
    return n;
}

struct Row {  // of the Loop table
    std::string name, latency, trip;
    u32 depth = 0, ii = 0, target = 0;
    bool pipelined = false;
};

// A memory's ports, from its core: "<Ports = 2>", or by its kind (RAM_1P, RAM_T2P).
u32 ports_of(std::string_view rest) {
    if (const u32 n = number(between(rest, "<Ports = ", ">"))) return n;
    for (const auto& [key, n] : {std::pair<std::string_view, u32>{"M_1P", 1}, {"M_2P", 2}, {"M_S2P", 1}, {"M_T2P", 2}, {"M_1WNR", 0}})
        if (rest.find(key) != std::string_view::npos) return n;
    return 0;
}

bool read_function(std::string_view text, HlsFunction* f, std::string* version) {
    std::vector<Row> rows;
    std::map<u32, u32> by_id;  // the tool's number of an operation: ours
    std::map<std::pair<std::string, u32>, std::vector<u32>> open;  // a statement with so many cycles to go: ours, the first to start first
    std::vector<Names> names;
    struct Pipeline {
        u32 ii = 0;
        std::vector<u32> states;
    };
    std::vector<Pipeline> pipelines;
    enum { kNone, kLatency, kLoops, kWays, kOps } in = kNone;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        const std::string_view line = text.substr(at, nl - at), t = trim(line);
        at = nl + 1;
        if (t.starts_with("== ") && t.find("Report for '") != std::string_view::npos) {
            f->name = std::string(between(t, "Report for '", "'"));
        } else if (t.starts_with("* Version:")) {
            const std::string_view v = trim(t.substr(10));
            *version = std::string(v.substr(0, v.find(" (")));
        } else if (t.starts_with("+ Latency")) {
            in = kLatency;
        } else if (t.starts_with("* Loop:")) {
            in = kLoops;
        } else if (t.starts_with("* FSM state transitions")) {
            in = kWays;
        } else if (t.starts_with("* FSM state operations")) {
            in = kOps;
        } else if (t.starts_with("=====") || (t.starts_with("+ ") && in != kOps)) {
            in = kNone;
        } else if (t.starts_with("Pipeline-") && t.find("States = {") != std::string_view::npos) {
            Pipeline p;
            p.ii = number(between(t, "II = ", ","));
            std::string_view s = between(t, "States = {", "}");
            while (!(s = trim(s)).empty()) {
                if (const u32 n = number(s)) p.states.push_back(n);
                s.remove_prefix(std::min(s.find(' '), s.size()));
            }
            pipelines.push_back(std::move(p));
        } else if (const std::vector<std::string_view> c = cells(line); c.size() >= 4 && trim(c[0]) == "ap_clk") {
            f->clock = real(c[1]);
            f->usable = f->clock - real(c[3]);
        } else if (in == kLatency && c.size() >= 7) {
            if (const std::string_view low = trim(c[0]), high = trim(c[1]); f->latency.empty() && number(low)) f->latency = std::string(low) + (low == high ? "" : " to " + std::string(high));
        } else if (in == kLoops && c.size() >= 8) {
            Row r;
            std::string_view name = trim(c[0]);
            while (!name.empty() && (name[0] == '-' || name[0] == '+')) r.depth += name[0] == '+', name.remove_prefix(1);
            if (name = trim(name); name.empty() || name == "Loop Name") continue;
            r.name = std::string(name);
            const std::string low(trim(c[1])), high(trim(c[2]));
            r.latency = low == high ? low : low + " to " + high;
            r.ii = number(c[4]), r.target = number(c[5]);
            r.trip = std::string(trim(c[6]));
            if (r.trip == "-") r.trip.clear();
            r.pipelined = trim(c[7]) == "yes";
            rows.push_back(std::move(r));
        } else if (in == kWays) {
            const size_t arrow = t.find("-->");
            if (arrow == std::string_view::npos) continue;
            const u32 from = number(t);
            std::string_view s = t.substr(arrow + 3);
            while (!(s = trim(s)).empty()) {
                if (const u32 to = number(s)) f->ways.push_back({from - 1, to - 1});
                s.remove_prefix(std::min(s.find(' '), s.size()));
            }
        } else if (in == kOps && t.starts_with("ST_")) {
            const u32 state = number(t.substr(3)), id = number(between(t, "Operation ", " "));
            const std::string_view stage = between(t, " [", "]");
            const size_t slash = stage.find('/');
            if (!state || !id || slash == std::string_view::npos) continue;
            const u32 left = number(stage), of = number(stage.substr(slash + 1));
            const size_t quote = t.find("\"", t.find("--->"));
            // (the statement: to the quote before its place, or before the next arrow; it may have quotes in it)
            size_t end = t.find("--->", quote == std::string_view::npos ? 0 : quote);
            if (quote == std::string_view::npos || end == std::string_view::npos) continue;
            const std::string_view middle = trim(t.substr(quote + 1, end - quote - 1));
            const size_t close = middle.rfind('"');
            if (close == std::string_view::npos) continue;
            const std::string_view rest = t.substr(end + 4);
            // ("(2.03ns)", or a registered memory's "( I:0.00ns O:1.20ns )": when what it gives is there)
            std::string_view ns = between(t, " (", "ns");
            if (const std::string_view io = between(t, " ( I:", " )"); !io.empty()) ns = between(io, "O:", "ns");
            const double delay = real(ns);
            const std::string statement(middle.substr(0, close));
            auto [it, fresh] = by_id.try_emplace(id, static_cast<u32>(f->ops.size()));
            if (fresh && left < of)
                if (const auto was = open.find({statement, left + 1}); was != open.end() && !was->second.empty()) {
                    it->second = was->second.front(), fresh = false;
                    was->second.erase(was->second.begin());
                }
            if (left > 1) open[{statement, left}].push_back(it->second);
            if (!fresh) {  // (its next cycle)
                HlsOp& o = f->ops[it->second];
                o.last = std::max(o.last, state - 1), o.first = std::min(o.first, state - 1);
                if (left == 1) o.delay = delay;
                continue;
            }
            HlsOp o;
            o.text = statement;
            place(between(middle.substr(close), "[", "]"), &o.file, &o.line);
            o.kind = std::string(between(rest, "'", "'"));
            const size_t second = rest.find("' '");
            o.name = second == std::string_view::npos ? o.kind : std::string(between(rest, "'", "'", second + 2));
            o.first = o.last = o.block = state - 1;
            o.delay = delay;
            o.ports = ports_of(rest);
            o.keep = o.kind == "call";
            // (a call by the function it runs: the tool calls every one of no line "call_ln0")
            if (const size_t to = o.text.find('@'); o.keep && to != std::string::npos) o.name = o.text.substr(to + 1, o.text.find_first_of(",() ", to) - to - 1);
            names.push_back(names_of(o.text));
            f->ops.push_back(std::move(o));
        }
    }
    if (f->name.empty() || f->ops.empty()) return false;
    f->states = true;

    // What each needs, by name; a name made later is the pass before's.
    std::map<std::string, u32> made;
    for (u32 k = 0; k < names.size(); ++k)
        if (!names[k].made.empty()) made.emplace(names[k].made, k);
    std::map<std::string, std::vector<u32>> scalars;  // a local variable's loads and stores
    for (u32 k = 0; k < f->ops.size(); ++k) {
        HlsOp& o = f->ops[k];
        const bool memory = o.kind == "load" || o.kind == "store";
        for (const std::string& n : names[k].used) {
            const auto it = made.find(n);
            if (it == made.end() || it->second == k) continue;
            const HlsOp& a = f->ops[it->second];
            if (a.kind == "alloca") continue;
            const bool later = it->second > k && (o.kind == "phi" || o.kind == "phimux" || a.first >= o.first);
            o.needs.push_back({it->second, HlsNeed::kData, later});
        }
        if (!memory || names[k].used.empty()) continue;
        std::string at = names[k].used.back();
        const auto it = made.find(at);
        if (it != made.end() && f->ops[it->second].kind == "getelementptr" && !names[it->second].used.empty()) {
            o.array = names[it->second].used.front();
        } else if (it != made.end() && f->ops[it->second].kind == "alloca") {
            if (o.ports || f->ops[it->second].ports) o.array = at;
            else scalars[at].push_back(k);
        } else if (it == made.end()) {
            o.array = at;
        }
        if (!o.array.empty()) o.keep = true;
    }
    for (const auto& [name, uses] : scalars) {
        u32 last = kHlsNone;
        for (const u32 k : uses)
            if (f->ops[k].kind == "store") last = k;
        // A load before the last store has the pass before's value (what is
        // stored before a loop is there in time, and holds nothing up).
        for (const u32 k : uses)
            if (last != kHlsNone && f->ops[k].kind != "store") f->ops[k].needs.push_back({last, HlsNeed::kData, k < last});
    }
    // (A memory's ports are said where its core is, once.)
    std::map<std::string, u32> ports;
    for (const HlsOp& o : f->ops)
        if (!o.array.empty()) ports[o.array] = std::max(ports[o.array], o.ports);
    for (HlsOp& o : f->ops)
        if (!o.array.empty()) o.ports = ports[o.array];

    // The loops: the state machine's, in order, are the table's, in order.
    std::vector<std::vector<u32>> loops = hls_block_loops(f->ways);
    for (const Pipeline& p : pipelines) {  // (one whose states do not go round: a pipeline with a state machine of its own)
        std::vector<u32> b;
        for (const u32 s : p.states) b.push_back(s - 1);
        std::ranges::sort(b);
        if (b.empty() || rows.size() <= loops.size() || std::ranges::any_of(loops, [&](const auto& l) { return std::ranges::binary_search(l, b.front()); })) continue;
        loops.push_back(std::move(b));
        std::ranges::sort(loops, {}, [](const auto& l) { return l.front(); });
    }
    for (std::vector<u32>& l : loops)  // (a pipeline's later states are past its way back)
        for (const Pipeline& p : pipelines)
            if (std::ranges::find(p.states, l.front() + 1) != p.states.end() && p.states.size() > l.size()) {
                for (const u32 n : p.states) l.push_back(n - 1);
                std::ranges::sort(l);
                l.erase(std::ranges::unique(l).begin(), l.end());
            }
    for (size_t k = 0; k < loops.size(); ++k) {
        HlsLoop l;
        l.blocks = loops[k];
        const bool matched = loops.size() == rows.size();
        if (matched) l.name = rows[k].name, l.ii = rows[k].ii, l.target = rows[k].target, l.trip = rows[k].trip, l.latency = rows[k].latency, l.pipelined = rows[k].pipelined;
        for (const Pipeline& p : pipelines)
            if (std::ranges::includes(l.blocks, std::vector<u32>{p.states.empty() ? ~0u : p.states.front() - 1}) && p.states.size() >= l.blocks.size()) l.pipelined = true, l.ii = p.ii;
        // Its line: the one its name was made from, else the first said in its first state.
        for (const HlsOp& o : f->ops) {
            const bool own = o.text.find("SpecLoopName") != std::string::npos, head = o.block == l.blocks.front();
            if (!o.line || !(head || (own && std::ranges::binary_search(l.blocks, o.block)))) continue;
            if (!l.line || own || o.line < l.line) l.line = o.line, l.file = o.file;
            if (own) break;
        }
        // What a pipeline of its own does before its first pass is in that pass's first
        // state, up to the jump into the loop.
        for (size_t at = 0; at < f->ops.size(); ++at) {
            const HlsOp& o = f->ops[at];
            if (o.block != l.blocks.front()) continue;
            // (the loop's own marks; an interface's, SpecInterface, come before it)
            if (o.text.find("_ssdm_op_SpecPipeline") != std::string::npos || o.text.find("_ssdm_op_SpecLoop") != std::string::npos || o.text.find("br i1 ") != std::string::npos) break;
            if (o.text.find("br void ") == std::string::npos) continue;
            for (size_t j = 0; j < at; ++j) f->ops[j].before |= f->ops[j].block == o.block;
            break;
        }
        if (const size_t under = l.name.rfind('_'); l.name.starts_with("VITIS_LOOP_") && under > 11) l.line = number(std::string_view(l.name).substr(11));
        if (l.name.empty()) l.name = l.line ? "at line " + std::to_string(l.line) : "of states " + std::to_string(l.blocks.front() + 1) + " to " + std::to_string(l.blocks.back() + 1);
        f->loops.push_back(std::move(l));
    }
    return true;
}

// The log's words on the loops: what each asked for, and why it was not met.
void read_log(std::string_view text, HlsSchedule* s) {
    std::string module;
    HlsLimit crowd;  // (said before the result that names its loop)
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        const std::string_view t = trim(text.substr(at, nl - at));
        at = nl + 1;
        if (t.find("Implementing module '") != std::string_view::npos) module = std::string(between(t, "Implementing module '", "'"));
        const bool result = t.find("Pipelining result") != std::string_view::npos;
        if (const size_t due = t.find("due to multiple operations accessing "); t.starts_with("WARNING") && due != std::string_view::npos) {
            // ("Lower bound of II is 2 due to multiple operations accessing core:RAM:bins_r: operation list {'load' operation 32 bit ('bins_r_load', fir.cpp:31->fir.cpp:39) on array 'bins_r', ...}";
            // the loop is the next result's)
            std::string_view what = t.substr(due + 37);
            const std::string_view list = between(what, "{", "}");
            what = what.substr(0, std::min(what.find(": operation list"), what.size()));
            crowd = {};
            crowd.said = true;
            size_t n = 0;
            for (size_t p = list.find("' operation "); p != std::string_view::npos; p = list.find("' operation ", p + 1)) ++n;
            crowd.text = std::string(what.substr(what.rfind(':') + 1)) + " is used " + (n ? std::to_string(n) + " times" : std::string("more often")) + " in one pass, more than its ports allow (Vitis HLS)";
            if (const std::string_view first = between(list, "('", ")"); first.find(", ") != std::string_view::npos) place(first.substr(first.find(", ") + 2), &crowd.file, &crowd.line);
            continue;
        }
        const size_t why = std::min(t.find("Unable to enforce a carried"), t.find("Unable to schedule"));
        if (!result && why == std::string_view::npos) continue;
        std::string in = module;
        if (const std::string_view m = between(t, "in module '", "'"); !m.empty()) in = std::string(m);
        const std::string_view loop = between(t, result ? "loop '" : "(loop '", "'");
        for (HlsFunction& f : s->functions) {
            if (f.name != in) continue;
            HlsLoop* l = nullptr;
            size_t missed = 0;
            for (HlsLoop& k : f.loops) {
                if (!loop.empty() && k.name == loop) l = &k;
                missed += k.pipelined && k.ii > k.target;
            }
            if (loop.empty() && missed == 1)  // (the older messages name no loop)
                for (HlsLoop& k : f.loops)
                    if (k.pipelined && k.ii > k.target) l = &k;
            if (!l) continue;
            if (result) {
                l->target = number(between(t, "Target II = ", ","));
                if (!crowd.text.empty()) l->limits.push_back(std::exchange(crowd, {}));
                continue;
            }
            const std::string_view words = t.substr(why);
            HlsLimit w;
            w.said = true;
            // (each place in it as "('name', fir.cpp:12)" or "(fir.cpp:12)")
            for (size_t p = words.find('('); p != std::string_view::npos && !w.line; p = words.find('(', p + 1)) {
                std::string_view inner = words.substr(p + 1, words.find(')', p) - p - 1);
                if (const size_t comma = inner.rfind(", "); comma != std::string_view::npos) inner = inner.substr(comma + 2);
                place(inner, &w.file, &w.line);
            }
            if (words.starts_with("Unable to schedule")) {
                const std::string array(between(words, "on array '", "'"));
                w.text = "Vitis HLS: " + std::string(words.substr(0, words.find(". ")));
                if (!array.empty() && words.find("limited memory ports") != std::string_view::npos) w.text = array + " has too few ports for the " + std::string(between(words, "'", "'")) + "s of one pass (Vitis HLS)";
            } else {
                std::string_view b = words.substr(std::min(words.find("between "), words.size()));
                // ("between 'store' operation ('store_ln8', fir.cpp:8) ... and 'load' operation ('acc_load', fir.cpp:8) on local variable 'acc'")
                const size_t one = b.find("('"), two = b.find("('", b.find(" and '"));
                const std::string_view does = between(b, "('", "'"), needs = two == std::string_view::npos || two <= one ? std::string_view{} : between(b, "('", "'", two);
                const size_t of = two == std::string_view::npos ? two : b.find("variable '", two), array = two == std::string_view::npos ? two : b.find("array '", two);
                const std::string_view on = of != std::string_view::npos ? between(b, "variable '", "'", of) : array != std::string_view::npos ? between(b, "array '", "'", array) : std::string_view{};
                if (!does.empty() && !needs.empty()) w.text = std::string(needs) + " must wait for " + std::string(does) + " of the pass before" + (on.empty() ? "" : ", through " + std::string(on)) + " (Vitis HLS)";
                else w.text = "a pass must wait for the one before it (Vitis HLS): " + std::string(b.substr(0, b.size() - b.ends_with('.')));
            }
            // (said again for each interval tried: the last)
            std::erase_if(l->limits, [&](const HlsLimit& o) { return o.text == w.text; });
            l->limits.push_back(std::move(w));
        }
    }
}

}  // namespace

bool hls_vitis_log(const HlsFile& f) { return f.text.find("Unable to enforce a carried") != std::string::npos || f.text.find("Pipelining result") != std::string::npos || f.text.find("[HLS 200-") != std::string::npos; }

bool hls_vitis_schedule(const std::vector<HlsFile>& files, const std::vector<HlsFile>&, HlsSchedule* out, std::string* why) {
    std::string version;
    bool log = false;
    for (const HlsFile& file : files) {
        if (!file.path.ends_with(".verbose.sched.rpt")) continue;
        HlsFunction f;
        if (read_function(file.text, &f, &version)) out->functions.push_back(std::move(f));
    }
    if (out->functions.empty()) return *why = "no schedule in Vitis HLS's reports (.verbose.sched.rpt)", false;
    out->tool = "Vitis HLS" + (version.empty() ? "" : " " + version);
    for (const HlsFile& file : files)
        if (file.path.ends_with(".log")) read_log(file.text, out), log = true;
    if (!log) out->notes.push_back("The run's log was not found: what Vitis HLS said of the loops that missed their interval is not here.");
    for (HlsFunction& f : out->functions) hls_schedule_finish(&f);
    return true;
}

}  // namespace blit
