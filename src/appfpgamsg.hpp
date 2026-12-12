#pragma once
// "Explain this FPGA message", messages hidden by rule and lint waived
// (appfpgamsg.cpp, applintwaive.cpp): a feature of its own, through
// AppCore.
#include "appcore.hpp"

namespace blit {

class FpgaMsgFeature {
public:
    explicit FpgaMsgFeature(AppCore& core) : core_(core) {}
    void lint_waive();  // "Waive the Verilator warning…": in the source or in the waiver file
    u32 hide(std::vector<BuildProblem>* found);
    void explain(bool all);
    void hide_picked();
    void rules_tcl();

private:
    const BuildProblem* problem_here();
    AppCore& core_;
    u64 msg_tab_ = 0;
};

}  // namespace blit
