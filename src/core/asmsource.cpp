#include "asmsource.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <iterator>

#include "strutil.hpp"

namespace blit {

namespace {

bool digit(char c) { return c >= '0' && c <= '9'; }
bool in_name(char c) { return std::isalnum(static_cast<u8>(c)) || c == '_' || c == '.' || c == '$'; }
template <size_t N>
bool one_of(const std::array<std::string_view, N>& all, std::string_view w) {
    return std::ranges::find(all, w) != all.end();
}
bool all_digits(std::string_view s) { return !s.empty() && std::ranges::all_of(s, digit); }

std::string_view first_word(std::string_view s) { return s.substr(0, s.find_first_of(" \t")); }
std::string_view after_first(std::string_view s) { return str_trim(s.substr(first_word(s).size()), kIsSpace); }

// ---------------------------------------------------------------- statements

// How a target's assembler writes a comment: what starts one anywhere in a line.
struct Comments {
    bool hash = true;        // (else # is a number's: a comment only where it starts the line)
    bool semicolon = false;  // (else ; ends a statement)
    bool at = false;
};
Comments comments_of(std::string_view triple, bool nasm) {
    const auto of = [&](std::string_view arch) { return triple.starts_with(arch); };
    Comments c;
    const bool a64 = of("aarch64") || of("arm64"), a32 = !a64 && (of("arm") || of("thumb"));
    c.hash = !a64 && !a32 && !of("msp430") && !of("hexagon") && !nasm;
    c.semicolon = nasm || of("avr") || of("msp430") || of("amdgcn") || of("nvptx") || (a64 && (triple.find("apple") != std::string_view::npos || triple.find("darwin") != std::string_view::npos));
    c.at = a32;
    return c;
}

// A label at the start of a statement: its length with the colon; 0: none.
size_t label_at(std::string_view s) {
    size_t i = 0;
    if (s.starts_with('"')) {
        const size_t end = s.find('"', 1);
        if (end == std::string_view::npos) return 0;
        i = end + 1;
    } else {
        while (i < s.size() && (in_name(s[i]) || s[i] == '@' || s[i] == '?')) ++i;
    }
    if (!i) return 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
    return i < s.size() && s[i] == ':' && (i + 1 == s.size() || (s[i + 1] != ':' && s[i + 1] != '=')) ? i + 1 : 0;
}

// Directives of NASM's and MASM's, which have no dot: as a statement's first word, or as what follows a name.
constexpr std::array<std::string_view, 21> kNasmFirst{"section", "segment", "global", "extern", "bits", "default", "align", "alignb", "db", "dw", "dd", "dq",
                                                      "resb",    "resw",    "resd",   "resq",   "times", "org", "cpu", "end", "public"};
constexpr std::array<std::string_view, 12> kNasmSecond{"db", "dw", "dd", "dq", "dt", "equ", "resb", "resw", "resd", "resq", "endp", "proc"};

AsmStatement::Kind kind_of(std::string_view s, bool nasm) {
    static constexpr std::array<std::string_view, 24> kMode{".set",          ".equ",         ".equiv",       ".eqv", ".option", ".attribute", ".arch",  ".arch_extension",
                                                            ".cpu",          ".fpu",         ".syntax",      ".thumb", ".arm",  ".code",      ".intel_syntax", ".att_syntax",
                                                            ".altmacro",     ".noaltmacro",  ".purgem",      ".unreq", ".macro", ".endm",    ".endmacro",     ".eabi_attribute"};
    static constexpr std::array<std::string_view, 7> kAround{".rept", ".rep", ".irp", ".irpc", ".endr", ".else", ".endif"};
    static constexpr std::array<std::string_view, 3> kCode{".insn", ".inst", ".inst.n"};  // (an instruction written as its bits)
    const std::string word = str_lower(first_word(s));
    const std::string_view rest = after_first(s);
    if (word.starts_with('.')) {
        if (one_of(kMode, word)) return AsmStatement::kMode;
        if (one_of(kAround, word) || word.starts_with(".if") || word.starts_with(".elseif")) return AsmStatement::kAround;
        if (one_of(kCode, word)) return AsmStatement::kInstruction;
    }
    // (NAME = VALUE, and Arm's NAME .req REGISTER.)
    if ((rest.starts_with('=') && !rest.starts_with("==")) || str_lower(first_word(rest)) == ".req") return AsmStatement::kMode;
    if (const size_t eq = word.find('='); eq && eq != std::string::npos && std::ranges::all_of(word.substr(0, eq), in_name)) return AsmStatement::kMode;
    if (word.starts_with('.')) return AsmStatement::kOther;
    if (nasm && (one_of(kNasmFirst, word) || word.starts_with('%') || word.starts_with('[') || one_of(kNasmSecond, str_lower(first_word(rest))))) return AsmStatement::kOther;
    return AsmStatement::kInstruction;
}

// An instruction with each numbered label it names (1b, 2f) a symbol of its
// own: the labels are not in what llvm-mca is given, and it takes any symbol.
std::string numbered_named(std::string_view s) {
    std::string out;
    for (size_t i = 0; i < s.size();) {
        if (digit(s[i]) && i && !in_name(s[i - 1]) && s[i - 1] != '#' && s[i - 1] != '%') {
            size_t end = i;
            while (end < s.size() && digit(s[end])) ++end;
            if (end < s.size() && (s[end] == 'b' || s[end] == 'f') && (end + 1 == s.size() || !in_name(s[end + 1]))) {
                out += ".L";
                out += s.substr(i, end + 1 - i);
                i = end + 1;
                continue;
            }
            out += s.substr(i, end - i);
            i = end;
            continue;
        }
        // ($1f: the address of one.)
        if (s[i] == '$' && i + 1 < s.size() && digit(s[i + 1]) && (!i || !in_name(s[i - 1]))) {
            size_t end = i + 1;
            while (end < s.size() && digit(s[end])) ++end;
            out += '$';
            if (end < s.size() && (s[end] == 'b' || s[end] == 'f') && (end + 1 == s.size() || !in_name(s[end + 1]))) out += ".L";
            out += s.substr(i + 1, end - i - 1);
            i = end;
            continue;
        }
        out += s[i++];
    }
    return out;
}

// NASM's "dword [rdi]" as LLVM's Intel syntax has it: "dword ptr [rdi]".
std::string with_ptr(std::string_view s) {
    static constexpr std::array<std::string_view, 7> kSizes{"byte", "word", "dword", "qword", "xmmword", "ymmword", "zmmword"};
    std::string out(s);
    for (size_t at = out.find('['); at != std::string::npos; at = out.find('[', at + 1)) {
        size_t end = at;
        while (end && (out[end - 1] == ' ' || out[end - 1] == '\t')) --end;
        size_t from = end;
        while (from && std::isalpha(static_cast<u8>(out[from - 1]))) --from;
        if (one_of(kSizes, str_lower(std::string_view(out).substr(from, end - from)))) out.insert(end, " ptr"), at += 4;
    }
    return out;
}

// ---------------------------------------------------------------- what it is for

constexpr std::string_view kRiscvAll = "+m,+a,+f,+d,+c,+v,+zba,+zbb,+zbs";

struct Votes {
    int x86 = 0, riscv = 0, arm = 0, a64 = 0, other = 0;
    int bare = 0, percent = 0;   // (x86's registers: Intel's way of writing them, AT&T's)
    int wide = 0, narrow = 0;    // (those of 64 bits; addresses of 32)
};

bool numbered(std::string_view t, std::string_view prefix, int most) {
    if (!t.starts_with(prefix) || !all_digits(t.substr(prefix.size())) || t.size() > prefix.size() + 2) return false;
    int n = 0;
    for (const char c : t.substr(prefix.size())) n = n * 10 + (c - '0');
    return n <= most;
}

// Each word of an instruction's operands: what registers it says there are.
void vote(std::string_view t, char before, bool in_address, Votes* v) {
    static constexpr std::array<std::string_view, 9> kWide{"rax", "rbx", "rcx", "rdx", "rsi", "rdi", "rbp", "rsp", "rip"};
    static constexpr std::array<std::string_view, 8> kHalf{"eax", "ebx", "ecx", "edx", "esi", "edi", "ebp", "esp"};
    static constexpr std::array<std::string_view, 12> kSmall{"ax", "bx", "cx", "dx", "al", "bl", "cl", "dl", "ah", "bh", "ch", "dh"};
    if (before == '$') {  // (MIPS's and LoongArch's: $a0. x86's $ has a number or a symbol after it.)
        if (numbered(t, "a", 7) || numbered(t, "t", 9) || numbered(t, "v", 1) || numbered(t, "s", 8) || t == "zero" || t == "ra" || t == "sp") v->other += 3;
        return;
    }
    const bool percent = before == '%';
    if (percent && (numbered(t, "r", 7) || numbered(t, "o", 7) || numbered(t, "l", 7) || numbered(t, "g", 7) || numbered(t, "i", 7))) return void(v->other += 3);  // (s390x, PowerPC, SPARC)
    std::string_view extra = t;  // (r10d, r8b: as r10, r8)
    if (extra.size() > 2 && extra.starts_with('r') && (extra.ends_with('d') || extra.ends_with('w') || extra.ends_with('b'))) extra.remove_suffix(1);
    const bool high = numbered(extra, "r", 15) && !numbered(extra, "r", 7);
    const bool wide = one_of(kWide, t) || (high && percent && extra.size() == t.size()), half = one_of(kHalf, t);
    if (wide || half || one_of(kSmall, t) || (high && (percent || extra.size() < t.size())) || numbered(t, "xmm", 31) || numbered(t, "ymm", 31) || numbered(t, "zmm", 31)) {
        v->x86 += 3, ++(percent ? v->percent : v->bare);
        if (wide || high) ++v->wide;
        if (half && in_address) ++v->narrow;
        return;
    }
    if (percent) return;
    if (numbered(t, "a", 7) || numbered(t, "t", 6) || t == "ra" || t == "zero" || numbered(t, "fa", 7) || numbered(t, "ft", 11) || numbered(t, "fs", 11)) v->riscv += 2;
    else if (numbered(t, "x", 31)) ++v->riscv, ++v->a64;
    else if (numbered(t, "w", 30) || t == "wzr" || t == "xzr") v->a64 += 2;
    else if ((t[0] == 'v' || t[0] == 'z') && t.find('.') != std::string_view::npos && numbered(t.substr(0, t.find('.')), t.substr(0, 1), 31)) v->a64 += 3;
    else if (numbered(t, "r", 15)) v->arm += 2;
    else if (t == "lr" || t == "pc") ++v->arm;
}

}  // namespace

std::string cortex_m_triple(std::string_view cpu) {
    if (cpu == "cortex-m0" || cpu == "cortex-m0plus" || cpu == "cortex-m0+" || cpu == "cortex-m1") return "thumbv6m-none-eabi";
    if (cpu == "cortex-m33" || cpu == "cortex-m35p" || cpu == "cortex-m55" || cpu == "cortex-m85") return "thumbv8m.main-none-eabi";
    if (cpu == "cortex-m4" || cpu == "cortex-m7") return "thumbv7em-none-eabi";
    return "thumbv7m-none-eabi";
}

std::string riscv_attrs(std::string_view isa) {
    std::string out;
    const auto add = [&](std::string_view name) {
        const std::string one = "+" + std::string(name);
        if (("," + out + ",").find("," + one + ",") == std::string::npos) out += (out.empty() ? "" : ",") + one;
    };
    if (!isa.starts_with("rv32") && !isa.starts_with("rv64")) return out;
    isa.remove_prefix(4);
    while (!isa.empty()) {
        if (!std::isalpha(static_cast<u8>(isa[0]))) {
            isa.remove_prefix(1);
            continue;
        }
        if (isa[0] == 'z' || isa[0] == 'x' || isa[0] == 's') {  // (one of a longer name, to the next _)
            std::string_view name = isa.substr(0, isa.find('_'));
            isa.remove_prefix(name.size());
            size_t end = name.size();
            while (end && digit(name[end - 1])) --end;
            if (end > 1 && end < name.size() && name[end - 1] == 'p' && digit(name[end - 2])) {  // (its version, 1p0)
                --end;
                while (end && digit(name[end - 1])) --end;
                name = name.substr(0, end);
            }
            add(name);
            continue;
        }
        const char c = isa[0];
        isa.remove_prefix(1);
        size_t end = 0;
        while (end < isa.size() && digit(isa[end])) ++end;
        if (end && end + 1 < isa.size() && isa[end] == 'p' && digit(isa[end + 1]))
            for (++end; end < isa.size() && digit(isa[end]);) ++end;
        isa.remove_prefix(end);
        if (c == 'g')
            for (const char* const x : {"m", "a", "f", "d", "zicsr", "zifencei"}) add(x);
        else if (c != 'i') add(std::string_view(&c, 1));
    }
    return out;
}

AsmTarget asm_target(std::string_view text) {
    static constexpr std::array<std::string_view, 34> kRiscv{"addi", "li",   "lw",   "sw",   "ld",   "sd",   "lbu",  "lhu",   "beqz", "bnez",  "bgeu",  "bltu",  "bge",    "blt",     "bne",    "beq",   "jal",
                                                            "jalr", "auipc", "lui", "slli", "srli", "srai", "addw", "addiw", "ecall", "mret", "csrr", "csrw", "csrrw", "csrrs", "vsetvli", "vsetivli", "fence"};
    static constexpr std::array<std::string_view, 12> kA64{"ldp", "stp", "adrp", "cbz", "cbnz", "tbz", "tbnz", "madd", "csel", "cset", "ldur", "stur"};
    static constexpr std::array<std::string_view, 8> kNasm{"section", "segment", "global", "extern", "bits", "default", "proc", "endp"};
    Votes v;
    AsmTarget out;
    std::string isa, arm_arch;
    bool apple = false, nasm = false, said_syntax = false, bits32 = false, thumb = false;
    // (Comments as an x86 or a RISC-V file has them: what a # or a ; starts
    // for another target is read as an instruction at worst, of no name known here.)
    for (const AsmStatement& s : asm_statements(text, {})) {
        const std::string word = str_lower(first_word(s.text));
        const std::string_view rest = after_first(s.text);
        if (s.kind == AsmStatement::kLabel) continue;
        if (word.starts_with('.')) {
            if (word == ".intel_syntax" || word == ".att_syntax") v.x86 += 20, said_syntax = true;
            else if (word == ".code64") v.x86 += 20;
            else if (word == ".code32" || word == ".code16") v.x86 += 20, bits32 = true;
            else if (word == ".attribute" || word == ".option") {
                static constexpr std::array<std::string_view, 9> kOptions{"arch", "rvc", "norvc", "push", "pop", "relax", "norelax", "pic", "nopic"};
                const size_t rv = rest.find("rv");
                if (rv != std::string_view::npos && (rest.substr(rv).starts_with("rv32") || rest.substr(rv).starts_with("rv64"))) v.riscv += 20, isa = rest.substr(rv, rest.find_first_of("\" \t,", rv) - rv);
                else if (word == ".attribute" || one_of(kOptions, rest.substr(0, rest.find_first_of(" \t,")))) v.riscv += 10;
            } else if (word == ".syntax" || word == ".thumb_func" || word == ".fpu" || word == ".fnstart" || word == ".eabi_attribute" || word == ".arm" || word == ".thumb") {
                v.arm += 20;
                thumb |= word.starts_with(".thumb");
            } else if (word == ".cpu") {
                out.cpu = first_word(rest);
                (out.cpu.starts_with("cortex-m") ? v.arm : v.a64) += 10;
            } else if (word == ".arch") {
                (rest.starts_with("armv8") || rest.starts_with("armv9") ? v.a64 : rest.starts_with("arm") ? v.arm : v.other) += 10;
                if (rest.starts_with("arm")) arm_arch = first_word(rest);
            } else if (word == ".build_version" || word == ".subsections_via_symbols" || ((word == ".globl" || word == ".global") && rest.starts_with('_'))) {
                apple = true;
            }
            if (s.kind != AsmStatement::kMode) continue;
        }
        nasm |= one_of(kNasm, word) || one_of(kNasm, str_lower(first_word(rest)));
        if (word.ends_with(',')) continue;
        // (Each word of the operands, and what stands before it.)
        int depth = 0;
        for (size_t i = 0; i < rest.size();) {
            if (!std::isalnum(static_cast<u8>(rest[i])) && rest[i] != '_' && rest[i] != '.') {
                depth += (rest[i] == '(' || rest[i] == '[') - (rest[i] == ')' || rest[i] == ']');
                ++i;
                continue;
            }
            const size_t at = i;
            while (i < rest.size() && (std::isalnum(static_cast<u8>(rest[i])) || rest[i] == '_' || rest[i] == '.')) ++i;
            vote(str_lower(rest.substr(at, i - at)), at ? rest[at - 1] : ' ', depth > 0, &v);
        }
        if (one_of(kRiscv, word)) v.riscv += 2;
        if (one_of(kA64, word) || word.starts_with("b.")) v.a64 += 2;
        apple |= rest.find("@PAGE") != std::string_view::npos || rest.find("@GOTPAGE") != std::string_view::npos;
    }
    const int most = std::max({v.x86, v.riscv, v.arm, v.a64, v.other});
    if (!most || most == v.other || (v.x86 == most) + (v.riscv == most) + (v.arm == most) + (v.a64 == most) > 1) return {};
    if (most == v.x86) {
        bits32 |= !v.wide && v.narrow;
        out.triple = bits32 ? "i386-unknown-linux-gnu" : "x86_64-unknown-linux-gnu", out.name = bits32 ? "32-bit x86" : "x86-64";
        out.intel = !said_syntax && v.bare > v.percent;
        out.nasm = out.intel && nasm;
        out.cpu.clear();
    } else if (most == v.riscv) {
        const bool wide = !isa.starts_with("rv32");
        out.triple = wide ? "riscv64-unknown-linux-gnu" : "riscv32-unknown-elf", out.name = wide ? "RISC-V (RV64)" : "RISC-V (RV32)";
        out.attrs = isa.empty() ? std::string(kRiscvAll) : riscv_attrs(isa);
        out.cpu.clear();
    } else if (most == v.arm) {
        const bool m = out.cpu.starts_with("cortex-m") || arm_arch.ends_with("-m") || arm_arch.ends_with("-m.main") || arm_arch == "armv7e-m";
        out.triple = !m ? (thumb ? "thumbv7-unknown-linux-gnueabihf" : "armv7-unknown-linux-gnueabihf")
                     : !out.cpu.empty() ? cortex_m_triple(out.cpu)
                     : cortex_m_triple(arm_arch == "armv6-m" || arm_arch == "armv6s-m" ? "cortex-m0" : arm_arch == "armv7e-m" ? "cortex-m4" : arm_arch.starts_with("armv8") ? "cortex-m33" : "cortex-m3");
        out.name = m || thumb ? "Arm (Thumb)" : "Arm";
    } else {
        out.triple = apple ? "arm64-apple-macosx" : "aarch64-unknown-linux-gnu", out.name = "AArch64", out.attrs = "+all";
    }
    return out;
}

std::vector<AsmStatement> asm_statements(std::string_view text, std::string_view triple, bool nasm) {
    const Comments how = comments_of(triple, nasm);
    std::vector<AsmStatement> out;
    u32 n = 0;
    bool block = false;  // (in a /* */)
    int macro = 0;       // (in a .macro's own lines, and those in them)
    std::string now;
    const auto ended = [&] {
        std::string_view s = str_trim(now, kIsSpace);
        for (size_t len; !s.empty() && (len = label_at(s)); s = str_trim(s.substr(len), kIsSpace)) out.push_back({n, macro ? AsmStatement::kMode : AsmStatement::kLabel, std::string(s.substr(0, len))});
        if (!s.empty()) {
            const std::string word = str_lower(first_word(s));
            const AsmStatement::Kind kind = macro ? AsmStatement::kMode : kind_of(s, nasm);
            if (word == ".macro") ++macro;
            else if (macro && (word == ".endm" || word == ".endmacro")) --macro;
            out.push_back({n, kind, kind != AsmStatement::kInstruction ? std::string(s) : nasm ? with_ptr(s) : numbered_named(s)});
        }
        now.clear();
    };
    for (const std::string_view line : str_lines(text)) {
        char quote = 0;
        for (size_t i = 0; i < line.size(); ++i) {
            const char c = line[i], next = i + 1 < line.size() ? line[i + 1] : '\0';
            if (block) {
                if (c == '*' && next == '/') block = false, ++i, now += ' ';
                continue;
            }
            if (quote) {
                now += c;
                if (c == '\\' && next) now += next, ++i;
                else if (c == quote) quote = 0;
                continue;
            }
            if (c == '\'' && next && !nasm) {  // (a character's value: ';' or ';)
                size_t end = i + (next == '\\' && i + 2 < line.size() ? 3 : 2);
                if (end < line.size() && line[end] == '\'') ++end;
                now += line.substr(i, end - i);
                i = end - 1;
                continue;
            }
            if (c == '/' && next == '*') {
                block = true, ++i;
                continue;
            }
            const bool starts = line.find_first_not_of(" \t") == i;
            if ((c == '/' && next == '/') || (c == '#' && (how.hash || starts)) || (c == '@' && how.at) || (c == ';' && how.semicolon)) break;
            if (c == ';') {
                ended();
                continue;
            }
            if (c == '"' || (c == '\'' && nasm)) quote = c;
            now += c;
        }
        ended();
        ++n;
    }
    return out;
}

std::pair<u32, u32> asm_block(std::span<const AsmStatement> all, u32 line) {
    // The label it is under, and the one after that; then on, until there is an instruction between the two.
    size_t at = 0;
    u32 from = 0;
    for (size_t i = 0; i < all.size() && all[i].line <= line; ++i)
        if (all[i].kind == AsmStatement::kLabel) at = i, from = all[i].line;
    bool any = false;
    for (size_t i = at; i < all.size(); ++i) {
        const AsmStatement& s = all[i];
        if (s.kind == AsmStatement::kLabel && any) return {from, std::max(from, s.line ? s.line - 1 : 0)};
        if (s.kind == AsmStatement::kLabel) from = s.line;
        any |= s.kind == AsmStatement::kInstruction;
    }
    return any ? std::pair{from, all.back().line} : std::pair{line, line};
}

AsmPiece asm_piece(std::span<const AsmStatement> all, u32 from, u32 to) {
    AsmPiece out;
    for (const AsmStatement& s : all) {
        if (s.line > to) break;
        const bool in = s.line >= from;
        if (s.kind != AsmStatement::kMode && (!in || (s.kind != AsmStatement::kInstruction && s.kind != AsmStatement::kAround))) continue;
        out.input += s.text + "\n";
        out.line.push_back(s.line);
        if (s.kind != AsmStatement::kInstruction) continue;
        if (!out.count++) out.from = s.line;
        out.to = s.line;
    }
    if (!out.count) return {};
    return out;
}

}  // namespace blit
