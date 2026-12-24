#pragma once
// MATLAB's and Octave's code read into a tree: a file's functions (a
// script's lines, a class's methods), their statements and expressions,
// each with its place. Pure, and with no MATLAB: what blit's own checks
// (matlabcheck.hpp) work from.
//
// It takes what the two languages differ in alike (endif, #, !=, x += 1,
// do ... until), and never fails: what it cannot read is an expression of
// no kind (kUnknown), or a statement passed over.
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct MatExpr {
    enum Kind : u8 {
        kUnknown,  // not read (or none: a `~` output, an else's condition)
        kNumber, kText, kName,
        kCall,     // a(b, c): an index or a call, kids[0] what is in front
        kCell,     // a{b, c}
        kField,    // a.name (`text`); a.(e): `text` empty, kids[1] the e
        kUnary, kPostfix,  // `text` the operator (' or .' after)
        kBinary,
        kRange,    // kids: first, last, or first, step, last
        kMatrix, kCellArray,  // kids: a kRow each
        kRow,
        kAnon,     // @(x) body: kids[0] the body, then the parameters
        kHandle,   // @name
        kColon, kEnd,  // in an index: all of it, the last
    };
    Kind kind = kUnknown;
    u16 height = 1;         // of the tree under it (kept low: it is walked by recursion)
    u32 line = 0, col = 0;  // from 1
    u32 at = 0, to = 0;     // its bytes in the source
    std::string text;       // a name, a number, an operator, a text without its quotes
    std::vector<MatExpr> kids;

    bool is(Kind k, std::string_view t) const { return kind == k && text == t; }
    // a(...)'s a, when it is a plain name ("" if not).
    std::string_view callee() const { return kind == kCall && !kids.empty() && kids[0].kind == kName ? std::string_view(kids[0].text) : std::string_view(); }
    size_t args() const { return kids.empty() ? 0 : kids.size() - 1; }  // (of a kCall or kCell)
};

struct MatStmt;
struct MatBlock {
    MatExpr when;  // an if's or elseif's condition, a case's value (kUnknown: else, otherwise, a loop's body)
    std::vector<MatStmt> body;
};

struct MatStmt {
    enum Kind : u8 {
        kExpr,     // `value`
        kAssign,   // `to` = `value` (op: "+" for +=)
        kFor,      // `to`[0] over `value`, blocks[0]; parallel: parfor
        kWhile,    // while `value` (do ... until too)
        kIf, kSwitch,  // blocks; a switch's `value`
        kTry,      // blocks[0], and what is done after or on an error in blocks[1]
        kSpmd,
        kBreak, kContinue, kReturn,
        kGlobal, kPersistent,  // `to`: the names
        kCommand,  // hold on: `op` the first word, `words` the rest of the line
    };
    Kind kind = kExpr;
    bool parallel = false;
    u32 line = 0, col = 0;
    std::string op, words;
    std::vector<MatExpr> to;
    MatExpr value;
    std::vector<MatBlock> blocks;
};

struct MatFunction {
    std::string name;        // ("": the file's own lines, a script's)
    u32 line = 1;
    bool shares = false;     // a nested function, or one that has them: its variables are seen from another
    std::vector<std::string> in, out;
    struct Size {
        std::string name;    // a parameter the arguments block gives a size: x (1,:)
        std::string rows, cols;
    };
    std::vector<Size> sizes;
    std::vector<MatStmt> body;
};

// A line's %#ok: every message of the line accepted, or those named (%#ok<AGROW,FNDSB>).
struct MatOk {
    u32 line = 0;  // 0: the whole file's (%#ok<*AGROW>)
    std::string id;  // "": any
};

struct MatSource {
    std::vector<MatFunction> functions;
    std::vector<MatOk> oks;
};

MatSource matlab_read(std::string_view text);

// The names an expression reads (variables and functions alike), an
// anonymous function's own parameters left out.
void mat_names(const MatExpr& e, std::vector<const MatExpr*>& to);
bool mat_mentions(const MatExpr& e, std::string_view name);
// The name at the front of a.b(c).d ("" if there is none).
std::string mat_base(const MatExpr& e);
// The names a block's statements set (a loop's variable too), whole or in
// part, however deep; `f` is given each target and its statement.
void mat_targets(std::span<const MatStmt> body, const std::function<void(const MatExpr&, const MatStmt&)>& f);

}  // namespace blit
