// A GPU memory access worked out from its index (bankpattern.hpp).
//
// The figures of gpu_banks() and where they are from:
// - NVIDIA: 32 banks of 4 bytes; a load of 8 bytes a thread is served 16
//   threads at a time and one of 16 bytes 8 at a time (NVIDIA's answers on
//   its forum, with Nsight Compute's counts: "Problem about bank conflict
//   test"); 128-byte lines of 32-byte sectors.
// - AMD's data-center GPUs: the lanes served together for each instruction,
//   as Omniprobe's authors measured them against SQ_LDS_BANK_CONFLICT on an
//   MI210 and an MI350X (its src/memory_analysis_handler.cc), and as
//   tests/drive/realgpu.py (test_banks) measured them on an MI300X.
// - CDNA 5: what AMD timed on a gfx1250, "LDS Banks Plugin" of its rocjitsu
//   (ROCm/rocm-systems, pull request 18383: docs/plugins.md): 64 banks, the
//   lanes of a pass by an access's size and alignment.
// - AMD's GCN, and which architecture has which row (amdgpus.cpp): the banks
//   as LLVM's AMDGPU backend has them; 64-byte lines (AMD's "Graphics Cores
//   Next Architecture").
// - AMD's RDNA: 32 banks and 32 words a cycle (AMD's "RDNA Architecture").
// - Intel: 64 bytes in a row lie in 16 banks of 4 bytes (the oneAPI GPU
//   optimization guide, "Shared Local Memory").
// Where only the banks are published, wide accesses are taken as many lanes
// at a time as the banks have words for.
#include "bankpattern.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <optional>
#include <set>

#include "amdgpus.hpp"
#include "calc.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr const char* kDot = " \xC2\xB7 ";
constexpr u32 kMostLanes = 1u << 16;

constexpr u8 bit(BankOp op) { return static_cast<u8>(1u << static_cast<u8>(op)); }
constexpr u8 kReads = bit(BankOp::kRead), kWrites = bit(BankOp::kWrite), kBoth = kReads | kWrites, kAtomics = bit(BankOp::kAtomic), kSwaps = bit(BankOp::kSwap);
// (Atomics on floats, and on pairs of 16-bit ones, where they are not served as whole numbers' are.)
constexpr u8 kFloatAtomics = 1u << 6, kHalfAtomics = 1u << 7;

// Every `n` lanes in a row together.
std::vector<LaneSet> in_rows(int lanes, int n) {
    std::vector<LaneSet> out;
    for (int a = 0; a < lanes; a += n) out.push_back({{a, std::min(lanes, a + n)}});
    return out;
}

// AMD's reads of 12 and 16 bytes: two runs of four lanes that are not neighbours.
std::vector<LaneSet> cdna_wide_reads() {
    std::vector<LaneSet> out;
    for (const int h : {0, 32})
        for (const auto& [a, b] : {std::pair{0, 20}, {4, 16}, {8, 28}, {12, 24}}) out.push_back({{h + a, h + a + 4}, {h + b, h + b + 4}});
    return out;
}

std::vector<BankRule> plain_rules(int lanes, int banks, u8 ops) {
    std::vector<BankRule> out;
    for (const int bytes : {4, 8, 16}) out.push_back({bytes, ops, banks, in_rows(lanes, std::min(lanes, std::max(1, banks * 4 / bytes)))});
    return out;
}

std::vector<BankRule> cdna_rules(bool four) {
    std::vector<BankRule> r{
        {4, kBoth, 32, in_rows(64, 32)},
        {8, kWrites, 32, in_rows(64, 16)},
        {16, kWrites, 32, in_rows(64, 8)},
        {12, kReads, 32, cdna_wide_reads()},
        {4, kAtomics, 32, in_rows(64, 32)},
        {8, kAtomics, 32, in_rows(64, 16)},
        {4, kSwaps, 16, in_rows(64, 16)},
        {8, kSwaps, 16, in_rows(64, 8)},
    };
    if (four) {
        r.push_back({8, kReads, 64, in_rows(64, 32)});
        std::vector<LaneSet> wide;
        for (const int h : {0, 32}) {
            wide.push_back({{h, h + 4}, {h + 12, h + 16}, {h + 20, h + 28}});
            wide.push_back({{h + 4, h + 12}, {h + 16, h + 20}, {h + 28, h + 32}});
        }
        r.push_back({16, kReads, 64, std::move(wide)});
    } else {
        r.push_back({8, kReads, 32, in_rows(64, 16)});
        r.push_back({16, kReads, 32, cdna_wide_reads()});
    }
    return r;
}

// CDNA 5's, for a wave of 32: its lanes in a row, fewer at a time the less an address is aligned.
std::vector<BankRule> cdna5_rules() {
    struct {
        int bytes, align;
        u8 ops;
        int lanes;
    } constexpr kTimed[] = {
        {1, 1, kBoth, 32}, {2, 2, kBoth, 32}, {2, 1, kBoth, 8}, {4, 4, kBoth, 32}, {4, 1, kBoth, 8}, {8, 8, kBoth, 32}, {8, 4, kBoth, 16}, {8, 1, kBoth, 4},
        {12, 16, kBoth, 16}, {12, 4, kWrites, 8}, {12, 1, kBoth, 2}, {16, 8, kBoth, 16}, {16, 4, kBoth, 8}, {16, 1, kBoth, 2},
        {4, 1, kAtomics, 32}, {8, 1, kAtomics, 16}, {8, 1, kFloatAtomics, 16}, {8, 1, kSwaps, 16},
    };
    std::vector<BankRule> r;
    for (const auto& t : kTimed) r.push_back({t.bytes, t.ops, 64, in_rows(32, t.lanes), t.align});
    r.push_back({12, kReads, 64, in_rows(32, 32), 4, true});
    r.push_back({16, kHalfAtomics, 64, {}});  // (served by odd and even words, not by banks)
    return r;
}

// Atomics on floats apart, for a GPU that has rules for them.
u8 bits_of(const GpuBanks& g, const AccessAsk& q) {
    if (q.op != BankOp::kAtomic) return bit(q.op);
    const std::string_view t = q.type;
    const u8 as = t.starts_with("half") || t.starts_with("bfloat") || t.starts_with("_Float16") || t.starts_with("float16_t") ? kHalfAtomics
                  : t.starts_with("float") || t.starts_with("double")                                                          ? kFloatAtomics
                                                                                                                                : kAtomics;
    return std::ranges::any_of(g.rules, [&](const BankRule& r) { return (r.ops & as) != 0; }) ? as : kAtomics;
}

// The rule for an access: the narrowest that takes its bytes, for addresses all multiples of `align`.
const BankRule* rule_of(const GpuBanks& g, u32 bytes, u8 ops, u64 align) {
    const BankRule* best = nullptr;
    for (const BankRule& r : g.rules)
        if ((r.ops & ops) && static_cast<u32>(r.bytes) >= bytes && align % static_cast<u64>(r.align) == 0 && (!best || r.bytes < best->bytes || (r.bytes == best->bytes && r.align > best->align))) best = &r;
    return best;
}

