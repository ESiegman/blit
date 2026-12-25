#pragma once
// A Verilog-style expression of numbers and names, read once and worked out
// as often as asked, each name's value given by the caller: what a wave
// tab's search looks for (`state == 3 && valid`, `data > 'h10`), and a
// parameter's value from those it is made of (`W * 2`, `$clog2(DEPTH)`).
// Values are unsigned, as wide as the signals they are read from (HdlBits),
// and each operand is as wide as Verilog makes it: ~rst_n of a one-bit rst_n is
// one bit, ~state == 2'b10 is of two. A number with no width of its own (3, a
// parameter's value) widens nothing: it is 64 bits, as + and * beside it then
// are, while ~ stays as wide as the widest operand that has a width. A name with
// no value (x or z in it, or none known) makes what uses it unknown.
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// A value of any width. (Its bits past `width` are 0.)
struct HdlBits {
    u64 low = 0;            // its lowest 64 bits, and the rest of them after those
    std::vector<u64> more;
    u32 width = 0;          // (0: a number with no width of its own)
    // As declared, for a select: [left:right] ([7:0]; none: from 0 up).
    bool ranged = false;
    i32 left = 0, right = 0;

    u64 word(size_t i) const { return i == 0 ? low : i <= more.size() ? more[i - 1] : 0; }
    void set_word(size_t i, u64 v);
    size_t words() const { return 1 + more.size(); }
    bool any() const;  // (not 0)
    bool operator==(const HdlBits& o) const { return low == o.low && more == o.more; }  // (as numbers, whatever their widths)
    void keep(u64 bits);  // its lowest bits alone
    std::string text() const;  // 42; more than 64 bits as 0x1f...
    // From "0101", the highest bit first (its width: how many there are); false: x or z in it, or it is empty.
    bool read(std::string_view binary);
};

class HdlExpr {
public:
    HdlExpr();
    ~HdlExpr();
    HdlExpr(HdlExpr&&) noexcept;
    HdlExpr& operator=(HdlExpr&&) noexcept;

    // Reads it; false, with why, if it is not an expression.
    bool parse(std::string_view text, std::string* why);
    // The names it uses, each once, in the order written (`u_rx.state`,
    // `IDLE`), and whether a name is used bare where a number is wanted.
    const std::vector<std::string>& names() const { return names_; }
    // Its value, a name's from `lookup` (false: unknown). False if unknown.
    using Lookup = std::function<bool(const std::string& name, u64* value)>;
    bool eval(const Lookup& lookup, u64* out) const;
    // The same of signals, each with its width (which `lookup` gives for one
    // whose value is unknown too, as `out` has the expression's: 0, none).
    // into: how wide what it is assigned to is (0: it is not), which widens it.
    using BitsLookup = std::function<bool(const std::string& name, HdlBits* value)>;
    bool eval_bits(const BitsLookup& lookup, HdlBits* out, u32 into = 0) const;
    // Whether the bits it selects by number are there in signals so declared; false, and which is not.
    bool selects_there(const BitsLookup& lookup, std::string* why) const;

    // A literal's value: 12, 'h1f, 8'b1010_0101, 0x1f, 'd9 (false: x or z
    // in it, or not a number).
    static bool literal(std::string_view text, u64* out);

private:
    struct Node;
    struct Work;
    std::vector<Node> nodes_;
    int root_ = -1;
    std::vector<std::string> names_;
};

}  // namespace blit
