#include "gpuflow.hpp"

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <functional>
#include <map>
#include <set>
#include <span>
#include <tuple>
#include <unordered_map>

#include "strutil.hpp"

namespace blit {

std::vector<std::string_view> gpu_operands(std::string_view s) {
    std::vector<std::string_view> out;
    int depth = 0;
    size_t from = 0;
    const auto add = [&](size_t to) {
        if (const std::string_view one = str_trim(s.substr(from, to - from)); !one.empty()) out.push_back(one);
        from = to + 1;
    };
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '(' || s[i] == '[' || s[i] == '{') ++depth;
        else if ((s[i] == ')' || s[i] == ']' || s[i] == '}') && depth > 0) --depth;
        else if (s[i] == ',' && depth == 0) add(i);
    }
    if (from < s.size()) add(s.size());
    return out;
}

namespace {

constexpr u32 kNone = ~0u;

// Why a value differs: what first made it, and the listing's line that read memory by it, if one did.
struct Why {
    std::string what;
    size_t row = 0;           // where it was first made (the listing's line)
    size_t read = ~size_t{0};  // where memory was read at a place it chose
};
struct Level {
    GpuSpread spread = GpuSpread::kSame;
    u32 why = kNone;  // (an index into Code::whys)
    // Raised to another's: whether it was lower.
    bool raise(Level to) {
        if (to.spread <= spread) return false;
        *this = to;
        return true;
    }
};
Level capped(Level l, GpuSpread at_most) {
    if (l.spread > at_most) l.spread = at_most;
    if (l.spread == GpuSpread::kSame) l.why = kNone;
    return l;
}

// A value: what one instruction set one register to, what a register held as
// the function began, or (`phi`) the one of several it has where ways meet.
struct Value {
    u32 reg = 0, block = 0;
    size_t insn = ~size_t{0};  // (none: as the function began, or a phi)
    bool phi = false;
    std::vector<u32> from;     // a phi's, one for each way into its block
    Level level;
};

struct Insn {
    GpuStep step;
    size_t row = 0;
    std::vector<u32> sets, reads;            // registers
    std::vector<u32> made, used;             // values, the same
    std::vector<u32> were;                   // what those it sets held before (where it keeps some of it)
    u32 test = kNone, tested = kNone;        // the predicate's register, and its value
    size_t callee = ~size_t{0};              // the function called, where it is known
};

struct Block {
    size_t from = 0, to = 0;  // its instructions
    std::vector<u32> next, prev;
    // What says which of `next` is taken: the instruction with the condition (none: there is one way).
    size_t by = ~size_t{0};
    bool on_mask = false;     // the lanes the mask was narrowed by, at `by`
    bool predicate = false;   // `by`'s predicate alone: it is the next block's first, done or gone round
    Level level;              // how the threads differ in it
};

struct Loop {
    u32 head = 0;
    std::vector<bool> in;
    size_t size = 0;
    Level leaves;  // how its threads differ in when they leave it
};

// One function of the listing.
struct Function {
    std::string name;
    bool kernel = false;
    size_t head = 0;  // its heading's line
    std::vector<Insn> code;
    std::map<std::string, size_t, std::less<>> labels;  // the instruction each is before
    std::vector<Block> blocks;                          // [0] the first; the last a way out that all ends lead to
    std::vector<u32> order;                             // those that can be reached, each before those after it but for loops
    std::vector<u32> place;                             // each one's place in that order (kNone: never reached)
    std::vector<u32> over, after;                       // what every way to it goes through last; what every way from it comes to first
    std::vector<Loop> loops;
    std::vector<std::string> regs;
    std::unordered_map<std::string, u32> reg_of;
    std::vector<Value> values;
    std::vector<u32> began;     // each register's value as it began (kNone: not read)
    std::vector<Level> given;   // what its callers give it, by register
    std::vector<Level> meets;   // for each block: how the ways into it differ between threads
    bool waits = false;         // it has a barrier, or calls what has one
    bool makes = false;         // what it answers may differ whatever it is given
};

// ---------------------------------------------------------------- the code cut up

class Reader {
public:
    Reader(const GpuListing& l, const GpuFlow& flow, size_t form) : l_(l), flow_(flow), form_(form) {}
    std::vector<Function> read() {
        const std::string& text = l_.code.v.text;
        // The local labels that are called: functions of their own, inside another's text.
        std::set<std::string, std::less<>> called;
        std::vector<Function> out;
        std::vector<std::pair<size_t, std::string_view>> lines;
        for (size_t at = 0, row = 0; at <= text.size(); ++row) {
            const size_t nl = std::min(text.find('\n', at), text.size());
            lines.emplace_back(row, std::string_view(text).substr(at, nl - at));
            at = nl + 1;
        }
        std::vector<GpuStep> steps(lines.size());
        for (const auto& [row, line] : lines)
            if (line.starts_with("    ")) {
                steps[row] = flow_.step(str_trim(line), form_);
                if (steps[row].kind == GpuStep::kCall && !steps[row].targets.empty() && steps[row].targets[0].starts_with('$')) called.insert(steps[row].targets[0]);
            }
        bool ends = false, returns = false, said = false;
        const auto close = [&] {
            if (out.empty()) return;
            out.back().kernel = said || (ends && !returns);
            ends = returns = said = false;
        };
        for (const auto& [row, line] : lines) {
            if (line.empty()) continue;
            if (!line.starts_with(' ')) {
                const std::string_view label = line.substr(0, line.find(':'));
                std::string_view name = gpu_function(line);
                if (name.empty() && called.contains(label)) name = label;
                if (!name.empty()) {
                    close();
                    out.emplace_back().name = name;
                    out.back().head = row;
                    said = line.find("; kernel") != std::string_view::npos;
                } else if (!out.empty()) {
                    out.back().labels.emplace(label, out.back().code.size());
                }
                continue;
            }
            if (out.empty()) continue;
            Insn& i = out.back().code.emplace_back();
            i.step = std::move(steps[row]), i.row = row;
            ends = ends || i.step.kind == GpuStep::kEnd, returns = returns || i.step.kind == GpuStep::kReturn;
        }
        close();
        std::erase_if(out, [](const Function& f) { return f.code.empty(); });
        if (std::ranges::any_of(l_.code.addr, [](u64 a) { return a != 0; }))
            for (Function& f : out) addressed(&f, out);
        return out;
    }

private:
    u64 address(const Insn& i) const { return i.row < l_.code.addr.size() ? l_.code.addr[i.row] : 0; }
    // A program's: where a branch goes and what is called, by their addresses.
    void addressed(Function* f, const std::vector<Function>& all) const {
        const u64 start = address(f->code[0]);
        u64 from = 0;
        std::string_view in;  // (the register it was read into)
        for (size_t n = 0; n < f->code.size(); ++n) {
            GpuStep& s = f->code[n].step;
            for (const std::string& t : s.targets) {
                const size_t plus = t.rfind("+0x");
                if (s.kind != GpuStep::kBranch || f->labels.contains(t)) continue;
                u64 to = 0;
                if (plus != std::string::npos) std::from_chars(t.data() + plus + 3, t.data() + t.size(), to, 16);
                const auto at = std::ranges::lower_bound(f->code, start + to, {}, [&](const Insn& i) { return address(i); });
                if (t.substr(0, plus) == f->name && at != f->code.end()) f->labels.emplace(t, static_cast<size_t>(at - f->code.begin()));
            }
            if (s.here && !s.sets.empty() && n + 1 < f->code.size()) from = address(f->code[n + 1]), in = s.sets[0];
            if (!s.beyond || !from || s.sets.empty() || s.sets[0] != in) continue;
            const u64 to = from + static_cast<u64>(*s.beyond);
            for (const Function& g : all)
                if (address(g.code[0]) == to) s.named = g.name;
            from = 0;
        }
    }

