#pragma once
// "Import a Vivado project (.xpr)…", "Make a clock (MMCM)…" and "Regenerate
// the IP (.xci)" (appfpgagen.cpp): a feature of its own, through AppCore.
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "appcore.hpp"

namespace blit {

class FpgaGenFeature {
public:
    explicit FpgaGenFeature(AppCore& core) : core_(core) {}
    void hdl_mark_debug();
    void hdl_ila_setup();
    void hdl_testbench();
    void hdl_run_testbench(const std::string& which = {});
    const std::vector<std::pair<u32, std::string>>& hdl_benches(const Doc& d);
    bool hdl_bench_at(const Doc& d, u64 line, std::string* name = nullptr);
    void fpga_clock_wizard();
    void fpga_ip_regenerate();
    void fpga_import_xpr();

private:
    struct FpgaGenUi;
    AppCore& core_;
    std::shared_ptr<FpgaGenUi> fpgagen_;
};

}  // namespace blit
