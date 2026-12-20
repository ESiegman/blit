#pragma once
// "Run this testbench" for a VHDL testbench, an entity with no ports
// (apphdlvhdl.cpp): a feature of its own, through the parts of AppCore it
// takes.
#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "hdlaccess.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

class VhdlBenchFeature {
public:
    VhdlBenchFeature(BufferAccess& docs, Status& status, Workspace& workspace, BuildAccess& build, HdlAccess& hdl_tools)
        : docs_(docs), status_(status), workspace_(workspace), build_(build), hdl_tools_(hdl_tools) {}
    void run_vhdl_testbench(const std::string& which);

private:
    BufferAccess& docs_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    HdlAccess& hdl_tools_;
};

}  // namespace blit