    const GpuListing& l_;
    const GpuFlow& flow_;
    size_t form_;
};

// What ends a block: anything that goes elsewhere, and anything that decides
// whether a barrier, an end or a call is done.
bool turns(const GpuStep& s) { return s.kind == GpuStep::kBranch || s.kind == GpuStep::kEnd || s.kind == GpuStep::kReturn; }

void link(Function* f, u32 from, u32 to) {
    Block &a = f->blocks[from], &b = f->blocks[to];
    if (std::ranges::contains(a.next, to)) return;
    a.next.push_back(to), b.prev.push_back(from);
}

// The mask narrowed with no branch after it to go round (a short stretch the
// compiler lets the wave run through with no lane on): where its lanes are
// put back, by the register the mask was kept in.
size_t widened(const Function& f, size_t at) {
    const GpuStep& narrow = f.code[at].step;
    std::vector<std::string> kept;
    for (const std::string& r : narrow.sets)
        if (r != "scc" && r != "vcc" && r != "exec") kept.push_back(r);
    if (kept.empty())
        for (size_t i = at; i-- > 0 && at - i < 16 && kept.empty();)
            if (f.code[i].step.mask == GpuStep::kKeep) kept = f.code[i].step.sets;
    if (kept.empty()) kept = narrow.reads;
    for (size_t i = at + 1; i < f.code.size(); ++i) {
        const GpuStep& s = f.code[i].step;
        if (std::ranges::none_of(s.reads, [&](const std::string& r) { return std::ranges::contains(kept, r); })) continue;
        if (s.mask == GpuStep::kWiden || s.mask == GpuStep::kSwap) return i;
        // (Those it turned off, worked out from both masks: they can be in another register than all were.)
        if (s.mask == GpuStep::kNone && std::ranges::any_of(s.reads, [](const std::string& r) { return r == "exec"; }))
            for (const std::string& r : s.sets)
                if (r != "scc") kept.push_back(r);
    }
    return ~size_t{0};
}

void cut(Function* f) {
    const size_t n = f->code.size();
    std::vector<bool> starts(n + 1, false);
    std::vector<size_t> round(n, ~size_t{0});  // (a narrowing with no branch: where it ends)
    starts[0] = true;
    for (const auto& [name, at] : f->labels) starts[at] = true;
    size_t narrowed = ~size_t{0};
    std::vector<size_t> by(n, ~size_t{0});  // (a branch on the mask: the instruction that narrowed it)
    for (size_t i = 0; i < n; ++i) {
        const GpuStep& s = f->code[i].step;
        if (starts[i]) narrowed = ~size_t{0};
        if (turns(s)) starts[i + 1] = true;
        if (s.maybe && s.kind != GpuStep::kPlain && s.kind != GpuStep::kBranch) starts[i] = starts[i + 1] = true;
        if (s.on_mask) by[i] = narrowed;
        if (s.mask == GpuStep::kNarrow || s.mask == GpuStep::kSwap) narrowed = i;
    }
    for (size_t i = 0; i < n; ++i) {
        const GpuStep& s = f->code[i].step;
        if (s.mask != GpuStep::kNarrow && s.mask != GpuStep::kSwap) continue;
        bool branch = false;
        for (size_t k = i + 1; k < n && !starts[k] && !branch; ++k) branch = f->code[k].step.on_mask;
        if (branch) continue;
        if (round[i] = widened(*f, i); round[i] != ~size_t{0}) starts[i + 1] = starts[round[i]] = true;
    }
    std::vector<u32> block_at(n + 1, kNone);
    for (size_t i = 0; i < n;) {
        size_t e = i + 1;
        while (e < n && !starts[e]) ++e;
        block_at[i] = static_cast<u32>(f->blocks.size());
        f->blocks.emplace_back().from = i;
        f->blocks.back().to = e;
        i = e;
    }
    const u32 out = static_cast<u32>(f->blocks.size());
    f->blocks.emplace_back().from = n;
    f->blocks.back().to = n;
    block_at[n] = out;
    for (u32 b = 0; b < out; ++b) {
        const size_t last = f->blocks[b].to - 1, next = f->blocks[b].to;
        const GpuStep& s = f->code[last].step;
        const u32 on = block_at[next];
        if (s.kind == GpuStep::kEnd || s.kind == GpuStep::kReturn) {
            link(f, b, out);
        } else if (s.kind == GpuStep::kBranch) {
            for (const std::string& t : s.targets)
                if (const auto it = f->labels.find(t); it != f->labels.end()) link(f, b, block_at[it->second]);
            if (s.either || s.maybe || f->blocks[b].next.empty()) link(f, b, on);
            if (f->blocks[b].next.size() > 1) f->blocks[b].by = s.on_mask && by[last] != ~size_t{0} ? by[last] : last, f->blocks[b].on_mask = s.on_mask;
        } else {
            link(f, b, on);
            if (round[last] != ~size_t{0} && block_at[round[last]] != on) {
                link(f, b, block_at[round[last]]);
                f->blocks[b].by = last, f->blocks[b].on_mask = true;
            }
        }
        // The next instruction, done or not: a way round it.
        if (next < n && s.kind != GpuStep::kEnd && s.kind != GpuStep::kReturn && s.kind != GpuStep::kBranch && f->blocks[b].by == ~size_t{0}) {
            const GpuStep& p = f->code[next].step;
            if (p.maybe && p.kind != GpuStep::kPlain && p.kind != GpuStep::kBranch) {
                link(f, b, block_at[next + 1]);
                f->blocks[b].by = next, f->blocks[b].predicate = true;
            }
        }
    }
    // (Such an instruction where a branch or a label's block comes to it: its own block leads on both ways.)
    for (u32 b = 0; b < out; ++b) {
        Block& k = f->blocks[b];
        const GpuStep& s = f->code[k.from].step;
        if (!s.maybe || (s.kind != GpuStep::kEnd && s.kind != GpuStep::kReturn)) continue;
        if (std::ranges::all_of(k.prev, [&](u32 p) { return f->blocks[p].predicate && f->blocks[p].by == k.from; }) && b != 0) continue;
        link(f, b, block_at[k.to]);
        if (k.next.size() > 1 && k.by == ~size_t{0}) k.by = k.from;
    }
}

// ---------------------------------------------------------------- what comes before what

// For each node, the last one that every way from `root` to it goes through (kNone: not reached).
std::vector<u32> dominators(size_t count, u32 root, const std::function<const std::vector<u32>&(u32)>& next, const std::function<const std::vector<u32>&(u32)>& prev, std::vector<u32>* order) {
    std::vector<u32> place(count, kNone), after;
    std::vector<std::pair<u32, size_t>> stack{{root, 0}};
    std::vector<bool> seen(count, false);
    seen[root] = true;
    while (!stack.empty()) {
        auto& [b, i] = stack.back();
        const std::vector<u32>& to = next(b);
        if (i < to.size()) {
            const u32 t = to[i++];
            if (!seen[t]) seen[t] = true, stack.emplace_back(t, 0);
        } else {
            after.push_back(b);
            stack.pop_back();
        }
    }
    std::ranges::reverse(after);
    for (u32 i = 0; i < after.size(); ++i) place[after[i]] = i;
    std::vector<u32> over(count, kNone);
    over[root] = root;
    for (bool again = true; again;) {
        again = false;
        for (const u32 b : after) {
            if (b == root) continue;
            u32 one = kNone;
            for (u32 p : prev(b)) {
                if (place[p] == kNone || over[p] == kNone) continue;
                if (one == kNone) {
                    one = p;
                    continue;
                }
                while (p != one) {
                    while (place[p] > place[one]) p = over[p];
                    while (place[one] > place[p]) one = over[one];
                }
            }
            if (one != over[b]) over[b] = one, again = true;
        }
    }
    if (order) *order = std::move(after);
    return over;
}

void shape(Function* f) {
    std::vector<Block>& bs = f->blocks;
    const u32 out = static_cast<u32>(bs.size() - 1);
    const auto next = [&](u32 b) -> const std::vector<u32>& { return bs[b].next; };
    const auto prev = [&](u32 b) -> const std::vector<u32>& { return bs[b].prev; };
    f->over = dominators(bs.size(), 0, next, prev, &f->order);
    f->place.assign(bs.size(), kNone);
    for (u32 i = 0; i < f->order.size(); ++i) f->place[f->order[i]] = i;
    // (A loop with no way out is given one, for the ways back from the end to reach all of it.)
    std::vector<std::vector<u32>> to(bs.size()), from(bs.size());
    for (u32 b = 0; b < bs.size(); ++b) to[b] = bs[b].next, from[b] = bs[b].prev;
    std::vector<bool> ends(bs.size(), false);
    const auto reach = [&](u32 b) {
        std::vector<u32> work{b};
        ends[b] = true;
        while (!work.empty()) {
            const u32 at = work.back();
            work.pop_back();
            for (const u32 p : from[at])
                if (!ends[p]) ends[p] = true, work.push_back(p);
        }
    };
    reach(out);
    for (size_t i = f->order.size(); i-- > 0;)
        if (const u32 b = f->order[i]; !ends[b]) to[b].push_back(out), from[out].push_back(b), reach(b);
    f->after = dominators(bs.size(), out, [&](u32 b) -> const std::vector<u32>& { return from[b]; }, [&](u32 b) -> const std::vector<u32>& { return to[b]; }, nullptr);
    // The loops: a way back to a block that every way to it went through.
    std::map<u32, size_t> of;
    for (const u32 b : f->order)
        for (const u32 h : bs[b].next) {
            u32 d = b;
            while (d != h && d != 0) d = f->over[d];
            if (d != h) continue;
            const auto [it, fresh] = of.emplace(h, f->loops.size());
            if (fresh) f->loops.emplace_back().head = h, f->loops.back().in.assign(bs.size(), false), f->loops.back().in[h] = true, f->loops.back().size = 1;
            Loop& l = f->loops[it->second];
            std::vector<u32> work{b};
            while (!work.empty()) {
                const u32 at = work.back();
                work.pop_back();
                if (l.in[at] || f->place[at] == kNone) continue;
                l.in[at] = true, ++l.size;
                work.insert(work.end(), bs[at].prev.begin(), bs[at].prev.end());
            }
        }
    std::ranges::sort(f->loops, {}, &Loop::size);
}

// Those a branch decides on: every block that can be come to from it before
// all its ways are together again.
std::vector<u32> decided(const Function& f, u32 b) {
    const u32 end = f.after[b];
    std::vector<u32> out, work;
    std::vector<bool> seen(f.blocks.size(), false);
    const auto add = [&](u32 x) {
        if (x != end && !seen[x]) seen[x] = true, out.push_back(x), work.push_back(x);
    };
    for (const u32 n : f.blocks[b].next) add(n);
    while (!work.empty()) {
        const u32 at = work.back();
        work.pop_back();
        for (const u32 n : f.blocks[at].next) add(n);
    }
    std::ranges::sort(out, {}, [&](u32 x) { return f.place[x]; });
    return out;
}

// ---------------------------------------------------------------- values

u32 reg(Function* f, const std::string& name) {
    const auto [it, fresh] = f->reg_of.emplace(name, static_cast<u32>(f->regs.size()));
    if (fresh) f->regs.push_back(name);
    return it->second;
}

void name_registers(Function* f) {
    for (Insn& i : f->code) {
        for (const std::string& r : i.step.sets) i.sets.push_back(reg(f, r));
        for (const std::string& r : i.step.reads) i.reads.push_back(reg(f, r));
        if (!i.step.test.empty()) i.test = reg(f, i.step.test);
    }
}

// Each register's sets and reads tied together: a value for each set, and
// one more wherever two of them can both come from different ways.
void tie(Function* f) {
    const size_t count = f->blocks.size(), regs = f->regs.size();
    // Where a block's ways in come from what it does not follow alone.
    std::vector<std::vector<u32>> frontier(count), under(count);
    for (const u32 b : f->order) {
        if (b != 0) under[f->over[b]].push_back(b);
        if (f->blocks[b].prev.size() < 2) continue;
        for (u32 p : f->blocks[b].prev) {
            if (f->place[p] == kNone) continue;
            for (; p != f->over[b]; p = f->over[p]) {
                if (!std::ranges::contains(frontier[p], b)) frontier[p].push_back(b);
                if (p == 0) break;
            }
        }
    }
    std::vector<std::vector<u32>> set_in(regs);
    for (const u32 b : f->order)
        for (size_t i = f->blocks[b].from; i < f->blocks[b].to; ++i)
            for (const u32 r : f->code[i].sets)
                if (set_in[r].empty() || set_in[r].back() != b) set_in[r].push_back(b);
    std::vector<std::vector<u32>> phis(count);  // values
    for (u32 r = 0; r < regs; ++r) {
        std::vector<u32> work = set_in[r];
        std::set<u32> has;
        while (!work.empty()) {
            const u32 b = work.back();
            work.pop_back();
            for (const u32 j : frontier[b])
                if (j + 1 != count && has.insert(j).second) {
                    Value v;
                    v.reg = r, v.block = j, v.phi = true;
                    phis[j].push_back(static_cast<u32>(f->values.size()));
                    f->values.push_back(std::move(v));
                    work.push_back(j);
                }
        }
    }
    f->began.assign(regs, kNone);
    std::vector<u32> now(regs, kNone);
    const auto value = [&](u32 r) {
        if (now[r] != kNone) return now[r];
        if (f->began[r] == kNone) {
            f->began[r] = static_cast<u32>(f->values.size());
            Value v;
            v.reg = r;
            f->values.push_back(std::move(v));
        }
        return f->began[r];
    };
    // Down the tree of what each follows, what each register holds put back on the way up.
    struct At {
        u32 block;
        size_t child = 0;
        std::vector<std::pair<u32, u32>> was;
    };
    std::vector<At> stack;
    const auto enter = [&](u32 b) {
        At at{b, 0, {}};
        const auto set = [&](u32 r, u32 v) { at.was.emplace_back(r, now[r]), now[r] = v; };
        for (const u32 p : phis[b]) set(f->values[p].reg, p);
        for (size_t i = f->blocks[b].from; i < f->blocks[b].to; ++i) {
            Insn& in = f->code[i];
            for (const u32 r : in.reads) in.used.push_back(value(r));
            if (in.test != kNone) in.tested = value(in.test);
            for (const u32 r : in.sets) {
                in.were.push_back(in.step.maybe || in.step.keeps ? value(r) : kNone);
                Value v;
                v.reg = r, v.block = b, v.insn = i;
                in.made.push_back(static_cast<u32>(f->values.size()));
                f->values.push_back(std::move(v));
                set(r, in.made.back());
            }
        }
        for (const u32 n : f->blocks[b].next)
            for (const u32 p : phis[n]) {
                const u32 v = value(f->values[p].reg);
                std::vector<u32>& from = f->values[p].from;
                from.resize(f->blocks[n].prev.size(), kNone);
                for (size_t k = 0; k < from.size(); ++k)
                    if (f->blocks[n].prev[k] == b) from[k] = v;
            }
        stack.push_back(std::move(at));
    };
    enter(0);
    while (!stack.empty()) {
        const u32 b = stack.back().block;
        if (stack.back().child < under[b].size()) {
            enter(under[b][stack.back().child++]);
            continue;
        }
        for (auto it = stack.back().was.rbegin(); it != stack.back().was.rend(); ++it) now[it->first] = it->second;
        stack.pop_back();
    }
}

// ---------------------------------------------------------------- what differs between threads

// A function's name as the source has it ("$_Z5callsPfi$_Z7wait_ifi": NVIDIA's for one inside a kernel's text).
std::string named(std::string_view name) {
    if (const size_t in = name.rfind("$_Z"); in != std::string_view::npos) name.remove_prefix(in + 1);
    return demangle_names(name);
}

class Spreader {
public:
    Spreader(std::vector<Function>* all, const GpuFlow& flow, std::vector<Why>* whys) : all_(*all), flow_(flow), whys_(*whys) {}
    void run() {
        for (Function& f : all_) f.meets.assign(f.blocks.size(), {}), f.given.assign(f.regs.size(), {});
        for (Function& f : all_) begin(&f);
        // (A function's callers say what it is given, so all of them until nothing changes: levels only rise.)
        for (int turn = 0; turn < 64; ++turn) {
            bool more = false;
            for (Function& f : all_)
                while (pass(&f)) more = true;
            if (!more) break;
        }
    }

private:
    u32 why(std::string what, size_t row) {
        whys_.push_back({std::move(what), row});
        return static_cast<u32>(whys_.size() - 1);
    }
    void begin(Function* f) {
        if (f->kernel)
            for (const std::string& r : flow_.entry)
                if (const auto it = f->reg_of.find(r); it != f->reg_of.end()) f->given[it->second] = {GpuSpread::kByThread, why(flow_.entry_why, f->head)};
        for (Insn& i : f->code)
            if (i.step.makes != GpuSpread::kSame) source_[&i] = why(i.step.why, i.row);
    }
    // A value as it is read in a block: one made in a loop that threads leave
    // at different turns differs once they have.
    Level read(const Function& f, u32 v, u32 in) const {
        if (v == kNone) return {};
        Level l = f.values[v].level;
        if (f.values[v].insn == ~size_t{0} && !f.values[v].phi) return l;
        for (const Loop& p : f.loops)
            if (p.leaves.spread > l.spread && p.in[f.values[v].block] && !p.in[in]) l.raise(p.leaves);
        return l;
    }
    // (What the nth of its results comes to: by all it reads, or its own half's of two instructions in one.)
    Level of(const Function& f, const Insn& i, u32 block, size_t nth = 0) {
        Level l;
        size_t from = 0, to = i.used.size();
        if (i.step.second) (nth < i.step.second->first ? to : from) = i.step.second->second;
        for (; from < to; ++from) l.raise(read(f, i.used[from], block));
        if (i.step.memory && l.spread != GpuSpread::kSame) {
            // (Read from memory: by the place, and that is what to say.)
            const auto [it, fresh] = loads_.emplace(std::pair{&i, l.why}, 0);
            if (fresh) whys_.push_back({whys_[l.why].what, whys_[l.why].row, i.row}), it->second = static_cast<u32>(whys_.size() - 1);
            l.why = it->second;
        }
        if (const auto it = source_.find(&i); it != source_.end()) l.raise({i.step.makes, it->second});
        return capped(l, i.step.at_most);
    }
    bool pass(Function* f) {
        bool more = false;
        for (u32 r = 0; r < f->regs.size(); ++r)
            if (f->began[r] != kNone) more |= f->values[f->began[r]].level.raise(f->given[r]);
        for (Value& v : f->values) {
            if (!v.phi) continue;
            Level l;
            bool same = true;
            u32 first = kNone;
            const Block& b = f->blocks[v.block];
            for (size_t k = 0; k < v.from.size(); ++k) {
                if (v.from[k] == kNone) continue;
                l.raise(read(*f, v.from[k], b.prev[k]));
                if (first == kNone) first = v.from[k];
                same = same && v.from[k] == first;
            }
            if (!same) l.raise(f->meets[v.block]);
            more |= v.level.raise(l);
        }
        for (const u32 b : f->order)
            for (size_t i = f->blocks[b].from; i < f->blocks[b].to; ++i) {
                Insn& in = f->code[i];
                if (in.step.kind == GpuStep::kCall) more |= call(f, &in, b);
                if (in.made.empty()) continue;
                Level l = of(*f, in, b);
                if (in.callee != ~size_t{0} && all_[in.callee].makes) l.raise({GpuSpread::kByThread, called(in, all_[in.callee])});
                if (in.tested != kNone) l.raise(read(*f, in.tested, b));
                for (size_t k = 0; k < in.made.size(); ++k) {
                    Level one = l;
                    if (in.step.second && k >= in.step.second->first) one = of(*f, in, b, k);
                    if (in.were[k] != kNone) one.raise(read(*f, in.were[k], b));
                    more |= f->values[in.made[k]].level.raise(one);
                }
            }
        for (const u32 b : f->order) {
            Block& k = f->blocks[b];
            if (k.by == ~size_t{0}) continue;
            const Insn& in = f->code[k.by];
            Level l;
            if (k.predicate || in.step.kind != GpuStep::kBranch) {
                if (in.tested != kNone) l = read(*f, in.tested, b);
            } else {
                l = of(*f, in, b);
                if (in.tested != kNone) l.raise(read(*f, in.tested, b));
            }
            if (k.on_mask) {
                // The lanes that go on are those of a mask: only where they differ does the compiler use one.
                Level m = in.step.kind == GpuStep::kBranch ? Level{} : of(*f, in, b);
                if (m.spread != GpuSpread::kSame) m.spread = GpuSpread::kByThread;
                l = m;
            }
            if (!k.level.raise(l)) continue;
            more = true;
            spread(f, b);
        }
        return more;
    }
    u32 called(const Insn& i, const Function& f) {
        const auto [it, fresh] = called_.emplace(&i, 0);
        if (fresh) it->second = why("what " + named(f.name) + " answers", i.row);
        return it->second;
    }
    // A branch whose threads part: where they meet again, what they set on
    // their ways differs, and what a loop they leave has set.
    void spread(Function* f, u32 b) {
        const Block& k = f->blocks[b];
        for (Loop& l : f->loops)
            if (l.in[b] && std::ranges::any_of(k.next, [&](u32 n) { return !l.in[n]; })) l.leaves.raise(k.level);
        std::vector<u32> in = decided(*f, b);
        in.push_back(f->after[b]);
        std::unordered_map<u32, u32> way;
        for (const u32 n : k.next) way[n] = n;
        for (int turn = 0; turn < 2; ++turn)
            for (const u32 x : in) {
                u32 one = way.contains(x) && std::ranges::contains(k.next, x) ? x : kNone;
                bool meet = false;
                for (const u32 p : f->blocks[x].prev) {
                    u32 w = kNone;
                    if (p == b) w = x;
                    else if (const auto it = way.find(p); it != way.end() && p != f->after[b]) w = it->second;
                    if (w == kNone) continue;
                    if (one == kNone) one = w;
                    else if (one != w) meet = true;
                }
                if (meet) f->meets[x].raise(k.level), one = x;
                if (one != kNone) way[x] = one;
            }
    }
    // What a call gives the function it goes to.
    bool call(Function* f, Insn* in, u32 b) {
        if (in->callee == ~size_t{0}) return false;
        Function& to = all_[in->callee];
        bool more = false;
        const auto give = [&](const std::string& theirs, u32 v) {
            if (const auto it = to.reg_of.find(theirs); it != to.reg_of.end() && to.began[it->second] != kNone) more |= to.given[it->second].raise(read(*f, v, b));
        };
        for (size_t k = 0; k < in->used.size(); ++k) give(f->regs[in->reads[k]], in->used[k]);
        for (const auto& [theirs, ours] : in->step.gives)
            for (size_t k = 0; k < in->used.size(); ++k)
                if (f->regs[in->reads[k]] == ours) give(theirs, in->used[k]);
        return more;
    }

