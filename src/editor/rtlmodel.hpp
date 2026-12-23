#pragma once
// A design's logic as its source writes it, the same for every language:
// each module's processes (what starts them, and their statements) and
// assignments, with every signal read or written at its place. A language
// has a reader that makes it (rtlverilog.cpp, rtlvhdl.cpp), and the checks
// (rtlcheck.cpp) know no language. What a reader cannot tell it says so
// (RtlExpr::kUnknown), and the checks are quiet about.
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct RtlExpr {
    enum class Op : u8 {
        kUnknown,  // a call, a macro, a name not declared in sight: its operands are all that is known
        kConst,    // a number, a parameter, an enumeration's value
        kSignal,   // a signal, or a part of one
        kNot,
        kAnd,
        kOr,
        kOther,    // any other logic of its operands (a comparison, a sum, an xor)
        kChoose,   // kids[1] or kids[2], by kids[0]
        kJoin,     // its operands side by side ({a, b}, a & b in VHDL)
        kEdge,     // an edge of kids[0] (rising_edge(clk))
    };
    Op op = Op::kUnknown;
    std::string path;    // a signal's name, with its fields: s.valid (VHDL's in lower case); a constant's too, a variable's, and that of anything else named
    std::string part;    // the part of it, as written without spaces: [3]
    // What its operator is as written, where `op` does not say it: "+", "==",
    // "<" (VHDL's as Verilog's: "==", "!=", "^"), of one operand after a
    // "1" ("1&": all its bits); "!" a kNot of a whole value, "||" and "&&"
    // of two; "call" (of `path`), "cast" (to `path`: a type, or a number of
    // bits), "repeat" (kids[1], kids[0] times), "each" (an aggregate, each of
    // its kids for what `names` says; "" by its place), "select" (kids[0]
    // chooses: a value, "", then the choices it is for, "when" or "others").
    std::string mark;
    std::vector<std::string> names;
    std::string shown;   // as written
    bool wide = false;   // a signal's: more than one bit
    bool moving = false; // a signal's: its part is chosen by another signal
    bool rising = false; // an edge's
    bool one = false;    // a constant that is a single 1
    bool bit = false;    // a constant that is a single 0 or 1
    u32 line = 0, col = 0;
    std::vector<RtlExpr> kids;  // its operands; a signal's: what its indexes read
};

RtlExpr rtl_make(RtlExpr::Op op, std::vector<RtlExpr> kids);
// a = b (or, not `same`, a /= b): of a bit and a constant bit, that bit or its inverse.
RtlExpr rtl_equal(RtlExpr a, RtlExpr b, bool same);
bool rtl_reads_signal(const RtlExpr& e);

struct RtlStmt;

// A branch of an if or a case.
struct RtlArm {
    std::vector<RtlExpr> when;  // its condition, or its choices; none: the else, or the default
    std::vector<RtlStmt> body;
};

struct RtlStmt {
    enum class Kind : u8 { kAssign, kIf, kCase, kLoop, kCall, kReturn };  // (kReturn: a function's, its value in `reads`)
    Kind kind = Kind::kAssign;
    u32 line = 0, col = 0;
    std::vector<RtlExpr> targets;  // an assignment's
    std::vector<RtlExpr> reads;    // an assignment's value (one), a case's selector (one), a loop's bounds, a call's arguments
    bool at_once = false;          // the target has its new value for the statements after it (Verilog's =, a VHDL variable's :=)
    bool full = false;             // a case: one of its arms is always taken
    std::vector<RtlArm> arms;      // an if's, a case's; a loop's body is its one arm
    std::string mark;              // a compound assignment's operator ("+": x += y); a case's word (casez)
    // A loop over a range: its variable, and as written its first value, the
    // condition it goes on by and its next value ("i + 1"); or, `range`, VHDL's "0 to 3".
    struct Over {
        std::string name, first, until, next, range;
    };
    Over over;
};

// else, and nothing in it but an if: made an elsif (the readers have done it).
void rtl_join_ifs(std::vector<RtlStmt>* body);

// What starts a process: a signal's change, or its edge.
struct RtlEvent {
    enum class Edge : u8 { kNone, kRising, kFalling };
    RtlExpr on;
    Edge edge = Edge::kNone;
};

struct RtlProcess {
    enum class List : u8 { kNone, kAll, kGiven };
    u32 line = 0, col = 0;
    List list = List::kNone;
    std::vector<RtlEvent> events;  // kGiven's
    bool timed = false;            // it has waits or delays: a testbench's, not logic
    std::vector<RtlStmt> body;
};

struct RtlAssign {  // outside any process
    RtlExpr target, value;
};

// How wide a signal is declared, as written: its type where that says it
// (int, state_t), its packed ranges ("7:0", "W-1 downto 0") and an array's
// ("0:15"), each without its brackets. A struct's or a record's type: its fields.
// (rtlwidth.hpp works out the bits.)
struct RtlWidth {
    std::string type;
    std::vector<std::string> packed, array;
    std::vector<RtlWidth> fields;
    std::string name = {};   // a field's own
    bool side_by_side = false;  // its fields are bits of one number (struct packed)
    bool either = false;        // its fields are the same bits, each by another name (a union)
};

// A package's constant: how wide it says it is, and its value, as written.
struct RtlConst {
    RtlWidth width;
    std::string value;
};

// A function, as its body says it.
struct RtlFunction {
    std::vector<std::pair<std::string, RtlWidth>> takes;
    RtlWidth gives;
    std::map<std::string, RtlWidth> locals;
    std::vector<RtlStmt> body;
};

struct RtlModule {
    std::string name;
    std::set<std::string> inputs;
    std::map<std::string, bool> signals;  // each signal, and whether it is more than one bit
    std::map<std::string, RtlWidth> widths;  // (those whose declaration is in this source)
    // Its constants', and its processes' and subprograms' own variables'; of
    // a name declared twice with different widths, RtlWidth::type is "?".
    std::map<std::string, RtlWidth> locals;
    std::vector<RtlProcess> processes;
    std::vector<RtlAssign> assigns;
    std::map<std::string, RtlExpr> starts;       // the values its signals are declared with
    std::map<std::string, std::string> values;   // its constants' values, as written
    std::map<std::string, RtlFunction> functions;
};

struct RtlFile {
    std::vector<RtlModule> modules;
    std::map<std::string, RtlWidth> types;  // the types it declares, a package's and its modules' own, by name
    std::map<std::string, RtlConst> constants;  // its packages', by name
    std::map<std::string, RtlFunction> functions;  // its packages'
    std::string list_all;    // how the language writes a list of all that is read: "always @*"
    std::string clocked;     // and what it calls a clocked process, "clocked block"
    // An expression of the language in a module (an instance's connection).
    RtlExpr (*expr)(const RtlModule& m, std::string_view text) = nullptr;
};

struct HdlIndex;

RtlFile rtl_read_verilog(std::string_view text);
// A Verilog source's own `define's with a value and no arguments, added to
// `out`; and the source with such names' uses written out, line for line, for a reader
// that leaves them out.
void verilog_defines(std::string_view text, std::map<std::string, std::string, std::less<>>* out);
std::string verilog_expanded(std::string_view text, const std::map<std::string, std::string, std::less<>>& defines);
// (`ix`: the design's entities, for an architecture whose entity is in another file)
RtlFile rtl_read_vhdl(std::string_view text, const HdlIndex* ix = nullptr);

}  // namespace blit