// ---------------------------------------------------------------- types and names

struct Sized {
    std::string_view name;
    u32 bytes;
};
constexpr Sized kTypes[] = {
    {"char", 1}, {"uchar", 1}, {"bool", 1}, {"int8_t", 1}, {"uint8_t", 1}, {"short", 2}, {"ushort", 2}, {"half", 2}, {"bfloat", 2}, {"bfloat16", 2}, {"_Float16", 2}, {"int16_t", 2}, {"uint16_t", 2}, {"float16_t", 2},
    {"int", 4}, {"uint", 4}, {"unsigned", 4}, {"float", 4}, {"int32_t", 4}, {"uint32_t", 4}, {"dword", 4}, {"long", 8}, {"ulong", 8}, {"double", 8}, {"size_t", 8}, {"int64_t", 8}, {"uint64_t", 8}, {"ptrdiff_t", 8},
    {"vec", 4}, {"ivec", 4}, {"uvec", 4}, {"dvec", 8}, {"packed_float", 4},
};

// A type's bytes: its own, a vector's (float4, vec3, int2) or a number as it is; 0 not known.
u32 bytes_of(std::string_view type) {
    type = str_trim(type);
    if (type.starts_with("sycl::")) type.remove_prefix(6);
    if (type.starts_with("unsigned ")) type = str_trim(type.substr(9));
    if (type == "long long") return 8;
    u32 n = 0;
    if (!type.empty() && type[0] >= '0' && type[0] <= '9') {
        const auto [p, e] = std::from_chars(type.data(), type.data() + type.size(), n);
        return e == std::errc() && p == type.data() + type.size() && n <= 256 ? n : 0;
    }
    for (const Sized& s : kTypes)
        if (type == s.name) return s.name.ends_with("vec") ? 0 : s.bytes;
    size_t digits = type.size();
    while (digits && type[digits - 1] >= '0' && type[digits - 1] <= '9') --digits;
    if (digits == type.size() || !digits) return 0;
    std::from_chars(type.data() + digits, type.data() + type.size(), n);
    if (n < 2 || n > 16) return 0;
    for (const Sized& s : kTypes)
        // (A vector of three takes the room of four, but for CUDA's, GLSL's packed and HLSL's.)
        if (type.substr(0, digits) == s.name) return s.bytes * n;
    return 0;
}

bool name_char(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
bool name_start(char c) { return name_char(c) && !(c >= '0' && c <= '9'); }

// A name by itself at a place (not the end or the start of a longer one).
bool whole_at(std::string_view s, size_t at, size_t n) { return (at == 0 || !name_char(s[at - 1])) && (at + n >= s.size() || !name_char(s[at + n])); }
size_t find_whole(std::string_view s, std::string_view name, size_t from = 0) {
    for (size_t at = s.find(name, from); at != std::string_view::npos; at = s.find(name, at + 1))
        if (whole_at(s, at, name.size())) return at;
    return std::string_view::npos;
}
void replace_all(std::string* s, std::string_view what, std::string_view with, bool whole) {
    for (size_t at = 0; (at = s->find(what, at)) != std::string::npos;) {
        if (whole && !whole_at(*s, at, what.size())) {
            ++at;
            continue;
        }
        s->replace(at, what.size(), with);
        at += with.size();
    }
}

// What each language calls a thread's place in its block, and the block's size.
struct Alias {
    std::string_view written, name;
};
constexpr Alias kAliases[] = {
    {"threadIdx.x", "x"}, {"threadIdx.y", "y"}, {"threadIdx.z", "z"},
    {"blockDim.x", "dx"}, {"blockDim.y", "dy"}, {"blockDim.z", "dz"},
    {"blockIdx.x", "0"}, {"blockIdx.y", "0"}, {"blockIdx.z", "0"},
    {"get_local_id(0)", "x"}, {"get_local_id(1)", "y"}, {"get_local_id(2)", "z"},
    {"get_global_id(0)", "x"}, {"get_global_id(1)", "y"}, {"get_global_id(2)", "z"},
    {"get_local_size(0)", "dx"}, {"get_local_size(1)", "dy"}, {"get_local_size(2)", "dz"},
    {"get_group_id(0)", "0"}, {"get_group_id(1)", "0"}, {"get_group_id(2)", "0"},
    {"get_local_linear_id()", "(x + dx * (y + dy * z))"},
    {"gl_LocalInvocationID.x", "x"}, {"gl_LocalInvocationID.y", "y"}, {"gl_LocalInvocationID.z", "z"},
    {"gl_GlobalInvocationID.x", "x"}, {"gl_GlobalInvocationID.y", "y"}, {"gl_GlobalInvocationID.z", "z"},
    {"gl_LocalInvocationIndex", "(x + dx * (y + dy * z))"},
    {"gl_WorkGroupSize.x", "dx"}, {"gl_WorkGroupSize.y", "dy"}, {"gl_WorkGroupSize.z", "dz"},
    {"gl_WorkGroupID.x", "0"}, {"gl_WorkGroupID.y", "0"}, {"gl_WorkGroupID.z", "0"},
};
constexpr std::string_view kOwnNames[] = {"x", "y", "z", "dx", "dy", "dz"};
constexpr std::string_view kCasts[] = {"(int)", "(uint)", "(unsigned)", "(unsigned int)", "(long)", "(size_t)", "(int32_t)", "(uint32_t)", "(int64_t)", "(uint64_t)", "(ptrdiff_t)", "static_cast<int>", "static_cast<unsigned>", "static_cast<unsigned int>", "static_cast<size_t>", "static_cast<long>", "static_cast<uint32_t>", "static_cast<int64_t>"};
constexpr std::string_view kCastCalls[] = {"int", "uint", "unsigned", "size_t", "uint32_t", "int32_t", "ulong", "long"};

std::string plain_index(std::string s) {
    for (const std::string_view c : kCasts) replace_all(&s, c, "", false);
    for (const std::string_view c : kCastCalls) replace_all(&s, std::string(c) + "(", "(", true);
    for (const Alias& a : kAliases) replace_all(&s, a.written, a.name, false);
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        const bool arrow = s.compare(i, 2, "->") == 0;
        // (A member of something: a name of its own. 1.5 keeps its point.)
        if ((arrow || s[i] == '.') && i && name_char(s[i - 1]) && i + (arrow ? 2u : 1u) < s.size() && name_start(s[i + (arrow ? 2 : 1)])) {
            out += '_';
            i += arrow ? 1 : 0;
        } else if (s[i] == '\n' || s[i] == '\t' || s[i] == '\r') {
            out += ' ';
        } else {
            out += s[i];
        }
    }
    return std::string(str_trim(out));
}