    std::vector<Function>& all_;
    const GpuFlow& flow_;
    std::vector<Why>& whys_;
    std::map<const Insn*, u32> source_, called_;
    std::map<std::pair<const Insn*, u32>, u32> loads_;
};

// ---------------------------------------------------------------- calls

void find_calls(std::vector<Function>* all) {
    std::unordered_map<std::string_view, size_t> by_name;
    for (size_t i = 0; i < all->size(); ++i) by_name.emplace((*all)[i].name, i);
    for (Function& f : *all) {
        std::map<std::string, size_t, std::less<>> address;  // (a register pair's first, and the function put there)
        for (Insn& i : f.code) {
            if (!i.step.named.empty() && !i.step.sets.empty())
                if (const auto it = by_name.find(i.step.named); it != by_name.end()) address[i.step.sets[0]] = it->second;
            if (i.step.kind != GpuStep::kCall) continue;
            if (!i.step.targets.empty() && !i.step.targets[0].empty()) {
                if (const auto it = by_name.find(i.step.targets[0]); it != by_name.end()) i.callee = it->second;
            } else {
                for (const std::string& r : i.step.reads)
                    if (const auto it = address.find(r); it != address.end()) i.callee = it->second;
            }
        }
    }
    // What a call reads and sets is what the function does, and those it calls
    // in turn; one that is not known answers something.
    std::vector<Insn*> calls;
    for (Function& f : *all)
        for (Insn& i : f.code) {
            if (i.step.kind != GpuStep::kCall) continue;
            if (i.callee != ~size_t{0} && i.step.gives.empty() && i.step.sets.empty()) calls.push_back(&i);
            else if (i.callee == ~size_t{0} && !i.step.answers.empty()) i.step.sets = i.step.answers, i.step.makes = GpuSpread::kByThread, i.step.why = "a called function's answer";
        }
    for (bool more = true; more;) {
        more = false;
        for (Insn* const i : calls) {
            std::set<std::string> set, read;
            for (const Insn& c : (*all)[i->callee].code) {
                for (const std::string& r : c.step.reads)
                    if (!set.contains(r) && !r.starts_with("m:")) read.insert(r);
                for (const std::string& r : c.step.sets)
                    if (!r.starts_with("m:")) set.insert(r);
            }
            if (set.size() == i->step.sets.size() && read.size() == i->step.reads.size()) continue;
            // (Only ever more of each: a function that calls itself comes to an end too.)
            set.insert(i->step.sets.begin(), i->step.sets.end()), read.insert(i->step.reads.begin(), i->step.reads.end());
            if (set.size() == i->step.sets.size() && read.size() == i->step.reads.size()) continue;
            i->step.sets.assign(set.begin(), set.end()), i->step.reads.assign(read.begin(), read.end());
            more = true;
        }
    }
    for (bool more = true; more;) {
        more = false;
        for (Function& f : *all) {
            if (f.waits) continue;
            f.waits = std::ranges::any_of(f.code, [&](const Insn& i) { return i.step.kind == GpuStep::kBarrier || (i.callee != ~size_t{0} && (*all)[i.callee].waits); });
            more = more || f.waits;
        }
        for (Function& f : *all) {
            if (f.makes) continue;
            f.makes = std::ranges::any_of(f.code, [&](const Insn& i) { return i.step.makes != GpuSpread::kSame || (i.callee != ~size_t{0} && (*all)[i.callee].makes); });
            more = more || f.makes;
        }
    }
}

// ---------------------------------------------------------------- places in the sources

class Places {
public:
    Places(const GpuListing& l, std::string_view source) : c_(l.code), source_(source) {
        for (const std::string& f : c_.v.places.files) mine_.push_back(!source.empty() && same_source(f, source));
    }
    // The place of a line: in the file compiled where some of it is (the
    // call that was inlined, say), else where the code itself is. A
    // program's: the outermost, in the kernel's own text.
    GpuSource of(size_t row) const {
        const std::span<const LinePlaces::Place> all = c_.v.places.of(row);
        for (const LinePlaces::Place& p : all)
            if (mine_[p.file]) return {"", p.line};
        if (!all.empty()) {
            const LinePlaces::Place& p = source_.empty() ? all.back() : all.front();
            return {c_.v.places.files[p.file], p.line};
        }
        if (row < c_.v.line.size() && c_.v.line[row]) return {row < c_.file.size() && c_.file[row] >= 0 ? c_.files[static_cast<size_t>(c_.file[row])] : "", c_.v.line[row]};
        return {};
    }

private:
    const IsaView& c_;
    std::string_view source_;
    std::vector<bool> mine_;
};

// ---------------------------------------------------------------- the findings

std::string plural(size_t n, std::string_view one) { return std::to_string(n) + " " + std::string(one) + (n == 1 ? "" : "s"); }

class Finder {
public:
    Finder(const GpuListing& l, const GpuVendor& v, std::string_view source) : l_(l), flow_(*v.flow), at_(l, source) {}
    GpuChecked find(std::vector<Function>& all, const std::vector<Why>& whys) {
        whys_ = &whys;
        for (Function& f : all) {
            f_ = &f, all_ = &all;
            elses_.clear();
            for (const Block& b : f.blocks)
                if (b.on_mask && b.by != ~size_t{0})
                    if (const size_t other = turn(b.by); other != ~size_t{0}) elses_.emplace(other, b.by);
            barriers();
            // (A mask made of nothing that differs between threads: not so, but what it is made of was lost.)
            if (std::ranges::any_of(f.blocks, [](const Block& b) { return b.on_mask && b.level.spread == GpuSpread::kSame; }) && f.kernel) {
                unfollowed_.push_back(named(f.name));
                continue;
            }
            divergent();
            spills();
        }
        // The same of one source line once (code unrolled, or copied into two places), the surest of them.
        std::vector<GpuFinding> once;
        std::map<std::tuple<std::string, int, std::string, u32>, size_t> had;
        for (GpuFinding& g : out_) {
            if (g.place.line) {
                const auto [it, fresh] = had.emplace(std::tuple{g.function, static_cast<int>(g.kind), g.place.file, g.place.line}, once.size());
                if (!fresh) {
                    if ((g.sure && !once[it->second].sure) || (g.loop && !once[it->second].loop)) once[it->second] = std::move(g);
                    continue;
                }
            }
            once.push_back(std::move(g));
        }
        std::ranges::stable_sort(once, {}, [](const GpuFinding& g) { return std::tuple(g.kind, !g.sure, std::string_view(g.place.file), g.place.line); });
        return {std::move(once), std::move(unfollowed_)};
    }

private:
    // The place of an instruction; where the compiler gives it none, the nearest that has one, before it if there is.
    GpuSource place(size_t insn) const {
        const GpuSource p = at_.of(f_->code[insn].row);
        if (p.line) return p;
        for (size_t i = insn; i-- > 0;)
            if (const GpuSource q = at_.of(f_->code[i].row); q.line) return q;
        for (size_t i = insn + 1; i < f_->code.size(); ++i)
            if (const GpuSource q = at_.of(f_->code[i].row); q.line) return q;
        return p;
    }
    std::string line_said(const GpuSource& p) const {
        if (!p.line) return "a line not known";
        return "line " + std::to_string(p.line) + (p.file.empty() ? "" : " of " + p.file.substr(p.file.rfind('/') + 1));
    }
    // Where the condition is that a block ends with: at the branch, or where the predicate of what comes next was worked out.
    GpuSource decides(u32 b) const {
        const Block& k = f_->blocks[b];
        if (const Insn& in = f_->code[k.by]; k.predicate && in.tested != kNone)
            if (const size_t made = f_->values[in.tested].insn; made != ~size_t{0})
                if (const GpuSource p = place(made); p.line) return p;
        // (An else: the lanes take their turn at its end, by the condition of the first ones.)
        const auto first = elses_.find(k.by);
        return place(first != elses_.end() ? first->second : k.by);
    }
    bool pass(u32 b) const { return f_->blocks[b].level.spread != GpuSpread::kSame; }
    // Whether every way from there does nothing more but end.
    bool only_ends(u32 b) const {
        for (int n = 0; n < 8; ++n) {
            if (b + 1 == f_->blocks.size()) return true;
            for (size_t i = f_->blocks[b].from; i < f_->blocks[b].to; ++i) {
                const Insn& in = f_->code[i];
                if (turns(in.step) || in.step.mask != GpuStep::kNone || (in.sets.empty() && in.reads.empty())) continue;
                return false;
            }
            if (f_->blocks[b].next.size() != 1) return false;
            b = f_->blocks[b].next[0];
        }
        return false;
    }
    bool waits(const Insn& i) const { return i.step.kind == GpuStep::kBarrier || (i.callee != ~size_t{0} && (*all_)[i.callee].waits); }
    // Why a branch's threads part, in words, and the notes that lead there.
    std::string because(const Level& l, std::vector<GpuFinding::Note>* notes) const {
        if (l.why == kNone) return "";
        const Why& w = (*whys_)[l.why];
        if (w.what.empty()) return "";
        std::string s = w.what;
        if (w.read != ~size_t{0}) {
            const GpuSource p = at_.of(w.read);
            s = "what " + (p.line ? line_said(p) : std::string("it")) + " reads from memory at a place that " + w.what + " chooses";
            if (notes) notes->push_back({p, w.read, "read from memory at a place that " + w.what + " chooses", ""});
        }
        if (notes && w.row != f_->head)
            if (const GpuSource p = at_.of(w.row); p.line) notes->push_back({p, w.row, w.what + " is read here", ""});
        return s;
    }

