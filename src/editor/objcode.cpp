// An object file's code as instructions that can be followed (objcode.hpp).
#include "objcode.hpp"

#include <algorithm>
#include <cstdlib>
#include <tuple>

#include "strutil.hpp"

namespace blit {

namespace {

// How a processor's instructions that go elsewhere are told, by their names
// as both objdumps write them. (A jump that is in none of these lists and
// names a place is one that may not be taken.)
struct Jumps {
    u16 machine;
    std::initializer_list<std::string_view> calls;
    std::initializer_list<std::string_view> goes;     // always taken
    std::initializer_list<std::string_view> leaves;   // no way on: a return, a trap
    std::initializer_list<std::string_view> names;    // name a place, but do not go there
    std::string_view pc = {};                         // the register that is where it is, where any instruction may write it
};
const Jumps kJumps[] = {
    {62, {"call", "callq"}, {"jmp", "jmpq"}, {"ret", "retq", "ud2", "hlt", "int3"}, {"lea", "leaq", "mov", "movq", "movl"}},
    {3, {"call", "calll"}, {"jmp", "jmpl"}, {"ret", "retl", "ud2", "hlt", "int3"}, {"lea", "leal", "mov", "movl"}},
    {183, {"bl", "blr", "blraa", "blrab", "blraaz", "blrabz"}, {"b", "br", "braa", "brab", "braaz", "brabz"}, {"ret", "retaa", "retab", "brk", "udf", "eret"}, {"adr", "adrp", "ldr", "ldrsw", "prfm"}},
    {40, {"bl", "blx", "bl.w", "blx.w"}, {"b", "b.n", "b.w", "bx", "tbb", "tbh"}, {"udf", "udf.w", "udf.n"}, {"adr", "adr.w", "ldr", "ldr.w", "ldr.n", "vldr"}, "pc"},
    {243, {"jal", "jalr", "call", "c.jal", "c.jalr"}, {"j", "jr", "tail", "c.j", "c.jr"}, {"ret", "ebreak", "unimp", "c.unimp", "c.ebreak", "mret", "sret"}, {"auipc", "la", "lla", "ld", "lw"}},
};
constexpr std::string_view kPrefixes[] = {"notrack", "bnd", "rep", "repz", "repnz", "lock", "data16", "cs", "ds"};

bool among(const std::initializer_list<std::string_view>& list, std::string_view w) { return std::ranges::find(list, w) != list.end(); }

// The word at the front, and the rest.
std::pair<std::string_view, std::string_view> first_word(std::string_view s) {
    s = str_trim(s);
    const size_t end = std::min(s.find_first_of(" \t"), s.size());
    return {s.substr(0, end), str_trim(s.substr(end))};
}

// A place an instruction names: its last operand, "40 <f+0x40>" or "0x40 <f>"
// (and not one an objdump only remarks on, "lea 0x0(%rip),%rax # 7 <f+0x7>").
u64 place_of(std::string_view operands) {
    const size_t open = operands.rfind(" <");
    if (open == std::string_view::npos) return CodeInsn::kNowhere;
    for (const std::string_view remark : {"# ", "@ ", "// ", "; "})
        if (operands.find(remark) < open) return CodeInsn::kNowhere;
    const size_t before = operands.find_last_of(" \t,", open - 1), from = before == std::string_view::npos ? 0 : before + 1;
    const std::string n(operands.substr(from, open - from));
    char* stop = nullptr;
    const u64 v = std::strtoull(n.c_str(), &stop, 16);
    return n.empty() || *stop ? CodeInsn::kNowhere : v;
}

// Whether an instruction of a processor any of whose may write it writes
// where it is ("pop {r4, pc}", "ldr pc, [r3]", "mov pc, lr").
bool writes(std::string_view reg, std::string_view name, std::string_view operands) {
    if (reg.empty() || name.starts_with("cmp") || name.starts_with("str") || name.starts_with("push") || name.starts_with("stm")) return false;
    if (const size_t brace = operands.find('{'); brace != std::string_view::npos) return operands.find(reg, brace) != std::string_view::npos;
    return operands.starts_with(reg) && operands.substr(reg.size()).starts_with(",");
}

constexpr auto kByPlace = [](const auto& x) { return std::tuple(x.section, x.at); };

}  // namespace

std::vector<BinRef> object_refs(const BinFile& f) {
    std::vector<BinRef> out = f.refs ? f.refs() : std::vector<BinRef>{};
    std::ranges::stable_sort(out, {}, kByPlace);
    return out;
}

std::span<const BinRef> refs_between(const std::vector<BinRef>& refs, u32 section, u64 from, u64 to) {
    const auto a = std::ranges::lower_bound(refs, std::tuple(section, from), {}, kByPlace), b = std::ranges::lower_bound(refs, std::tuple(section, to), {}, kByPlace);
    return a < b ? std::span<const BinRef>(a, b) : std::span<const BinRef>();
}

std::string refs_written(const BinFile& f, const std::vector<BinRef>& refs, u32 section) {
    const BinSection& s = f.sections[section];
    std::string b(s.bytes);
    for (const BinRef& r : refs_between(refs, section, s.addr, s.addr + b.size())) {
        if (r.how != BinRef::kSet && r.how != BinRef::kAdd && r.how != BinRef::kSub) continue;
        size_t p = static_cast<size_t>(r.at - s.addr), count = r.bytes;
        if (!count) {  // (a LEB128, kept as long as it is)
            while (p + count < b.size() && static_cast<u8>(b[p + count]) & 0x80) ++count;
            ++count;
        }
        if (count > b.size() - p) continue;
        const u32 each = r.bytes ? 8 : 7;
        u64 v = 0;
        for (size_t k = 0; k < count && k * each < 64; ++k) v |= u64{static_cast<u8>(static_cast<u8>(b[p + k]) & (r.bytes ? 0xff : 0x7f))} << (k * each);
        v = r.how == BinRef::kSet ? r.value : r.how == BinRef::kAdd ? v + r.value : v - r.value;
        for (size_t k = 0; k < count; ++k) {
            const u64 d = k * each < 64 ? v >> (k * each) : 0;
            b[p + k] = static_cast<char>(r.bytes ? d & 0xff : (d & 0x7f) | (k + 1 < count ? 0x80 : 0));
        }
    }
    return b;
}

std::string_view ref_name(const BinFile& f, const BinRef& r) {
    if (!r.name.empty() || r.target == ~0u) return r.name;
    std::string_view found;
    // (The defined ones are by address; an object's sections may all be at 0.)
    for (auto it = std::ranges::lower_bound(f.symbols, r.value, {}, [](const BinSymbol& s) { return s.needed ? ~0ull : s.addr; }); it != f.symbols.end() && !it->needed && it->addr == r.value; ++it)
        if (it->section == r.target && (found.empty() || it->kind != BinSymbol::kLabel)) found = it->name;
    return found;
}

ObjectCode ObjectCode::read(const BinFile& f, std::string listing) {
    ObjectCode o;
    o.refs_ = object_refs(f);
    o.listing_ = std::make_shared<const std::string>(std::move(listing));
    const auto row = std::ranges::find(kJumps, f.code.machine, &Jumps::machine);
    o.known_ = row != std::end(kJumps);

    std::vector<bool> used(f.sections.size());
    u32 section = ~0u;
    for (std::string_view l : str_split(*o.listing_, '\n')) {
        while (l.ends_with('\r') || l.ends_with(' ')) l.remove_suffix(1);
        constexpr std::string_view kHead = "Disassembly of section ";
        if (l.starts_with(kHead)) {
            // (Sections of one name are listed in the file's order.)
            const std::string_view name = l.substr(kHead.size(), l.size() - kHead.size() - l.ends_with(':'));
            section = ~0u;
            for (u32 i = 0; i < f.sections.size() && section == ~0u; ++i)
                if (!used[i] && f.sections[i].name == name) section = i, used[i] = true;
            continue;
        }
        if (section == ~0u) continue;
        const std::string_view line = str_trim(l);
        const size_t colon = line.find(':');
        if (colon == 0 || colon == std::string_view::npos || line.substr(0, colon).find_first_not_of("0123456789abcdefABCDEF") != std::string_view::npos) continue;
        CodeInsn i;
        i.section = section, i.at = std::strtoull(std::string(line.substr(0, colon)).c_str(), nullptr, 16);
        i.text = str_trim(line.substr(colon + 1));
        if (i.text.empty() || i.at < f.sections[section].addr || i.at >= f.sections[section].addr + f.sections[section].size) continue;
        o.insns_.push_back(i);
    }
    std::ranges::stable_sort(o.insns_, {}, kByPlace);
    std::string_view named;  // (a function the instruction before named, for the call this one makes: RISC-V's in two)
    for (size_t n = 0; n < o.insns_.size(); ++n) {
        CodeInsn& i = o.insns_[n];
        const BinSection& s = f.sections[i.section];
        const u64 next = n + 1 < o.insns_.size() && o.insns_[n + 1].section == i.section ? o.insns_[n + 1].at : s.addr + s.size;
        i.size = static_cast<u32>(next - i.at);
        const std::string_view before = std::exchange(named, {});
        if (!o.known_) continue;
        auto [name, operands] = first_word(i.text);
        while (std::ranges::find(kPrefixes, name) != std::end(kPrefixes) && !operands.empty()) std::tie(name, operands) = first_word(operands);

        const std::span<const BinRef> refs = refs_between(o.refs_, i.section, i.at, next);
        std::string_view to;
        for (const BinRef& r : refs)
            if (r.how == BinRef::kNear || r.how == BinRef::kCode)
                if (const std::string_view called = ref_name(f, r); !called.empty()) to = called;
        i.call = among(row->calls, name);
        const bool goes = among(row->goes, name), leaves = among(row->leaves, name) || (!i.call && !goes && writes(row->pc, name, operands));
        i.ends = goes || leaves;
        // (A return written as a jump to where the call came from.)
        const bool back = goes && (operands == "lr" || operands == "ra");
        if (!i.call && !goes && !leaves && among(row->names, name)) {
            if (!to.empty()) named = to;
            continue;
        }
        u64 place = place_of(operands);
        if (i.call || place != CodeInsn::kNowhere || goes) {
            for (const BinRef& r : refs) {
                if (r.how != BinRef::kNear && r.how != BinRef::kCode) continue;
                if (r.target == ~0u || i.call) {
                    place = CodeInsn::kNowhere;
                    continue;
                }
                // (A distance is from the instruction's end, or its start; one written in the
                // instruction itself is in the place it already names.)
                i.to_section = r.target;
                place = r.inside ? r.value + (place == CodeInsn::kNowhere ? 0 : place - i.at) : r.how == BinRef::kNear ? r.value + (next - r.at) : r.value;
            }
            if (i.call) place = CodeInsn::kNowhere;
            if (place != CodeInsn::kNowhere) {
                i.to = place;
                if (i.to_section == ~0u) i.to_section = i.section;
            }
        }
        if (i.call || goes) i.callee = to.empty() ? before : to;
        i.indirect = goes && !back && i.to == CodeInsn::kNowhere && i.callee.empty();
    }
    return o;
}

std::span<const CodeInsn> ObjectCode::code(u32 section, u64 from, u64 to) const {
    const auto a = std::ranges::lower_bound(insns_, std::tuple(section, from), {}, kByPlace), b = std::ranges::lower_bound(insns_, std::tuple(section, to), {}, kByPlace);
    return a < b ? std::span<const CodeInsn>(a, b) : std::span<const CodeInsn>();
}

std::span<const BinRef> ObjectCode::refs(u32 section, u64 from, u64 to) const { return refs_between(refs_, section, from, to); }

std::vector<u64> ObjectCode::numbers(std::string_view text) {
    std::vector<u64> out;
    for (size_t i = 1; i < text.size(); ++i) {
        const auto digit = [&](size_t k) { return k < text.size() && text[k] >= '0' && text[k] <= '9'; };
        if (!digit(i) || !std::string_view("$#, \t").contains(text[i - 1])) continue;
        const std::string rest(text.substr(i, 24));
        char* stop = nullptr;
        const u64 v = std::strtoull(rest.c_str(), &stop, rest.starts_with("0x") ? 16 : 10);
        const size_t length = static_cast<size_t>(stop - rest.c_str());
        // ("40 <f>" is a place, "8(sp)" an offset.)
        if (length == rest.size() || std::string_view(", \t").contains(rest[length]) || !rest[length]) out.push_back(v);
        i += length;
    }
    return out;
}

}  // namespace blit