// The names in an expression, but for the functions called and a number's letters.
std::vector<std::string> names_in(std::string_view s) {
    std::vector<std::string> out;
    for (size_t i = 0; i < s.size();) {
        if (!name_char(s[i])) {
            ++i;
            continue;
        }
        size_t e = i;
        while (e < s.size() && name_char(s[e])) ++e;
        const std::string_view w = s.substr(i, e - i);
        const size_t next = s.find_first_not_of(' ', e);
        if (name_start(w[0]) && (next == std::string_view::npos || s[next] != '(') && std::ranges::find(out, w) == out.end()) out.emplace_back(w);
        i = e;
    }
    return out;
}
bool own_name(std::string_view n) { return std::ranges::find(kOwnNames, n) != std::end(kOwnNames); }

// Where the bracket opened at `at` closes (npos: nowhere).
size_t closes(std::string_view s, size_t at) {
    int depth = 0;
    for (size_t i = at; i < s.size(); ++i) {
        if (s[i] == '(' || s[i] == '[' || s[i] == '{') ++depth;
        else if ((s[i] == ')' || s[i] == ']' || s[i] == '}') && --depth == 0) return i;
    }
    return std::string_view::npos;
}

std::string_view op_word(BankOp op) {
    switch (op) {
        case BankOp::kRead: return "read";
        case BankOp::kWrite: return "write";
        case BankOp::kAtomic: return "atomic";
        case BankOp::kSwap: return "swap";
    }
    return "read";
}

std::string counted(u64 n, const char* one, const char* many) {
    std::string s = std::to_string(n);
    for (size_t at = s.size(); at > 3; at -= 3) s.insert(at - 3, ",");
    return s + " " + (n == 1 ? one : many);
}

// ---------------------------------------------------------------- the cost

// Every lane's element, by its number in the block.
bool elements(const AccessAsk& q, std::string_view index, std::vector<i64>* out, std::string* why) {
    const u64 n = static_cast<u64>(q.block[0]) * q.block[1] * q.block[2];
    CalcScope scope;
    const auto whole = [](u64 v) { return CalcValue{false, static_cast<i64>(v), 0}; };
    scope.names = {{"x", {}}, {"y", {}}, {"z", {}}, {"dx", whole(q.block[0])}, {"dy", whole(q.block[1])}, {"dz", whole(q.block[2])}};
    for (const auto& [name, v] : q.names) scope.names.emplace_back(name, CalcValue{false, v, 0});
    out->clear();
    out->reserve(n);
    for (u64 i = 0; i < n; ++i) {
        scope.names[0].second = whole(i % q.block[0]);
        scope.names[1].second = whole(i / q.block[0] % q.block[1]);
        scope.names[2].second = whole(i / q.block[0] / q.block[1]);
        CalcValue v;
        if (!calc_eval(index, &v, why, &scope)) return false;
        if (v.is_float) return *why = "the index is not a whole number", false;
        out->push_back(v.i);
    }
    return true;
}

void shared_cost(const GpuBanks& g, const std::vector<i64>& at, const AccessAsk& q, u32 lanes, BankCost* c) {
    const bool own_turn = q.op == BankOp::kAtomic || q.op == BankOp::kSwap;  // (one lane at a time, one address or not)
    const u8 ops = bits_of(g, q);
    std::vector<std::set<std::pair<i64, u32>>> held;
    for (u32 w = 0; w < c->warps; ++w) {
        const auto byte_of = [&](u64 i) { return static_cast<i64>(q.base) + at[i] * static_cast<i64>(c->bytes); };
        // (Its least aligned address, in a power of two up to 16.)
        u64 align = 16;
        for (u64 i = static_cast<u64>(w) * lanes; i < std::min<u64>(at.size(), static_cast<u64>(w + 1) * lanes); ++i)
            while (static_cast<u64>(byte_of(i)) % align) align /= 2;
        const BankRule& rule = *rule_of(g, c->bytes, ops, align);
        const u32 banks = static_cast<u32>(rule.banks);
        const u32 words = rule.by_word ? (c->bytes + 3) / 4 : 1;
        if (w == 0) c->each = static_cast<u32>(rule.passes.size()) * words;
        held.resize(banks);
        u32 conflicts = 0;
        std::vector<u32> wanted(banks);
        for (const LaneSet& pass : rule.passes)
            for (u32 word = 0; word < words; ++word) {
                for (auto& b : held) b.clear();
                size_t most = 0;
                for (const auto& [from, to] : pass)
                    for (u32 l = static_cast<u32>(from); l < static_cast<u32>(to); ++l) {
                        const u64 i = static_cast<u64>(w) * lanes + l;
                        if (l >= lanes || i >= at.size()) continue;
                        const i64 byte = byte_of(i) + 4 * static_cast<i64>(word), last = rule.by_word ? byte : byte + c->bytes - 1;
                        const auto word_at = [](i64 b) { return b >= 0 ? b / 4 : -((3 - b) / 4); };
                        for (i64 d = word_at(byte); d <= word_at(last); ++d) {
                            const size_t bank = static_cast<size_t>(((d % banks) + banks) % banks);
                            held[bank].emplace(d, own_turn ? l : 0);
                            most = std::max(most, held[bank].size());
                            ++wanted[bank];
                        }
                    }
                if (!most) continue;
                c->passes += most, ++c->least;
                conflicts += static_cast<u32>(most - 1);
            }
        if (w == 0 || conflicts > c->worst) c->worst = conflicts, c->in_bank = std::move(wanted);
    }
    c->conflicts = c->passes - c->least;
}

void global_cost(const GpuBanks& g, const std::vector<i64>& at, const AccessAsk& q, u32 lanes, BankCost* c) {
    for (u32 w = 0; w < c->warps; ++w) {
        std::set<i64> lines, sectors;
        u64 bytes = 0;
        for (u64 i = static_cast<u64>(w) * lanes; i < std::min<u64>(at.size(), static_cast<u64>(w + 1) * lanes); ++i) {
            const i64 first = static_cast<i64>(q.base) + at[i] * static_cast<i64>(c->bytes), last = first + c->bytes - 1;
            const auto part = [](i64 b, i64 of) { return b >= 0 ? b / of : -((of - 1 - b) / of); };
            for (i64 l = part(first, g.line); l <= part(last, g.line); ++l) lines.insert(l);
            for (i64 s = part(first, g.sector); s <= part(last, g.sector); ++s) sectors.insert(s);
            bytes += c->bytes;
        }
        const auto need = [&](u64 of) { return (bytes + of - 1) / of; };
        c->used += lines.size(), c->needed += std::min<u64>(lines.size(), need(static_cast<u64>(g.line)));
        c->sectors += sectors.size(), c->sectors_needed += std::min<u64>(sectors.size(), need(static_cast<u64>(g.sector)));
    }
}

