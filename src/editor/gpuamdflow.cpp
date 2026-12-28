// What each of an AMD GPU's instructions does to the wave's lanes, for
// gpuflow.hpp. A wave has one program counter and a mask of the lanes it
// runs for (exec): lanes part where an instruction narrows it, and are
// together again where one puts the mask back. A branch on SCC or VCC is
// the whole wave's.
#include <algorithm>
#include <charconv>

#include "gpucode.hpp"
#include "gpuflow.hpp"
#include "isa.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

using Step = GpuStep;

bool has(std::string_view s, std::string_view what) { return s.find(what) != std::string_view::npos; }
bool starts(std::string_view s, std::initializer_list<std::string_view> with) {
    return std::ranges::any_of(with, [&](std::string_view w) { return s.starts_with(w); });
}
bool word(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; }

// The registers in an operand: "-v3", "|v[4:5]|", "vcc_lo", "s[0:1]".
void registers(std::string_view s, std::vector<std::string>* out) {
    for (size_t i = 0; i < s.size();) {
        if (!word(s[i])) {
            ++i;
            continue;
        }
        size_t e = i;
        while (e < s.size() && word(s[e])) ++e;
        const std::string_view w = s.substr(i, e - i);
        i = e;
        if (w.starts_with("vcc")) {
            out->emplace_back("vcc");
        } else if (w == "m0") {
            out->emplace_back(w);
        } else if (w == "v" || w == "s" || w == "a") {
            u32 from = 0, to = 0;
            const char* const end = s.data() + s.size();
            if (e >= s.size() || s[e] != '[') continue;
            auto r = std::from_chars(s.data() + e + 1, end, from);
            to = from;
            if (r.ptr < end && *r.ptr == ':') r = std::from_chars(r.ptr + 1, end, to);
            for (u32 n = from; n <= to && n < from + 64; ++n) out->push_back(std::string(w) + std::to_string(n));
            i = static_cast<size_t>(r.ptr - s.data());
        } else if (w.size() > 1 && (w[0] == 'v' || w[0] == 's' || w[0] == 'a') && std::ranges::all_of(w.substr(1), [](char c) { return c >= '0' && c <= '9'; })) {
            out->emplace_back(w);
        }
    }
}

// The bytes a memory instruction moves, by its name.
u32 width(std::string_view name) {
    static constexpr std::pair<std::string_view, u32> kWidths[] = {
        {"dwordx2", 8}, {"dwordx3", 12}, {"dwordx4", 16}, {"dwordx8", 32}, {"_b64", 8}, {"_b96", 12}, {"_b128", 16}, {"byte", 1}, {"short", 2}, {"_b8", 1}, {"_b16", 2},
    };
    for (const auto& [n, b] : kWidths)
        if (has(name, n)) return b;
    return 4;
}

// A lane's memory at a fixed place: scratch_store_b32 off, v4, s32 offset:8;
// buffer_store_dword v2, off, s[8:11], 0 offset:4. False: another place, or no such memory.
bool stack_place(std::string_view name, const std::vector<std::string_view>& ops, Step* s) {
    const bool scratch = name.starts_with("scratch_"), store = has(name, "_store");
    if (!scratch && !starts(name, {"buffer_store", "buffer_load"})) return false;
    std::string_view base;
    if (scratch) {
        if (ops.size() < 3 || str_trim(ops[store ? 0 : 1]) != "off") return s->frame = true, false;
        base = ops[2];
    } else {
        if (ops.size() < 4 || str_trim(ops[1]) != "off" || has(ops[3], "offen") || has(ops[3], "idxen")) return s->frame = true, false;
        base = ops[3];
    }
    base = str_trim(base);
    u32 at = 0;
    if (const size_t o = base.find("offset:"); o != std::string_view::npos) std::from_chars(base.data() + o + 7, base.data() + base.size(), at);
    const std::string_view from = base.substr(0, base.find(' '));
    s->bytes = width(name);
    std::vector<std::string>& places = store ? s->sets : s->reads;
    if (store) {
        registers(ops[scratch ? 1 : 0], &s->reads);
    } else {
        registers(ops[0], &s->sets);
    }
    for (u32 b = 0; b < s->bytes; b += 4) places.push_back("m:" + std::string(from == "0" || from.starts_with("offset") || from == "off" ? "" : from) + "+" + std::to_string(at + b));
    s->spill = store ? Step::kStore : Step::kLoad;
    return true;
}

