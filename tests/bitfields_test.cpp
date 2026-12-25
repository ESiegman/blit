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
    if (!failed) std::printf("bitfields: all passed\n");
    return failed ? 1 : 0;
}
