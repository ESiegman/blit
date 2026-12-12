#pragma once
// "Run this testbench" for a VHDL testbench, an entity with no ports
// (apphdlvhdl.cpp): a feature of its own, through AppCore.
#include "appcore.hpp"

namespace blit {

class VhdlBenchFeature {
public:
    explicit VhdlBenchFeature(AppCore& core) : core_(core) {}
    void run_vhdl_testbench(const std::string& which);

private:
    AppCore& core_;
};

}  // namespace blit
