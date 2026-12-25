// What each of an NVIDIA GPU's instructions does to a warp's threads, for
// gpuflow.hpp: SASS's, which the GPU runs, and PTX's. A thread has a program
// counter of its own; nearly any instruction can be done only where a
// predicate holds (@!P0), a barrier too.
#include <algorithm>
#include <charconv>

#include "gpucode.hpp"
#include "gpuflow.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

using Step = GpuStep;

bool has(std::string_view s, std::string_view what) { return s.find(what) != std::string_view::npos; }
bool starts(std::string_view s, std::initializer_list<std::string_view> with) {
    return std::ranges::any_of(with, [&](std::string_view w) { return s.starts_with(w); });
}
bool digit(char c) { return c >= '0' && c <= '9'; }
bool word(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || digit(c) || c == '_' || c == '$'; }

i64 number(std::string_view s) {
    bool minus = false;
    if (s.starts_with('+')) s.remove_prefix(1);
    if (s.starts_with('-')) minus = true, s.remove_prefix(1);
    i64 n = 0;
    if (s.starts_with("0x")) std::from_chars(s.data() + 2, s.data() + s.size(), n, 16);
    else std::from_chars(s.data(), s.data() + s.size(), n);
    return minus ? -n : n;
}

// What makes a value differ between threads, by the register it is read from; "" where none does.
// (blockIdx, the block's size and the like are one for all of a block.)
std::string special(std::string_view r, GpuSpread* spread) {
    static constexpr struct {
        std::string_view sass, ptx;
        GpuSpread spread;
        const char* why;
    } kSpecial[] = {
        {"SR_TID.X", "%tid.x", GpuSpread::kByThread, "threadIdx.x"},
        {"SR_TID.Y", "%tid.y", GpuSpread::kByThread, "threadIdx.y"},
        {"SR_TID.Z", "%tid.z", GpuSpread::kByThread, "threadIdx.z"},
        {"SR_TID", "%tid", GpuSpread::kByThread, "threadIdx"},
        {"SR_LANEID", "%laneid", GpuSpread::kByThread, "the lane's number"},
        {"SR_VIRTID", "%warpid", GpuSpread::kByWarp, "the warp's number"},
        {"SR_CLOCK", "%clock", GpuSpread::kByThread, "the clock"},
        {"SR_EQMASK", "%lanemask", GpuSpread::kByThread, "the lane's number"},
        {"SR_LTMASK", "%lanemask", GpuSpread::kByThread, "the lane's number"},
        {"SR_LEMASK", "%lanemask", GpuSpread::kByThread, "the lane's number"},
        {"SR_GTMASK", "%lanemask", GpuSpread::kByThread, "the lane's number"},
        {"SR_GEMASK", "%lanemask", GpuSpread::kByThread, "the lane's number"},
    };
    for (const auto& s : kSpecial)
        if (r.starts_with(s.sass) || r.starts_with(s.ptx)) return *spread = s.spread, s.why;
    return {};
}

// ---------------------------------------------------------------- SASS

// The registers in an operand, `wide` of them from each general one on
// ("-R3", "|R4|.reuse", "desc[UR6][R2.64]", "c[0x0][R5]", "!P0").
void registers(std::string_view s, u32 wide, std::vector<std::string>* out) {
    for (size_t i = 0; i < s.size();) {
        if (!word(s[i])) {
            ++i;
            continue;
        }
        size_t e = i;
        while (e < s.size() && word(s[e])) ++e;
        const std::string_view w = s.substr(i, e - i);
        const bool pair = s.substr(e).starts_with(".64");
        i = e;
        const size_t name = w.starts_with("UR") || w.starts_with("UP") ? 2 : w.starts_with('R') || w.starts_with('P') ? 1 : 0;
        if (!name || w.size() == name || !std::ranges::all_of(w.substr(name), digit)) continue;
        const u32 n = static_cast<u32>(number(w.substr(name)));
        const u32 many = w[name - 1] == 'P' ? 1 : pair ? std::max(wide, 2u) : wide;
        for (u32 k = 0; k < many; ++k) out->push_back(std::string(w.substr(0, name)) + std::to_string(n + k));
    }
}

bool predicate(std::string_view o) { return o == "PT" || o == "UPT" || ((o.starts_with('P') || o.starts_with("UP")) && o.size() > 1 && digit(o.back()) && o.size() < 5); }

