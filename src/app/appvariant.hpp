#pragma once
// "Wrap the lines in variants", "Switch the variant", where a build came
// from and benchmark results kept and compared (appvariant.cpp,
// appprov.cpp, appbenchres.cpp): a feature of its own, through the parts of
// AppCore it takes.
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "benchres.hpp"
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
    void prov_ended(const std::string& dir, const std::string& cmd, const std::string& name, int status, i64 started, const std::vector<std::string>& env);  // (env: whose values are not kept, runfeed.hpp)
    void prov_where();

private:
    static std::string bench_power();
    // Results to keep: a file's (read on the worker), or a text already had.
    struct BenchFrom {
        std::string name, text;  // (name: the file's path, or what it is said to be from)
        bool lines = false;      // (a run a line)
    };
    void bench_keep_all(std::vector<BenchFrom> from, const std::string& note, std::function<void()> none);
    void bench_keep_output(u64 term, const std::string& name, const std::string& note);
    struct BenchFile {
        std::string name, power, why;
        std::vector<BenchRun> runs;
        std::vector<std::string> names;
    };
    static std::shared_ptr<const BenchFile> bench_file(const std::string& path);
    void bench_compare_files(const std::shared_ptr<const BenchFile>& b, const std::string& now_path);
    std::function<void()> bench_compared(const BenchFile& b, const BenchFile& n, u32 nth);
    // What starts a comment in the code at the cursor ("": nothing does, said).
    std::string comment_here();
    std::string variants_active(const std::string& path);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    u32 bench_compares_ = 0;
};

}  // namespace blit
