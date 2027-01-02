#pragma once
// "Import a Vivado project (.xpr)…" and "Regenerate the IP (.xci)"
// (appfpgagen.cpp): a feature of its own, through the parts of AppCore it
// takes.
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "hdlaccess.hpp"
#include "status.hpp"
#include "workspace.hpp"
#include "writeaccess.hpp"

namespace blit {

class FpgaGenFeature {
public:
    FpgaGenFeature(BufferAccess& docs, Status& status, Workspace& workspace, BuildAccess& build, HdlAccess& hdl_tools, WriteAccess& writes)
        : docs_(docs), status_(status), workspace_(workspace), build_(build), hdl_tools_(hdl_tools), writes_(writes) {}
    void hdl_mark_debug();
    void hdl_ila_setup();
    void hdl_testbench();
    void hdl_run_testbench(const std::string& which = {});
    bool testbench_in_front(SimConfig* out, std::string* folder);
    const std::vector<std::pair<u32, std::string>>& hdl_benches(const Doc& d);
    bool hdl_bench_at(const Doc& d, u64 line, std::string* name = nullptr);
    void fpga_ip_regenerate();
    void fpga_import_xpr();

private:
    struct FpgaGenUi;
    std::string testbench_simulator(const std::string& root, std::vector<std::string>* options);
    std::string testbench_at_cursor(const Doc& d);
    BufferAccess& docs_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    HdlAccess& hdl_tools_;
    WriteAccess& writes_;
    std::shared_ptr<FpgaGenUi> fpgagen_;
};

}  // namespace blit
