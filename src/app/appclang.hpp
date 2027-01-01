#pragma once
// C and C++ with the file's own compile command (appclang.cpp): compile
// this file, a header's context, define sets, the includes' tree and who
// includes a header, a macro expanded, a struct's layout, the compiler's
// fixes: a feature of its own, through the parts of AppCore it takes.
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "frameaccess.hpp"
#include "lspaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "viewaccess.hpp"
#include "workspace.hpp"

namespace blit {

struct LspServer;
struct RecordLayout;

class ClangFeature {
public:
    ClangFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, LspAccess& code,
                 FrameAccess& frame, ViewAccess& views)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), code_(code), frame_(frame),
          views_(views) {}
    // A file's own compile command (a header's: its context's).
    struct CppCommand {
        std::vector<std::string> words;
        std::string dir, source, db;  // source: the file the command compiles (a header's context)
        bool header = false;
    };
    bool cpp_command(const std::string& file, CppCommand* out, std::string* why, bool as_header);
    std::vector<std::string> define_flags();  // the define set chosen (.blit/defines.json)
    void compile_this_file();
    void compile_command_show();
    void includers_show();
    void include_tree_show();
    void header_context_pick();
    void clangd_overrides(LspServer* s, const std::string& folder);
    void define_set_pick();
    void macro_expand_here();
    void struct_layout_show();
    bool struct_layout_ask(const Doc& d, const std::vector<std::string>& names, const std::vector<std::string>& types, const std::string& tag,
                           std::function<void(std::vector<RecordLayout>, std::string)> then, std::string* why, std::string* note = nullptr);  // (note: as FileCompile::note)
    i64 build_problem_here();
    void overload_table_show();
    void build_fix_apply();
    void build_output_show();
    void include_unused_remove();
    std::string dump();

private:
    struct ClangUi;
    ClangUi& ui();
    void include_index_then(std::function<void()> then);
    void header_context_tell(const std::string& header);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    LspAccess& code_;
    FrameAccess& frame_;
    ViewAccess& views_;
    std::shared_ptr<ClangUi> clang_;
};

}  // namespace blit
