#pragma once
// C and C++ projects' tools around the build (appcxxtools.cpp): CMake's
// cache, variables, generator expressions and targets; Conan; a compiler
// cache's hits; ELF files; undefined references: a feature of its own,
// through the parts of AppCore it takes.
#include <memory>
#include <string>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "frameaccess.hpp"
#include "inputaccess.hpp"
#include "panelhost.hpp"
#include "sessionaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "viewaccess.hpp"
#include "workspace.hpp"

namespace blit {

class CxxToolsFeature {
public:
    CxxToolsFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build,
                    FrameAccess& frame, InputAccess& input, SessionAccess& session, ViewAccess& views)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), frame_(frame), input_(input),
          session_(session), views_(views) {}
    void cmake_cache_show();
    void cmake_variable_show();
    void genex_eval_here();
    void cmake_targets_show();
    void cmake_add_to_target();
    void conan_install();
    void cache_stats_before(const std::string& dir, const std::string& cmd);  // (before the run is started)
    void cache_stats_start(u64 doc);  // (and once it has its terminal)
    void cache_stats_end(u64 doc);
    void elf_inspect(const std::string& path = {});
    void elf_compare(const std::string& a = {}, const std::string& b = {});
    void link_symbol_find();
    std::string cxxtools_dump();

private:
    void cmake_cache_edit(const std::string& name);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    FrameAccess& frame_;
    InputAccess& input_;
    SessionAccess& session_;
    ViewAccess& views_;
    std::shared_ptr<struct CxxToolsUi> cxxtools_;
};

}  // namespace blit
