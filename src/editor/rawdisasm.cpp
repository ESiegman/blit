#include "rawdisasm.hpp"

#include <algorithm>

#include "elf.hpp"
#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u16 kArm = 40;
constexpr u32 kAttributes = 0x70000003;  // SHT_ARM_ATTRIBUTES, SHT_RISCV_ATTRIBUTES: a processor's own section type, the same number

// A machine's cross binutils, as distributions and vendors name them.
struct CrossTools {
    u16 machine;
    std::vector<std::string_view> objdumps;
};
const std::vector<CrossTools>& cross_tools() {
    static const std::vector<CrossTools> kTools = {
        {kArm, {"arm-none-eabi-objdump"}},
        {243, {"riscv64-unknown-elf-objdump", "riscv32-unknown-elf-objdump", "riscv-none-elf-objdump", "riscv32-esp-elf-objdump", "riscv64-elf-objdump"}},
        {94, {"xtensa-esp32-elf-objdump", "xtensa-esp32s3-elf-objdump", "xtensa-esp-elf-objdump"}},
        {189, {"mb-objdump", "microblaze-xilinx-elf-objdump", "microblazeel-xilinx-elf-objdump"}},
        {92, {"or1k-elf-objdump", "or1k-none-elf-objdump"}},
        {113, {"nios2-elf-objdump"}},
        {138, {"lm32-elf-objdump"}},
        {2, {"sparc-gaisler-elf-objdump", "sparc-elf-objdump"}},
        {8, {"mips-elf-objdump", "mipsel-elf-objdump"}},
        {20, {"powerpc-eabi-objdump", "powerpc-elf-objdump"}},
    };
    return kTools;
}

}  // namespace

std::vector<std::string> objdumps_for(u16 machine) {
    std::vector<std::string> out;
    for (const CrossTools& t : cross_tools())
        if (t.machine == machine) out.assign(t.objdumps.begin(), t.objdumps.end());
    out.emplace_back("llvm-objdump");
    out.emplace_back("objdump");
    return out;
}

const std::vector<CodeKind>& code_kinds() {
    static const std::vector<CodeKind> kKinds = {
        {"RISC-V 32-bit", 243, false, true, false, 1, {}, {}},  // (flags: compressed instructions)
        {"RISC-V 64-bit", 243, true, true, false, 1, {}, {}},
        {"Arm Cortex-M (Thumb)", kArm, false, true, true, 0x05000000, {}, {}},
        {"MicroBlaze", 189, false, true, false, 0, {}, {}},
        {"OpenRISC 1000", 92, false, false, false, 0, {}, {}},
        {"Nios II", 113, false, true, false, 0, {}, {}},
        {"LatticeMico32", 138, false, false, false, 0, {}, {}},
        {"SPARC (LEON)", 2, false, false, false, 0, {}, {}},
        {"MIPS, little-endian", 8, false, true, false, 0, {}, {}},
        {"MIPS, big-endian", 8, false, false, false, 0, {}, {}},
        {"PowerPC", 20, false, false, false, 0, {}, {}},
    };
    return kKinds;
}

CodeKind code_kind_of(const Elf& elf) {
    CodeKind k;
    k.machine = elf.machine();
    k.wide = elf.wide();
    k.little = elf.little();
    k.thumb = k.machine == kArm && elf.entry() & 1;
    k.name = elf.machine_name() + (k.wide ? " 64-bit" : " 32-bit");
    for (const CodeKind& known : code_kinds())  // (one core/elf.cpp has no name for)
        if (k.name.starts_with("machine ") && known.machine == k.machine) k.name = known.name;
    const std::string_view b = elf.bytes();
    const size_t at = k.wide ? 48 : 36;  // (e_flags)
    if (b.size() >= at + 4)
        for (size_t i = 0; i < 4; ++i) k.flags |= static_cast<u32>(static_cast<u8>(b[at + (k.little ? i : 3 - i)])) << (8 * i);
    for (const ElfSection& s : elf.sections())
        if (s.type == kAttributes && s.name.ends_with("attributes")) k.attributes_name = s.name, k.attributes = elf.data(s);
    return k;
}