void scalar(std::string_view name, const std::vector<std::string_view>& ops, Step* s) {
    if (name.starts_with("s_endpgm")) return void(s->kind = Step::kEnd);
    // (gfx12's: -1 is the work-group's. A named one is waited for by the waves that joined it, whichever those are.)
    if (name == "s_barrier" || (name == "s_barrier_wait" && (ops.empty() || ops[0] == "-1" || ops[0] == "0xffff"))) return void(s->kind = Step::kBarrier);
    if (name == "s_branch") return s->kind = Step::kBranch, s->targets.emplace_back(ops.empty() ? "" : ops[0]), void();
    if (name.starts_with("s_cbranch")) {
        s->kind = Step::kBranch, s->either = true, s->at_most = GpuSpread::kByWarp;
        if (!ops.empty()) s->targets.emplace_back(ops[0]);
        if (has(name, "exec")) s->on_mask = true, s->at_most = GpuSpread::kByThread;
        else if (has(name, "scc")) s->reads.emplace_back("scc");
        else if (has(name, "vcc")) s->reads.emplace_back("vcc");
        return;
    }
    if (starts(name, {"s_setpc", "s_set_pc"})) return void(s->kind = Step::kReturn);
    if (starts(name, {"s_swappc", "s_swap_pc", "s_call"})) {
        s->kind = Step::kCall;
        if (name.starts_with("s_call") && ops.size() > 1) s->targets.emplace_back(ops[1]);
        else if (ops.size() > 1) registers(ops[1], &s->reads);  // (what `named` made)
        s->answers = {"v0", "v1", "v2", "v3"};
        return;
    }
    if (starts(name, {"s_wait", "s_nop", "s_sleep", "s_delay_alu", "s_clause", "s_setreg", "s_set_", "s_trap", "s_inst_prefetch", "s_icache", "s_dcache", "s_code_end", "s_ttrace", "s_barrier", "s_wakeup_barrier", "s_monitor_sleep", "s_prefetch", "s_buffer_prefetch"}) ||
        name == "s_sendmsg")
        return;
    const auto mask = [](std::string_view o) { return o.starts_with("exec"); };
    if (has(name, "saveexec") || has(name, "wrexec")) {
        if (ops.size() < 2) return;
        registers(ops[0], &s->sets), registers(ops[1], &s->reads);
        s->mask = name.starts_with("s_or_") ? Step::kWiden : starts(name, {"s_andn2", "s_and_not1", "s_xor", "s_andn1", "s_and_not0"}) ? Step::kSwap : Step::kNarrow;
        s->sets.emplace_back("scc");
        return;
    }
    if (!ops.empty() && mask(ops[0])) {
        for (size_t i = 1; i < ops.size(); ++i) registers(ops[i], &s->reads);
        const bool from_mask = std::ranges::any_of(ops.begin() + 1, ops.end(), mask);
        if (s->reads.empty()) return;  // (every lane on, for a moment)
        s->mask = starts(name, {"s_or_", "s_mov_"}) || !from_mask ? Step::kWiden : Step::kNarrow;
        return;
    }
    if (starts(name, {"s_cmp", "s_bitcmp"})) {
        for (const std::string_view o : ops) registers(o, &s->reads);
        s->sets.emplace_back("scc");
        return;
    }
    const bool store = has(name, "_store");
    for (size_t i = 0; i < ops.size(); ++i) registers(ops[i], i == 0 && !store ? &s->sets : &s->reads);
    if (name.starts_with("s_mov_") && ops.size() == 2 && mask(ops[1])) s->mask = Step::kKeep;
    // (s_xor_b32 s1, exec_lo, s1 after a v_cmpx: the lanes that it turned off, for an else.)
    if (name.starts_with("s_xor_") && std::ranges::any_of(ops.begin() + 1, ops.end(), mask)) s->reads.emplace_back("exec");
    if (has(name, "_load") || name.starts_with("s_buffer_load")) s->memory = true;
    if (starts(name, {"s_cselect", "s_cmov", "s_addc", "s_subb", "s_add_co_ci", "s_sub_co_ci"})) s->reads.emplace_back("scc");
    if (name.starts_with("s_cmov") || name.starts_with("s_bitset")) s->keeps = true;
    if (starts(name, {"s_add", "s_sub", "s_and", "s_or", "s_xor", "s_nand", "s_nor", "s_xnor", "s_not", "s_lsh", "s_ash", "s_bfe", "s_min", "s_max", "s_abs", "s_bcnt", "s_wqm", "s_quadmask"}))
        s->sets.emplace_back("scc");
    // (s_add_u32 s4, s4, _Z4pickfi@rel32@lo+4: the function a call after it goes to.)
    if (ops.size() == 3)
        if (const size_t at = ops[2].find('@'); at != std::string_view::npos && (has(ops[2], "@lo") || has(ops[2], "@rel64"))) s->named = ops[2].substr(0, at);
    // (In a program, s_getpc_b64 s[4:5]; s_add_u32 s4, s4, 0xffffff74. gfx1250: s_get_pc_i64, s_add_nc_u64.)
    s->here = name == "s_getpc_b64" || name == "s_get_pc_i64";
    if (ops.size() == 3 && name.starts_with("s_add_") && ops[1] == ops[0]) {
        const bool hex = ops[2].starts_with("0x");
        u64 n = 0;
        if (const auto [end, bad] = std::from_chars(ops[2].data() + (hex ? 2 : 0), ops[2].data() + ops[2].size(), n, hex ? 16 : 10); bad == std::errc() && end == ops[2].data() + ops[2].size()) s->beyond = name.ends_with("64") ? static_cast<i64>(n) : static_cast<i32>(static_cast<u32>(n));
    }
    if (s->sets.size() == 0 && !store) s->keeps = false;
}