BankCost cost_of(const AccessAsk& q, std::string_view index) {
    BankCost c;
    const GpuBanks* const g = gpu_banks_of(q.gpu);
    if (!g) return c.why = "no GPU called \"" + q.gpu + "\" is known", c;
    c.bytes = bytes_of(q.type);
    if (!c.bytes) return c.why = "how large a " + q.type + " is is not known: write its bytes in its place", c;
    if (static_cast<u64>(q.block[0]) * q.block[1] * q.block[2] > kMostLanes) return c.why = "a block of at most " + std::to_string(kMostLanes) + " threads is worked out", c;
    if (q.shared && g->rules.empty()) return c.why = std::string("how ") + g->title + "'s " + g->shared_is + " serves its lanes is not published", c;
    // (By any alignment: what the addresses allow is seen once they are known.)
    const BankRule* const rule = q.shared ? rule_of(*g, c.bytes, bits_of(*g, q), 1) : nullptr;
    if (rule && rule->passes.empty()) return c.why = std::string("how many passes ") + g->title + "'s " + g->shared_is + " takes for atomics on 16-bit floats is not worked out: it does not go by banks", c;
    if (q.shared && !rule)
        return c.why = q.op == BankOp::kAtomic || q.op == BankOp::kSwap ? std::string("how ") + g->title + "'s " + g->shared_is + " serves atomics of " + std::to_string(c.bytes) + " bytes is not published"
                                                                        : "an access of " + std::to_string(c.bytes) + " bytes a lane is made of several: work out one of them",
               c;
    std::vector<i64> at;
    if (!elements(q, index, &at, &c.why)) return c;
    c.lanes = static_cast<u32>(g->lanes);
    c.warps = static_cast<u32>((at.size() + c.lanes - 1) / c.lanes);
    c.even = at.size() > 1;
    c.stride = at.size() > 1 ? at[1] - at[0] : 0;
    for (size_t i = 1; i < at.size() && c.even; ++i)
        if (i % c.lanes) c.even = at[i] - at[i - 1] == c.stride;
    if (rule) shared_cost(*g, at, q, c.lanes, &c);
    else global_cost(*g, at, q, c.lanes, &c);
    at.resize(std::min<size_t>(at.size(), c.lanes));
    c.first = std::move(at);
    return c;
}

}  // namespace

const std::vector<GpuBanks>& gpu_banks() {
    static const std::vector<GpuBanks> kAll{
        {"nvidia", "NVIDIA", "cuda sm_ ga ad gh gb", "warp", "shared memory", 32, 128, 32, "NVIDIA's answers on its forum, checked there with Nsight Compute", plain_rules(32, 32, kBoth)},
        {"cdna3", "AMD CDNA 1 to 3", "amd hip cdna1 cdna2 mi1 mi2 mi3", "wavefront", "LDS", 64, 128, 128, "measured on an MI210 by Omniprobe's authors, and on an MI300X by blit's", cdna_rules(false)},
        {"cdna4", "AMD CDNA 4", "mi35", "wavefront", "LDS", 64, 128, 128, "measured on an MI350X by Omniprobe's authors", cdna_rules(true)},
        {"cdna5", "AMD CDNA 5", "mi4", "wavefront", "LDS", 32, 128, 128, "timed on a gfx1250 by AMD (rocjitsu's LDS Banks Plugin); lanes whose atomics are on one address take 6 cycles each there, counted as a pass each here", cdna5_rules()},
        {"rdna", "AMD RDNA", "", "wavefront", "LDS", 32, 128, 128, "AMD's RDNA Architecture slides; how accesses over 4 bytes are served is assumed", plain_rules(32, 32, kBoth)},
        {"intel", "Intel", "xe sycl dg2 pvc bmg", "sub-group", "SLM", 16, 64, 64, "Intel's oneAPI GPU optimization guide, for a sub-group of 16; how accesses over 4 bytes are served is assumed", plain_rules(16, 16, kBoth)},
        {"gcn", "AMD GCN", "vega mi25 mi50 mi6 mi8", "wavefront", "LDS", 64, 64, 64, "the banks as LLVM's AMDGPU backend has them; how accesses over 4 bytes are served is assumed", plain_rules(64, 32, kBoth)},
        {"gcn16", "AMD GCN with half the LDS banks", "", "wavefront", "LDS", 64, 64, 64, "the banks as LLVM's AMDGPU backend has them; how accesses over 4 bytes are served is assumed", plain_rules(64, 16, kBoth)},
        {"gfx12.5", "AMD GFX12.5", "", "wavefront", "LDS", 32, 128, 128, "LLVM's AMDGPU backend, for the cache line", {}},
    };
    return kAll;
}

const GpuBanks* gpu_banks_of(std::string_view name) {
    const std::string low = str_lower(name);
    const GpuBanks* best = nullptr;
    size_t longest = 0;
    const GpuArch* const arch = gpu_arch(low);
    for (const GpuBanks& g : gpu_banks()) {
        if (low == g.name || (arch && std::string_view(arch->banks) == g.name)) return &g;
        for (const std::string_view a : str_split(g.also, ' '))
            if (!a.empty() && low.starts_with(a) && a.size() > longest) best = &g, longest = a.size();
    }
    return best;
}

