// A SystemVerilog text's packed structs (bitfields.hpp): how wide each field
// is by its type, and so where each of them is.
#include <cstdio>
#include <string>

#include "bitfields.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

// Each struct as "NAME WIDTH: FIELD[HI:LO] ...".
static std::string read(const char* text) {
    std::string out;
    for (const PackedStruct& p : packed_structs(text)) {
        out += (out.empty() ? "" : "; ") + p.name + " " + std::to_string(p.width) + ":";
        for (const BitField& f : p.fields) out += " " + f.name + "[" + std::to_string(f.lsb + f.width - 1) + ":" + std::to_string(f.lsb) + "]";
    }
    return out;
}

int main() {
    check("an enum with no range is an int, 32 bits", read("typedef enum { A, B } op_t;\ntypedef struct packed { op_t op; logic [3:0] n; } s_t;"), "s_t 36: op[35:4] n[3:0]");
    check("an enum's own type", read("typedef enum byte { A, B } op_t;\ntypedef struct packed { op_t op; logic n; } s_t;"), "s_t 9: op[8:1] n[0:0]");
    check("its range", read("typedef enum logic [2:0] { A, B } op_t;\ntypedef struct packed { op_t op; logic n; } s_t;"), "s_t 4: op[3:1] n[0:0]");
    check("one bit, where that is its type", read("typedef enum logic { A, B } op_t;\ntypedef struct packed { op_t op; logic n; } s_t;"), "s_t 2: op[1:1] n[0:0]");
    check("the integer types as fields", read("typedef struct packed { int unsigned a; shortint b; byte signed c; bit d; } s_t;"), "s_t 57: a[56:25] b[24:9] c[8:1] d[0:0]");
    // Numbers too long for any width.
    Literal l;
    check("a size of 24 digits is no literal", std::to_string(literal_at("999999999999999999999999'h1F", 26, true, &l)), "0");
    check("nor one just past 32 bits", std::to_string(literal_at("4294967296'h1F", 12, true, &l)), "0");
    const bool fits = literal_at("12'h1F", 4, true, &l);
    check("a size that fits", std::to_string(fits) + " " + std::to_string(l.size), "1 12");
    // Read as calc.hpp reads one, and written again as it was.
    const auto again = [&](const char* text, bool verilog, u64 value) { return literal_at(text, 0, verilog, &l) ? std::to_string(l.value) + " " + literal_text(l, value) : std::string("none"); };
    check("C's, its digits, case and suffix kept", again("0x00Ful", false, 0x1F) + "; " + again("0XA'BCDE", false, 0x12345) + "; " + again("0b0101u", false, 3) + "; " + again("017", false, 8) + "; " + again("12u", false, 13), "15 0x01Ful; 703710 0X1'2345; 5 0b0011u; 15 010; 12 13u");
    check("Verilog's", again("8'hF_F", true, 0x1A) + "; " + again("'b1010_", true, 1) + "; " + again("4'sd7", true, 9) + "; " + again("1_000", true, 5), "255 8'h1A; 10 'b0001; 7 4'sd9; 1000 5");
    check("neither's", again("0x1F", true, 0) + again("8'hFF", false, 0) + again("1_000", false, 0) + again("0o17", false, 0) + again("8'hxF", true, 0) + again("1.5e3", false, 0), "nonenonenonenonenonenone");
    check("more bits than its fields can be shown in", again("128'hFFFF_FFFF_FFFF_FFFF_FFFF", true, 0) + again("0x10000000000000000", false, 0), "nonenone");
    check("a range of 24 digits: its struct unknown", read("typedef struct packed { logic [999999999999999999999999:0] a; } s_t;\ntypedef struct packed { logic [7:0] b; } ok_t;"), "ok_t 8: b[7:0]");
    check("nor is one that adds up past 32 bits", read("typedef struct packed { logic [4294967294:0] a; logic [2:0] b; } s_t;"), "");
    check("fields whose names start as signed does", read("typedef struct packed { logic signed_x; logic unsigned_y; logic signed [3:0] z; } s_t;"), "s_t 6: signed_x[5:5] unsigned_y[4:4] z[3:0]");
    // An enum's values, each worked out from what is before it.
    const auto values = [](const char* body) {
        std::string out;
        const std::string text = std::string("typedef enum logic [7:0] { ") + body + " } op_t;\ntypedef struct packed { op_t op; } s_t;";
        for (const PackedStruct& p : packed_structs(text))
            for (const auto& [name, v] : p.fields[0].values) out += (out.empty() ? "" : " ") + name + "=" + std::to_string(v);
        return out;
    };
    check("an enum counted", values("A, B = 8'h10, C"), "A=0 B=16 C=17");
    check("its expressions", values("A = 1 << 4, B, C = A + 8, D = (B | 2) * 2, E = ~8'h0F"), "A=16 B=17 C=24 D=38 E=240");
    check("a value not known here: it and those after it left out, to the next that is", values("A, B = WIDTH - 1, C, D = 5, E"), "A=0 D=5 E=6");
    check("many names in one: left out, and those counted from them", values("A, R[4], B, C = 9"), "A=0 C=9");
    if (!failed) std::printf("bitfields: all passed\n");
    return failed ? 1 : 0;
}
