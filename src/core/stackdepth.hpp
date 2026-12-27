#pragma once
// Static stack depth (milestone 18): GCC's -fcallgraph-info=su call graphs
// (.ci, VCG: a node per function, "name\nfile:line:col\nN bytes (static)",
// an edge per call; a static function titled "file:name") and its
// -fstack-usage files (.su: "file:line:col:name<TAB>bytes<TAB>static|
// dynamic|dynamic,bounded") read into one graph, and from each entry point
// (a function nothing calls: main, a handler) the worst-case depth and the
// path that reaches it. What cannot be bounded is said: recursion, a frame
// of dynamic size, a call through a pointer, a call into code with no
// stack data (a library built without -fstack-usage).
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct StackFn {
    std::string title;  // its key in the graph ("main", "b.c:helper")
    std::string name;   // as written ("helper")
    std::string file;   // where it is defined, as the compiler was given it
    std::string dir;    // the folder of the file that said so (the compiler ran there, or above it)
    u32 line = 0, col = 0;
    u64 frame = 0;
    bool known = false;    // (a frame size was given)
    bool dynamic = false;  // (its frame's size is not fixed)
    bool bounded = true;   // (dynamic, but bounded)
    std::vector<u32> calls;  // (callees, by index)
    bool called = false;     // (something calls it)
    // Worked out:
    u64 depth = 0;           // worst-case depth from here, its frame included
    u32 worst = ~0u;         // the callee on the worst path (~0u: none)
    u8 flags = 0;            // kRecursive | kDynamic | kIndirect | kUnknown, on its worst paths or anywhere below
};

class StackGraph {
public:
    enum : u8 { kRecursive = 1, kDynamic = 2, kIndirect = 4, kUnknown = 8 };
    // A .ci file's nodes and edges taken in (false: not one).
    bool add_ci(std::string_view text, const std::string& dir);
    // A .su file's frames taken in (functions the call graphs lack, or none).
    void add_su(std::string_view text, const std::string& dir);
    // The depths worked out, once all are in.
    void solve();

    const std::vector<StackFn>& fns() const { return fns_; }
    // The entry points (nothing calls them; with a frame), worst first.
    std::vector<u32> entries() const;
    // A function's callees, the deepest first.
    std::vector<u32> callees(u32 f) const;
    // Why no bound can be given to a function's depth, by what it calls (at
    // most three): "recursion in f", "a frame of no bound in g". None: it has one.
    std::vector<std::string> unbounded(u32 from) const;
    bool has_calls() const { return edges_ > 0; }
    std::string flag_words(u8 flags) const;  // "recursive, through a pointer"

private:
    std::vector<StackFn> fns_;
    std::map<std::string, u32, std::less<>> by_title_;
    std::map<std::string, u32, std::less<>> by_place_;  // (the call graphs' functions: "motor.c:11:39:store")
    size_t edges_ = 0;
    u32 fn(const std::string& title);
};

// Whether the stack is big enough: main's worst path, with the deepest
// interrupt handler on top of it and the core's exception frame (32 B;
// 104 B with the FPU's registers), against the stack the linker gave
// (`size`, 0 not known). Handlers are the entries named so (..._Handler,
// ..._IRQHandler, ..._isr). Priorities are set as the program runs, so
// nesting is given as its bound: every handler on top of the others.
// (ESP-IDF's app_main is a task's: its interrupts have a stack of their own.)
struct StackBudget {
    std::string main, isr;  // ("" none)
    u64 main_depth = 0, isr_depth = 0, frame = 32, size = 0;
    u64 nested = 0;         // (main, every handler and a frame for each: the worst nesting can reach)
    u32 handlers = 0;
};
StackBudget stack_budget(const StackGraph& g, u64 size, bool fpu);
// "main 40 B + interrupts 152 B (the deepest handler, SysTick_Handler, and a
// 32 B frame; 400 B if all 3 nest) of 8 KB" (and whether that is enough):
// "" when there is no main.
std::string stack_budget_words(const StackBudget& b);

}  // namespace blit
