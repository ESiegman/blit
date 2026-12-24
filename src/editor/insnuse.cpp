#include "insnuse.hpp"

#include <algorithm>
#include <map>

#include "addrsrc.hpp"
#include "elf.hpp"
#include "fsio.hpp"
#include "remote.hpp"

namespace blit {

namespace {

constexpr u64 kCode = 4, kLoaded = 2;     // SHF_EXECINSTR, SHF_ALLOC
constexpr u32 kSymbols = 2, kNoBytes = 8;  // SHT_SYMTAB, SHT_NOBITS

// Where a section's instructions start again (a function, a mapping
// symbol: $x, $t, $a), and where it has data in it ($d).
using Marks = std::map<u64, bool>;  // (true: data)

u64 number(std::string_view b, size_t at, u32 n, bool little) {
    u64 v = 0;
    if (at > b.size() || b.size() - at < n) return 0;
    for (u32 i = 0; i < n; ++i) v |= static_cast<u64>(static_cast<u8>(b[at + i])) << (8 * (little ? i : n - 1 - i));
    return v;
}

// Each section's marks, by its number.
std::map<u32, Marks> marks_of(const Elf& elf) {
    std::map<u32, Marks> out;
    for (const ElfSymbol& s : elf.symbols())
        if (s.type == 2) out[s.shndx].try_emplace(s.value, false);
    const std::vector<ElfSection>& sections = elf.sections();
    for (const ElfSection& t : sections) {
        if (t.type != kSymbols || t.link >= sections.size()) continue;
        const std::string_view all = elf.data(t), names = elf.data(sections[t.link]);
        const bool wide = elf.wide(), little = elf.little();
        const size_t each = wide ? 24 : 16;
        for (size_t at = 0; at + each <= all.size(); at += each) {
            const u64 name = number(all, at, 4, little);
            if (name + 2 > names.size() || names[name] != '$') continue;
            const char kind = names[name + 1], after = name + 2 < names.size() ? names[name + 2] : '\0';
            // ("$xrv32i2p1_m2p0": RISC-V's say which extensions too.)
            if (kind != 'd' && kind != 'x' && kind != 't' && kind != 'a') continue;
            if (after && after != '.' && kind != 'x') continue;
            out[static_cast<u32>(number(all, at + (wide ? 6 : 14), 2, little))][number(all, at + (wide ? 8 : 4), wide ? 8 : 4, little)] = kind == 'd';
        }
    }
    return out;
}

}  // namespace

InsnUses insn_uses(const InsnBook& book, const Elf& elf, const AddrSource* source) {
    InsnUses out;
    const u16 machine = elf.machine();
    const InsnSetRule* set = book.set_of(machine);
    if (!set) return out.why = "its processor (" + elf.machine_name() + ") is none that .blit/instructions.json or blit describes", out;
    const std::map<u32, Marks> marks = marks_of(elf);
    const std::vector<ElfSection>& sections = elf.sections();
    for (u32 n = 0; n < sections.size(); ++n) {
        const ElfSection& s = sections[n];
        if (!(s.flags & kCode) || !(s.flags & kLoaded) || s.type == kNoBytes) continue;
        const std::string_view code = elf.data(s);
        const auto of = marks.find(n);
        static const Marks kNone;
        const Marks& m = of == marks.end() ? kNone : of->second;
        bool data = false;
        for (u64 at = 0; at < code.size();) {
            const auto next = m.upper_bound(s.addr + at);
            if (const auto here = m.find(s.addr + at); here != m.end()) data = here->second;
            const u64 stop = std::min<u64>(code.size(), next == m.end() ? code.size() : next->first - s.addr);
            u64 word = 0;
            const CustomInsn* c = book.find(machine, elf.little(), code.substr(at, stop - at), &word);
            // (In data only a word alone: an assembler told ".4byte" marks it so.)
            if (c && data && stop - at != c->is.bits / 8) c = nullptr;
            if (data && !c) {
                at = stop;
                continue;
            }
            const u32 bits = c ? c->is.bits : set->read(code.substr(at, stop - at), 0, elf.little(), &word);
            if (!bits) {
                at = stop;
                continue;
            }
            ++out.count;
            if (c) {
                InsnUse u;
                u.insn = static_cast<u32>(c - book.insns().data()), u.addr = s.addr + at, u.word = word, u.section = n;
                if (elf.type() != 1) {
                    if (const ElfSymbol* f = elf.function_at(u.addr, &u.into)) u.function = demangled(f->name);
                    if (source)
                        for (const SourceFrame& f : source->lookup(u.addr)) {
                            if (f.path.empty() || !f.line) continue;
                            u.path = f.path, u.line = f.line;
                            // (Not in the header blit writes: where its function is called.)
                            if (book.header().empty() || !f.path.ends_with(book.header())) break;
                        }
                } else {
                    for (const ElfSymbol& f : elf.symbols())
                        if (f.shndx == n && f.type == 2 && f.value <= u.addr) u.function = demangled(f.name), u.into = u.addr - f.value;
                }
                out.uses.push_back(std::move(u));
            }
            at += bits / 8;
        }
    }
    if (!out.count && out.why.empty()) out.why = "there is no code in it";
    return out;
}

std::string_view insn_code_at(const Elf& elf, u64 addr) {
    for (const ElfSegment& s : elf.segments())
        if (s.type == 1 && addr >= s.vaddr && addr - s.vaddr < s.filesz && s.offset <= elf.bytes().size() && addr - s.vaddr <= elf.bytes().size() - s.offset)
            return elf.bytes().substr(s.offset, s.filesz).substr(addr - s.vaddr);  // (cut short in a file that ends in it)
    return {};
}

std::shared_ptr<const Elf> insn_program(const std::string& path, std::stop_token stop, std::string* why) {
    if (!is_remote(path)) return Elf::read_file(path, why);
    std::string bytes;
    return fs_read_whole(path, &bytes, why, 512u << 20, stop) ? Elf::read(std::move(bytes), why) : nullptr;
}

}  // namespace blit
