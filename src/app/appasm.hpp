#pragma once
// "Compile to assembly", the ISA tabs and the GPU kit (appasm.cpp, appisa.cpp,
// appgpukit.cpp): a feature of its own, through the parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <array>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "asm.hpp"
#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "docsaccess.hpp"
#include "frame.hpp"
#include "frameaccess.hpp"
#include "inputaccess.hpp"
#include "layoutaccess.hpp"
#include "lspaccess.hpp"
#include "panelhost.hpp"
#include "perfaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"
#include "writeaccess.hpp"

namespace blit {

struct AsmMade;
struct GpuRegisters;  // (gpucode.hpp)
struct GpuVendor;     // (gpucode.hpp)
struct TritonKernel;  // (triton.hpp)

class AsmFeature {
public:
    AsmFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, LspAccess& code,
               DocsAccess& pages, PerfAccess& perf, FrameAccess& frame, LayoutAccess& layout, InputAccess& input, WriteAccess& writes)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), code_(code), pages_(pages), perf_(perf),
          frame_(frame), layout_(layout), input_(input), writes_(writes) {}
    void compilers_compare();
    void compilers_add(const std::string& cc = {}, const std::string& options = {});  // a column more: a compiler, or one again with other options
    void compilers_remove();  // the column in front (or one chosen) taken out
    void asm_open(bool preprocessed = false);
    // "Show the compiler's IR beside the file": one of the IRs there are
    // adapters for (ir.hpp), chosen; and its debug information shown or not.
    void ir_open(bool trees = false);  // (or a compiler's syntax tree: "Show the compiler's syntax tree beside the file")
    void ir_open(const struct IrChoice& what);
    void ir_debug_info();
    // The tab with the IR of the file in front (or of the one it is made of;
    // an IR's own file: itself), opened beside it if there is none, as the
    // file's own compiler makes it (0: there can be none, said).
    u64 ir_tab();
    void panes_open();  // "Show the source, its IR and its assembly side by side"
    void asm_options(const std::string& of = {});  // (of: the file, where the tab in front is a feature's that AsmFeature does not know)
    void asm_mangled();
    Doc* asm_tab_of(Doc* d);
    // How a file is compiled (appfilecompile.hpp), a HIP file's as its GPU
    // code is, given on the main thread.
    void compile_command(const std::string& path, std::function<void(struct FileCompile)> then);
    struct FileCompile compile_of(const std::string& path, std::vector<std::string> command, std::string dir);  // (by a command found already)
    void analyze(bool whole);
    void asm_saved(const std::string& path);
    void asm_marks(FrameDesc& fd);
    std::string asm_dump(const std::string& arg = {});
    void isa_marks(FrameDesc& fd);
    bool isa_key(const SDL_KeyboardEvent& k);
    // "Check the file's GPU kernels" (appkernelcheck.cpp): the ISA tab's of
    // the file in front, or the one in front, opened beside it if there is
    // none; what is found is listed as problems.
    void kernels_check();
    bool kernels_checked_key(int by);  // (]w and [w: the next and the one before in the ISA tab in front)
    std::string kernels_dump();        // (the tests: the marks after the front file's lines)
    void isa_binary_pick();
    void isa_binary_open(const std::string& program, const std::string& arch);
    std::string isa_dump();
    std::string isa_labels_dump();
    const std::vector<struct KernelResources>* isa_resources_of(const std::string& file);  // (a file's kernels' resources, if known)
    std::string gpu_choice_root() const;
    void gpu_rocm_choose();
    void gpu_archs_choose();
    void gpu_hip_pass_toggle();
    std::string gpu_hip_pass(std::string* arch);
    void gpu_devices_choose();
    void gpu_devices_set(const std::string& root, std::string ids);
    std::string gpu_devices_chosen() const;
    void isa_occupancy();
    void gpu_access();  // "Work out a GPU memory access…"
    void gpu_specs();
    void isa_next_form();  // (the vendor's next kind of code: SASS, then PTX)
    void isa_compare_before();
    void isa_compare_kernels();
    std::string isa_insn_note(const Doc& d, const std::string& line);
    void hipify_preview();
    bool gpukit_key(const SDL_KeyboardEvent& k);
    void port_lint();
    void sweep_ask(bool kernels = false);
    void sweep_stop();
    bool sweep_running() const;
    std::string sweep_pareto_dump();
    std::string gpukit_dump(const std::string& what);
    void gpu_run_ended(u64 term, const std::string& dir, const std::string& cmd, int status, bool stopped, i64 started_at);
    // Triton's kernels (apptriton.cpp): one of its cache chosen, its GPU code
    // shown beside the Python, or (`follow`) a stage of its compile between
    // the two; another of its stages, chosen, or the next (the one before).
    void triton_pick(bool follow = false);
    void triton_stage_pick();
    void triton_stage_step(int by);
    bool triton_key(const SDL_KeyboardEvent& k);