bool read_access_ask(std::string_view line, AccessAsk* out, std::string* why) {
    AccessAsk q;
    line = str_trim(line);
    const size_t open = line.find('['), shut = open == std::string_view::npos ? open : closes(line, open);
    if (shut == std::string_view::npos) return *why = "as: nvidia shared float[x * 32] block=256", false;
    // Before the index: the GPU, the memory, the type.
    std::vector<std::string_view> words;
    for (const std::string_view w : str_split(str_trim(line.substr(0, open)), ' '))
        if (!w.empty()) words.push_back(w);
    if (words.size() < 3) return *why = "a GPU, shared or global, and a type come before the index: nvidia shared float[x * 32]", false;
    q.gpu = words[0];
    if (!gpu_banks_of(q.gpu)) {
        if (const GpuArch* const a = gpu_arch(str_lower(q.gpu))) return *why = std::string("how ") + a->name + " serves its lanes' memory accesses is not published", false;
        std::string all;
        for (const GpuBanks& g : gpu_banks()) all += (all.empty() ? "" : ", ") + std::string(g.name);
        return *why = "no GPU called \"" + q.gpu + "\" is known: " + all + ", or an architecture's name (gfx942)", false;
    }
    if (words[1] == "shared" || words[1] == "local" || words[1] == "lds" || words[1] == "slm" || words[1] == "threadgroup") q.shared = true;
    else if (words[1] == "global" || words[1] == "device") q.shared = false;
    else return *why = "\"" + std::string(words[1]) + "\" is neither shared nor global memory", false;
    q.type = std::string(str_trim(line.substr(static_cast<size_t>(words[2].data() - line.data()), open - static_cast<size_t>(words[2].data() - line.data()))));
    if (!bytes_of(q.type)) return *why = "how large a " + q.type + " is is not known: write its bytes in its place (12[...])", false;
    q.index = plain_index(std::string(line.substr(open + 1, shut - open - 1)));
    if (q.index.empty()) return *why = "the index is missing", false;
    if (q.index.find('[') != std::string::npos) return *why = "an index that is itself read from memory is not known before the program runs", false;
    // After it: NAME=value, and what the access does.
    for (const std::string_view w : str_split(line.substr(shut + 1), ' ')) {
        if (w.empty()) continue;
        bool op = false;
        for (const BankOp o : {BankOp::kRead, BankOp::kWrite, BankOp::kAtomic, BankOp::kSwap})
            if (w == op_word(o)) q.op = o, op = true;
        if (op) continue;
        const size_t eq = w.find('=');
        if (eq == std::string_view::npos || !eq) return *why = "\"" + std::string(w) + "\" is not read, write, atomic, swap or a name's value (N=1024)", false;
        const std::string name(w.substr(0, eq)), value(w.substr(eq + 1));
        if (value.empty() || value == "?") return *why = "give " + name + " a value: the code at the cursor does not say it", false;
        if (name == "block") {
            q.block[1] = q.block[2] = 1;
            size_t k = 0;
            for (const std::string_view p : str_split(value, ',')) {
                CalcValue v;
                if (k == 3 || !calc_eval(p, &v, why) || v.is_float || v.i < 1 || v.i > kMostLanes) return *why = "block= takes one to three sizes: block=16,16", false;
                q.block[k++] = static_cast<u32>(v.i);
            }
            continue;
        }
        CalcValue v;
        if (!calc_eval(value, &v, why)) return *why = name + ": " + *why, false;
        if (v.is_float) return *why = name + " is not a whole number", false;
        if (name == "base") {
            if (v.i < 0) return *why = "base= is the array's first byte: 0 or more", false;
            q.base = static_cast<u64>(v.i);
        } else {
            q.names.emplace_back(name, v.i);
        }
    }
    for (const std::string& n : names_in(q.index))
        if (!own_name(n) && std::ranges::find(q.names, n, &std::pair<std::string, i64>::first) == q.names.end()) return *why = "give " + n + " a value too: " + n + "=1024 (the thread's place in its block is x, y and z)", false;
    *out = std::move(q);
    return true;
}

std::string access_ask_text(const AccessAsk& q) {
    std::string s = q.gpu + (q.shared ? " shared " : " global ") + q.type + "[" + q.index + "] block=" + std::to_string(q.block[0]);
    if (q.block[1] > 1 || q.block[2] > 1) s += "," + std::to_string(q.block[1]);
    if (q.block[2] > 1) s += "," + std::to_string(q.block[2]);
    if (q.base) s += " base=" + std::to_string(q.base);
    s += " " + std::string(op_word(q.op));
    for (const auto& [n, v] : q.names) s += " " + n + "=" + std::to_string(v);
    return s;
}

// ---------------------------------------------------------------- from the code

