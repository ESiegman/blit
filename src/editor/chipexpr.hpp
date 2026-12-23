#pragma once
// The arithmetic a chip's description is written in (chipdesc.hpp): C's
// operators on unsigned 64-bit numbers, and what a chip's registers need
// beside them:
//
//   @(0xE000E100 + 4 * n)   the 32-bit word there; @name: at that address
//   $basepri, $pmpaddr{n}   a register of the core's, as the debugger names it
//   x[7:4], x[n]            those bits of x, or that one
//   has(x)                  1 where x can be read, 0 where it cannot
//   known(a)                1 where the chip's SVD has a register at a
//   pick(i, a, b, ...)      the i-th of what follows it, from 0
//   ones(x)                 how many of its bits are set
//
// Worked out against what has been read so far: a value that needs more
// is "wanted", and names what is to be read. Reads nothing itself.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct ChipValue {
    enum State : u8 { kKnown, kWanted, kFailed };  // (kFailed: it could not be read, or there is no such thing)
    u64 v = 0;
    State state = kKnown;
    bool known() const { return state == kKnown; }
    bool yes() const { return state == kKnown && v; }
};

// What an expression asks for: names, words of memory, the core's registers.
class ChipScope {
public:
    virtual ~ChipScope() = default;
    virtual ChipValue name(std::string_view n) = 0;
    virtual ChipValue word(u64 address) = 0;
    virtual ChipValue core(const std::string& reg) = 0;
    virtual bool has_register(u64 address) = 0;
};

class ChipExpr {
public:
    // Read; false, with why, when it is not one.
    bool parse(std::string_view text, std::string* why);
    bool empty() const { return nodes_.empty(); }
    ChipValue eval(ChipScope& scope) const;
    // The names it uses ("n", "ctrl"), each once.
    const std::vector<std::string>& names() const { return names_; }

private:
    enum Op : u8 { kNumber, kName, kWord, kCore, kUnary, kBinary, kChoose, kBits, kHas, kHasRegister, kPick, kOnes };
    struct Node {
        Op op = kNumber;
        char what = 0;     // (an operator: its character, or 'l' <<, 'r' >>, 'e' ==, 'n' !=, 'L' <=, 'G' >=, 'a' &&, 'o' ||)
        u64 v = 0;
        std::string text;  // (a name; a core register's, before its {})
        std::vector<int> on;
    };
    struct Reader;
    ChipValue eval(ChipScope& scope, int node) const;
    std::vector<Node> nodes_;
    int root_ = -1;
    std::vector<std::string> names_;
};

// Words with numbers in them: "threshold {@threshold}", each {} an expression.
class ChipWords {
public:
    bool parse(std::string_view text, std::string* why);
    bool empty() const { return parts_.empty(); }
    std::string say(ChipScope& scope) const;  // ("?" for one that is not known)
    const std::vector<std::string>& names() const { return names_; }

private:
    struct Part {
        std::string text;
        ChipExpr value;
    };
    std::vector<Part> parts_;
    std::vector<std::string> names_;
};

}  // namespace blit
