// The header a program includes to use the project's custom instructions
// (custominsn.hpp's insn_header): for the assembler a macro each, for C a
// function each (a macro, where an operand is a constant), both giving the
// assembler the instruction's bits by the set's own directive. No
// toolchain has to know the instructions. A register's number comes from a
// symbol named after it, set beside each use, as the Linux kernel does it.
#include <algorithm>
#include <set>

#include "custominsn.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

std::string c_name(std::string_view s) {
    std::string out;
    for (const char c : s) out += (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ? c : '_';
    if (out.empty() || (out[0] >= '0' && out[0] <= '9')) out.insert(0, "_");
    return out;
}

std::string upper(std::string s) {
    for (char& c : s)
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    return s;
}

std::string symbol(const std::string& file) { return ".Lblit_" + file + "_"; }
// An operand's names as symbols ("add" of fir.op's mode).
std::string symbol(const CustomInsn& c, const InsnOperand& o) { return ".Lblit_" + c_name(c.name) + "_" + o.name + "_"; }

// Each register's symbol and number, a line each.
std::vector<std::string> numbers(const InsnSetRule& s, const std::string& file) {
    std::vector<std::string> out;
    const InsnRegisters& r = s.files.at(file);
    for (size_t i = 0; i < r.names.size(); ++i) out.push_back(".set " + symbol(file) + r.names[i] + ", " + std::to_string(i));
    for (const auto& [name, n] : r.also) out.push_back(".set " + symbol(file) + name + ", " + std::to_string(n));
    return out;
}

// The instruction's bits as an expression, each operand by how it is written.
template <class Say>
std::string value(const CustomInsn& c, Say say) {
    std::string out = "(" + hex_u64(c.is.match, static_cast<int>(c.is.bits / 4));
    for (const InsnOperand& o : c.operands) {
        if (!c.syntax.contains("{" + o.name + "}")) continue;
        std::string v = say(o);
        if (o.plus) v = "(" + v + " - " + std::to_string(o.plus) + ")";
        if (o.scale > 1) v = "(" + v + " / " + std::to_string(o.scale) + ")";
        for (const InsnOperand::Piece& p : o.pieces) {
            std::string part = v;
            if (p.from) part = "(" + part + " >> " + std::to_string(p.from) + ")";
            // (A register's number has no more bits than there are.)
            if (o.kind != InsnOperand::kRegister) part = "(" + part + " & " + hex_u64(p.width >= 64 ? ~0ull : (1ull << p.width) - 1) + ")";
            out += " | (" + part + " << " + std::to_string(p.at) + ")";
        }
    }
    return out + ")";
}

struct Range {
    i64 lo = 0, hi = 0;
    u32 step = 1;  // (its lowest bits may not be in the encoding: imm[12:1])
};
Range range(const InsnOperand& o) {
    const bool sign = o.kind == InsnOperand::kSigned || o.kind == InsnOperand::kPcRelative;
    const u32 w = std::min(o.width, 40u);
    const i64 lo = sign ? -(i64{1} << (w - 1)) : 0, hi = sign ? (i64{1} << (w - 1)) - 1 : (i64{1} << w) - 1;
    u32 low = 63;
    for (const InsnOperand::Piece& p : o.pieces) low = std::min(low, p.from);
    const i64 by = i64{1} << low;
    return {lo * o.scale + o.plus, (hi & -by) * o.scale + o.plus, static_cast<u32>(by) * o.scale};
}

// What the assembler refuses, for an operand that is a number.
std::vector<std::string> checks(const CustomInsn& c, const InsnOperand& o, const std::string& v) {
    if (o.kind == InsnOperand::kRegister || o.kind == InsnOperand::kNamed) return {};
    const Range r = range(o);
    std::vector<std::string> out = {".if (" + v + ") < " + std::to_string(r.lo) + " || (" + v + ") > " + std::to_string(r.hi),
                                    ".error \\\"" + c.name + ": " + o.name + " is " + std::to_string(r.lo) + " to " + std::to_string(r.hi) + "\\\"", ".endif"};
    if (r.step > 1) out.append_range(std::vector<std::string>{".if ((" + v + ") - " + std::to_string(o.plus) + ") % " + std::to_string(r.step), ".error \\\"" + c.name + ": " + o.name + " goes by " + std::to_string(r.step) + "\\\"", ".endif"});
    return out;
}

std::string directive(const CustomInsn& c, const std::string& value) {
    const auto d = c.set->directives.find(c.is.bits);
    std::string out = d == c.set->directives.end() ? c.is.bits == 16 ? ".2byte {value}" : c.is.bits == 64 ? ".8byte {value}" : ".4byte {value}" : d->second;
    out.replace(out.find("{value}"), 7, value);
    return out;
}

// The operands as they are written in assembly, but in a list ("imm(rs1)"
// is two of them: a macro takes them by commas).
std::vector<const InsnOperand*> written(const CustomInsn& c) {
    std::vector<const InsnOperand*> out;
    for (const InsnOperand& o : c.operands)
        if (c.syntax.contains("{" + o.name + "}")) out.push_back(&o);
    return out;
}

std::string comment(const CustomInsn& c) {
    std::string says = c.says;
    for (size_t i = 0; (i = says.find("*/", i)) != std::string::npos;) says.replace(i, 2, "* /");
    return "/* " + c.syntax + (says.empty() ? "" : ": " + says) + "\n   " + c.encoding + " */\n";
}

void assembler(const InsnSetRule& set, const std::vector<const CustomInsn*>& insns, std::string* out) {
    std::set<std::string> files;
    for (const CustomInsn* c : insns)
        for (const InsnOperand& o : c->operands)
            if (o.kind == InsnOperand::kRegister) files.insert(o.file);
    for (const std::string& f : files)
        for (const std::string& l : numbers(set, f)) *out += l + "\n";
    for (const CustomInsn* c : insns) {
        *out += "\n" + comment(*c);
        for (const InsnOperand& o : c->operands)
            for (size_t i = 0; i < o.names.size(); ++i) *out += ".set " + symbol(*c, o) + o.names[i] + ", " + std::to_string(i) + "\n";
        *out += ".macro " + c->name;
        bool first = true;
        for (const InsnOperand* o : written(*c)) *out += (std::exchange(first, false) ? " " : ", ") + o->name;
        *out += "\n";
        for (const InsnOperand* o : written(*c))
            for (std::string l : checks(*c, *o, "\\" + o->name)) {
                std::erase(l, '\\');
                // (Only the quotes' own: the macro's argument keeps its.)
                for (size_t i = 0; (i = l.find("(" + o->name + ")", i)) != std::string::npos; i += o->name.size() + 3) l.insert(i + 1, "\\");
                *out += "    " + l + "\n";
            }
        *out += "    " + directive(*c, value(*c, [&](const InsnOperand& o) {
            if (o.kind == InsnOperand::kRegister) return symbol(o.file) + "\\" + o.name;
            if (o.kind == InsnOperand::kNamed) return symbol(*c, o) + "\\" + o.name;
            return "(\\" + o.name + ")";
        })) + "\n.endm\n";
    }
}

void c_code(const InsnSetRule& set, const std::vector<const CustomInsn*>& insns, std::string* out) {
    std::set<std::string> files;
    for (const CustomInsn* c : insns)
        for (const InsnOperand& o : c->operands)
            if (o.kind == InsnOperand::kRegister) files.insert(o.file);
    const auto registers = [&](const std::string& f) { return "BLIT_REGISTERS_" + upper(c_name(set.id + "_" + f)); };
    for (const std::string& f : files) {
        *out += "/* Each register's number, for the assembler. */\n#define " + registers(f);
        for (const std::string& l : numbers(set, f)) *out += " \\\n    \"" + l + "\\n\"";
        *out += "\n";
    }
    for (const CustomInsn* c : insns) {
        const std::string name = c_name(c->name);
        *out += "\n" + comment(*c);
        const std::vector<const InsnOperand*> ops = written(*c);
        std::vector<const InsnOperand*> outs, ins;
        bool constant = false;
        for (const InsnOperand* o : ops) {
            if (o->kind != InsnOperand::kRegister) constant = true;
            (o->kind == InsnOperand::kRegister && o->written ? outs : ins).push_back(o);
        }
        for (const InsnOperand* o : ops)
            if (o->kind == InsnOperand::kNamed) {
                *out += "enum {";
                for (size_t i = 0; i < o->names.size(); ++i) *out += (i ? ", " : " ") + name + "_" + o->names[i] + " = " + std::to_string(i);
                *out += " };\n";
            }
        // One result is given back; more are written where they are pointed to.
        const bool gives = outs.size() == 1;
        const auto number = [&](const InsnOperand& o) {
            size_t n = 0;
            for (const auto* list : {&outs, &ins})
                for (const InsnOperand* p : *list) {
                    if (p == &o) return n;
                    ++n;
                }
            return n;
        };
        std::vector<std::string> lines;
        for (const std::string& f : files)
            if (std::ranges::any_of(ops, [&](const InsnOperand* o) { return o->kind == InsnOperand::kRegister && o->file == f; })) lines.push_back(registers(f));
        for (const InsnOperand* o : ops)
            for (const std::string& l : checks(*c, *o, "%c" + std::to_string(number(*o)))) {
                std::string safe = l;
                // (A % of the assembler's own, not of an operand.)
                if (const size_t p = safe.find(") % "); p != std::string::npos) safe.insert(p + 2, "%");
                lines.push_back("\"" + safe + "\\n\"");
            }
        lines.push_back("\"" + directive(*c, value(*c, [&](const InsnOperand& o) { return o.kind == InsnOperand::kRegister ? symbol(o.file) + "%" + std::to_string(number(o)) : "(%c" + std::to_string(number(o)) + ")"; })) + "\"");
        const std::string end = constant ? " \\\n" : "\n";
        std::string args;
        const auto arg = [&](const std::string& s) { args += (args.empty() ? "" : ", ") + s; };
        for (const InsnOperand* o : outs)
            if (!gives) arg(constant ? o->name : set.files.at(o->file).type + "* " + o->name);
        for (const InsnOperand* o : ops)
            if (o->kind != InsnOperand::kRegister || (o->read && (!o->written || gives))) arg(constant || o->kind != InsnOperand::kRegister ? o->name : set.files.at(o->file).type + " " + o->name);
        const std::string result = gives ? set.files.at(outs[0]->file).type : "void";
        // (In a macro its own names, that an argument's cannot be.)
        const auto local = [&](const InsnOperand* o) { return "blit_" + o->name; };
        if (constant) *out += "#define " + name + "(" + args + ") __extension__({" + end;
        else *out += "static inline " + result + " " + name + "(" + (args.empty() ? "void" : args) + ") {" + end;
        for (const InsnOperand* o : outs) {
            const std::string from = gives ? "(" + o->name + ")" : "*(" + o->name + ")";
            *out += "    " + set.files.at(o->file).type + " " + local(o) + (o->read ? " = " + from : "") + ";" + end;
        }
        *out += "    __asm__ volatile(";
        for (size_t i = 0; i < lines.size(); ++i) *out += (i ? "                     " : "") + lines[i] + (i + 1 < lines.size() ? end : "");
        *out += end + "                     : ";
        for (size_t i = 0; i < outs.size(); ++i) *out += std::string(i ? ", " : "") + "\"" + (outs[i]->read ? "+" : "=") + set.files.at(outs[i]->file).constraint + "\"(" + local(outs[i]) + ")";
        *out += end + "                     : ";
        for (size_t i = 0; i < ins.size(); ++i)
            *out += std::string(i ? ", " : "") + "\"" + (ins[i]->kind == InsnOperand::kRegister ? set.files.at(ins[i]->file).constraint : "i") + "\"(" + (constant && ins[i]->kind == InsnOperand::kRegister ? "(" + set.files.at(ins[i]->file).type + ")(" + ins[i]->name + ")" : constant ? "(" + ins[i]->name + ")" : ins[i]->name) + ")";
        *out += ");" + end;
        if (!gives)
            for (const InsnOperand* o : outs) *out += "    *(" + o->name + ") = " + local(o) + ";" + end;
        if (gives) *out += std::string("    ") + (constant ? "" : "return ") + local(outs[0]) + ";" + end;
        *out += constant ? "})\n" : "}\n";
    }
}

}  // namespace

std::string insn_header(const InsnBook& book) {
    std::string out = "/* The project's custom instructions, for its C and its assembly (.S).\n   Written by blit from " + std::string(kInsnFile) +
                      ": change them there, this file is written again. */\n#ifndef BLIT_CUSTOM_INSTRUCTIONS_H\n#define BLIT_CUSTOM_INSTRUCTIONS_H\n";
    for (const auto& s : book.sets()) {
        std::vector<const CustomInsn*> of;
        for (const CustomInsn& c : book.insns())
            if (c.set == s.get()) of.push_back(&c);
        if (of.empty()) continue;
        out += "\n/* ---- " + s->title + " */\n";
        if (!s->defined.empty()) out += "#if defined(" + s->defined + ")\n";
        out += "#ifdef __ASSEMBLER__\n\n";
        assembler(*s, of, &out);
        out += "\n#else\n\n";
        c_code(*s, of, &out);
        out += "\n#endif\n";
        if (!s->defined.empty()) out += "#endif\n";
    }
    return out + "\n#endif\n";
}

}  // namespace blit
