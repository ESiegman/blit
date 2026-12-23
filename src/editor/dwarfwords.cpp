#include "dwarfwords.hpp"

#include <algorithm>
#include <array>
#include <iterator>
#include <vector>

#include "strutil.hpp"

namespace blit {

using namespace dwarf;

namespace {

struct Language {
    u16 code;
    const char* name;
};
constexpr Language kLanguages[] = {
    {0x01, "C89"}, {0x02, "C"}, {0x03, "Ada 83"}, {0x04, "C++"}, {0x05, "COBOL 74"}, {0x06, "COBOL 85"}, {0x07, "Fortran 77"}, {0x08, "Fortran 90"}, {0x09, "Pascal"}, {0x0a, "Modula-2"},
    {0x0b, "Java"}, {0x0c, "C99"}, {0x0d, "Ada 95"}, {0x0e, "Fortran 95"}, {0x0f, "PL/I"}, {0x10, "Objective-C"}, {0x11, "Objective-C++"}, {0x12, "UPC"}, {0x13, "D"}, {0x14, "Python"},
    {0x15, "OpenCL"}, {0x16, "Go"}, {0x17, "Modula-3"}, {0x18, "Haskell"}, {0x19, "C++03"}, {0x1a, "C++11"}, {0x1b, "OCaml"}, {0x1c, "Rust"}, {0x1d, "C11 or later"}, {0x1e, "Swift"}, {0x1f, "Julia"},
    {0x20, "Dylan"}, {0x21, "C++14 or later"}, {0x22, "Fortran 2003"}, {0x23, "Fortran 2008"}, {0x24, "RenderScript"}, {0x25, "BLISS"}, {0x26, "Kotlin"}, {0x27, "Zig"}, {0x28, "Crystal"}, {0x2a, "C++17"}, {0x2b, "C++20"}, {0x2c, "C17"},
    {0x2d, "Fortran 2018"}, {0x2e, "Ada 2005"}, {0x2f, "Ada 2012"}, {0x30, "HIP"}, {0x31, "assembly"}, {0x32, "C#"}, {0x33, "Mojo"}, {0x34, "GLSL"}, {0x37, "HLSL"}, {0x3a, "C++23"}, {0x3b, "Odin"}, {0x3e, "C23"},
    {0x3f, "Fortran 2023"}, {0x8001, "assembly"},
};

// A run of a processor's registers: each by its name, or one name and a number.
struct Registers {
    u16 machine;
    u16 first, count;
    const char* const* names;  // (null: `prefix` and the number, from 0)
    const char* prefix;
};
constexpr const char* kAmd64[] = {"rax", "rdx", "rcx", "rbx", "rsi", "rdi", "rbp", "rsp", "r8", "r9", "r10", "r11", "r12", "r13", "r14", "r15", "rip"};
constexpr const char* kI386[] = {"eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi", "eip", "eflags"};
constexpr const char* kArm[] = {"r0", "r1", "r2", "r3", "r4", "r5", "r6", "r7", "r8", "r9", "r10", "r11", "r12", "sp", "lr", "pc"};
constexpr const char* kArm64High[] = {"x29", "x30", "sp", "pc"};
constexpr const char* kRiscv[] = {"zero", "ra", "sp", "gp", "tp", "t0", "t1", "t2", "s0", "s1", "a0", "a1", "a2", "a3", "a4", "a5", "a6", "a7", "s2", "s3", "s4", "s5", "s6", "s7", "s8", "s9", "s10", "s11", "t3", "t4", "t5", "t6",
                                  "ft0", "ft1", "ft2", "ft3", "ft4", "ft5", "ft6", "ft7", "fs0", "fs1", "fa0", "fa1", "fa2", "fa3", "fa4", "fa5", "fa6", "fa7", "fs2", "fs3", "fs4", "fs5", "fs6", "fs7", "fs8", "fs9", "fs10", "fs11", "ft8", "ft9", "ft10", "ft11"};
constexpr const char* kMips[] = {"zero", "at", "v0", "v1", "a0", "a1", "a2", "a3", "t0", "t1", "t2", "t3", "t4", "t5", "t6", "t7", "s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7", "t8", "t9", "k0", "k1", "gp", "sp", "fp", "ra"};
template <size_t N>
constexpr Registers named(u16 machine, u16 first, const char* const (&names)[N]) {
    return {machine, first, static_cast<u16>(N), names, nullptr};
}
constexpr Registers kRegisters[] = {
    named(62, 0, kAmd64), {62, 17, 16, nullptr, "xmm"}, {62, 33, 8, nullptr, "st"}, {62, 41, 8, nullptr, "mm"}, {62, 118, 8, nullptr, "k"},
    named(3, 0, kI386), {3, 11, 8, nullptr, "st"}, {3, 21, 8, nullptr, "xmm"},
    named(40, 0, kArm), {40, 64, 32, nullptr, "s"}, {40, 256, 32, nullptr, "d"},
    {183, 0, 29, nullptr, "x"}, named(183, 29, kArm64High), {183, 64, 32, nullptr, "v"},
    named(243, 0, kRiscv), {243, 96, 32, nullptr, "v"},
    {94, 0, 16, nullptr, "a"},
    named(8, 0, kMips), {8, 32, 32, nullptr, "f"},
    {20, 0, 32, nullptr, "r"}, {20, 32, 32, nullptr, "f"}, {21, 0, 32, nullptr, "r"}, {21, 32, 32, nullptr, "f"},
};

// The operations: their names, and what follows each in the expression.
struct Operation {
    u8 code;
    const char* name;
    const char* operands;  // a address, 1 2 4 8 unsigned bytes, b w l q signed ones, u and s of any length, o an offset, e a block, x an indexed address
};
constexpr Operation kOperations[] = {
    {0x03, "addr", "a"}, {0x06, "deref", ""}, {0x08, "const1u", "1"}, {0x09, "const1s", "b"}, {0x0a, "const2u", "2"}, {0x0b, "const2s", "w"}, {0x0c, "const4u", "4"}, {0x0d, "const4s", "l"}, {0x0e, "const8u", "8"},
    {0x0f, "const8s", "q"}, {0x10, "constu", "u"}, {0x11, "consts", "s"}, {0x12, "dup", ""}, {0x13, "drop", ""}, {0x14, "over", ""}, {0x15, "pick", "1"}, {0x16, "swap", ""}, {0x17, "rot", ""}, {0x18, "xderef", ""},
    {0x19, "abs", ""}, {0x1a, "and", ""}, {0x1b, "div", ""}, {0x1c, "minus", ""}, {0x1d, "mod", ""}, {0x1e, "mul", ""}, {0x1f, "neg", ""}, {0x20, "not", ""}, {0x21, "or", ""}, {0x22, "plus", ""}, {0x23, "plus_uconst", "u"},
    {0x24, "shl", ""}, {0x25, "shr", ""}, {0x26, "shra", ""}, {0x27, "xor", ""}, {0x28, "bra", "w"}, {0x29, "eq", ""}, {0x2a, "ge", ""}, {0x2b, "gt", ""}, {0x2c, "le", ""}, {0x2d, "lt", ""}, {0x2e, "ne", ""}, {0x2f, "skip", "w"},
    {0x90, "regx", "u"}, {0x91, "fbreg", "s"}, {0x92, "bregx", "us"}, {0x93, "piece", "u"}, {0x94, "deref_size", "1"}, {0x95, "xderef_size", "1"}, {0x96, "nop", ""}, {0x97, "push_object_address", ""}, {0x98, "call2", "2"},
    {0x99, "call4", "4"}, {0x9a, "call_ref", "o"}, {0x9b, "form_tls_address", ""}, {0x9c, "call_frame_cfa", ""}, {0x9d, "bit_piece", "uu"}, {0x9e, "implicit_value", "e"}, {0x9f, "stack_value", ""}, {0xa0, "implicit_pointer", "os"},
    {0xa1, "addrx", "x"}, {0xa2, "constx", "u"}, {0xa3, "entry_value", "e"}, {0xa4, "const_type", "ut"}, {0xa5, "regval_type", "uu"}, {0xa6, "deref_type", "1u"}, {0xa8, "convert", "u"}, {0xa9, "reinterpret", "u"},
    {0xe0, "GNU_push_tls_address", ""}, {0xf0, "GNU_uninit", ""}, {0xf2, "GNU_implicit_pointer", "os"}, {0xf3, "GNU_entry_value", "e"}, {0xf4, "GNU_const_type", "ut"}, {0xf5, "GNU_regval_type", "uu"},
    {0xf6, "GNU_deref_type", "1u"}, {0xf7, "GNU_convert", "u"}, {0xf9, "GNU_reinterpret", "u"}, {0xfa, "GNU_parameter_ref", "4"}, {0xfb, "GNU_addr_index", "x"}, {0xfc, "GNU_const_index", "u"}, {0xfd, "GNU_variable_value", "o"},
};

struct Step {
    u8 code = 0;
    u64 a = 0, b = 0;        // (its operands; a signed one as it is in 64 bits)
    std::string_view block;
};

// The next operation; false: at the end, or one that is not known.
bool next(const Reader& r, const Head& u, Cursor& c, Step* s) {
    if (!c.ok || c.at >= c.d.size()) return false;
    *s = {};
    s->code = static_cast<u8>(c.u(1));
    if (s->code >= 0x30 && s->code < 0x70) return true;                        // (a literal, a register: in the code)
    if (s->code >= 0x70 && s->code < 0x90) return s->a = static_cast<u64>(c.sleb()), c.ok;  // (breg)
    const auto it = std::ranges::find(kOperations, s->code, &Operation::code);
    if (it == std::end(kOperations)) return c.fail(), false;
    u64* to = &s->a;
    for (const char* o = it->operands; *o; ++o, to = &s->b) {
        switch (*o) {
        case 'a': *to = c.u(u.addr_size); break;
        case '1': *to = c.u(1); break;
        case '2': *to = c.u(2); break;
        case '4': *to = c.u(4); break;
        case '8': case 'q': *to = c.u(8); break;
        case 'b': *to = static_cast<u64>(static_cast<i64>(static_cast<std::int8_t>(c.u(1)))); break;
        case 'w': *to = static_cast<u64>(static_cast<i64>(static_cast<std::int16_t>(c.u(2)))); break;
        case 'l': *to = static_cast<u64>(static_cast<i64>(static_cast<i32>(c.u(4)))); break;
        case 'u': *to = c.uleb(); break;
        case 's': *to = static_cast<u64>(c.sleb()); break;
        case 'o': *to = u.version <= 2 ? c.u(u.addr_size) : r.offset(c, u.dwarf64); break;
        case 'x': *to = r.addrx(u, c.uleb()); break;
        case 'e':
        case 't': {
            const u64 n = *o == 'e' ? c.uleb() : c.u(1), from = c.at;
            c.skip(n);
            if (c.ok) s->block = c.d.substr(static_cast<size_t>(from), static_cast<size_t>(n));
            break;
        }
        default: break;
        }
    }
    return c.ok;
}

std::string number(u64 v) {
    const i64 s = static_cast<i64>(v);
    return s < 0 ? "\xE2\x88\x92" + std::to_string(0 - v) : std::to_string(v);
}
std::string moved(const std::string& from, u64 by) {
    const i64 s = static_cast<i64>(by);
    return !s ? from : from + (s < 0 ? " \xE2\x88\x92 " : " + ") + std::to_string(s < 0 ? 0 - by : by);
}
std::string bytes_words(std::string_view b) {
    std::string out;
    for (size_t i = 0; i < b.size() && i < 16; ++i) out += (i ? " " : "") + hex_u64(static_cast<u8>(b[i]), 2).substr(2);
    return out + (b.size() > 16 ? " \xE2\x80\xA6" : "");
}

std::string by_names(const Reader& r, const Head& u, std::string_view expr, u16 machine) {
    std::string out;
    Cursor c{expr, 0, r.little};
    for (Step s; next(r, u, c, &s);) {
        out += out.empty() ? "" : ", ";
        if (s.code < 0x50 && s.code >= 0x30) out += "lit" + std::to_string(s.code - 0x30);
        else if (s.code >= 0x50 && s.code < 0x70) out += "reg " + dwarf_register(machine, s.code - 0x50u);
        else if (s.code >= 0x70 && s.code < 0x90) out += "breg " + dwarf_register(machine, s.code - 0x70u) + " " + number(s.a);
        else {
            const Operation& o = *std::ranges::find(kOperations, s.code, &Operation::code);
            out += o.name;
            for (size_t i = 0; o.operands[i]; ++i) {
                const char k = o.operands[i];
                out += " " + (k == 'e' || k == 't' ? bytes_words(s.block) : k == 'a' || k == 'x' || k == 'o' ? hex_u64(i ? s.b : s.a) : number(i ? s.b : s.a));
            }
        }
    }
    if (!c.ok || c.at < expr.size()) out += (out.empty() ? "" : ", ") + std::string("bytes not read");
    return out;
}

}  // namespace

std::string dwarf_language(u64 code) {
    if (!code) return {};
    const auto it = std::ranges::find(kLanguages, code, &Language::code);
    return it != std::end(kLanguages) ? it->name : "language " + hex_u64(code);
}

std::string dwarf_register(u16 machine, u64 n) {
    for (const Registers& r : kRegisters)
        if (r.machine == machine && n >= r.first && n - r.first < r.count) return r.names ? r.names[n - r.first] : r.prefix + std::to_string(n - r.first);
    return "register " + std::to_string(n);
}

bool dwarf_address(const Reader& r, const Head& u, std::string_view expr, u64* addr, bool* thread) {
    *thread = false;
    Cursor c{expr, 0, r.little};
    Step s;
    if (!next(r, u, c, &s)) return false;
    const bool constant = (s.code >= 0x08 && s.code <= 0x11) || s.code == 0xa2 || s.code == 0xfc;
    if (s.code != 0x03 && s.code != 0xa1 && s.code != 0xfb && !constant) return false;
    *addr = s.code == 0xa2 || s.code == 0xfc ? r.addrx(u, s.a) : s.a;
    for (Step t; next(r, u, c, &t);) {
        if (t.code == 0x23) *addr += t.a;
        else if (t.code == 0x9b || t.code == 0xe0) *thread = true;
        else return false;
    }
    return c.ok && (!constant || *thread);
}

// What two numbers make, where words are not needed for it.
static bool worked_out(u64 op, u64 a, u64 b, u64* out) {
    switch (op) {
    case 0x1a: return *out = a & b, true;
    case 0x1c: return *out = a - b, true;
    case 0x1e: return *out = a * b, true;
    case 0x21: return *out = a | b, true;
    case 0x22: return *out = a + b, true;
    case 0x24: return b < 64 && (*out = a << b, true);
    case 0x27: return *out = a ^ b, true;
    default: return false;
    }
}

std::string dwarf_where(const Reader& r, const Head& u, std::string_view expr, u16 machine, const std::function<std::string(u64)>& address) {
    if (expr.empty()) return "optimized out";
    // (A stack of what each operation leaves, in words. `done`: the whole
    // answer of a piece, which is a register, a value, or the address left.)
    struct Item {
        std::string words;
        enum : u8 { kWords, kNumber, kAddress } is = kWords;  // (the last two: just `value`)
        u64 value = 0;
    };
    const auto told = [&](const Item& i) { return i.is == Item::kWords ? i.words : i.is == Item::kNumber ? number(i.value) : address ? address(i.value) : hex_u64(i.value, 8); };
    std::vector<Item> stack;
    std::string pieces, done;
    bool plain = true;  // (nothing yet that words do not say well)
    const auto place = [&] {
        if (!done.empty()) return std::exchange(done, {});
        if (stack.empty()) return std::string("optimized out");
        const Item top = stack.back();
        stack.clear();
        return top.is == Item::kAddress ? told(top) : "[" + told(top) + "]";
    };
    Cursor c{expr, 0, r.little};
    Step s;
    while (plain && next(r, u, c, &s)) {
        const auto two = [&](const char* sign) {
            if (stack.size() < 2) return plain = false, void();
            const Item b = stack.back();
            stack.pop_back();
            Item& a = stack.back();
            u64 made = 0;
            if (a.is != Item::kWords && b.is == Item::kNumber && worked_out(s.code, a.value, b.value, &made)) a.value = made;
            else a = {"(" + told(a) + " " + sign + " " + told(b) + ")"};
        };
        if (s.code >= 0x50 && s.code < 0x70) {
            done = dwarf_register(machine, s.code - 0x50u);
        } else if (s.code >= 0x70 && s.code < 0x90) {
            stack.push_back({moved(dwarf_register(machine, s.code - 0x70u), s.a)});
        } else if (s.code >= 0x30 && s.code < 0x50) {
            stack.push_back({{}, Item::kNumber, s.code - 0x30u});
        } else {
            switch (s.code) {
            case 0x03: case 0xa1: case 0xfb: stack.push_back({{}, Item::kAddress, static_cast<u64>(s.a)}); break;
            case 0x08: case 0x09: case 0x0a: case 0x0b: case 0x0c: case 0x0d: case 0x0e: case 0x0f: case 0x10: case 0x11: stack.push_back({{}, Item::kNumber, static_cast<u64>(s.a)}); break;
            case 0x06: case 0x94:
                if (stack.empty()) plain = false;
                else stack.back() = {"[" + told(stack.back()) + "]"};
                break;
            case 0x12: stack.empty() ? void(plain = false) : stack.push_back(Item(stack.back())); break;
            case 0x1a: two("&"); break;
            case 0x1b: two("/"); break;
            case 0x1c: two("\xE2\x88\x92"); break;
            case 0x1d: two("%"); break;
            case 0x1e: two("*"); break;
            case 0x21: two("|"); break;
            case 0x22: two("+"); break;
            case 0x24: two("<<"); break;
            case 0x25: case 0x26: two(">>"); break;
            case 0x27: two("^"); break;
            case 0x23:
                if (stack.empty()) plain = false;
                else if (stack.back().is != Item::kWords) stack.back().value += static_cast<u64>(s.a);
                else stack.back() = {moved(stack.back().words, s.a)};
                break;
            case 0x90: done = dwarf_register(machine, s.a); break;
            case 0x91: stack.push_back({moved("frame", s.a)}); break;
            case 0x92: stack.push_back({moved(dwarf_register(machine, s.a), s.b)}); break;
            case 0x93: {
                const std::string part = place();
                pieces += (pieces.empty() ? "" : ", ") + part + " (" + std::to_string(s.a) + (s.a == 1 ? " byte)" : " bytes)");
                break;
            }
            case 0x96: case 0xf0: break;
            case 0x9b: case 0xe0:
                if (stack.empty()) plain = false;
                else done = "this thread's storage + " + (stack.back().is == Item::kAddress ? number(stack.back().value) : told(stack.back()));
                break;
            case 0x9c: stack.push_back({"the caller's stack pointer"}); break;
            case 0x9e: done = "the bytes " + bytes_words(s.block); break;
            case 0x9f:
                if (stack.empty()) plain = false;
                else done = "the value " + told(stack.back());
                break;
            case 0xa0: case 0xf2: done = "a pointer to something optimized out"; break;
            case 0xa3: case 0xf3: {
                std::string in = dwarf_where(r, u, s.block, machine, address);
                if (in.starts_with('[') && in.ends_with(']') && in.find('[', 1) == std::string::npos) in = in.substr(1, in.size() - 2);  // (what a register held, moved or not)
                stack.push_back({in + " as the function began"});
                break;
            }
            case 0xa8: case 0xf7: case 0xa9: case 0xf9: break;  // (as another type: the same value)
            case 0xa5: case 0xf5: stack.push_back({dwarf_register(machine, s.a)}); break;
            default: plain = false;
            }
        }
    }
    if (!plain || !c.ok || c.at < expr.size()) return by_names(r, u, expr, machine);
    return pieces.empty() ? place() : pieces;
}

}  // namespace blit