    // The fewest and the most barriers on a way from a branch to where its ways are together again.
    std::pair<int, int> counts(u32 b, const std::vector<u32>& in) const {
        std::unordered_map<u32, std::pair<int, int>> to;
        for (size_t k = in.size(); k-- > 0;) {
            const u32 x = in[k];
            int here = 0;
            for (size_t i = f_->blocks[x].from; i < f_->blocks[x].to; ++i) here += waits(f_->code[i]);
            to[x] = over_next(x, to);
            to[x].first += here, to[x].second += here;
        }
        return over_next(b, to);
    }
    std::pair<int, int> over_next(u32 x, const std::unordered_map<u32, std::pair<int, int>>& to) const {
        int least = 1 << 20, most = 0;
        for (const u32 n : f_->blocks[x].next) {
            const auto it = to.find(n);
            const std::pair<int, int> c = it == to.end() ? std::pair{0, 0} : it->second;  // (together again, or round a loop)
            least = std::min(least, c.first), most = std::max(most, c.second);
        }
        return {least == 1 << 20 ? 0 : least, most};
    }

    void barriers() {
        const std::vector<Block>& bs = f_->blocks;
        std::map<size_t, std::pair<u32, std::vector<u32>>> nearest;  // a barrier: the branch nearest above it that some threads go round it by
        for (const u32 b : f_->order) {
            if (!pass(b)) continue;
            std::vector<u32> in = decided(*f_, b);
            for (const u32 x : in)
                for (size_t i = bs[x].from; i < bs[x].to; ++i) {
                    if (!waits(f_->code[i])) continue;
                    const auto it = nearest.find(i);
                    if (it == nearest.end() || in.size() < it->second.second.size()) nearest[i] = {b, in};
                }
        }
        for (const auto& [i, by] : nearest) {
            const auto& [b, in] = by;
            const Insn& bar = f_->code[i];
            const Insn& branch = f_->code[bs[b].by];
            const auto [least, most] = counts(b, in);
            const bool loops = std::ranges::contains(in, b);
            const bool elsewhere = (!loops && least == most) || other_half(i) || other_lanes(b, in);
            const bool ended = !elsewhere && only_ends(f_->after[b]);
            GpuFinding g;
            g.kind = GpuFinding::kBarrier;
            g.function = f_->name;
            g.row = bar.row, g.place = place(i);
            g.sure = !elsewhere && !ended;
            const std::string some = bs[b].level.spread == GpuSpread::kByWarp ? "some " + flow_.warp + "s of the " + flow_.group : "some threads of the " + flow_.group;
            const GpuSource when = decides(b);
            const std::string why = because(bs[b].level, &g.notes);
            const std::string what = bar.callee != ~size_t{0} ? "The barrier in " + named((*all_)[bar.callee].name) + ", called here," : "This barrier";
            const std::string cause = (loops ? "how often the loop on " : "the condition on ") + line_said(when) + (loops ? " goes round" : "") + (why.empty() ? " differs between them" : " depends on " + why);
            if (elsewhere) {
                g.text = what + " is not every thread's: " + some + " wait at another one, since " + cause + ". All of the " + flow_.group + " should come to the same barrier; what happens where they don't is undefined.";
                g.label = "not every thread's barrier";
            } else if (ended) {
                g.text = what + " is never reached by " + some + ", which have ended by then: " + cause + ". GPUs mostly let the others go on then, but a barrier is meant for every thread of the " + flow_.group + ".";
                g.label = some.substr(5, some.find(" of ") - 5) + " can end before this barrier";
            } else {
                g.text = what + " can wait for ever: " + (loops ? some + " come to it more often than others, since " : some + " go round it, since ") + cause + ".";
                g.label = std::string("can deadlock: not every ") + (bs[b].level.spread == GpuSpread::kByWarp ? flow_.warp : "thread") + " gets here";
            }
            g.notes.insert(g.notes.begin(), {when, branch.row, loops ? "threads leave this loop at different turns" : "threads part here", ""});
            out_.push_back(std::move(g));
        }
    }
    // Where the lanes that a narrowing turned off take their turn (an else), if there is one.
    size_t turn(size_t narrow) const {
        size_t at = widened(*f_, narrow);
        // (Put back, then narrowed to the others, in two steps.)
        if (at != ~size_t{0} && f_->code[at].step.mask == GpuStep::kWiden && !f_->code[at].step.sets.empty())
            for (size_t k = at + 1; k < f_->code.size() && k < at + 6; ++k)
                if (f_->code[k].step.mask == GpuStep::kNarrow) return k;
        return at != ~size_t{0} && f_->code[at].step.mask == GpuStep::kSwap ? at : ~size_t{0};
    }
    // A branch on the lanes' mask, and the one that has the other lanes take
    // their turn right after it: as many barriers in the one as in the other.
    bool other_lanes(u32 b, const std::vector<u32>& in) const {
        const std::vector<Block>& bs = f_->blocks;
        if (!bs[b].on_mask) return false;
        const auto many = [&](u32 x, const std::vector<u32>& of) {
            const auto [least, most] = counts(x, of);
            return std::ranges::contains(of, x) || least != 0 ? -1 : most;
        };
        for (u32 o = 0; o < bs.size(); ++o) {
            if (o == b || !bs[o].on_mask || f_->place[o] == kNone) continue;
            if (turn(bs[b].by) != bs[o].by && turn(bs[o].by) != bs[b].by) continue;
            const int n = many(o, decided(*f_, o));
            return n > 0 && n == many(b, in);
        }
        return false;
    }
    // A barrier done where a predicate holds, with another one where it does not.
    bool other_half(size_t i) const {
        const Insn& a = f_->code[i];
        if (!a.step.maybe) return false;
        return std::ranges::any_of(f_->code, [&](const Insn& b) { return b.step.kind == GpuStep::kBarrier && b.step.maybe && b.tested == a.tested && b.step.inverted != a.step.inverted; });
    }

