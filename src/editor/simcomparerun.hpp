#pragma once
// The same program run on a simulator and on its board, each stopped at the
// points chosen and looked at there: the core's registers, the interrupt
// controller's state as the chip's description says (chipdesc.hpp) and the
// peripherals' registers of its SVD. Both sides are the same to this: a gdb
// server (gdbtarget.hpp), a simulator's that blit starts (boardsim.hpp), the
// debug probe's tool's (probeserver.hpp) or one that runs already. What
// each had is a record (simcompare.hpp), kept in .blit/compare, and a record
// can stand in for a side. `blit --board-compare` does it in a terminal.
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "build.hpp"
#include "simcompare.hpp"
#include "svd.hpp"

namespace blit {

struct CompareAsk {
    CompareConfig config;
    std::string root;
    std::vector<std::string> points;   // where the configuration has none: the debugger's breakpoints
    Board board;                       // the run configuration's
    std::string elf;                   // its program, where the configuration names none
    std::string svd;                   // the chip's, where neither it nor the board names one
};
struct CompareRan {
    bool ok = false;
    std::string why;
    bool other_program = false;  // (why not: the board holds another program than the one compared)
    CompareRecord a, b;
    std::shared_ptr<const Svd> svd;
};
// On a worker thread, a thread a side. `say`: what happens, a line each, from either.
CompareRan compare_run(const CompareAsk& ask, const std::atomic<bool>* stop, const std::function<void(const std::string&)>& say);
// The last run's two records, as they were kept; nothing is started.
CompareRan compare_kept(const CompareAsk& ask);

// Whether a side is the board's probe, which has to be had first.
bool compare_uses_probe(const CompareConfig& c);
// Where a project's records are: ".blit/compare/simulator.record", "board.record".
std::string compare_record_path(const std::string& root, bool board);
inline constexpr const char* kCompareConfig = ".blit/simcompare.json";

int board_compare_main(int argc, char** argv);

}  // namespace blit