void vector(std::string_view name, const std::vector<std::string_view>& ops, Step* s) {
    if (ops.empty()) return;
    if (name.starts_with("v_cmpx")) {
        s->mask = Step::kNarrow;
        for (size_t i = 0; i < ops.size(); ++i) registers(ops[i], i == 0 && ops.size() == 3 ? &s->sets : &s->reads);
        s->sets.emplace_back("exec");  // (the mask itself, for the xor below)
        return;
    }
    if (name.starts_with("v_writelane") && ops.size() == 3) {
        // A lane of a vector register used as a place for a scalar one.
        registers(ops[1], &s->reads);
        std::vector<std::string> v;
        registers(ops[0], &v);
        s->sets.push_back((v.empty() ? "" : v[0]) + "#" + std::string(ops[2]));
        s->spill = Step::kStore, s->bytes = 4;
        return;
    }
    registers(ops[0], &s->sets);
    size_t from = 1;
    if (ops.size() > 1 && (has(name, "_co_") || starts(name, {"v_div_scale", "v_mad_u64_u32", "v_mad_i64_i32", "v_mad_co", "v_swap"}))) {
        registers(ops[1], &s->sets);
        if (!name.starts_with("v_swap")) from = 2;
        else registers(ops[0], &s->reads);
    }
    for (size_t i = from; i < ops.size(); ++i) registers(ops[i], &s->reads);
    s->keeps = starts(name, {"v_fmac", "v_mac", "v_dot2c", "v_dot4c", "v_dot8c", "v_pk_fmac"}) || has(ops.back(), "UNUSED_PRESERVE");
    if (starts(name, {"v_readfirstlane", "v_readlane"})) {
        s->at_most = GpuSpread::kByWarp;
        if (name.starts_with("v_readlane") && ops.size() == 3 && ops[2].find_first_not_of("0123456789") == std::string_view::npos && !s->reads.empty()) {
            s->reads[0] += "#" + std::string(ops[2]);
            s->spill = Step::kLoad, s->bytes = 4;
        }
    }
    if (name.starts_with("v_mbcnt")) s->makes = GpuSpread::kByThread, s->why = "the lane's number";
}