    void divergent() {
        const std::vector<Block>& bs = f_->blocks;
        for (const u32 b : f_->order) {
            if (bs[b].level.spread != GpuSpread::kByThread || (bs[b].predicate && f_->code[bs[b].by].step.kind != GpuStep::kEnd)) continue;
            const std::vector<u32> in = decided(*f_, b);
            size_t insns = 0;
            for (const u32 x : in) insns += bs[x].to - bs[x].from;
            if (!insns) continue;
            GpuFinding g;
            g.function = f_->name;
            g.row = f_->code[bs[b].by].row, g.place = decides(b);
            const bool leaves = std::ranges::any_of(f_->loops, [&](const Loop& l) { return l.in[b] && std::ranges::any_of(bs[b].next, [&](u32 n) { return !l.in[n]; }); });
            g.loop = leaves;
            const std::string why = because(bs[b].level, &g.notes);
            // Where all of them go on together.
            GpuSource again;
            if (const u32 j = f_->after[b]; !only_ends(j))
                for (size_t i = bs[j].from; i < bs[j].to && !again.line; ++i)
                    if (f_->code[i].step.mask == GpuStep::kNone) again = at_.of(f_->code[i].row);
            g.text = "A " + flow_.warp + "'s " + flow_.thread + "s part here: " + (leaves ? "how often they go round the loop" : "the condition") + (why.empty() ? " differs between them" : " depends on " + why) + ". " +
                     (leaves ? "The " + flow_.warp + " goes round as often as its slowest, " + plural(insns, "instruction") + " a turn at most"
                             : "The " + flow_.warp + " takes each way in turn, " + plural(insns, "instruction") + " in all") +
                     (again.line && again != g.place ? ", until " + line_said(again) : "") + ".";
            const std::string by = bs[b].level.why == kNone ? "" : (*whys_)[bs[b].level.why].what;
            g.label = flow_.thread + "s part" + (by.empty() ? "" : (*whys_)[bs[b].level.why].read == ~size_t{0} ? " by " + by : " by memory " + by + " indexes");
            out_.push_back(std::move(g));
        }
    }