private:
    void compilers_compare_with(const std::vector<std::string>& compilers);
    std::vector<std::string> compilers_found(std::vector<std::string>* called);
    struct OwnCompilers own_programs();
    Doc* compilers_column(Doc& src, const std::string& cc, const std::vector<std::string>& extra, Pane* left);
    void asm_ask(Doc& d);
    void asm_run(Doc& d, struct FileCompile c, std::string text = {});
    void asm_said(Doc& d, const std::string& why);  // (in place of its text)
    void asm_compile(Doc& d, std::vector<std::string> argv, std::string dir);
    void ir_known(u64 ir, bool another);
    void ir_look(Doc& d, std::vector<std::string> argv, std::string dir);
    u64 tab_beside(AsmKind kind, const struct IrAdapter* ir, size_t form, bool pick = false);
    std::string whose_command(const struct AsmTab& t, const std::vector<std::string>& argv, bool by);
    void isa_fill(Doc& d, i64 to = -1);  // (to: the line its cursor goes to)
    void isa_resources_seen(const std::vector<struct KernelResources>& res);
    void isa_binary_ask(Doc& d);
    void isa_binary_take(Doc& d, struct GpuListing l, struct GpuChecked checked);
    void kernels_said(Doc& d);  // (what was found, as problems)
    static std::string gpu_failed(const GpuVendor& v, int code, const std::string& err, const std::string& why, const std::string& host);
    void isa_build_output(u64 term, const std::string& dir);
    std::string gpu_project_archs() const;  // (those chosen for the project, ";" between them)
    std::string gpu_project_arch() const;   // (the first of them)
    const std::string* machine_arch(std::function<void()> again);
    std::vector<std::string> gpu_sh(const std::string& script, std::vector<std::string> args = {});
    void gpu_choice_set(const std::string& root, const std::string& what, const std::string& value);
    void isa_occupancy_show(const std::string& line);
    void gpu_access_show(const std::string& line);
    void gpu_specs_fill();
    void isa_made(u64 doc, const std::string& text);
    void isa_diff_show(u64 from, const std::string& title, const std::string& was, const std::string& now, const GpuRegisters* now_written = nullptr);  // (now_written: how `now` writes its registers, where another vendor's)
    std::string isa_insn_doc(const Doc& d, const std::string& line, std::string* mnemonic);
    void port_lint_text(const std::string& path, const std::string& text, bool say_none = false);
    void sweep_start(const struct Sweep& sw, const std::string& pattern);
    void sweep_fill();
    void sweep_done();
    void gpu_kernel_log(u64 term, const std::string& dir, bool failed, i64 started_at);
    static bool triton_source(const Doc& d);
    void triton_open(std::shared_ptr<const TritonKernel> k, bool follow, bool stay);
    void triton_stage_set(Doc& d, size_t stage);
    Doc* triton_tab();
    void isa_forget(u64 doc);  // (what its code was before: not one to compare it with)
    BufferAccess& docs_;
    PanelHost& panels_;
    void asm_taken(AsmMade& m);
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    LspAccess& code_;
    DocsAccess& pages_;
    PerfAccess& perf_;
    FrameAccess& frame_;
    LayoutAccess& layout_;
    InputAccess& input_;
    WriteAccess& writes_;
    std::shared_ptr<struct IsaUi> isa_;
    std::shared_ptr<struct GpuKitUi> gpukit_;
    bool sweep_kernels_ = false;  // (the sweep being asked for traces its kernels)
    int stage_bracket_ = 0;  // (] or [ typed in a tab of a kernel's stage: p next)
    int isa_bracket_ = 0;  // (] or [ typed in an ISA tab: s next)
    std::vector<GridDeco> asm_decos_[kMaxViews];
    std::array<u64, 4> asm_seen_{};
    std::string lit_;  // (the tests: the nodes and the source's text the last frame lit for a syntax tree)
};

}  // namespace blit
