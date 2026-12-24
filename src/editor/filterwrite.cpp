#include "filterwrite.hpp"

#include <algorithm>
#include <cstdio>

#include "strutil.hpp"

namespace blit {

namespace {

std::string number(double v, int digits) {
    char s[40];
    std::snprintf(s, sizeof s, "%.*g", digits, v);
    return s;
}

std::string upper(std::string s) {
    for (char& c : s)
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    return s;
}

// The numbers of one coefficient's kind (b or a) as they are written.
struct Rows {
    std::vector<const std::vector<u64>*> raw;
    std::vector<const std::vector<double>*> value;
    std::vector<int> shift;
    size_t most = 0;  // in a section
    u64 at(size_t s, size_t k) const { return k < raw[s]->size() ? (*raw[s])[k] : 0; }
    double of(size_t s, size_t k) const { return k < value[s]->size() ? (*value[s])[k] : 0; }
};

Rows rows(const QuantFilter& q, bool a) {
    Rows r;
    for (size_t i = 0; i < q.sections.size(); ++i) {
        const QuantSection& s = q.sections[i];
        r.raw.push_back(a ? &s.a : &s.b);
        r.value.push_back(a ? &q.after.sections[i].a : &q.after.sections[i].b);
        r.shift.push_back(a ? s.a_shift : s.b_shift);
        r.most = std::max(r.most, r.raw.back()->size());
    }
    return r;
}

// The comments every form starts with.
std::string head(const QuantFilter& q, std::string_view mark, std::string_view from, std::string_view said, bool bad, bool feedback) {
    const FilterAsk& ask = q.ask;
    const bool fixed = ask.format.kind != NumFormat::kFloat;
    std::string out;
    auto line = [&](std::string_view s) { out += std::string(mark) + (s.empty() ? "" : " ") + std::string(s) + "\n"; };
    std::string origin;  // (on one line, whatever it was typed as)
    for (const char c : from) origin += static_cast<u8>(c) < ' ' ? ' ' : c;
    line(ask.name + ": the filter " + origin + ", rounded by blit");
    line(ask.text());
    line(std::string(bad ? "WARNING: " : "") + std::string(said));
    line("");
    const std::string b = fixed ? "2^b_shift * sum(b[k] x[n-k])" : "sum(b[k] x[n-k])", a = fixed ? "2^a_shift * sum(a[k] y[n-1-k])" : "sum(a[k] y[n-1-k])";
    line((q.sections.size() > 1 ? "Each section, the first given the input, each other the one before's output: " : "") + std::string("y[n] = ") + b + (feedback ? " - " + a : ""));
    if (fixed && ask.format.frac) line("A coefficient is its number / 2^" + std::to_string(ask.format.frac) + "; its value, the shift in it, is beside it.");
    else line("A coefficient's value" + std::string(fixed ? ", the shift in it," : "") + " is beside it.");
    if (feedback) line("The denominator's first coefficient, 1, is left out: a[0] is what y[n-1] is multiplied by.");
    return out;
}

// ---------------------------------------------------------------- C

struct CType {
    std::string name;
    u32 bits;
};

CType c_type(const NumFormat& f) {
    if (f.kind == NumFormat::kFloat && f.bits == 32) return {"float", 32};
    if (f.kind == NumFormat::kFloat && f.bits == 64) return {"double", 64};
    const u32 bits = f.bits <= 8 ? 8 : f.bits <= 16 ? 16 : f.bits <= 32 ? 32 : 64;
    return {(f.kind == NumFormat::kFloat ? "uint" : "int") + std::to_string(bits) + "_t", bits};
}

std::string c_number(u64 raw, const NumFormat& f) {
    if (f.kind == NumFormat::kFloat) {
        if (f.bits == 16) return hex_u64(raw, 4);
        std::string s = number(num_value(raw, f), f.bits == 32 ? 9 : 17);
        if (s.find_first_of(".e") == std::string::npos) s += ".0";
        return f.bits == 32 ? s + "f" : s;
    }
    const i64 v = num_signed(raw, f);
    if (v == INT64_MIN) return "INT64_MIN";
    return f.bits > 32 ? "INT64_C(" + std::to_string(v) + ")" : std::to_string(v);
}

std::string c_text(const QuantFilter& q, bool feedback) {
    const FilterAsk& ask = q.ask;
    const bool fixed = ask.format.kind != NumFormat::kFloat, flat = !feedback && q.sections.size() == 1;
    const std::string& n = ask.name;
    const std::string N = upper(n), type = c_type(ask.format).name;
    std::string out = "#ifndef " + N + "_COEFFICIENTS_H\n#define " + N + "_COEFFICIENTS_H\n\n#include <stdint.h>\n\n";
    if (ask.format.kind == NumFormat::kFloat && ask.format.bits == 16) out += "// (" + ask.format.text() + " numbers as their bits: C has no type for them that every compiler takes)\n";
    if (!flat) out += "#define " + N + "_SECTIONS " + std::to_string(q.sections.size()) + "\n";
    auto kind = [&](bool a) {
        const Rows r = rows(q, a);
        const std::string name = n + (a ? "_a" : "_b"), count = N + (a ? "_A_COUNT" : "_B_COUNT");
        out += "#define " + count + " " + std::to_string(r.most) + "\n";
        const std::string by = flat ? "" : "[" + N + "_SECTIONS]";
        if (fixed) {
            out += "static const int8_t " + name + "_shift" + by + " = ";
            if (flat) out += std::to_string(r.shift[0]);
            else {
                out += "{";
                for (size_t i = 0; i < r.shift.size(); ++i) out += (i ? ", " : "") + std::to_string(r.shift[i]);
                out += "}";
            }
            out += ";\n";
        }
        out += "static const " + type + " " + name + by + "[" + count + "] = {\n";
        for (size_t s = 0; s < r.raw.size(); ++s) {
            if (!flat) out += "    {  // section " + std::to_string(s) + "\n";
            for (size_t k = 0; k < r.most; ++k) out += std::string(flat ? "    " : "        ") + c_number(r.at(s, k), ask.format) + ",  // " + number(r.of(s, k), 10) + "\n";
            if (!flat) out += "    },\n";
        }
        out += "};\n";
    };
    out += "\n";
    kind(false);
    if (feedback) out += "\n", kind(true);
    return out + "\n#endif\n";
}

// ---------------------------------------------------------------- Verilog

std::string verilog_text(const QuantFilter& q, bool feedback) {
    const FilterAsk& ask = q.ask;
    const bool fixed = ask.format.kind != NumFormat::kFloat;
    const std::string N = upper(ask.name), width = std::to_string(ask.format.bits);
    const int digits = static_cast<int>((ask.format.bits + 3) / 4);
    std::string out = "localparam " + N + "_SECTIONS = " + std::to_string(q.sections.size()) + ";\nlocalparam " + N + "_WIDTH = " + width + ";\n";
    if (fixed) out += "localparam " + N + "_FRAC = " + std::to_string(ask.format.frac) + ";\n";
    auto kind = [&](bool a) {
        const Rows r = rows(q, a);
        const std::string name = N + (a ? "_A" : "_B");
        const size_t all = r.most * r.raw.size();
        out += "\nlocalparam " + name + "_COUNT = " + std::to_string(r.most) + ";\n";
        out += "// Coefficient k of section s: " + std::string(fixed ? "$signed(" : "") + name + "[(s*" + name + "_COUNT + k)*" + N + "_WIDTH +: " + N + "_WIDTH]" + (fixed ? ")" : "") + "\n";
        out += "localparam [" + std::to_string(all * ask.format.bits - 1) + ":0] " + name + " = {\n";
        for (size_t i = all; i-- > 0;) {
            const size_t s = i / r.most, k = i % r.most;
            out += "    " + width + "'h" + hex_u64(r.at(s, k), digits).substr(2) + (i ? "," : " ") + "  // section " + std::to_string(s) + ", " + (a ? "a[" : "b[") + std::to_string(k) + "] = " + number(r.of(s, k), 10) + "\n";
        }
        out += "};\n";
        if (!fixed) return;
        out += "// Section s's shift: $signed(" + name + "_SHIFT[s*8 +: 8])\nlocalparam [" + std::to_string(r.shift.size() * 8 - 1) + ":0] " + name + "_SHIFT = {\n";
        for (size_t s = r.shift.size(); s-- > 0;)
            out += "    8'h" + hex_u64(static_cast<u8>(r.shift[s]), 2).substr(2) + (s ? "," : " ") + "  // section " + std::to_string(s) + ": " + std::to_string(r.shift[s]) + "\n";
        out += "};\n";
    };
    kind(false);
    if (feedback) kind(true);
    return out;
}

// ---------------------------------------------------------------- VHDL

std::string vhdl_text(const QuantFilter& q, bool feedback) {
    const FilterAsk& ask = q.ask;
    const bool fixed = ask.format.kind != NumFormat::kFloat, flat = !feedback && q.sections.size() == 1;
    const std::string& n = ask.name;
    const u32 bits = ask.format.bits;
    const std::string element = std::string(fixed ? "signed(" : "std_logic_vector(") + std::to_string(bits - 1) + " downto 0)", last = std::to_string(q.sections.size() - 1);
    std::string out = "library ieee;\nuse ieee.std_logic_1164.all;\nuse ieee.numeric_std.all;\n\npackage " + n + "_pkg is\n";
    out += "  constant " + n + "_sections : positive := " + std::to_string(q.sections.size()) + ";\n";
    if (fixed) {
        out += "  constant " + n + "_frac : natural := " + std::to_string(ask.format.frac) + ";\n";
        out += "  type " + n + "_shifts_t is array (0 to " + last + ") of integer;\n";
    }
    auto literal = [&](u64 raw) {
        if (bits % 4 == 0) return "x\"" + hex_u64(raw, static_cast<int>(bits / 4)).substr(2) + "\"";
        std::string s = "\"";
        for (u32 i = bits; i-- > 0;) s += raw >> i & 1 ? '1' : '0';
        return s + "\"";
    };
    auto kind = [&](bool a) {
        const Rows r = rows(q, a);
        const std::string name = n + (a ? "_a" : "_b"), counts = "0 to " + std::to_string(r.most - 1);
        out += "\n  type " + name + "_t is array (" + (flat ? "" : "0 to " + last + ", ") + counts + ") of " + element + ";\n";
        out += "  constant " + name + " : " + name + "_t := (\n";
        for (size_t s = 0; s < r.raw.size(); ++s) {
            const std::string in(flat ? 4 : 6, ' ');
            if (!flat) out += "    " + std::to_string(s) + " => (\n";
            for (size_t k = 0; k < r.most; ++k) out += in + std::to_string(k) + " => " + literal(r.at(s, k)) + (k + 1 < r.most ? "," : " ") + "  -- " + number(r.of(s, k), 10) + "\n";
            if (!flat) out += std::string("    )") + (s + 1 < r.raw.size() ? "," : "") + "\n";
        }
        out += "  );\n";
        if (!fixed) return;
        out += "  constant " + name + "_shift : " + n + "_shifts_t := (";
        for (size_t s = 0; s < r.shift.size(); ++s) out += (s ? ", " : "") + std::to_string(s) + " => " + std::to_string(r.shift[s]);
        out += ");\n";
    };
    kind(false);
    if (feedback) kind(true);
    return out + "end package " + n + "_pkg;\n";
}

}  // namespace

std::string filter_file(const FilterAsk& ask) {
    return ask.as == FilterAs::kC ? ask.name + ".h" : ask.as == FilterAs::kVerilog ? ask.name + ".vh" : ask.name + "_pkg.vhd";
}

std::string_view filter_language(FilterAs as) { return as == FilterAs::kC ? "c" : as == FilterAs::kVerilog ? "verilog" : "vhdl"; }

bool filter_write(const QuantFilter& q, std::string_view from, std::string_view said, bool bad, std::string* out, std::string* why) {
    const bool feedback = std::ranges::any_of(q.sections, [](const QuantSection& s) { return !s.a.empty(); });
    if (q.ask.as == FilterAs::kVerilog)
        for (const bool a : {false, true})
            if (rows(q, a).most * q.sections.size() * q.ask.format.bits > 65536) return *why = "Verilog promises no vector of more than 65536 bits: as=c or as=vhdl", false;
    *out = head(q, q.ask.as == FilterAs::kVhdl ? "--" : "//", from, said, bad, feedback);
    *out += "\n" + (q.ask.as == FilterAs::kC ? c_text(q, feedback) : q.ask.as == FilterAs::kVerilog ? verilog_text(q, feedback) : vhdl_text(q, feedback));
    return true;
}

}  // namespace blit