    // ---- registers put in memory

    const GpuFlow::Bank* bank(const std::string& r) const {
        for (const GpuFlow::Bank& b : flow_.banks)
            if (r.size() > b.prefix.size() && r.starts_with(b.prefix) && r[b.prefix.size()] >= '0' && r[b.prefix.size()] <= '9' && r.find('#') == std::string::npos) return &b;
        return nullptr;
    }
    void spills() {
        std::vector<Insn>& code = f_->code;
        // Each place in memory: what puts values there and what reads them back.
        struct Slot {
            std::vector<size_t> stores, loads;
            bool said = false;
        };
        std::map<u32, Slot> slots;
        bool frame = false;
        for (size_t i = 0; i < code.size(); ++i) {
            const GpuStep& s = code[i].step;
            frame = frame || s.frame;
            if (s.spill == GpuStep::kNoSpill) continue;
            for (const u32 r : s.spill == GpuStep::kStore ? code[i].sets : code[i].reads) {
                Slot& slot = slots[r];
                (s.spill == GpuStep::kStore ? slot.stores : slot.loads).push_back(i);
                slot.said = slot.said || s.said;
            }
        }
        std::erase_if(slots, [](const auto& s) { return s.second.stores.empty() || s.second.loads.empty(); });
        if (slots.empty()) return;
        // (What only looks like one: not where the compiler counted none, or the function has arrays of its own there.)
        const auto res = std::ranges::find(l_.res, f_->name, &KernelResources::name);
        const auto counted = [&](const GpuFlow::Bank* b) { return !b || b->spilled.empty() || res == l_.res.end() ? i64{-1} : res->count(b->spilled); };
        std::unordered_map<u32, const GpuFlow::Bank*> kept;  // (whose registers each place holds)
        for (const auto& [r, slot] : slots) kept[r] = stored(slot.stores[0], r).second;
        const std::unordered_map<u64, Peak> peaks = most_wanted(kept);
        struct Spilled {
            GpuSource made;
            size_t made_row = 0;
            u32 bytes = 0;
            std::set<u32> back;  // the lines that read it back
            size_t values = 0;
        };
        struct Cause {
            size_t insn = 0;
            const GpuFlow::Bank* bank = nullptr;
            u32 wants = 0, has = 0;
            std::vector<Spilled> of;
        };
        std::vector<Cause> causes;
        for (const auto& [r, slot] : slots) {
            for (const size_t store : slot.stores) {
                const Insn& in = code[store];
                // The register stored there, and where what it holds was made.
                const auto [src, b] = stored(store, r);
                if (!b || src >= in.used.size()) continue;
                if (!slot.said && (counted(b) == 0 || (counted(b) < 0 && frame))) continue;
                const size_t made = origin(in.used[src]);
                const auto peak = peaks.find(static_cast<u64>(store) << 32 | r);
                if (made == ~size_t{0} || peak == peaks.end()) continue;  // (the caller's, kept for it)
                const auto [most, wants] = peak->second;
                auto c = std::ranges::find_if(causes, [&](const Cause& x) { return x.bank == b && place(x.insn) == place(most); });
                if (c == causes.end()) c = causes.insert(c, {most, b, wants, has(b), {}});
                if (wants > c->wants) c->insn = most, c->wants = wants;
                const GpuSource from = place(made);
                auto s = std::ranges::find(c->of, from, &Spilled::made);
                if (s == c->of.end()) s = c->of.insert(s, {from, code[made].row, 0, {}, 0});
                s->bytes += 4, ++s->values;
                for (const size_t l : slot.loads)
                    if (const GpuSource p = place(l); p.line) s->back.insert(p.line);
            }
        }
        for (Cause& c : causes) {
            std::ranges::stable_sort(c.of, std::ranges::greater{}, &Spilled::values);
            GpuFinding g;
            g.kind = GpuFinding::kSpill;
            g.sure = c.wants > c.has;
            g.function = f_->name;
            g.row = code[c.insn].row, g.place = place(c.insn);
            size_t values = 0;
            for (const Spilled& s : c.of) values += s.values;
            g.text = (g.sure ? "Too few " + c.bank->name + ": " + std::to_string(c.wants) + " are wanted at once here and " + named(f_->name) + " has " + std::to_string(c.has) + ", so "
                             : "No more than " + std::to_string(c.wants) + " " + c.bank->name + " of " + std::to_string(c.has) + " are wanted here, but ") + plural(values, "value") + " made on " + (c.of.size() > 1 && c.of[0].made.file == c.of[1].made.file ? "lines " + std::to_string(c.of[0].made.line) : line_said(c.of[0].made));
            for (size_t k = 0; k < c.of.size(); ++k) {
                const Spilled& s = c.of[k];
                if (k > 0 && k < 4) g.text += (k + 1 == c.of.size() ? " and " : ", ") + (s.made.file != c.of[0].made.file ? line_said(s.made) : std::to_string(s.made.line));
                else if (k == 4) g.text += " and others";
                std::string back;
                for (const u32 line : s.back) back += (back.empty() ? "" : ", ") + std::to_string(line);
                g.notes.push_back({s.made, s.made_row, plural(s.values, "value") + " made here (" + std::to_string(s.bytes) + " B) kept in memory" + (back.empty() ? "" : ", read back on line" + std::string(s.back.size() > 1 ? "s " : " ") + back),
                                   s.made == g.place ? "" : plural(s.values, "value") + " spilled, for line " + std::to_string(g.place.line)});
            }
            g.text += std::string(values == 1 ? " goes" : " go") + " to memory and back" + (g.sure ? "." : ": a call, or registers that must be next to each other, can ask for that.");
            g.label = "spills " + plural(values, "value") + ": " + std::to_string(c.wants) + " " + c.bank->name + " wanted" + (g.sure ? "" : " of") + (g.sure ? ", " : " ") + std::to_string(c.has) + (g.sure ? " there" : "");
            out_.push_back(std::move(g));
        }
    }
    // Of a store of registers to memory, the operand that goes to the place `r`, and whose it is.
    std::pair<size_t, const GpuFlow::Bank*> stored(size_t store, u32 r) const {
        const Insn& in = f_->code[store];
        const size_t nth = static_cast<size_t>(std::ranges::find(in.sets, r) - in.sets.begin());
        size_t n = 0;
        for (size_t i = 0; i < in.reads.size(); ++i)
            if (const GpuFlow::Bank* const b = bank(f_->regs[in.reads[i]]); b && n++ == nth) return {i, b};
        return {~size_t{0}, nullptr};
    }
    // The registers of a bank the function was given: as the compiler counts them, else as far as its numbers go.
    u32 has(const GpuFlow::Bank* b) const {
        const auto res = std::ranges::find(l_.res, f_->name, &KernelResources::name);
        u32 n = res == l_.res.end() ? 0 : static_cast<u32>(std::max<i64>(0, res->count(b->count)));
        for (const std::string& r : f_->regs)
            if (bank(r) == b) n = std::max(n, static_cast<u32>(std::strtoul(r.c_str() + b->prefix.size(), nullptr, 10)) + 1);
        return n;
    }

