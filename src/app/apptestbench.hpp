#pragma once
// "Write a cocotb testbench for a module…", "Write a UVM testbench for a
// module…" and "Write a testbench that replays the waves…"
// (apptestbench.cpp): a feature of its own, through the parts of AppCore it
// takes. And where a testbench goes, for the plain ones too (appfpgagen.cpp).
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "hdlaccess.hpp"
#include "pythonaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"
#include "writeaccess.hpp"

namespace blit {

struct HdlModule;
struct ReplayInstance;
struct TbFile;
struct Wave;

// The folder a testbench of the module in `source` goes into: the project's
// tb/ (`root`; null: none open), one beside the source's folder, else the source's.
std::string tb_folder(const std::string* root, const std::string& source);
// A testbench's file added at the end of the project's file list, where it
// has one and does not name it yet ("" or why not).
std::string tb_listed(HdlAccess& hdl_tools, const std::string& path, const std::string& name);

class TestbenchFeature {
public:
    TestbenchFeature(BufferAccess& docs, TaskRunner& tasks, Status& status, Workspace& workspace, HdlAccess& hdl_tools, WriteAccess& writes, PythonAccess& python)
        : docs_(docs), tasks_(tasks), status_(status), workspace_(workspace), hdl_tools_(hdl_tools), writes_(writes), python_(python) {}
    void cocotb();
    void uvm();
    void replay();

private:
    struct Design;
    void choose_module(const std::string& what, bool vhdl, std::function<void(const HdlModule&)> then);
    Design design_of(const HdlModule& m);
    bool write_all(const std::string& what, const std::string& folder, const std::vector<TbFile>& files);
    void write_cocotb(const HdlModule& m);
    void write_uvm(const HdlModule& m);
    void write_replay(const std::shared_ptr<const Wave>& w, const std::string& dump, const ReplayInstance& in, u64 from, u64 to);
    BufferAccess& docs_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    HdlAccess& hdl_tools_;
    WriteAccess& writes_;
    PythonAccess& python_;
    bool replaying_ = false;
};

}  // namespace blit
