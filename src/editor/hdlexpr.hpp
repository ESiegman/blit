#pragma once
// A Verilog-style expression of numbers and names, read once and worked out
// as often as asked, each name's value given by the caller: what a wave
// tab's search looks for (`state == 3 && valid`, `data > 'h10`), and a
// parameter's value from those it is made of (`W * 2`, `$clog2(DEPTH)`).
// Values are unsigned 64-bit, as Verilog's unsized arithmetic is; a name
// with no value (x or z in it, or none known) makes what uses it unknown.
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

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

    // A literal's value: 12, 'h1f, 8'b1010_0101, 0x1f, 'd9 (false: x or z
    // in it, or not a number).
    static bool literal(std::string_view text, u64* out);

private:
    struct Node;
    std::vector<Node> nodes_;
    int root_ = -1;
    std::vector<std::string> names_;
};

}  // namespace blit