    // Where most is wanted while a value is in memory, and how much: the
    // registers whose values are still to be read, and the places in memory
    // that stand for one more each. By store and place.
    struct Peak {
        size_t insn = 0;
        u32 wants = 0;
    };
    std::unordered_map<u64, Peak> most_wanted(const std::unordered_map<u32, const GpuFlow::Bank*>& kept) const {
        const std::vector<Block>& bs = f_->blocks;
        const size_t regs = f_->regs.size(), words = (regs + 63) / 64;
        std::vector<const GpuFlow::Bank*> whose(regs, nullptr);
        for (u32 r = 0; r < regs; ++r) {
            const auto it = kept.find(r);
            whose[r] = it != kept.end() ? it->second : bank(f_->regs[r]);
        }
        using Bits = std::vector<u64>;
        const auto on = [](Bits& b, u32 r) { b[r / 64] |= u64{1} << (r % 64); };
        const auto off = [](Bits& b, u32 r) { b[r / 64] &= ~(u64{1} << (r % 64)); };
        const auto back = [&](Bits& live, const Insn& i) {
            if (!i.step.maybe && !i.step.keeps)
                for (const u32 r : i.sets) off(live, r);
            for (const u32 r : i.reads) on(live, r);
            if (i.test != kNone) on(live, i.test);
        };
        // What is still to be read as each block begins.
        std::vector<Bits> in(bs.size(), Bits(words, 0));
        const auto after = [&](u32 b) {
            Bits live(words, 0);
            for (const u32 n : bs[b].next)
                for (size_t w = 0; w < words; ++w) live[w] |= in[n][w];
            return live;
        };
        for (bool more = true; more;) {
            more = false;
            for (size_t k = f_->order.size(); k-- > 0;) {
                const u32 b = f_->order[k];
                Bits live = after(b);
                for (size_t i = bs[b].to; i-- > bs[b].from;) back(live, f_->code[i]);
                if (live != in[b]) in[b] = std::move(live), more = true;
            }
        }
        std::unordered_map<u64, Peak> out;
        std::unordered_map<u32, Peak> across;  // (a place's, where it is in use from one block to another)
        std::vector<std::pair<size_t, u32>> open;
        const auto higher = [](Peak* p, Peak q) {
            if (q.wants > p->wants || (q.wants == p->wants && q.wants && q.insn < p->insn)) *p = q;
        };
        for (const u32 b : f_->order) {
            Bits live = after(b);
            std::unordered_map<const GpuFlow::Bank*, u32> count;
            for (u32 r = 0; r < regs; ++r)
                if (whose[r] && live[r / 64] >> (r % 64) & 1) ++count[whose[r]];
            std::map<u32, std::pair<Peak, bool>> now;  // (each place in use: its most so far, and whether it was in use as the block ended)
            for (const auto& [r, whom] : kept)
                if (live[r / 64] >> (r % 64) & 1) now[r] = {{}, true};
            for (size_t i = bs[b].to; i-- > bs[b].from;) {
                const Insn& in_ = f_->code[i];
                for (size_t k = 0; k < in_.sets.size(); ++k)
                    if (const auto it = now.find(in_.sets[k]); it != now.end() && in_.step.spill == GpuStep::kStore) {
                        const u64 key = static_cast<u64>(i) << 32 | in_.sets[k];
                        if (it->second.second) higher(&across[in_.sets[k]], it->second.first), open.emplace_back(i, in_.sets[k]);
                        else out[key] = it->second.first;
                        now.erase(it);
                    }
                Bits was = live;
                back(live, in_);
                for (const std::vector<u32>* const of : {&in_.sets, &in_.reads})
                    for (const u32 r : *of) {
                        const bool a = was[r / 64] >> (r % 64) & 1, z = live[r / 64] >> (r % 64) & 1;
                        if (!whose[r] || a == z) continue;
                        count[whose[r]] += z ? 1 : -1u;
                        on(was, r);
                        if (!z) off(was, r);
                    }
                if (in_.step.spill != GpuStep::kNoSpill) {
                    if (in_.step.spill == GpuStep::kLoad)
                        for (const u32 r : in_.reads)
                            if (kept.contains(r)) now.try_emplace(r);
                    continue;
                }
                for (auto& [r, p] : now) higher(&p.first, {i, count[whose[r]]});
            }
            for (const auto& [r, p] : now) higher(&across[r], p.first);
        }
        for (const auto& [i, r] : open) out[static_cast<u64>(i) << 32 | r] = across[r];
        std::erase_if(out, [](const auto& p) { return p.second.wants == 0; });
        return out;
    }
    // The instruction a value was made by, past the moves and copies that only carry it (none: it was there as the function began).
    size_t origin(u32 v) const {
        for (int n = 0; n < 32; ++n) {
            const Value& x = f_->values[v];
            if (x.phi) {
                u32 one = kNone;
                for (const u32 p : x.from)
                    if (p != kNone && p != v && one == kNone) one = p;
                if (one == kNone) return ~size_t{0};
                v = one;
                continue;
            }
            if (x.insn == ~size_t{0}) return x.insn;
            const Insn& in = f_->code[x.insn];
            if (in.step.spill == GpuStep::kNoSpill) return x.insn;
            // (Read back, and put away again: what was put there first.)
            const size_t nth = static_cast<size_t>(std::ranges::find(in.made, v) - in.made.begin());
            const size_t src = in.step.spill == GpuStep::kStore ? stored(x.insn, x.reg).first : nth;
            if (src >= in.used.size()) return x.insn;
            v = in.used[src];
        }
        return ~size_t{0};
    }

    const GpuListing& l_;
    const GpuFlow& flow_;
    Places at_;
    const std::vector<Why>* whys_ = nullptr;
    std::vector<Function>* all_ = nullptr;
    Function* f_ = nullptr;
    std::vector<GpuFinding> out_;
    std::vector<std::string> unfollowed_;
    std::unordered_map<size_t, size_t> elses_;  // (the narrowing for an else, and the one for what comes before it)
};

}  // namespace

GpuChecked gpu_check_code(const GpuListing& l, const GpuVendor& v, size_t form, std::string_view source) {
    if (!v.flow) return {};
    std::vector<Function> all = Reader(l, *v.flow, form).read();
    find_calls(&all);
    for (Function& f : all) {
        cut(&f);
        shape(&f);
        name_registers(&f);
        tie(&f);
    }
    std::vector<Why> whys;
    Spreader(&all, *v.flow, &whys).run();
    return Finder(l, v, source).find(all, whys);
}

}  // namespace blit
