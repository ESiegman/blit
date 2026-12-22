#pragma once
// "Wrap the lines in variants", "Switch the variant", where a build came
// from and benchmark results kept and compared (appvariant.cpp,
// appprov.cpp, appbenchres.cpp): a feature of its own, through the parts of
// AppCore it takes.
#include "bufferaccess.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

// What benchmark results were made at: the commit checked out in a folder
// ("" for none), whether its files had changed since, the machine's power state.
struct BenchAt {
    std::string commit, power;
    bool dirty = false;
};

class VariantFeature {
public:
    VariantFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace)
        : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace) {}
    void bench_keep();
    void bench_task_ended(u64 term, const std::string& dir, const std::string& cmd, const std::string& name, i64 started);
    void bench_compare_pick();
    // (These two may be called on any thread, and take a moment: git is asked.)
    static BenchAt bench_at(const std::string& root);
    // Results kept in the project's bench/, named by when and at what they
    // were made (*name), `note`'s lines beside them; false with *err.
    static bool bench_store(const std::string& root, const std::string& from, const std::string& text, const char* ext, const BenchAt& at, const std::string& note, std::string* name, std::string* err);
    void wrap_lines();
    void switch_pick();
    void prov_ended(const std::string& dir, const std::string& cmd, const std::string& name, int status, i64 started);
    void prov_where();

private:
    static std::string bench_power();
    void bench_keep_text(const std::string& from, const std::string& text, bool lines = false);
    void bench_compare_files(const std::string& base, const std::string& now);
    std::string variants_active(const std::string& path);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    u32 bench_compares_ = 0;
    std::string bench_variants_;
};

}  // namespace blit