// How many registers a name's result takes, and its operands: 64-bit arithmetic's are pairs.
u32 result_width(std::string_view name) {
    if (has(name, ".128")) return 4;
    if (has(name, ".96")) return 3;
    if (has(name, ".64") && !has(name, ".F32.") && !has(name, "32.F64") && !has(name, "32.S64") && !has(name, "32.U64")) return 2;
    if (has(name, ".WIDE") || starts(name, {"DADD", "DMUL", "DFMA", "DMNMX"}) || (name.starts_with("CS2R") && !has(name, ".32")) || has(name, "2F.F64") || has(name, "FP.F64")) return 2;
    return 1;
}

Step sass(std::string_view line) {
    Step s;
    const size_t semi = line.find("  ;");
    const std::string_view note = semi == std::string_view::npos ? std::string_view() : line.substr(semi);
    std::string_view text = str_trim(line.substr(0, semi));
    if (text.starts_with('@')) {
        const std::string_view p = text.substr(1, text.find(' ') - 1);
        text = str_trim(text.substr(std::min(p.size() + 1, text.size())));
        s.inverted = p.starts_with('!');
        s.test = p.substr(s.inverted ? 1 : 0);
        s.maybe = s.test != "PT" && s.test != "UPT";
        if (!s.maybe) s.test.clear();
    }
    const std::string_view name = text.substr(0, text.find(' '));
    const std::string_view op = name.substr(0, name.find('.'));
    const std::string_view rest = text.substr(name.size());
    const std::vector<std::string_view> ops = gpu_operands(rest);
    // A label or a function: `(.L_x_4), and a table's: (*"BRANCH_TARGETS .L_x_1,.L_x_2"*).
    const auto targets = [&] {
        for (size_t at = 0; (at = rest.find("`(", at)) != std::string_view::npos;) {
            const size_t end = std::min(rest.find(')', at), rest.size());
            s.targets.emplace_back(rest.substr(at + 2, end - at - 2));
            at = end;
        }
        if (const size_t t = rest.find("BRANCH_TARGETS"); t != std::string_view::npos)
            for (size_t i = t + 14; i < rest.size() && rest[i] != '"';) {
                size_t e = i;
                while (e < rest.size() && (word(rest[e]) || rest[e] == '.')) ++e;
                if (e > i) s.targets.emplace_back(rest.substr(i, e - i));
                i = e + 1;
            }
    };
    if (op == "EXIT" || op == "KILL") return s.kind = Step::kEnd, s;
    if (op == "RET") return s.kind = Step::kReturn, s;
    if (op == "BAR") {
        if (has(name, "SYNC") || has(name, "RED")) s.kind = Step::kBarrier;
        return s;
    }
    if (op == "BRA" || op == "BRX" || op == "JMP" || op == "JMX" || op == "BRXU" || op == "JMXU") {
        s.kind = Step::kBranch;
        targets();
        registers(rest.substr(0, std::min(rest.find('`'), rest.find("(*"))), 1, &s.reads);
        // (.DIV: only whether the warp's threads are together just then, for the compiler's own waits.)
        if (has(name, ".DIV") || has(name, ".CONV")) s.reads.clear(), s.either = true;
        else if (op == "BRA" || op == "JMP") s.either = !s.reads.empty();
        return s;
    }
    if (op == "CALL") {
        s.kind = Step::kCall;
        targets();
        s.answers = {"R4", "R5", "R6", "R7"};
        return s;
    }
    if (starts(op, {"BSSY", "BSYNC", "BREAK", "BMOV", "WARPSYNC", "NOP", "MEMBAR", "CCTL", "ERRBAR", "NANOSLEEP", "YIELD", "DEPBAR", "RPCMOV"})) return s;
    // Its own memory: the stack's, at R1.
    if (op == "STL" || op == "LDL") {
        const bool store = op == "STL";
        const u32 wide = result_width(name);
        if (ops.size() < 2) return s;
        const std::string_view at = str_trim(ops[store ? 0 : 1]);
        registers(ops[store ? 1 : 0], wide, store ? &s.reads : &s.sets);
        if (at == "[R1]" || (at.starts_with("[R1+") && !has(at, "R1+R") && !has(at, "UR"))) {
            const i64 n = at == "[R1]" ? 0 : number(at.substr(4, at.find(']') - 4));
            for (u32 k = 0; k < wide; ++k) (store ? s.sets : s.reads).push_back("m:" + std::to_string(n + 4 * k));
            s.spill = store ? Step::kStore : Step::kLoad;
            s.bytes = 4 * wide;
            s.said = has(note, "SpillRefill");
        } else {
            registers(at, 1, &s.reads);
            s.frame = true;
            if (!store) s.makes = GpuSpread::kByThread, s.why = "an array of the thread's own";
        }
        return s;
    }
    if (starts(op, {"ST", "SUST", "OUT", "PREFETCH", "RPT"}) && op != "STREAM") {
        // (What it stores is its last operand.)
        for (size_t i = 0; i < ops.size(); ++i) registers(ops[i], i + 1 == ops.size() ? result_width(name) : 1, &s.reads);
        return s;
    }
    const bool atomic = starts(op, {"ATOM", "SUATOM"}), many = starts(op, {"TEX", "TLD", "TXQ", "TXD", "TMML", "SULD"});
    if (ops.empty()) return s;
    // What it sets: the first operand, the flags right after it, and where flags come first the register after them.
    size_t from = 0;
    const u32 wide = result_width(name);
    const bool flags_first = predicate(ops[0]);
    // (A vote's last flag is what is voted on.)
    const size_t most = op.starts_with("VOTE") ? std::min<size_t>(2, ops.size() - 1) : flags_first ? 2 : 3;
    while (from < ops.size() && from < most) {
        const std::string_view o = ops[from];
        if (from == 0 ? true : flags_first ? (predicate(o) || atomic || op == "SHFL" || op == "LOP3" || op == "ULOP3") : (predicate(o) || (many && from == 1))) registers(o, many ? 2 : wide, &s.sets);
        else break;
        ++from;
    }
    const u32 reads_wide = starts(op, {"DADD", "DMUL", "DFMA", "DMNMX", "DSETP"}) || (has(name, ".64") && starts(op, {"IADD", "MOV", "LOP3", "ISETP", "SEL"})) ? 2 : 1;
    for (size_t i = from; i < ops.size(); ++i) registers(ops[i], has(name, ".WIDE") && i == from + 2 ? 2 : reads_wide, &s.reads);
    if (op == "S2R" || op == "S2UR" || op == "CS2R") {
        if (ops.size() > 1) s.why = special(ops[1], &s.makes);
    } else if (op == "VOTE" || op == "VOTEU") {
        s.at_most = GpuSpread::kByWarp;
    } else if (atomic) {
        s.makes = GpuSpread::kByThread, s.why = "an atomic's answer";
    } else if (op == "SHFL") {
        s.makes = GpuSpread::kByThread, s.why = "another lane's value";
    }
    s.memory = starts(op, {"LD", "TEX", "TLD", "SULD"}) && op != "LDC";
    // (The stack's own pointer set as the function starts; anything else made of it is a place worked out.)
    constexpr std::string_view kStack = "R1";
    if (std::ranges::contains(s.reads, kStack) && !std::ranges::contains(s.sets, kStack)) s.frame = true;
    return s;
}