void memory(std::string_view name, const std::vector<std::string_view>& ops, Step* s) {
    if (ops.empty()) return;
    if (stack_place(name, ops, s)) return;
    // (Memory to LDS, past the registers: each operand is an address or a descriptor.)
    if (has(name, "_to_lds") || has(name, "_from_lds") || starts(name, {"global_load_lds", "global_prefetch", "flat_prefetch", "tensor_"})) {
        for (const std::string_view o : ops) registers(o, &s->reads);
        return;
    }
    const std::string_view last = ops.back();
    const bool atomic = has(name, "_atomic") || (name.starts_with("ds_") && has(name, "_rtn")) || starts(name, {"ds_append", "ds_consume"});
    const bool answers = atomic ? name.starts_with("ds_") || has(last, "glc") || has(last, "RETURN") || has(name, "_rtn")
                                : starts(name, {"ds_read", "ds_load", "ds_bpermute", "ds_permute", "ds_swizzle"}) || has(name, "_load") || has(name, "_sample") || has(name, "_gather");
    for (size_t i = 0; i < ops.size(); ++i) registers(ops[i], i == 0 && answers ? &s->sets : &s->reads);
    s->memory = answers && !atomic && !starts(name, {"ds_bpermute", "ds_permute", "ds_swizzle"});
    s->keeps = has(name, "d16");
    if (atomic && answers) s->makes = GpuSpread::kByThread, s->why = "an atomic's answer";
    // (A lane's own memory, at a place worked out as it runs.)
    if (name.starts_with("scratch_") && answers) s->makes = GpuSpread::kByThread, s->why = "an array of the thread's own";
}

Step step(std::string_view whole, size_t) {
    Step s;
    const std::string meant = whole.find("/*") == std::string_view::npos ? std::string() : registers_meant(whole);
    const std::string_view line = meant.empty() ? whole : meant;
    const size_t semi = line.find(';');
    const std::string_view note = semi == std::string_view::npos ? std::string_view() : line.substr(semi);
    std::string_view text = str_trim(line.substr(0, semi));
    // (Two instructions in one: "v_dual_add_f32 v0, v1, v2 :: v_dual_mul_f32 v3, v4, v5".)
    if (const size_t two = text.find(" :: "); two != std::string_view::npos) {
        // (Each as if alone: what it adds to is read, and the mask a v_dual_cndmask_b32 of three goes by, which is not written.)
        const auto half = [](std::string_view one) {
            Step h = step("v_" + std::string(one.substr(one.starts_with("v_dual_") ? 7 : 2)), 0);
            if (h.keeps) h.reads.insert(h.reads.end(), h.sets.begin(), h.sets.end()), h.keeps = false;
            if (one.starts_with("v_dual_cndmask") && std::ranges::count(one, ',') == 2) h.reads.emplace_back("vcc");
            return h;
        };
        s = half(text.substr(0, two));
        const Step b = half(text.substr(two + 4));
        s.second.emplace(s.sets.size(), s.reads.size());
        s.sets.insert(s.sets.end(), b.sets.begin(), b.sets.end());
        s.reads.insert(s.reads.end(), b.reads.begin(), b.reads.end());
        return s;
    }
    const std::string_view name = text.substr(0, text.find(' '));
    const std::vector<std::string_view> ops = gpu_operands(text.substr(name.size()));
    if (name.starts_with("s_")) scalar(name, ops, &s);
    else if (name.starts_with("v_")) vector(name, ops, &s);
    else memory(name, ops, &s);
    // ("s_cbranch_execz 4  ; <_Z4pickfi+0x4c>", a program's.)
    if (const size_t lt = note.find('<'), gt = note.rfind('>'); s.kind == Step::kBranch && lt != std::string_view::npos && gt != std::string_view::npos && gt > lt) s.targets.assign(1, std::string(note.substr(lt + 1, gt - lt - 1)));
    // (What the compiler says of its own; an accumulation register can be the place too.)
    if (has(note, "Spill") || has(note, "Reload")) {
        const bool store = has(note, "Spill");
        if (s.spill == Step::kNoSpill) s.bytes = static_cast<u32>(4 * std::max<size_t>(1, s.sets.size()));
        s.spill = store ? Step::kStore : Step::kLoad;
        s.said = true;
    }
    return s;
}

}  // namespace

const GpuFlow kAmdFlow = {
    .step = step,
    .entry = {"v0", "v1", "v2"},
    .entry_why = "threadIdx",
    .banks = {{"v", "VGPRs", "vgpr", "vgpr_spill"}, {"s", "SGPRs", "sgpr", "sgpr_spill"}, {"a", "AGPRs", "agpr", ""}},
    .thread = "lane",
    .warp = "wave",
    .group = "work-group",
};

}  // namespace blit