std::string code_elf(const CodeKind& kind, const std::vector<std::pair<u64, std::string>>& runs) {
    std::string out;
    const auto put = [&](u64 v, int n) {
        for (int i = 0; i < n; ++i) out += static_cast<char>(v >> (8 * (kind.little ? i : n - 1 - i)) & 0xff);
    };
    const int word = kind.wide ? 8 : 4;
    const size_t header = kind.wide ? 64 : 52, section = kind.wide ? 64 : 40, symbol = kind.wide ? 24 : 16;
    struct Section {
        u32 name, type;
        u64 flags, addr, at, size;
        u32 link, info;
        u64 align, each;
    };
    std::vector<Section> sections{{0, 0, 0, 0, 0, 0, 0, 0, 0, 0}};
    std::string names(1, '\0'), strings("\0$t\0", 4);
    const auto named = [&](const std::string& n) {
        const u32 at = static_cast<u32>(names.size());
        names += n, names += '\0';
        return at;
    };
    out.assign(header, '\0');
    const auto pad = [&](size_t to) { out.resize((out.size() + to - 1) / to * to, '\0'); };
    const u32 text = named(".text");
    for (const auto& [addr, bytes] : runs) {
        pad(8);
        sections.push_back({text, 1, 6, addr, out.size(), bytes.size(), 0, 0, kind.thumb ? 2u : 4u, 0});
        out += bytes;
    }
    if (!kind.attributes.empty()) {
        pad(8);
        sections.push_back({named(kind.attributes_name), kAttributes, 0, 0, out.size(), kind.attributes.size(), 0, 0, 1, 0});
        out += kind.attributes;
    }
    if (kind.thumb) {  // (a $t at each run's start: Thumb code from here on)
        pad(8);
        const size_t at = out.size();
        out.append(symbol, '\0');
        for (size_t i = 0; i < runs.size(); ++i) {
            put(1, 4);
            if (kind.wide) out += '\0', out += '\0', put(i + 1, 2), put(runs[i].first, 8), put(0, 8);
            else put(runs[i].first, 4), put(0, 4), out += '\0', out += '\0', put(i + 1, 2);
        }
        sections.push_back({named(".symtab"), 2, 0, 0, at, out.size() - at, static_cast<u32>(sections.size() + 1), static_cast<u32>(runs.size() + 1), 8, symbol});
        sections.push_back({named(".strtab"), 3, 0, 0, out.size(), strings.size(), 0, 0, 1, 0});
        out += strings;
    }
    const u32 own = named(".shstrtab");
    sections.push_back({own, 3, 0, 0, out.size(), names.size(), 0, 0, 1, 0});
    out += names;
    pad(8);
    const size_t table = out.size();
    for (const Section& s : sections) {
        put(s.name, 4), put(s.type, 4), put(s.flags, word), put(s.addr, word), put(s.at, word), put(s.size, word);
        put(s.link, 4), put(s.info, 4), put(s.align, word), put(s.each, word);
    }
    const std::string rest = std::move(out);
    out.assign("\x7f" "ELF", 4);
    out += static_cast<char>(kind.wide ? 2 : 1), out += static_cast<char>(kind.little ? 1 : 2), out += '\1';
    out.resize(16, '\0');
    put(2, 2), put(kind.machine, 2), put(1, 4), put(runs.empty() ? 0 : runs[0].first | (kind.thumb ? 1 : 0), word), put(0, word), put(table, word), put(kind.flags, 4);
    put(header, 2), put(0, 2), put(0, 2), put(section, 2), put(sections.size(), 2), put(sections.size() - 1, 2);
    return out + rest.substr(header);
}

std::string code_command(const CodeKind& kind, const std::string& file) {
    std::string names;
    for (const std::string& n : objdumps_for(kind.machine)) names += n + " ";
    // (One that does not know the machine fails, and the next is tried.)
    return "for o in " + names + "; do command -v \"$o\" >/dev/null 2>&1 && \"$o\" -d -z --no-show-raw-insn " + sh_word(file) + " 2>/dev/null && exit 0; done; exit 127";
}

std::map<u64, std::string> code_lines(std::string_view out) {
    std::map<u64, std::string> lines;
    for (const std::string_view l : str_split(out, '\n')) {
        // ("  4:\taddi\ta0,a0,1": an address in hex, a colon, the instruction.)
        const std::string_view t = str_trim_left(l);
        const size_t colon = t.find(':');
        if (colon == std::string_view::npos || !colon || colon > 16 || t.size() == l.size()) continue;
        u64 at = 0;
        bool good = true;
        for (const char c : t.substr(0, colon)) {
            const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
            good = good && d >= 0;
            at = at << 4 | static_cast<u64>(d & 15);
        }
        const std::string_view said = str_trim(t.substr(colon + 1));
        if (!good || said.empty()) continue;
        std::string words;
        for (const char c : said)
            if (c != '\t') words += c;
            else if (!words.ends_with(' ')) words += ' ';
        lines[at] = std::move(words);
    }
    return lines;
}

}  // namespace blit