namespace {

// Comments and strings blanked, every byte still where it was.
std::string code_only(std::string_view text) {
    std::string s(text);
    for (size_t i = 0; i < s.size(); ++i) {
        size_t e = i;
        if (s.compare(i, 2, "//") == 0) e = std::min(s.find('\n', i), s.size());
        else if (s.compare(i, 2, "/*") == 0) e = s.find("*/", i + 2), e = e == std::string::npos ? s.size() : e + 2;
        else if (s[i] == '"') {
            for (e = i + 1; e < s.size() && s[e] != '"' && s[e] != '\n'; ++e) e += s[e] == '\\';
            e = std::min(e + 1, s.size());
        }
        for (size_t k = i; k < e; ++k)
            if (s[k] != '\n') s[k] = ' ';
        if (e > i) i = e - 1;
    }
    return s;
}

// Whether what is declared at `from` can still be seen at `to`: no block that holds it has ended.
bool in_sight(std::string_view s, size_t from, size_t to) {
    int depth = 0, brackets = 0;
    for (size_t i = from; i < to; ++i) {
        if (s[i] == '{') ++depth;
        else if (s[i] == '}' && --depth < 0) return false;
        // (A parameter's, or a for's: seen in the block that follows it, no further.)
        else if (s[i] == '(') ++brackets;
        else if (s[i] == ')' && --brackets == -1) {
            const size_t body = s.find_first_of("{;", i);
            if (body == std::string_view::npos || body >= to || s[body] == ';') return body >= to || body == std::string_view::npos;
            const size_t end = closes(s, body);
            return end == std::string_view::npos || end >= to;
        }
    }
    return true;
}

struct Declared {
    size_t at = 0;                  // its name's
    bool shared = false;
    std::string type;
    std::vector<std::string> dims;  // ("tile[32][16]": 32, 16)
};

constexpr std::string_view kSharedWords[] = {"__shared__", "__local", "local", "shared", "groupshared", "threadgroup", "local_accessor"};
constexpr std::string_view kNotTypes[] = {"const", "constexpr", "static", "volatile", "restrict", "__restrict__", "__restrict", "__global", "global", "device", "constant", "__constant", "inline", "extern", "thread", "mutable", "readonly", "writeonly", "coherent", "in", "out", "inout", "sycl"};
constexpr std::string_view kNoDeclaration[] = {"return", "else", "case", "goto", "delete", "throw", "new", "typedef", "using"};

template <size_t N>
bool among(const std::string_view (&all)[N], std::string_view w) { return std::ranges::find(all, w) != std::end(all); }

// A name's declaration as it is before `limit`, the nearest one above.
std::optional<Declared> declared(std::string_view s, std::string_view name, size_t limit) {
    std::optional<Declared> best;
    for (size_t at = find_whole(s, name); at != std::string_view::npos && at < limit; at = find_whole(s, name, at + 1)) {
        // The words before it, back to where its declaration starts.
        size_t from = at;
        int angle = 0;
        for (; from > 0; --from) {
            const char c = s[from - 1];
            if (c == '>') ++angle;
            else if (c == '<') --angle;
            else if (c == ';' || c == '{' || c == '}' || c == '(' || c == ')' || c == '#' || c == ':' || (c == ',' && angle <= 0)) {
                if (c != ':' || from < 2 || s[from - 2] != ':') break;
                --from;  // (sycl::local_accessor)
            }
        }
        std::string_view before = str_trim(s.substr(from, at - from));
        if (before.empty() && from && s[from - 1] == ',') {
            // ("int row = a, col = b": the type is the first one's.)
            size_t b = from - 1;
            for (int depth = 0; b > 0; --b) {
                const char c = s[b - 1];
                if (c == ')' || c == ']') ++depth;
                else if ((c == '(' || c == '[') && --depth < 0) break;
                else if (c == ';' || c == '{' || c == '}') break;
            }
            before = str_trim(s.substr(b, s.find_first_of("=,[", b) - b));
            while (!before.empty() && name_char(before.back())) before.remove_suffix(1);
            before = str_trim(before);
        }
        if (before.empty() || before.find_first_of("=+-/%.[]!?|^") != std::string_view::npos) continue;
        std::vector<std::string_view> words;
        for (size_t i = 0; i < before.size();) {
            if (!name_char(before[i])) {
                ++i;
                continue;
            }
            size_t e = i;
            while (e < before.size() && name_char(before[e])) ++e;
            words.push_back(before.substr(i, e - i));
            i = e;
        }
        if (words.empty() || std::ranges::any_of(words, [](std::string_view w) { return among(kNoDeclaration, w); })) continue;
        const size_t after = s.find_first_not_of(" \t\r\n", at + name.size());
        const char next = after == std::string_view::npos ? ';' : s[after];
        const bool pointer = before.find_first_of("*&") != std::string_view::npos;
        // (a * b[i] declares nothing.)
        if (pointer ? !(next == ',' || next == ')' || next == ';' || next == '=' || s.substr(after, 2) == "[[" || next == ':') : next != '[' && next != ',' && next != ')' && next != ';' && next != '=' && next != '(' && next != ':') continue;
        if (!in_sight(s, at, limit)) continue;
        Declared d;
        d.at = at;
        for (const std::string_view w : words) d.shared |= among(kSharedWords, w);
        if (const size_t lt = before.find('<'); lt != std::string_view::npos) {
            d.type = std::string(str_trim(before.substr(lt + 1, before.find_first_of(",>", lt) - lt - 1)));  // (accessor<float, 1>)
        } else {
            for (const std::string_view w : words)
                if (!among(kSharedWords, w) && !among(kNotTypes, w) && !(w == "unsigned" && words.back() != w)) d.type = std::string(w);
        }
        for (size_t b = after; b < s.size() && s[b] == '[' && s.substr(b, 2) != "[[";) {
            const size_t e = closes(s, b);
            if (e == std::string_view::npos) break;
            d.dims.emplace_back(str_trim(s.substr(b + 1, e - b - 1)));
            b = s.find_first_not_of(' ', e + 1);
            if (b == std::string_view::npos) break;
        }
        best = std::move(d);
    }
    return best;
}

// Where a name gets its value: the expression, and whether it is only its
// first (a loop's counter, or a name changed later).
struct Value {
    std::string text;
    bool first_only = false;
};
std::optional<Value> value_of(std::string_view s, const std::string& name, size_t limit) {
    // A macro, wherever it is above.
    for (size_t at = s.rfind("#define", limit); at != std::string_view::npos; at = at ? s.rfind("#define", at - 1) : std::string_view::npos) {
        const size_t n = s.find_first_not_of(" \t", at + 7);
        if (n != std::string_view::npos && s.substr(n).starts_with(name) && n + name.size() < s.size() && (s[n + name.size()] == ' ' || s[n + name.size()] == '\t'))
            return Value{std::string(str_trim(s.substr(n + name.size(), std::min(s.find('\n', n), s.size()) - n - name.size()))), false};
    }
    const std::optional<Declared> d = declared(s, name, limit);
    if (!d) return {};
    const size_t eq = s.find_first_not_of(" \t\r\n", d->at + name.size());
    if (eq == std::string_view::npos || s[eq] != '=') return {};
    size_t end = eq + 1;
    for (int depth = 0; end < s.size() && !(depth == 0 && (s[end] == ';' || s[end] == ',' || s[end] == ')')); ++end) {
        if (s[end] == '(' || s[end] == '[' || s[end] == '{') ++depth;
        else if (s[end] == ')' || s[end] == ']' || s[end] == '}') --depth;
    }
    Value v{std::string(str_trim(s.substr(eq + 1, end - eq - 1))), false};
    for (size_t at = find_whole(s, name, end); at != std::string_view::npos && at < limit; at = find_whole(s, name, at + 1)) {
        const std::string_view rest = str_trim_left(s.substr(at + name.size(), 8));
        const std::string_view back = str_trim_right(s.substr(0, at));
        const bool set = rest.starts_with("++") || rest.starts_with("--") || back.ends_with("++") || back.ends_with("--") || (rest.starts_with("=") && !rest.starts_with("==")) ||
                         (rest.size() > 1 && rest[1] == '=' && std::string_view("+-*/%&|^").find(rest[0]) != std::string_view::npos) || rest.starts_with("<<=") || rest.starts_with(">>=");
        if (set) v.first_only = true;
    }
    return v;
}

// Metal's and HLSL's threads are parameters the shader names itself.
void own_threads(std::string_view s, std::string* index) {
    constexpr std::pair<std::string_view, bool> kSays[] = {{"thread_position_in_threadgroup", false}, {"thread_position_in_grid", false}, {"thread_index_in_threadgroup", true}, {"SV_GroupThreadID", false}, {"SV_DispatchThreadID", false}, {"SV_GroupIndex", true}};
    for (const auto& [word, one] : kSays)
        for (size_t at = s.find(word); at != std::string_view::npos; at = s.find(word, at + 1)) {
            const size_t e = s.find_last_not_of(" [:\t\r\n", at ? at - 1 : 0);
            if (e == std::string_view::npos || !name_char(s[e])) continue;
            size_t b = e;
            while (b && name_char(s[b - 1])) --b;
            const std::string name(s.substr(b, e - b + 1));
            if (one) {
                replace_all(index, name, "(x + dx * (y + dy * z))", true);
                continue;
            }
            for (const char* const c : {"x", "y", "z"}) replace_all(index, name + "." + c, c, true);
            replace_all(index, name, "x", true);
        }
}

// SYCL's last dimension is the one that runs fastest.
void own_items(std::string_view s, std::string* index) {
    const size_t at = s.find("nd_item<");
    if (at == std::string_view::npos) return;
    const int dims = at + 8 < s.size() ? s[at + 8] - '0' : 1;
    for (int d = 0; d < dims && dims <= 3; ++d) {
        const char* const axis = dims - 1 - d == 0 ? "x" : dims - 1 - d == 1 ? "y" : "z";
        for (const auto& [call, of] : {std::pair{"get_local_id(", ""}, {"get_global_id(", ""}, {"get_local_range(", "d"}}) {
            const std::string text = call + std::to_string(d) + ")";
            for (size_t i = 0; (i = index->find(text, i)) != std::string::npos;) {
                size_t b = i;
                while (b && (name_char((*index)[b - 1]) || (*index)[b - 1] == '.')) --b;
                index->replace(b, i + text.size() - b, std::string(of) + axis);
                i = b;
            }
        }
    }
}

// The block a kernel says it has: HLSL's numthreads, GLSL's layout, OpenCL's reqd_work_group_size.
void block_of(std::string_view s, size_t limit, AccessAsk* q) {
    for (const std::string_view w : {std::string_view("numthreads("), std::string_view("reqd_work_group_size(")}) {
        const size_t at = s.rfind(w, limit);
        if (at == std::string_view::npos) continue;
        size_t k = 0;
        for (const std::string_view p : str_split(s.substr(at + w.size(), closes(s, at + w.size() - 1) - at - w.size()), ','))
            if (const int n = std::atoi(std::string(str_trim(p)).c_str()); k < 3 && n > 0) q->block[k++] = static_cast<u32>(n);
        while (k && k < 3) q->block[k++] = 1;
    }
    const char* const axes[] = {"local_size_x", "local_size_y", "local_size_z"};
    if (s.find(axes[0]) == std::string_view::npos) return;
    for (size_t k = 0; k < 3; ++k) {
        const size_t at = s.find(axes[k]), eq = at == std::string_view::npos ? at : s.find('=', at);
        const int n = eq == std::string_view::npos ? 1 : std::atoi(std::string(str_trim(s.substr(eq + 1, 12))).c_str());
        q->block[k] = static_cast<u32>(std::max(1, n));
    }
}

}  // namespace

