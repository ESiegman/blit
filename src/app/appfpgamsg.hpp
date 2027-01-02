#pragma once
// "Explain this FPGA message", messages hidden by rule and lint waived
// (appfpgamsg.cpp, applintwaive.cpp): a feature of its own, through the parts
// of AppCore it takes.
#include <memory>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "hdlaccess.hpp"
#include "panelhost.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "workspace.hpp"
#include "writeaccess.hpp"

namespace blit {

class FpgaMsgFeature {
public:
    FpgaMsgFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, BuildAccess& build, HdlAccess& hdl_tools,
                   SessionAccess& session, WriteAccess& writes)
        : docs_(docs), panels_(panels), status_(status), workspace_(workspace), build_(build), hdl_tools_(hdl_tools), session_(session), writes_(writes) {}
    void lint_waive();  // "Waive the Verilator warning…": in the source or in the waiver file
    u32 hide(std::vector<BuildProblem>* found);
    void explain(bool all);
    void hide_picked();
    void rules_tcl();

private:
    struct Said;  // what Vivado said in the last run
    void hear(const std::string& root);
    void lint_waive_source(const std::string& path, const std::string& code, u32 line, const std::string& reason, const std::string& until);
    void lint_waive_file(const std::string& path, const std::string& code, u32 line, const std::string& reason, const std::string& until);
    const BuildProblem* problem_here(bool vivado);  // (of Vivado's messages, or of Verilator's warnings)
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    HdlAccess& hdl_tools_;
    SessionAccess& session_;
    WriteAccess& writes_;
    u64 msg_tab_ = 0;
    std::shared_ptr<Said> said_;
};

}  // namespace blit
