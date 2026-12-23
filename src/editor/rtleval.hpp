#pragma once
// A module's logic worked out, bit by bit, from its source as rtlmodel.hpp
// reads it, whichever language wrote it: what a signal is, and what a
// register is after the clock's edge, as functions (bitlogic.hpp) of the
// module's inputs and its registers' present values. Some signals may be
// held at a value (the address of a bus, a reset let go), which leaves the
// rest of the logic as it is then. Functions, loops of a known count,
// packed structs, arrays and parameters are followed; what is not (an
// instance's output, a multiplier, a task) is a variable of its own that
// says why, so that who asks can tell what is known from what is not.
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "bitlogic.hpp"
#include "hdlindex.hpp"
#include "rtlmodel.hpp"
#include "rtlwidth.hpp"

namespace blit {

class RtlLogic {
public:
    using Bit = BitLogic::Bit;
    using Bits = std::vector<Bit>;  // the lowest first

    // `all`: every file of the design (its packages' constants, types and
    // functions); `params`: the module's parameters where they are not its defaults.
    RtlLogic(const HdlIndex& ix, const std::vector<const RtlFile*>& all, const RtlFile& file, const RtlModule& m, std::map<std::string, std::string> params = {});

    // Signals held at a value from here on (by name, with their fields), instead of those before.
    void hold(std::map<std::string, u64> held);
    // Only these registers' next values are worked out (none said: all of them).
    void want(std::set<std::string> names) { want_ = std::move(names); }

    // A signal's bits, a whole one's; a register's are its own variables.
    const Bits& value(const std::string& name);
    // A register's after the edge of its clock.
    const Bits& next(const std::string& name);
    // Its bits' present values, as variables.
    Bits present(const std::string& name);

    bool is_register(const std::string& name) const { return clocked_.contains(name); }
    const std::set<std::string>& registers() const { return clocked_; }
    // A signal's bits (0: not known; those of one with no width said are taken to be 32).
    u32 width(const std::string& name) const;
    bool width_known(const std::string& name) const;
    bool no_bits(const std::string& name) const;  // (its range is none, with the parameters it has: -1 downto 0)
    std::optional<RtlShape> shape(const std::string& name) const;  // (none: its width is not known)
    // A signal, or a struct's field ("req.addr"), as bits of a signal's.
    struct Piece {
        std::string path, root;
        u32 at = 0, width = 0;  // (0: not known)
    };
    Piece piece(const std::string& path) const;
    // The field a signal's bit is in, whole; the signal where it is no struct.
    Piece piece_of(const std::string& root, u32 bit) const;
    // Every signal, a struct's by its fields.
    std::vector<Piece> pieces() const;
    // A piece's value; `after`: after the clock's edge, where it is a register.
    Bits bits(const Piece& p, bool after);

    // The value it is declared with, or an initial block gives it.
    std::optional<Bits> start(const std::string& name);

    // What a variable is.
    struct Leaf {
        std::string name;       // the signal ("" none: something not followed)
        u32 bit = 0;
        std::string why;        // (not followed: why, in a few words)
        std::vector<Bit> from;  // (and what it is made of)
    };
    const Leaf& leaf(u32 var) const { return leaves_.at(var); }
    // The variables a bit depends on, and through those not followed what they are made of.
    const std::set<u32>& depends(Bit b);
    BitLogic& logic() { return logic_; }

    // What an expression of the module's is (as an instance's port is given it).
    Bits worked_out(std::string_view text);

    // Where a signal is given its value (the statements that ran, with what is held), in order.
    struct Where {
        u32 line = 0, col = 0;
        u32 at = 0, width = 0;  // (its bits)
        bool operator==(const Where&) const = default;
    };
    const std::vector<Where>& given(const std::string& name) const;
    // What could not be followed in its clocked processes ("" all of it could).
    const std::string& doubt() const { return doubt_; }

    // The signals that are compared with constants, or choose among an array's:
    // each as it comes into the module's logic, through what only passes it
    // on, the lowest bit of it that is looked at, and the values of its own
    // that those constants are (one that chooses has a few of no meaning, from the top).
    struct Compared {
        std::string name;  // (or a struct's field: "req.addr")
        u32 lowest = 0;
        std::set<u64> with;
    };
    std::vector<Compared> compared();

private:
    struct Value {
        Bits b;
        bool fill = false;  // as wide as it has to be, each bit b[0]
    };
    // Where a name's part is: its first bit, or one for each value of what chooses it.
    struct Part {
        std::string root;
        u32 at = 0, width = 0;
        u32 past = 0;  // (this many more of it are past its end)
        bool known = false;
        std::vector<std::pair<Bit, u32>> either;  // (when, where)
        RtlShape shape;
    };
    struct Env {
        Env* up = nullptr;
        std::map<std::string, Bits> now, next;
    };
    using Steps = std::vector<RtlStmt>;