std::string access_at(std::string_view text, size_t at, std::string_view gpu) {
    const std::string s = code_only(text);
    at = std::min(at, s.size());
    const size_t line = at ? s.rfind('\n', at - 1) + 1 : 0, end = std::min(s.find('\n', at), s.size());
    // The subscripts that start on the line: the innermost that holds the cursor, else the first.
    size_t name_at = std::string::npos, name_end = 0;
    std::vector<std::pair<size_t, size_t>> subs;
    for (size_t i = line; i < end; ++i) {
        if (!name_start(s[i]) || (i && name_char(s[i - 1]))) continue;
        size_t e = i;
        while (e < s.size() && name_char(s[e])) ++e;
        std::vector<std::pair<size_t, size_t>> these;
        for (size_t b = e; b < s.size() && s[b] == '[' && s.compare(b, 2, "[[") != 0;) {
            const size_t c = closes(s, b);
            if (c == std::string::npos) break;
            these.emplace_back(b + 1, c);
            b = c + 1;
        }
        if (these.empty()) continue;
        const bool holds = at >= i && at <= these.back().second;
        if (name_at == std::string::npos || holds) {
            // (A declaration's own brackets are its size, not an access.)
            if (const std::optional<Declared> d = declared(s, s.substr(i, e - i), i + 1); d && d->at == i) continue;
            name_at = i, name_end = e, subs = these;
        }
    }
    if (name_at == std::string::npos) return {};

    AccessAsk q;
    q.gpu = gpu;
    const std::string name = s.substr(name_at, name_end - name_at);
    const std::optional<Declared> d = declared(s, name, name_at);
    q.shared = d && d->shared;
    if (d && !d->type.empty()) q.type = d->type;
    q.index = s.substr(subs[0].first, subs[0].second - subs[0].first);
    for (size_t k = 1; k < subs.size(); ++k) {
        const std::string size = d && k < d->dims.size() ? d->dims[k] : name + "_size" + std::to_string(k);
        q.index = "(" + q.index + ") * (" + size + ") + (" + s.substr(subs[k].first, subs[k].second - subs[k].first) + ")";
    }
    block_of(s, name_at, &q);
    // What is done with it.
    const size_t after = s.find_first_not_of(" \t\r\n", subs.back().second + 1);
    if (after != std::string::npos && s[after] == '=' && s.compare(after, 2, "==") != 0) q.op = BankOp::kWrite;
    if (const size_t amp = name_at ? s.find_last_not_of(" \t(&", name_at - 1) : std::string::npos; amp != std::string::npos && name_char(s[amp]) && s.find('(', amp) < name_at) {
        size_t b = amp;
        while (b && name_char(s[b - 1])) --b;
        const std::string call = str_lower(std::string_view(s).substr(b, amp - b + 1));
        if (call.find("atomic") != std::string::npos || call.find("interlocked") != std::string::npos)
            q.op = call.find("cas") != std::string::npos || call.find("cmp") != std::string::npos || call.find("comp") != std::string::npos ? BankOp::kSwap : BankOp::kAtomic;
    }

    // Its names, followed to where they are set.
    const auto settle = [&](std::string e) {
        own_items(s, &e);
        own_threads(s, &e);
        return plain_index(std::move(e));
    };
    // (A name of the program's own that is one of ours, or stands for its
    // first value only: kept apart by a mark until the end.)
    std::map<std::string, std::string> given;  // the name as it will be said: its value, or "?"
    std::string index = settle(q.index);
    std::set<std::string> done;
    for (int round = 0; round < 32; ++round) {
        // (x here is ours when it came from settle(), and the program's when
        // it was written so: the program's are looked for first.)
        std::string next;
        bool changed = false;
        for (size_t i = 0; i < index.size();) {
            if (!name_start(index[i])) {
                size_t e = i + 1;
                if (name_char(index[i]))
                    while (e < index.size() && name_char(index[e])) ++e;
                next.append(index, i, e - i);
                i = e;
                continue;
            }
            size_t e = i;
            while (e < index.size() && name_char(index[e])) ++e;
            const std::string w = index.substr(i, e - i);
            i = e;
            const size_t call = index.find_first_not_of(' ', e);
            if (own_name(w) || given.contains(w) || done.contains(w) || (call != std::string::npos && index[call] == '(')) {
                next += w;
                continue;
            }
            const std::optional<Value> v = value_of(s, w, name_at);
            if (v && !v->first_only && v->text.size() < 200) {
                next += "(" + settle(v->text) + ")";
                changed = true;
                continue;
            }
            CalcValue n;
            std::string ignore;
            given[w] = v && calc_eval(settle(v->text), &n, &ignore) && !n.is_float ? std::to_string(n.i) : "?";
            next += w;
        }
        index = std::move(next);
        if (!changed || index.size() > 2000) break;
    }
    // Brackets around one name or number say nothing.
    for (size_t i = index.size(); i-- > 0;) {
        if (index[i] != '(' || (i && name_char(index[i - 1]))) continue;
        size_t e = i + 1;
        while (e < index.size() && name_char(index[e])) ++e;
        if (e < index.size() && index[e] == ')' && e > i + 1) index.erase(e, 1), index.erase(i, 1);
    }
    while (index.size() > 1 && index[0] == '(' && closes(index, 0) == index.size() - 1) index = std::string(str_trim(index.substr(1, index.size() - 2)));
    q.index = index;
    std::string out = access_ask_text(q);
    for (const std::string& n : names_in(index))
        if (const auto g = given.find(n); g != given.end()) out += " " + n + "=" + g->second;
    return out;
}

// ---------------------------------------------------------------- in words