// ---------------------------------------------------------------- PTX

// A statement's registers: "%r1", "%rd2", "%p1"; and its parameters' memory by its names.
void ptx_registers(std::string_view s, std::vector<std::string>* out) {
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '%') continue;
        size_t e = i + 1;
        while (e < s.size() && word(s[e])) ++e;
        if (const std::string_view w = s.substr(i, e - i); w != "%SP" && w != "%SPL") out->emplace_back(w);
        i = e - 1;
    }
}

std::string_view inside(std::string_view s, char open, char close) {
    const size_t a = s.find(open), b = a == std::string_view::npos ? a : s.find(close, a);
    return b == std::string_view::npos ? std::string_view() : str_trim(s.substr(a + 1, b - a - 1));
}

Step ptx(std::string_view line) {
    Step s;
    std::string_view text = str_trim(line.substr(0, line.find("  ;")));
    if (text.starts_with('@')) {
        const std::string_view p = text.substr(1, text.find(' ') - 1);
        text = str_trim(text.substr(std::min(p.size() + 1, text.size())));
        s.inverted = p.starts_with('!');
        s.test = p.substr(s.inverted ? 1 : 0);
        s.maybe = true;
    }
    const std::string_view name = text.substr(0, text.find(' '));
    const std::string_view rest = str_trim(text.substr(name.size()));
    const std::vector<std::string_view> ops = gpu_operands(rest);
    if (name == "exit" || name == "trap") return s.kind = Step::kEnd, s;
    if (name.starts_with("ret")) return s.kind = Step::kReturn, s;
    if (starts(name, {"bar", "barrier"})) {
        s.kind = has(name, "warp") ? Step::kPlain : Step::kBarrier;
        // (bar.red.popc.u32 %r1, 0, %p1: the whole block's answer, one for all.)
        if (has(name, "red") && !ops.empty()) ptx_registers(ops[0], &s.sets);
        return s;
    }
    if (name.starts_with("bra") || name.starts_with("brx")) {
        s.kind = Step::kBranch;
        if (name.starts_with("brx") && ops.size() > 1) ptx_registers(ops[0], &s.reads);
        s.targets.emplace_back(ops.empty() ? "" : ops.back());
        return s;
    }
    if (name.starts_with("call")) {
        // call (retval0), pick, (param0, param1)
        s.kind = Step::kCall;
        size_t at = 0;
        if (!ops.empty() && ops[0].starts_with('(')) {
            for (const std::string_view r : gpu_operands(inside(ops[0], '(', ')'))) s.sets.push_back("p:" + std::string(r));
            at = 1;
        }
        if (at < ops.size()) {
            if (ops[at].starts_with('%')) ptx_registers(ops[at], &s.reads), s.targets.emplace_back();
            else s.targets.emplace_back(ops[at]);
        }
        if (at + 1 < ops.size())
            for (const std::string_view p : gpu_operands(inside(ops[at + 1], '(', ')'))) {
                s.reads.push_back("p:" + std::string(p));
                s.gives.emplace_back("p:" + s.targets.back() + "_param_" + std::to_string(s.gives.size()), s.reads.back());
            }
        return s;
    }
    // Memory with a name or a fixed place: a parameter's, the stack's.
    const std::string_view space = has(name, ".param") ? "p:" : has(name, ".local") ? "m:" : "";
    const std::string_view at = inside(rest, '[', ']');
    const std::string place = std::string(space) + std::string(at.substr(0, space == "p:" ? at.find('+') : at.npos));
    const bool fixed = !space.empty() && (at.starts_with("%SP") || !at.starts_with('%'));
    if (starts(name, {"st.", "sust", "prefetch", "membar", "fence", "nanosleep", "pragma"})) {
        ptx_registers(fixed && ops.size() > 1 ? rest.substr(static_cast<size_t>(ops[1].data() - rest.data())) : rest, &s.reads);
        if (fixed) s.sets.push_back(place), s.keeps = space == "p:";
        return s;
    }
    if (ops.empty()) return s;
    // (setp.lt.s32 %p1|%p2, %r1, %r2; a vector's {%f1, %f2} is one operand.)
    ptx_registers(ops[0], &s.sets);
    if (fixed && name.starts_with("ld")) return s.reads.push_back(place), s;
    for (size_t i = 1; i < ops.size(); ++i) {
        ptx_registers(ops[i], &s.reads);
        GpuSpread spread{};
        if (std::string why = special(ops[i], &spread); !why.empty()) s.makes = spread, s.why = std::move(why);
    }
    // (The special registers are read by name, not as registers.)
    std::erase_if(s.reads, [](const std::string& r) { return starts(r, {"%tid", "%ntid", "%ctaid", "%nctaid", "%laneid", "%warpid", "%lanemask", "%clock"}); });
    if (name.starts_with("atom")) s.makes = GpuSpread::kByThread, s.why = "an atomic's answer";
    else if (name.starts_with("shfl")) s.makes = GpuSpread::kByThread, s.why = "another lane's value";
    else if (name.starts_with("vote")) s.at_most = GpuSpread::kByWarp;
    else if (name.starts_with("ld.local")) s.makes = GpuSpread::kByThread, s.why = "an array of the thread's own";
    s.memory = starts(name, {"ld", "tex", "tld", "suld"});
    return s;
}

}  // namespace

const GpuFlow kNvidiaFlow = {
    .step = [](std::string_view line, size_t form) { return form == 1 ? ptx(line) : sass(line); },
    .entry = {},
    .entry_why = {},
    .banks = {{"R", "registers", "regs", "spill_out"}, {"UR", "uniform registers", "uregs", ""}},
    .thread = "thread",
    .warp = "warp",
    .group = "block",
};

}  // namespace blit
