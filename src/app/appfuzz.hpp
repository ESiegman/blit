#pragma once
// "Fuzz the design with coverage (Verilator)…" (appfuzz.cpp): a feature of its
// own, through the parts of AppCore it takes.
#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "hdlaccess.hpp"
#include "status.hpp"
#include "workspace.hpp"

namespace blit {

class FuzzFeature {
public:
    FuzzFeature(BufferAccess& docs, Status& status, Workspace& workspace, BuildAccess& build, HdlAccess& hdl_tools)
        : docs_(docs), status_(status), workspace_(workspace), build_(build), hdl_tools_(hdl_tools) {}
    void hdl_fuzz();  // "Fuzz the design with coverage (Verilator)…"
    void ended(const std::string& dir, const std::string& name, int status);

private:
    void hdl_fuzz_ask(const std::string& top, const std::string& start);
    void hdl_fuzz_run(const std::string& top, double seconds);
    BufferAccess& docs_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    HdlAccess& hdl_tools_;
};

}  // namespace blit