BankCost access_cost(const AccessAsk& q) { return cost_of(q, q.index); }

std::string access_text(const AccessAsk& q) {
    const BankCost c = access_cost(q);
    if (!c.why.empty()) return c.why;
    const GpuBanks& g = *gpu_banks_of(q.gpu);
    const std::string warp = g.lanes_are, warps = warp + "s";
    const bool rule = q.shared;
    const size_t banks = c.in_bank.size();
    std::string s = std::string(q.shared ? g.shared_is : "global memory") + kDot + q.type + "[" + q.index + "]" + kDot + std::string(op_word(q.op)) + kDot + g.title;
    s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    s += "\n\n";
    const std::string all = c.warps > 1 ? " in the block's " + counted(c.warps, warp.c_str(), warps.c_str()) : std::string();
    char buf[160];
    if (rule) {
        if (!c.conflicts) {
            s += "No bank conflicts: each " + warp + " of " + std::to_string(c.lanes) + " is served in " + counted(c.each, "pass", "passes") + ", the least there is.\n";
        } else {
            s += "Bank conflicts: " + counted(c.conflicts, "pass", "passes") + " more than the " + std::to_string(c.least) + " needed" + all + (c.warps > 1 ? ", " + std::to_string(c.worst) + " in " + (c.conflicts == static_cast<u64>(c.worst) * c.warps ? "each" : "the worst") : "") + ".\n";
        }
    } else if (c.used == c.needed) {
        s += "Coalesced: " + counted(c.used, "cache line", "cache lines") + " of " + std::to_string(g.line) + " bytes" + all + ", the least there is.\n";
    } else {
        std::snprintf(buf, sizeof buf, " (%.3g times)", static_cast<double>(c.used) / static_cast<double>(std::max<u64>(1, c.needed)));
        s += "Not coalesced: " + counted(c.used, "cache line", "cache lines") + " of " + std::to_string(g.line) + " bytes" + all + " where " + std::to_string(c.needed) + " would do" + buf;
        if (g.sector < g.line) s += "; " + std::to_string(c.sectors) + " sectors of " + std::to_string(g.sector) + " bytes where " + std::to_string(c.sectors_needed) + " would do";
        s += ".\n";
    }
    if (c.even && c.stride == 0) {
        s += "Stride: none, every lane of a " + warp + " has the same address" + (q.op == BankOp::kAtomic || q.op == BankOp::kSwap ? ", and an atomic takes them one at a time" : ", which is read once for all of them") + ".\n";
    } else if (c.even) {
        s += "Stride: each lane is " + counted(static_cast<u64>(c.stride < 0 ? -c.stride : c.stride), "element", "elements") + " (" + std::to_string(static_cast<u64>(c.stride < 0 ? -c.stride : c.stride) * c.bytes) + " bytes) " + (c.stride < 0 ? "before" : "after") + " the one before it.\n";
    } else {
        s += "Stride: not the same from lane to lane. The first " + warp + "'s elements: ";
        for (size_t i = 0; i < c.first.size() && i < 20; ++i) s += (i ? ", " : "") + std::to_string(c.first[i]);
        s += c.first.size() > 20 ? "\xE2\x80\xA6\n" : "\n";
    }
    if (rule) {
        const size_t busy = static_cast<size_t>(std::ranges::count_if(c.in_bank, [](u32 n) { return n > 0; }));
        s += "Banks: " + std::to_string(busy) + " of " + std::to_string(banks) + (c.conflicts ? " used by the worst " : " used by a ") + warp + ". Words wanted of each, from bank 0:\n\n ";
        for (size_t i = 0; i < c.in_bank.size(); ++i) {
            s += i % 16 == 8 ? "   " : " ";
            const std::string n = c.in_bank[i] ? std::to_string(c.in_bank[i]) : "\xC2\xB7";
            s += (c.in_bank[i] < 10 ? " " : "") + n;
            if (i % 16 == 15 && i + 1 < c.in_bank.size()) s += "\n ";
        }
        s += "\n";
    }

    // What would cost less: each worked out as the access itself is.
    std::vector<std::pair<std::string, BankCost>> better;
    const auto attempt = [&](const std::string& what, const std::string& index) {
        BankCost o = cost_of(q, index);
        if (o.why.empty() && (rule ? o.conflicts < c.conflicts : o.used < c.used)) better.emplace_back(what, std::move(o));
    };
    const std::string i = "(" + q.index + ")";
    if (rule) {
        const int every = std::max(1, static_cast<int>(banks * 4 / c.bytes));
        attempt("one element of padding after every " + std::to_string(every) + " (i + i / " + std::to_string(every) + ")", i + " + " + i + " / " + std::to_string(every));
    }
    if (c.even && (c.stride > 1 || c.stride < -1) && rule) {
        const i64 n = c.stride < 0 ? -c.stride : c.stride;
        attempt("a stride of " + std::to_string(n + 1) + ": rows one element longer", i + " / " + std::to_string(n) + " * " + std::to_string(n + 1) + " + " + i + " % " + std::to_string(n));
    }
    if (q.block[1] > 1) {
        std::string turned = q.index;
        replace_all(&turned, "x", "\x01", true), replace_all(&turned, "y", "x", true), replace_all(&turned, "\x01", "y", false);
        attempt("x and y the other way round: " + q.type + "[" + turned + "]", turned);
    }
    if (!rule && c.used > c.needed) attempt("the lanes' elements side by side: an array for each field, or the thread's own number as the last index", "x + dx * (y + dy * z)");
    if (!better.empty()) {
        s += "\nWhat would cost less:\n";
        for (const auto& [what, o] : better)
            s += "  " + what + ": " + (rule ? (o.conflicts ? counted(o.conflicts, "conflict", "conflicts") : std::string("no conflicts")) : counted(o.used, "cache line", "cache lines")) + "\n";
    }

    // The same access at other strides.
    s += "\n" + std::string(rule ? "Conflicts" : "Cache lines") + " a " + warp + " by stride, for " + std::to_string(c.bytes) + " bytes a lane:\n\n";
    AccessAsk o = q;
    o.block[0] = c.lanes, o.block[1] = o.block[2] = 1, o.base = 0, o.names.clear();
    std::string top = "  stride   ", under = rule ? "  conflicts" : "  lines    ";
    for (const int stride : {0, 1, 2, 3, 4, 7, 8, 16, 17, 31, 32, 33, 64}) {
        o.index = "x * " + std::to_string(stride);
        const BankCost t = access_cost(o);
        std::snprintf(buf, sizeof buf, "%5d", stride);
        top += buf;
        std::snprintf(buf, sizeof buf, "%5llu", static_cast<unsigned long long>(rule ? t.conflicts : t.used));
        under += buf;
    }
    s += top + "\n" + under + "\n\nHow this GPU serves lanes: " + g.known + ".\n";
    return s;
}

}  // namespace blit