    std::string root_of(const std::string& path) const;
    RtlShape shape_of(const std::string& root, bool* known = nullptr) const;
    RtlShape worked_shape(const std::string& root, bool* known) const;
    mutable std::unordered_map<std::string, std::pair<RtlShape, bool>> shapes_;
    std::unordered_map<Bit, std::set<u32>> depends_;
    std::optional<RtlRange> range_like(const std::string& name) const;
    Part part_of(const RtlExpr& e, Env* env);
    bool step_in(const RtlExpr& e, const std::vector<std::string>& fields, Part* p, Env* env);
    std::optional<Value> constant(const std::string& name);
    std::optional<i64> number(std::string_view text);
    HdlExpr::Lookup lookup();

    Value eval(const RtlExpr& e, u32 as, Env* env);
    Value two(const RtlExpr& e, u32 as, Env* env);
    Value call(const RtlExpr& e, u32 as, Env* env);
    Value each(const RtlExpr& e, const RtlShape* to, u32 as, Env* env);
    Value unknown(const std::string& why, const std::vector<Value>& from, u32 width);
    std::optional<Value> literal(const std::string& text, std::vector<bool>* any = nullptr) const;
    Value of_number(u64 v, u32 width) const;
    static std::optional<u64> number_of(const Value& v);
    Bits wide(const Value& v, u32 width) const;
    Bit truth(const Value& v);
    Bit equal(const Bits& a, const Bits& b);
    Bit less(const Bits& a, const Bits& b, bool or_equal);
    Bits shifted(const Bits& a, i64 by, u32 width) const;
    Bit matches(const Value& of, const RtlExpr& item, const std::string& how, Env* env);

    Bits read(const std::string& root, Env* env);
    void give(const Part& p, Bits v, bool at_once, Env* env, u32 line, u32 col);
    void run(const Steps& body, Env* env);
    void run_arms(const std::vector<RtlArm>& arms, const std::vector<Bit>& when, size_t from, Env* env);
    void loop(const RtlStmt& s, Env* env);
    void hold_in(const std::string& root, Bits* v);
    u32 leaf_of(const std::string& name, u32 bit);
    Bits leaves_of(const std::string& name, u32 width);
    void run_clocked();
    void doubt(const std::string& why) { if (doubt_.empty()) doubt_ = why; }

    const HdlIndex& ix_;
    const RtlFile& file_;
    const RtlModule& m_;
    std::vector<const RtlFile*> all_;
    std::map<std::string, std::string> params_;
    RtlTypes types_;
    BitLogic logic_;
    // By variable: those of one bit's place side by side, whatever they are
    // of, so that a sum or a comparison of two signals stays small.
    std::unordered_map<u32, Leaf> leaves_;
    u32 groups_ = 0;  // (signals, and things not followed, that have variables)
    u32 var_of(u32 group, u32 bit) const { return std::min(bit, 0x1ffffu) << 14 | group; }
    u32 group();
    std::map<std::string, u32> leaf_group_;
    std::map<std::pair<std::string, std::vector<Bit>>, u32> unknown_group_;
    std::map<std::string, std::vector<const RtlAssign*>> assigned_;
    std::map<std::string, std::vector<const RtlProcess*>> combined_;
    std::vector<const RtlProcess*> clocks_;
    std::set<std::string> clocked_, want_;
    std::map<std::string, std::string> instances_;  // a signal an instance gives: the instance
    std::map<std::string, u64> held_;
    std::map<std::string, Bits> values_, nexts_;
    std::set<std::string> under_way_;
    bool ran_ = false, in_clocked_ = false;
    std::map<std::string, std::vector<Where>> given_;
    std::map<std::string, std::optional<Value>> constants_;
    std::map<std::string, u64> loops_;
    std::vector<const RtlFunction*> calls_;
    std::map<std::pair<size_t, std::string>, u32> sizes_;  // by how deep the call is, an argument's bits, where it is declared with none
    size_t steps_ = 0;
    std::string doubt_;
    std::vector<Compared>* compared_ = nullptr;  // (being looked for)
    void note(const Value& of, const RtlExpr& e, std::optional<u64> with, Env* env);
};

}  // namespace blit
