// Bambu's schedules (hlsschedule.hpp has the model), from what the open
// tool writes of a function when it is asked for its graphs (--print-dot),
// in HLS_output/dot/FUNCTION/:
//   - HLS_scheduling.dot: every operation as a node ("NAME - KIND", its
//     statement), the control step each starts in ("{rank=same; CS3 12 14
//     ;}"), and what each needs as an edge, whose colour is its kind and
//     whether it is of the pass before;
//   - the state machine's graph (known by its first lines): each state's
//     operations with their times ("NAME [12.00---14.50(2.50)](II)(STEP)"),
//     its basic block ("| BB4"), and the ways between states.
// Why a loop has its interval is only in what the run printed (-v4): the
// units it is short of ("Res=... #Op=4 #Res=2"), resMII and recMII, "II=2
// solution found for loop (BB4)". It names no line of the C source, except
// in a debug build's dumps (after_STEP.raw: "@INDEX assign_stmt ...
// loc_info: "fir.c":12:7"), used where they match; else a line is worked
// out from the source (hlsschedguess.cpp).
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <set>
#include <utility>

#include "hlsschedule.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

bool digit(char c) { return c >= '0' && c <= '9'; }

bool number(std::string_view s, u32* v) {
    if (s.empty() || !digit(s[0])) return false;
    u64 n = 0;
    for (size_t k = 0; k < s.size() && digit(s[k]) && n < 4'000'000'000u; ++k) n = n * 10 + static_cast<u64>(s[k] - '0');
    return *v = static_cast<u32>(std::min<u64>(n, 4'000'000'000u)), true;
}

void replace(std::string* s, std::string_view a, std::string_view b) {
    for (size_t at = s->find(a); at != std::string::npos; at = s->find(a, at + b.size())) s->replace(at, a.size(), b);
}

// "fir_33505_33610": the number of its statement.
u32 statement(std::string_view name) {
    const size_t under = name.rfind('_');
    u32 v = kHlsNone;
    if (under != std::string_view::npos) (void)number(name.substr(under + 1), &v);
    return v;
}

// A graph's statements: lines, joined while a quoted label is open.
std::vector<std::string_view> statements(std::string_view text) {
    std::vector<std::string_view> out;
    bool quoted = false;
    size_t from = 0;
    for (size_t k = 0; k < text.size(); ++k) {
        if (text[k] == '\\') ++k;
        else if (text[k] == '"') quoted = !quoted;
        else if (text[k] == '\n' && !quoted) out.push_back(text.substr(from, k - from)), from = k + 1;
    }
    if (from < text.size()) out.push_back(text.substr(from));
    return out;
}

// "mult_node" as "mult", "LOAD" as "load".
std::string kind_of(std::string_view s) {
    for (const std::string_view end : {"_node", "_stmt", "_expr"})
        if (s.ends_with(end)) s.remove_suffix(end.size());
    std::string out(s);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
    return out;
}

// What an edge of this colour is (op_graph.cpp's OpEdgeWriter).
HlsNeed need_of(std::string_view attrs) {
    HlsNeed n;
    std::string_view c = attrs.substr(std::min(attrs.find("color="), attrs.size()));
    c.remove_prefix(std::min<size_t>(6, c.size()));
    c = c.substr(0, c.find_first_of(",]"));
    n.kind = c == "blue" || c == "lightblue" ? HlsNeed::kData : c == "green4" || c == "lawngreen" ? HlsNeed::kOrder : HlsNeed::kControl;
    n.carried = c == "lightblue" || c == "lawngreen" || c == "gold";
    return n;
}

// A statement's short name: what it sets ("acc = acc + _33611;"), or itself.
std::string set_by(std::string_view text) {
    const size_t eq = text.find(" = ");
    if (eq == std::string_view::npos) return {};
    std::string_view a = str_trim(text.substr(0, eq), " \t");
    return a.empty() || a.find_first_of(" (*") != std::string_view::npos ? std::string() : std::string(a);
}

// The pointer a load or a store goes through: "*((int*)(x))" or "*x".
std::string through(std::string_view text) {
    const size_t star = text.find("*(");
    std::string_view s = star == std::string_view::npos ? text.substr(std::min(text.find('*') + 1, text.size())) : text.substr(star);
    if (star != std::string_view::npos) {
        const size_t close = s.find(")(");
        if (close == std::string_view::npos) return {};
        s = s.substr(close + 2);
    }
    size_t end = 0;
    while (end < s.size() && (digit(s[end]) || s[end] == '_' || (s[end] >= 'a' && s[end] <= 'z') || (s[end] >= 'A' && s[end] <= 'Z'))) ++end;
    return std::string(s.substr(0, end));
}

struct Reader {
    HlsFunction f;
    std::map<std::string, u32, std::less<>> by_name;
    std::vector<u32> first_state;  // (of each block, in the state machine's order)

    // HLS_scheduling.dot
    void schedule(std::string_view text) {
        std::map<u32, u32> node, step;  // the graph's numbers: ours, its control step
        std::vector<std::pair<std::pair<u32, u32>, HlsNeed>> edges;
        for (std::string_view t : statements(text)) {
            t = str_trim(t, " \t\r");
            u32 a = 0, b = 0;
            if (t.starts_with("{rank=same; CS")) {
                t.remove_prefix(14);
                if (!number(t, &a)) continue;
                for (size_t k = t.find(' '); k != std::string_view::npos; k = t.find(' ', k + 1))
                    if (number(t.substr(k + 1), &b)) step[b] = a;
                continue;
            }
            if (!number(t, &a)) continue;
            size_t k = 0;
            while (k < t.size() && digit(t[k])) ++k;
            if (t.substr(k).starts_with("->")) {
                if (number(t.substr(k + 2), &b)) edges.push_back({{a, b}, need_of(t)});
                continue;
            }
            const size_t label = t.find("label=\"");
            if (label == std::string_view::npos) continue;
            std::string l(t.substr(label + 7, t.rfind('"') - label - 7));
            replace(&l, "\\\n", " ");
            replace(&l, "\\\"", "\"");
            const size_t dash = l.find(" - "), nl = l.find("\\n");
            const std::string name = l.substr(0, std::min(dash, nl));
            if (name == "ENTRY" || name == "EXIT" || name.empty()) continue;
            HlsOp o;
            if (dash != std::string::npos && dash < nl) o.kind = kind_of(std::string_view(l).substr(dash + 3, nl == std::string::npos ? nl : nl - dash - 3));
            if (nl != std::string::npos) o.text = l.substr(nl + 2);
            replace(&o.text, "\\n", " ");
            o.text = std::string(str_trim(o.text, " \t"));
            o.name = set_by(o.text);
            if (o.kind == "load" || o.kind == "store") {
                const size_t eq = o.text.find(" = ");
                o.array = through(eq == std::string::npos ? std::string_view(o.text) : o.kind == "load" ? std::string_view(o.text).substr(eq + 3) : std::string_view(o.text).substr(0, eq));
                o.keep = true;
            }
            if (o.name.starts_with('_') && o.name.find_first_not_of("0123456789", 1) == std::string::npos && !o.kind.empty()) o.name = o.kind + " " + o.name;  // (a value with no name of its own)
            if (o.name.empty()) o.name = o.kind + (statement(name) == kHlsNone ? "" : " " + std::to_string(statement(name)));
            if (o.kind.starts_with("call") || o.text.starts_with("return ")) o.keep = o.kind.starts_with("call");
            node[a] = static_cast<u32>(f.ops.size());
            by_name.emplace(name, static_cast<u32>(f.ops.size()));
            f.ops.push_back(std::move(o));
        }
        for (const auto& [n, k] : node)
            if (const auto it = step.find(n); it != step.end()) f.ops[k].first = f.ops[k].last = it->second;
        for (const auto& [ends, need] : edges) {
            const auto from = node.find(ends.first), to = node.find(ends.second);
            if (from == node.end() || to == node.end()) continue;
            HlsNeed n = need;
            n.op = from->second;
            if (ends.first == ends.second) n.carried = true;
            f.ops[to->second].needs.push_back(n);
        }
    }

    // The state machine's graph: each operation's times (from the
    // function's start), its block; the ways between blocks.
    void states(std::string_view text) {
        std::map<std::string, std::pair<u32, u32>, std::less<>> state;  // its order, its block
        std::vector<std::pair<double, double>> time(f.ops.size(), {-1, -1});
        std::map<u32, u32> ii;  // by block
        std::set<std::pair<u32, u32>> ways;
        for (size_t at = 0; at < text.size();) {
            size_t nl = std::min(text.find('\n', at), text.size());
            std::string_view t = text.substr(at, nl - at);
            const size_t label = t.find("label=<");
            if (label != std::string_view::npos && !t.ends_with(">];")) {  // (a statement with a line break in it)
                nl = std::min(text.find(">];\n", at), text.size());
                t = text.substr(at, nl - at);
                nl = std::min(nl + 3, text.size());
            }
            at = nl + 1;
            if (const size_t arrow = t.find(" -> "); arrow != std::string_view::npos && label == std::string_view::npos) {
                const auto a = state.find(t.substr(0, arrow)), b = state.find(t.substr(arrow + 4, t.find(" [") - arrow - 4));
                if (a == state.end() || b == state.end() || !a->second.second || !b->second.second) continue;
                // (within a block, only the way back is one)
                if (a->second.second != b->second.second || b->second.first <= a->second.first) ways.insert({a->second.second, b->second.second});
                continue;
            }
            if (label == std::string_view::npos) continue;
            const size_t bb = t.rfind("| BB");
            u32 block = 0;
            if (bb != std::string_view::npos) (void)number(t.substr(bb + 4), &block);
            state.emplace(std::string(t.substr(0, t.find(" ["))), std::pair{static_cast<u32>(state.size()), block});
            for (size_t dots = t.find("---"); dots != std::string_view::npos; dots = t.find("---", dots + 3)) {
                const size_t open = t.rfind(" [", dots);
                if (open == std::string_view::npos) continue;
                const size_t from = t.find_last_of(" >{", open - 1) + 1;
                const auto it = by_name.find(t.substr(from, open - from));
                if (it == by_name.end()) continue;
                HlsOp& o = f.ops[it->second];
                o.block = block;
                time[it->second] = {std::strtod(std::string(t.substr(open + 2, dots - open - 2)).c_str(), nullptr), std::strtod(std::string(t.substr(dots + 3, 24)).c_str(), nullptr)};
                u32 n = 0;
                if (const size_t close = t.find(")]", dots); close != std::string_view::npos && t.substr(close + 2).starts_with("(") && number(t.substr(close + 3), &n)) ii[block] = n;
            }
        }
        // The length of a step: every start is in or after its own.
        double step = 0;
        for (size_t k = 0; k < f.ops.size(); ++k)
            if (f.ops[k].first && time[k].first > 0) step = step > 0 ? std::min(step, time[k].first / f.ops[k].first) : time[k].first / f.ops[k].first;
        double end = 0;
        for (const auto& t : time) end = std::max(end, t.second);
        if (f.clock > 0 && (step <= 0 || std::abs(step - f.clock) < f.clock * 0.02)) step = f.clock;  // (as the run said)
        if (step <= 0) step = std::max(end, 0.01);
        f.clock = std::max(f.clock, step), f.usable = step;
        for (size_t k = 0; k < f.ops.size(); ++k) {
            if (time[k].first < 0) continue;
            HlsOp& o = f.ops[k];
            const double past = time[k].second / step;
            if (!ended.contains(static_cast<u32>(k))) o.last = std::max(o.first, past < 0.02 ? 0 : static_cast<u32>(std::ceil(past - 0.02)) - 1);
            o.start = std::max(0.0, time[k].first - o.first * step), o.end = std::max(0.0, time[k].second - o.last * step);
            if (o.last > o.first) o.delay = o.end;
            else o.delay = time[k].second - time[k].first;
        }
        // The loops, in the state machine's order (a block's number is not its place).
        std::vector<std::pair<u32, u32>> order;
        for (const auto& [name, s] : state)
            if (s.second) order.push_back({s.first, s.second});
        std::ranges::sort(order);
        std::map<u32, u32> place;
        std::vector<u32> block;
        for (const auto& [n, b] : order)
            if (place.emplace(b, static_cast<u32>(block.size())).second) block.push_back(b);
        for (const auto& [a, b] : ways) f.ways.push_back({place[a], place[b]});
        for (const std::vector<u32>& in : hls_block_loops(f.ways)) {
            HlsLoop l;
            l.blocks = in;
            const u32 head = block[in.front()];
            l.name = "of BB" + std::to_string(head);
            if (const auto it = ii.find(head); in.size() == 1 && it != ii.end()) l.pipelined = true, l.ii = it->second, l.target = 1;
            f.loops.push_back(std::move(l));
        }
        for (HlsOp& o : f.ops)
            if (const auto it = place.find(o.block); it != place.end()) o.block = it->second;
            else o.block = kHlsNone;
        blocks = std::move(block);
    }
    std::vector<u32> blocks;  // Bambu's number of each block

    // What the run said of this function.
    void log(std::string_view text) {
        const std::string head = "Scheduling Information of function " + f.name + ":";
        size_t at = text.rfind(head);  // (the last run's)
        if (at == std::string_view::npos) return;
        at += head.size();
        const std::string_view all = text.substr(at, text.find("Scheduling Information of function ", at) - at);
        std::vector<std::string> units, slow;
        Said s;
        u32 res = 0, rec = 0;
        double slack = -1, mhz = 0;
        size_t from = 0;
        while (from < all.size()) {
            const size_t nl = std::min(all.find('\n', from), all.size());
            const std::string_view t = str_trim(all.substr(from, nl - from), " \t\r");
            from = nl + 1;
            u32 n = 0;
            if (t.starts_with("Res=")) {
                const size_t ops = t.find(" #Op="), have = t.find(" #Res=");
                u32 a = 0, b = 0;
                if (ops != std::string_view::npos && have != std::string_view::npos && number(t.substr(ops + 5), &a) && number(t.substr(have + 6), &b))
                    s.unit = std::string(t.substr(4, ops - 4)), s.ops = a, s.have = b, units.push_back(std::string(t.substr(4, ops - 4)) + " is needed " + std::to_string(a) + " times a pass, and there " + (b == 1 ? "is one" : "are " + std::to_string(b)));
            } else if (t.starts_with("resMII=")) {
                (void)number(t.substr(7), &res);
            } else if (t.starts_with("recMII=")) {
                (void)number(t.substr(7), &rec);
            } else if (t.starts_with("Minimum II=") && t.find("due to multi-cycles operations: ") != std::string_view::npos && number(t.substr(11), &n)) {
                slow.push_back(std::string(t.substr(t.find("operations: ") + 12)) + " takes a new operation only every " + std::to_string(n) + " cycles");
            } else if (t.starts_with("Operation ") && t.find(" scheduled at control step (") != std::string_view::npos) {
                const auto it = by_name.find(t.substr(10, t.find('(') - 10));
                const size_t steps = t.find("step (") + 6, dash = t.find('-', steps), on = t.find("on functional unit ");
                u32 a = 0, b = 0;
                if (it != by_name.end() && dash != std::string_view::npos && number(t.substr(steps), &a) && number(t.substr(dash + 1), &b)) {
                    f.ops[it->second].first = a, f.ops[it->second].last = std::max(a, b), ended.insert(it->second);
                    if (on != std::string_view::npos) f.ops[it->second].unit = std::string(t.substr(on + 19));
                }
            } else if (t.starts_with("Minimum slack: ")) {
                slack = std::strtod(std::string(t.substr(15)).c_str(), nullptr);
            } else if (t.starts_with("Estimated max frequency (MHz): ")) {
                mhz = std::strtod(std::string(t.substr(31)).c_str(), nullptr);
            }
            const size_t bb = t.find("(BB");
            if (bb == std::string_view::npos || t.starts_with("Minimum II=") || !number(t.substr(bb + 3), &n)) continue;
            s.found = t.starts_with("II=");
            if (s.found) {
                (void)number(t.substr(3), &s.ii);
                if (res > 1 && res >= rec) s.why = units.empty() ? std::vector<std::string>{"its units allow a pass every " + std::to_string(res) + " cycles"} : std::vector<std::string>{units.back()};
                if (rec > 1 && rec >= res) s.why.push_back("what a pass needs of the one before allows one every " + std::to_string(rec) + " cycles (recMII)");
                for (const std::string& w : slow) s.why.push_back(w);
            } else if (t.find("not interesting") != std::string_view::npos) {
                s.why.push_back("not pipelined: its passes could start no sooner than one after another");
            } else if (t.find("not possible") != std::string_view::npos) {
                s.why.push_back("not pipelined: Bambu found no schedule that overlaps its passes");
            } else {
                continue;
            }
            said[n] = std::exchange(s, {});
            units.clear(), slow.clear(), res = rec = 0;
        }
        if (mhz > 0) f.clock = std::round((1000 / mhz + std::max(slack, 0.0)) * 1000) / 1000;
    }
    struct Said {
        bool found = false;
        u32 ii = 0, ops = 0, have = 0;  // (the unit it is short of: its uses, how many there are)
        std::string unit;
        std::vector<std::string> why;
    };
    std::map<u32, Said> said;  // by Bambu's block
    std::set<u32> ended;       // the operations it said the last step of

    void loops_said() {
        for (HlsLoop& l : f.loops) {
            const auto it = said.find(blocks[l.blocks.front()]);
            if (it == said.end() || l.blocks.size() > 1) continue;
            if (it->second.found) l.pipelined = true, l.ii = it->second.ii, l.target = 1;
            // (the unit it is short of: the memory's, where as many operations use the memory)
            const auto uses = [&](const HlsOp& o) { return o.block == l.blocks.front() && !o.array.empty(); };
            if (it->second.ops && static_cast<u32>(std::ranges::count_if(f.ops, uses)) == it->second.ops)
                for (HlsOp& o : f.ops)
                    if (uses(o) && o.unit.empty()) o.unit = it->second.unit, o.units = it->second.have;
            for (const std::string& w : it->second.why) l.limits.push_back({w, "", 0, true});
        }
    }

    // A debug build's dump: the lines of the statements it has by the same
    // number, if they are the same statements (in the same blocks).
    bool dump(std::string_view text) {
        struct At {
            u32 block = 0, line = 0;
            std::string file;
        };
        std::map<u32, At> places;
        for (size_t at = 0; at < text.size();) {
            const size_t nl = std::min(text.find('\n', at), text.size());
            const std::string_view t = text.substr(at, nl - at);
            at = nl + 1;
            const size_t loc = t.find(" loc_info: \""), bb = t.find("bb_index: ");
            u32 n = 0;
            if (!t.starts_with("@") || loc == std::string_view::npos || bb == std::string_view::npos || !number(t.substr(1), &n)) continue;
            At p;
            const size_t close = t.find("\":", loc + 12);
            if (close == std::string_view::npos || !number(t.substr(bb + 10), &p.block) || !number(t.substr(close + 2), &p.line)) continue;
            p.file = std::string(t.substr(loc + 12, close - loc - 12));
            places.emplace(n, std::move(p));
        }
        u32 same = 0, other = 0;
        std::vector<std::pair<u32, const At*>> found;
        for (const auto& [name, k] : by_name) {
            const auto it = places.find(statement(name));
            if (it == places.end() || f.ops[k].block == kHlsNone) continue;
            (blocks[f.ops[k].block] == it->second.block ? same : other)++;
            found.push_back({k, &it->second});
        }
        if (!same || other) return false;
        for (const auto& [k, p] : found)
            if (p->line) f.ops[k].file = p->file, f.ops[k].line = p->line;
        for (HlsLoop& l : f.loops)
            for (const HlsOp& o : f.ops)
                if (o.line && std::ranges::binary_search(l.blocks, o.block) && (!l.line || o.line < l.line)) l.file = o.file, l.line = o.line;
        for (HlsLoop& l : f.loops)
            if (l.line) l.name = "at line " + std::to_string(l.line);
        return true;
    }
};

}  // namespace

bool hls_bambu_more(const HlsFile& f) {
    return f.path.ends_with(".raw") ? f.text.find("loc_info: \"") != std::string::npos : f.text.find("Scheduling Information of function ") != std::string::npos;
}

bool hls_bambu_schedule(const std::vector<HlsFile>& files, const std::vector<HlsFile>& sources, HlsSchedule* out, std::string* why) {
    const auto dir_of = [](const std::string& p) { return p.substr(0, p.rfind('/') == std::string::npos ? 0 : p.rfind('/')); };
    bool log = false, dumped = false, lost = false;
    for (const HlsFile& file : files) {
        if (path_base(file.path) != "HLS_scheduling.dot") continue;
        Reader r;
        r.f.name = std::string(path_base(dir_of(file.path)));
        r.schedule(file.text);
        for (const HlsFile& l : files)
            if (l.path.ends_with(".log")) r.log(l.text), log = true;
        bool states = false;
        for (const HlsFile& s : files)
            if (!states && dir_of(s.path) == dir_of(file.path) && s.text.starts_with("digraph FSM {") && s.text.find("---") != std::string::npos) r.states(s.text), states = true;
        if (r.f.ops.empty() || !states) continue;
        r.loops_said();
        bool lines = false;
        for (const HlsFile& d : files)
            if (!lines && d.path.ends_with(".raw")) lines = r.dump(d.text);
        dumped = dumped || lines;
        if (!lines && !hls_guess_lines(&r.f, sources)) lost = true;
        hls_schedule_finish(&r.f);
        out->functions.push_back(std::move(r.f));
    }
    if (out->functions.empty()) return *why = "no schedule in Bambu's graphs (HLS_scheduling.dot and its state machine's): run it with --print-dot", false;
    out->tool = "Bambu";
    if (!log) out->notes.push_back("What the run printed was not found (a .log file with bambu -v4's output): what it said of each loop's interval is not here.");
    if (!dumped) out->notes.push_back("Bambu's graphs name no line of the source: the lines here (~) were worked out from it, and may be a line beside the right one.");
    if (lost) out->notes.push_back("The source of some functions was not found in the project.");
    return true;
}

}  // namespace blit
