#pragma once
// "Choose the simulation configuration…", "Edit the simulation configurations"
// and "Run the simulation…" (appsv.cpp): a feature of its own, through the
// parts of AppCore it takes.
#include <SDL3/SDL_events.h>

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "bufferaccess.hpp"
#include "hdlaccess.hpp"
#include "lspaccess.hpp"
#include "panelhost.hpp"
#include "scriptaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "termaccess.hpp"
#include "viewaccess.hpp"
#include "workspace.hpp"

namespace blit {

class Font;
struct FrameDesc;

class SvFeature {
public:
    SvFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, HdlAccess& hdl_tools, LspAccess& code,
              ScriptAccess& scripts, TermAccess& terms, ViewAccess& views)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), hdl_tools_(hdl_tools), code_(code), scripts_(scripts),
          terms_(terms), views_(views) {}
    std::shared_ptr<const struct FileList> project_list(const std::string& root, std::string* list);  // (the active configuration's lists, put together; null: no .blit/sim.json)
    void config_pick();
    void config_edit();
    void run_ask();
    void run_once(const std::string& test, const std::string& seed);  // (the active configuration)
    void run_ended(u64 doc, int status);  // (build_ended: a run's terminal has ended)
    void regress_pick();
    void regress_stop();
    void regress_runs();
    void regress_fill();
    void log_pick();
    void asserts_here();
    void matrix_show();    // the assertions of a regression's jobs across its seeds (appsvmatrix.cpp)
    void matrix_folder();  // ... of a folder of results
    void cov_pick();
    void cov_marks(FrameDesc& fd, Font& font);  // (each frame) a coverpoint's coverage after its line
    // Whether its tab has been made; a counterexample's dump's failed
    // property, its place (the tests', for "Explain the failed assertion").
    bool started() const { return svui_ != nullptr; }
    void cex_property(const std::string& dump, const std::string& file, u32 line) { cex_props_[dump] = {file, line}; }
    void uvm_classes();
    void uvm_factory();
    void uvm_config_db();
    void uvm_tlm();
    void rand_here();
    void regs_pick();
    void regs_write(bool header);
    void xtrace();
    void why_failed(const std::string& path = {}, i64 at = -1);  // why a signal has its value at the waves' cursor (or at a time)
    void flow();                                       // the handshakes' valid/ready throughput over the waves
    void pipeline();                                   // the pipeline diagram (.blit/pipeline.txt names its stages)
    void explain(const std::string& property = {});    // why the failed assertion failed: the values whose flip makes it pass
    bool key(const SDL_KeyboardEvent& k);
    const struct SimConfigs* configs(const std::string& root, std::string* why);
    std::string dump_text();
    bool busy() const;
    void profile();           // the simulation profiled (Verilator: appsv.cpp, simprof.hpp)

private:
    struct SvUi;
    SvUi& ui();
    void regress_start(const std::string& file);
    void regress_launch(std::vector<struct RegressJob> jobs, const std::string& name, const std::string& file, u32 workers, u32 timeout, const std::string& submit);
    void regress_next();
    std::shared_ptr<class Engine> compile_ways(const struct SimConfig& c, const struct FileList& fl, const std::string& root, const std::string& flat,
                                               std::function<void(std::vector<std::string>)> then);
    void job_again(const struct RegressJob& j, i64 cell = -1);
    void matrix_open(const struct RegressRun& run, const std::string& from, bool live);
    void matrix_folder_read(const std::string& dir);
    void matrix_sync();
    void matrix_read();
    void matrix_again(size_t job, const std::string& log, const std::string& dir, int status);
    void matrix_fill();
    void matrix_marks(FrameDesc& fd, Font& font);
    bool matrix_key(Doc& d, const SDL_KeyboardEvent& k);
    std::string matrix_said(const Doc& d);  // what the grid's cell at the cursor is
    void go_source(const struct SvAct& act, const std::string& near);
    void go_time(const struct SvAct& act);
    void regress_compare_with(const std::string& kept);
    void log_open(const std::string& path, const std::string& title = {}, u32 at = 0);  // (at: the log's line, from 1, the cursor goes to)
    void log_fill(Doc& d, u32 at = 0);
    void log_diff(const std::string& a, const std::string& b);
    void asserts_show(const std::string& output, const std::string& from);
    void waves_flag();  // (the assertions' failures over the waves on show)
    void cov_load(const std::string& path);
    void cov_fill(Doc& d);
    void cov_cross(size_t group, size_t point);
    std::vector<struct SvFile> sources();
    void rand_preview(u64 doc);
    void rand_refill(Doc& d);
    void rand_explain(const std::string& output, const std::string& from);
    void regs_open(const std::string& path);
    void tab_fill(Doc& d, std::string text, std::vector<u32> off, std::vector<u8> style, i64 line);
    void fill(Doc& d, struct SvOut& o, i64 line = -1);
    Doc* show_tab(const std::string& title, u8 kind);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    HdlAccess& hdl_tools_;
    LspAccess& code_;
    ScriptAccess& scripts_;
    TermAccess& terms_;
    ViewAccess& views_;
    std::shared_ptr<SvUi> svui_;
    std::map<std::string, std::pair<std::string, u32>> cex_props_;  // a counterexample's dump: the failed property's place
};

}  // namespace blit
