#include "hlsschedule.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>

#include "strutil.hpp"

namespace blit {

namespace {

std::string ns(double v) {
    char b[40];
    std::snprintf(b, sizeof b, "%.2f ns", v);
    return b;
}

std::string cycles_of(u32 n) { return std::to_string(n) + (n == 1 ? " cycle" : " cycles"); }

constexpr double kEps = 0.011;  // (the tools' times are in hundredths)

// Each operation's time within its cycles, where the tool gave only delays:
// it starts as the last of what it needs from the same cycle ends.
void times(HlsFunction* f) {
    std::vector<u8> state(f->ops.size(), 0);
    std::vector<std::pair<u32, size_t>> stack;
    for (u32 k = 0; k < f->ops.size(); ++k) {
        if (state[k]) continue;
        stack.push_back({k, 0});
        state[k] = 1;
        while (!stack.empty()) {
            auto& [at, next] = stack.back();
            HlsOp& o = f->ops[at];
            if (next < o.needs.size()) {
                const HlsNeed n = o.needs[next++];
                if (!n.carried && n.op < f->ops.size() && !state[n.op]) state[n.op] = 1, stack.push_back({n.op, 0});
                continue;
            }
            if (o.start < 0) {
                double s = 0;
                for (const HlsNeed& n : o.needs)
                    if (!n.carried && f->ops[n.op].last == o.first && f->ops[n.op].end > s) s = f->ops[n.op].end;
                o.start = s;
            }
            if (o.end < 0) o.end = o.last == o.first ? o.start + o.delay : o.delay;
            state[at] = 2;
            stack.pop_back();
        }
    }
}

// Those that take no time (a phi, an address, a widened number) taken out:
// what needed them needs what they need.
void fold(HlsFunction* f) {
    std::vector<u32> to(f->ops.size(), kHlsNone);
    std::vector<HlsOp> kept;
    std::vector<u32> old;
    for (u32 k = 0; k < f->ops.size(); ++k) {
        const HlsOp& o = f->ops[k];
        if (!o.keep && o.first == o.last && o.end - o.start < kEps) continue;
        to[k] = static_cast<u32>(old.size());
        old.push_back(k);
    }
    for (const u32 k : old) {
        HlsOp o = f->ops[k];
        std::vector<HlsNeed> needs;
        std::set<std::pair<u32, bool>> seen;
        std::vector<HlsNeed> todo(o.needs.rbegin(), o.needs.rend());
        while (!todo.empty()) {
            const HlsNeed n = todo.back();
            todo.pop_back();
            if (n.op >= f->ops.size() || !seen.insert({n.op, n.carried}).second) continue;
            if (to[n.op] != kHlsNone) {
                needs.push_back({to[n.op], n.kind, n.carried});
                continue;
            }
            const std::vector<HlsNeed>& more = f->ops[n.op].needs;
            for (size_t i = more.size(); i-- > 0;) {
                if (n.carried && more[i].carried) continue;  // (two passes back)
                todo.push_back({more[i].op, std::max(n.kind, more[i].kind), n.carried || more[i].carried});
            }
        }
        o.needs = std::move(needs);
        kept.push_back(std::move(o));
    }
    f->folded = static_cast<u32>(f->ops.size() - kept.size());
    f->ops = std::move(kept);
}

bool inside(const HlsFunction& f, u32 loop, u32 outer) {
    for (; loop != kHlsNone; loop = f.loops[loop].parent)
        if (loop == outer) return true;
    return false;
}

// The others that start in a cycle on the same memory or unit; in a
// pipelined loop, in that cycle of any pass under way.
std::vector<u32> beside(const HlsFunction& f, u32 op, u32 cycle, bool unit) {
    const HlsOp& o = f.ops[op];
    const u32 ii = o.loop != kHlsNone && f.loops[o.loop].pipelined ? f.loops[o.loop].ii : 0;
    std::vector<u32> out;
    for (u32 k = 0; k < f.ops.size(); ++k) {
        const HlsOp& p = f.ops[k];
        if (k == op || p.loop != o.loop || (unit ? p.unit != o.unit : p.array != o.array)) continue;
        if (p.first == cycle || (ii && p.first % ii == cycle % ii)) out.push_back(k);
    }
    return out;
}

void hold(HlsFunction* f, u32 at) {
    HlsOp& o = f->ops[at];
    // The last of what it needs.
    u32 last = kHlsNone;
    for (const HlsNeed& n : o.needs) {
        if (n.carried || n.op == at) continue;
        const HlsOp& a = f->ops[n.op];
        if (a.last > o.first) continue;  // (on another way through the program)
        if (last == kHlsNone || a.last > f->ops[last].last || (a.last == f->ops[last].last && a.end > f->ops[last].end)) last = n.op;
    }
    u32 begins = 0;  // its loop's first cycle, or the function's
    if (o.loop != kHlsNone) begins = f->loops[o.loop].first;
    if (last != kHlsNone && f->ops[last].last == o.first) {
        const HlsOp& a = f->ops[last];
        o.hold = HlsOp::kInput, o.by = last, o.from = o.first;
        o.why = "waits for " + a.name + (a.end - a.start > kEps || a.last > a.first ? ", ready " + ns(a.end) + " into the cycle" : "");
        return;
    }
    if (o.first <= begins) {
        o.hold = HlsOp::kStart, o.from = o.first;
        o.why = o.loop == kHlsNone ? "starts with the function" : "starts with the pass";
        return;
    }
    u32 from = begins;
    if (last != kHlsNone && f->ops[last].last >= begins) {
        const HlsOp& a = f->ops[last];
        from = a.last;
        const double takes = o.last > o.first ? std::max(0.0, o.delay) : o.end - o.start;
        if (f->usable > 0 && a.end + takes > f->usable + kEps) {
            ++from;
            if (from >= o.first) {
                o.hold = HlsOp::kClock, o.by = last, o.from = o.first;
                o.why = a.name + " ends " + ns(a.end) + " into its cycle: " + ns(takes) + " more is past the " + ns(f->usable) + " there is";
                return;
            }
        }
    }
    o.from = from;
    if (!o.array.empty() && o.ports) {
        const std::vector<u32> there = beside(*f, at, o.first - 1, false);
        if (there.size() >= o.ports) {
            o.hold = HlsOp::kPorts, o.by = there.front();
            o.why = o.array + "'s " + (o.ports == 1 ? std::string("one port is") : std::to_string(o.ports) + " ports are") + " taken by ";
            for (size_t k = 0; k < std::min<size_t>(there.size(), 2); ++k) o.why += (k ? " and " : "") + f->ops[there[k]].name;
            return;
        }
    }
    if (!o.unit.empty()) {
        if (const std::vector<u32> there = beside(*f, at, o.first - 1, true); there.size() >= std::max(1u, o.units)) {
            o.hold = HlsOp::kUnit, o.by = there.front();
            o.why = "shares its unit (" + o.unit + ") with " + f->ops[there.front()].name;
            return;
        }
    }
    if (last != kHlsNone && f->ops[last].last + 1 == o.first && f->ops[last].last >= begins) {
        o.hold = HlsOp::kInput, o.by = last;
        o.why = "starts the cycle after " + f->ops[last].name + " is ready";
        return;
    }
    // After a loop, or a call.
    u32 done = 0;
    for (const HlsLoop& l : f->loops)
        if (l.last < o.first && l.last >= std::max(from, done) && l.parent == o.loop) o.hold = HlsOp::kBlock, done = l.last, o.why = "comes after the loop " + l.name;
    for (u32 k = 0; k < f->ops.size(); ++k)
        if (const HlsOp& p = f->ops[k]; k != at && p.kind.starts_with("call") && p.last <= o.first && p.last >= std::max(from, done) && p.loop == o.loop) o.hold = HlsOp::kBlock, done = p.last, o.why = "comes after the call " + p.name, o.by = k;
    if (o.hold == HlsOp::kBlock) return;
    // The first cycle of its block: after a branch.
    bool first = !f->states;
    for (const HlsOp& p : f->ops) first = first && (p.block != o.block || p.first >= o.first);
    if (first) {
        o.hold = HlsOp::kBlock;
        o.why = "its part of the program starts here";
        return;
    }
    o.hold = HlsOp::kFree;
    o.why = "nothing in the report holds it here: what it needs is ready from cycle " + std::to_string(from + 1);
}

// What keeps a loop's passes apart, from the schedule itself.
void limits(HlsFunction* f, u32 at) {
    HlsLoop& l = f->loops[at];
    if (!l.pipelined) {
        if (l.limits.empty()) l.limits.push_back({"not pipelined: a pass starts when the one before it is over, " + cycles_of(l.last - l.first + 1) + " on", "", 0, false});
        return;
    }
    if (l.ii <= std::max(1u, l.target)) return;
    // A value of the pass before: made in cycle a, needed in cycle b.
    u32 to = kHlsNone, of = kHlsNone;
    int most = 0;
    std::map<std::string, std::pair<u32, u32>> memories;  // its uses, its ports
    for (u32 k = 0; k < f->ops.size(); ++k) {
        const HlsOp& o = f->ops[k];
        if (!inside(*f, o.loop, at)) continue;
        if (!o.array.empty() && o.ports) ++memories[o.array].first, memories[o.array].second = o.ports;
        for (const HlsNeed& n : o.needs) {
            if (!n.carried || !inside(*f, f->ops[n.op].loop, at)) continue;
            const int apart = static_cast<int>(f->ops[n.op].last) - static_cast<int>(o.first) + 1;
            if (apart > most) most = apart, to = k, of = n.op;
        }
    }
    if (to != kHlsNone && most >= static_cast<int>(l.ii)) {
        const HlsOp &a = f->ops[of], &b = f->ops[to];
        l.limits.push_back({to == of ? a.name + " needs its own result from the pass before, and takes " + cycles_of(static_cast<u32>(most))
                                     : b.name + " (cycle " + std::to_string(b.first + 1) + ") needs " + a.name + " from the pass before (cycle " + std::to_string(a.last + 1) + "): " + cycles_of(static_cast<u32>(most)) + " apart",
                            a.file, a.line, false});
    }
    for (const auto& [name, use] : memories)
        if ((use.first + use.second - 1) / use.second >= l.ii && std::ranges::none_of(l.limits, [&](const HlsLimit& w) { return w.said && w.text.starts_with(name + " "); }))
            l.limits.push_back({name + " is used " + std::to_string(use.first) + " times a pass through " + (use.second == 1 ? std::string("one port") : std::to_string(use.second) + " ports"), "", 0, false});
    if (l.limits.empty()) l.limits.push_back({"the report does not say what keeps its passes " + cycles_of(l.ii) + " apart", "", 0, false});
}

}  // namespace

std::vector<std::vector<u32>> hls_block_loops(const std::vector<std::pair<u32, u32>>& ways) {
    std::map<u32, std::vector<u32>> into;
    for (const auto& [a, b] : ways) into[b].push_back(a);
    std::map<u32, std::set<u32>> loops;  // by its first block
    for (const auto& [a, b] : ways) {
        if (b > a) continue;
        std::set<u32>& in = loops[b];
        in.insert(b);
        std::vector<u32> todo{a};
        while (!todo.empty()) {
            const u32 k = todo.back();
            todo.pop_back();
            if (k < b || !in.insert(k).second) continue;
            if (const auto it = into.find(k); it != into.end()) todo.insert(todo.end(), it->second.begin(), it->second.end());
        }
    }
    std::vector<std::vector<u32>> out;
    for (const auto& [head, in] : loops) out.emplace_back(in.begin(), in.end());
    return out;
}

void hls_schedule_finish(HlsFunction* f) {
    for (HlsOp& o : f->ops) {
        if (o.last < o.first) o.last = o.first;
        f->cycles = std::max(f->cycles, o.last + 1);
        std::erase_if(o.needs, [&](const HlsNeed& n) { return n.op >= f->ops.size(); });
    }
    // The loops: each one's parent the smallest that holds its blocks; each
    // operation in the smallest with its block.
    for (u32 k = 0; k < f->loops.size(); ++k) {
        HlsLoop& l = f->loops[k];
        std::ranges::sort(l.blocks);
        size_t least = ~size_t{0};
        for (u32 j = 0; j < f->loops.size(); ++j) {
            const std::vector<u32>& b = f->loops[j].blocks;
            if (j != k && b.size() > l.blocks.size() && b.size() < least && std::ranges::includes(b, l.blocks)) l.parent = j, least = b.size();
        }
    }
    for (HlsOp& o : f->ops) {
        size_t least = ~size_t{0};
        for (u32 j = 0; j < f->loops.size(); ++j)
            if (const std::vector<u32>& b = f->loops[j].blocks; b.size() < least && std::ranges::binary_search(b, o.block) && !(o.before && b.front() == o.block)) o.loop = j, least = b.size();
    }
    for (u32 k = 0; k < f->loops.size(); ++k) {
        HlsLoop& l = f->loops[k];
        bool any = false;
        for (const HlsOp& o : f->ops) {
            if (!inside(*f, o.loop, k)) continue;
            l.first = any ? std::min(l.first, o.first) : o.first;
            l.last = any ? std::max(l.last, o.last) : o.last;
            any = true;
        }
    }
    times(f);
    fold(f);
    for (u32 k = 0; k < f->ops.size(); ++k) hold(f, k);
    for (u32 k = 0; k < f->loops.size(); ++k) limits(f, k);
}

const std::vector<HlsScheduleTool>& hls_schedule_tools() {
    static const std::vector<HlsScheduleTool> tools = {
        {"Vitis HLS", "csynth.rpt", "/syn/", "/.autopilot/db", {".verbose.sched.rpt"}, 1, {".log"}, hls_vitis_log, hls_vitis_schedule, "run HLS synthesis"},
        {"Bambu", "HLS_scheduling.dot", "/HLS_output/dot/", "/HLS_output/dot", {".dot"}, 4, {".log", ".raw"}, hls_bambu_more, hls_bambu_schedule, "run bambu with --print-dot -v4, its output kept in a .log file"},
    };
    return tools;
}

std::string hls_loops_page(const HlsSchedule& s, ReportTable* rows, std::vector<HlsPlace>* places) {
    rows->name = "Loops";
    rows->header = {"Loop", "In", "Latency (cycles)", "Cycles of a pass", "II", "II wanted", "Trip count", "Pipelined", "What keeps the passes apart", "Line"};
    std::string md = "# HLS: " + (s.functions.empty() ? s.tool : s.functions.front().name) + "\n\n" + s.tool + "\n\n## Loops\n\n";
    bool about = false;
    for (const HlsFunction& f : s.functions)
        for (const HlsLoop& l : f.loops) {
            std::string why;
            for (const HlsLimit& w : l.limits) why += (why.empty() ? "" : "; ") + w.text;
            const std::string line = !l.line ? std::string() : (l.about ? "~" : "") + std::string(path_base(l.file)) + ":" + std::to_string(l.line);
            about = about || (l.line && l.about);
            rows->rows.push_back({l.name, l.parent == kHlsNone ? f.name : f.loops[l.parent].name, l.latency, std::to_string(l.last - l.first + 1), l.pipelined && l.ii ? std::to_string(l.ii) : std::string(),
                                  l.target ? std::to_string(l.target) : std::string(), l.trip, l.pipelined ? "yes" : "no", why, line});
            places->push_back({l.file, l.line});
        }
    if (rows->rows.empty()) return md + "It has no loops.\n";
    const auto put = [&md](const std::vector<std::string>& cells) {
        md += "|";
        for (std::string c : cells) {
            for (char& ch : c)
                if (ch == '|' || ch == '\n') ch = ' ';
            md += " " + c + " |";
        }
        md += "\n";
    };
    put(rows->header);
    md += "|";
    for (size_t k = 0; k < rows->header.size(); ++k) md += "---|";
    md += "\n";
    for (const std::vector<std::string>& r : rows->rows) put(r);
    md += "\nII is the initiation interval: how many cycles apart a loop starts its iterations.\n";
    if (about) md += "\n~ before a line: worked out from the source, as the tool names none.\n";
    if (!s.notes.empty()) md += "\n";
    for (const std::string& n : s.notes) md += "- " + n + "\n";
    return md;
}

}  // namespace blit
