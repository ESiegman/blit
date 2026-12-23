#pragma once
// Which bits a slice, a part-select or a concatenation in an HDL source
// stands for, without counting: its width, its place in the whole signal,
// the packed struct's or the register's fields it covers, and the same bits
// drawn in a row with the constants among them. A language has a reader
// that finds what is at a place and takes it apart (bitsliceverilog.cpp,
// bitslicevhdl.cpp); what the names are worth is read by cdcsource.hpp and
// rtlwidth.hpp, and the rest here knows no language. What cannot be worked
// out is said to be so, never guessed.
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "cdcsource.hpp"
#include "hdltokens.hpp"
#include "rtlwidth.hpp"
#include "svreg.hpp"

namespace blit {

// A step from a signal to a part of it: .field, [a], [a:b], [a +: b], [a -: b].
struct BitStep {
    enum class Kind : u8 { kField, kIndex, kRange, kUp, kDown };
    Kind kind = Kind::kField;
    std::string a, b;
};

// An expression, by what its width comes from.
struct BitExpr {
    enum class Op : u8 {
        kUnknown,
        kRef,     // a signal, a constant, or a part of one: `text`, `steps`
        kBits,    // a constant's bits, written: `text`, the highest first (0, 1, x, z)
        kFill,    // as wide as it has to be, each bit `text` ('0, others => '0')
        kNumber,  // a number of no width: `text`
        kJoin,    // its kids side by side, the first the highest
        kRepeat,  // its kids side by side, `text` times over
        kSized,   // made as wide as `text` says: a number, or a type (8'(x), resize(x, 8))
        kOne,     // one bit, whatever it is of (a comparison)
        kSame,    // as wide as its first kid (~a, a << 2)
        kWidest,  // as wide as the widest of its kids (a + b, c ? a : b)
    };
    Op op = Op::kUnknown;
    std::string shown;  // as written, on one line
    std::string text;
    std::vector<BitStep> steps;
    std::vector<BitExpr> kids;
    u32 off = 0, end = 0;  // where it is in the source
    u32 line = 0, col = 0;
};

// What a reader finds at a place.
struct BitsAt {
    std::string module;  // the one it is in ("" none)
    BitExpr what;        // a kRef with steps, a kJoin or a kRepeat
    // The constant a slice is compared with or given, or the signal a
    // concatenation is given to.
    std::optional<BitExpr> other;
};

// `off`: a byte of the text; `signal`: whether a module has a signal of
// the name (a call and a part of a signal are written alike in VHDL).
using BitSignal = std::function<bool(const std::string& module, const std::string& name)>;

struct BitLanguage {
    std::optional<BitsAt> (*at)(std::string_view text, u32 off, const BitSignal& signal);
    std::string (*range)(i64 left, i64 right, bool down);  // "7:0", "7 downto 0"
    bool any_case = false;                                // its names' case says nothing: they are in lower case
};
const BitLanguage& bits_verilog();
const BitLanguage& bits_vhdl();
const BitLanguage& bits_language(std::string_view path);

// A row of what is said: `from` to `to`, in bytes, the part it is about.
struct BitsLine {
    enum class Kind : u8 { kTitle, kPlain, kMuted, kRow, kMark, kBlank };
    std::string text;
    Kind kind = Kind::kPlain;
    u32 from = 0, to = 0;
};

// The design as it was last read, and the project's register maps, by the
// name each is said by.
struct BitsDesign {
    const HdlIndex* index = nullptr;
    const std::vector<CdcSourceFile>* files = nullptr;
    const CdcSources* read = nullptr;
    const std::vector<std::pair<std::string, RegMap>>* maps = nullptr;
};

// What to say of the bits at `off` of `text`, the source at `path` as it is
// now (one the design does not have is read alone), no row wider than
// `cols` cells. Empty: nothing there is a slice, a part-select or a
// concatenation. (They are its rows with the instances' values, a heading
// before each, where a module's instances differ.)
std::vector<BitsLine> bits_hover(const BitsDesign& design, const std::string& path, std::string_view text, u32 off, u32 cols = 68);

// A register in the maps by a signal's name (ctrl_q, r_ctrl: CTRL) and
// width; null: none, or more than one that differ. *from: its map's name.
const Reg* bits_register(const std::vector<std::pair<std::string, RegMap>>& maps, std::string_view signal, u64 width, std::string* from);

}  // namespace blit
