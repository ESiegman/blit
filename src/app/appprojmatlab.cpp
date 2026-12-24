// Live values in MATLAB and Octave (appprojlang.hpp): a script, or a
// function on its example, run as typing pauses in a MATLAB of its own that
// cannot change a file (matliverun.hpp), on a copy of the variables it
// names in the workspace of the command window's MATLAB, where there is one.
#include <unistd.h>

#include <atomic>
#include <cstdio>

#include "appprojlang.hpp"
#include "fsio.hpp"
#include "matlabaccess.hpp"
#include "matlive.hpp"
#include "matliverun.hpp"
#include "remote.hpp"
#include "taskrunner.hpp"
#include "workspace.hpp"

namespace blit {

namespace {

class ProjMatlab final : public ProjLanguage {
public:
    ProjMatlab(TaskRunner& tasks, MatlabAccess& matlab, Workspace& workspace) : tasks_(tasks), matlab_(matlab), workspace_(workspace) {}
    ~ProjMatlab() override {
        *alive_ = false;
        if (copy_.empty()) return;
        std::remove((copy_ + ".mat").c_str());
        std::remove((copy_ + ".path").c_str());
    }
    void off() override { drop_runner(); }

    bool target(const std::string& text, u64 line, ProjTarget* t, std::string* why) override {
        const MatliveFile f = matlive_read(text);
        if (f.classdef) return *why = "Live values are for scripts and functions, not a class", false;
        if (f.script) return *t = {}, true;  // (its functions show what they are called with)
        const MatliveFunction* fn = matlive_function_at(f, static_cast<u32>(line));
        if (!fn) return *why = f.functions.empty() ? "There is no code to run yet" : "Put the cursor in a function", false;
        *t = {fn->name, fn->line, fn->last, fn->takes ? std::string() : fn->name + "()"};
        return true;
    }

    // Four steps: the program found and the copy of the code made (a
    // worker), the variables it names copied (the command window's MATLAB),
    // the copy run (a worker), what it wrote down given back.
    void run(ProjAsk ask, std::function<void(ProjValues)> done) override {
        tasks_.job([this, alive = alive_, ask = std::move(ask), done = std::move(done)](std::stop_token) -> std::function<void()> {
            const std::vector<MatliveProgram> all = matlive_programs();
            const MatliveProgram* p = matlive_program(all, ask.text);
            if (!p)
                return [alive, line = ask.line, done] {
                    if (*alive) done({{}, "MATLAB or Octave runs this, and neither is installed here", static_cast<u32>(line), false});
                };
            auto plan = std::make_shared<MatlivePlan>();
            static std::atomic<u64> n{0};
            const std::string name = "blit_live_" + std::to_string(++n);
            *plan = matlive_plan(ask.text, {ask.path, name, ask.name, ask.example, p->engine->octave});
            return [this, alive, program = *p, plan, name, path = ask.path, done] {
                if (*alive) variables(program, plan, {name, plan->code, path, {}, {}}, done);
            };
        });
    }

    u64 pause_ns() const override { return 300'000'000ull; }
    std::string limit() const override { return "run as you pause typing, a second at most, on a copy that cannot change your files or workspace"; }
    std::string waiting() const override { return "starting MATLAB or Octave\xE2\x80\xA6"; }
    u64 stamp() override { return matlab_.matlab_workspace_stamp(); }

private:
    using Done = std::function<void(ProjValues)>;

    static std::string leaf(const char* what) {
        static std::atomic<u64> n{0};
        return cache_dir() + "/matlab/" + what + std::to_string(::getpid()) + "-" + std::to_string(++n);
    }

    void variables(const MatliveProgram& program, const std::shared_ptr<MatlivePlan>& plan, MatliveRun r, const Done& done) {
        const u64 stamp = matlab_.matlab_workspace_stamp();
        if (!stamp || plan->names.empty()) return go(program, plan, std::move(r), done);
        if (copy_.empty()) copy_ = leaf("live-copy-");
        const std::string file = copy_ + ".mat", paths = copy_ + ".path";
        auto with = [this, program, plan, r, done, file, paths](bool copied) mutable {
            if (copied) r.variables = file, r.paths = paths;
            go(program, plan, std::move(r), done);
        };
        if (stamp == copied_ && plan->names == copied_names_) return with(true);
        // (Busy with a run of the user's: the copy there is, until it is not.)
        const bool asked = matlab_.matlab_workspace_copy(file, paths, plan->names, [this, alive = alive_, stamp, names = plan->names, with](bool ok) mutable {
            if (!*alive) return;
            if (ok) copied_ = stamp, copied_names_ = names;
            with(ok);
        });
        if (!asked) with(copied_ != 0);
    }

    void go(const MatliveProgram& program, const std::shared_ptr<MatlivePlan>& plan, MatliveRun r, const Done& done) {
        if (runner_ && runner_->program().program != program.program) drop_runner();
        if (!runner_) {
            const std::string root = workspace_.build_root();
            const std::string cwd = !root.empty() && !is_remote(root) ? root : r.path.substr(0, r.path.rfind('/'));
            runner_ = std::make_shared<MatliveRunner>(program, leaf("live-"), cwd, program_path());
        }
        tasks_.job([this, alive = alive_, runner = runner_, plan, r = std::move(r), done](std::stop_token stop) -> std::function<void()> {
            const MatliveSaid said = runner->run(r, stop);
            ProjValues v;
            bool again = false;
            if (!said.why.empty()) {
                v.error = said.why;
                v.error_line = static_cast<u32>(plan->slots.back().line);
                for (const i32 l : plan->from)
                    if (l >= 0) {
                        v.error_line = static_cast<u32>(l);
                        break;
                    }
            } else {
                MatliveValues m = matlive_values(*plan, said.record, said.gone);
                again = m.slow || said.gone;
                v = {std::move(m.values), std::move(m.error), m.error_line, m.parse};
            }
            return [this, alive, runner, again, v = std::move(v), done] {
                if (!*alive) return;
                // (Stopped, or ended: back at its prompt, or another started, by the next pause.)
                if (again)
                    tasks_.job([runner](std::stop_token s) -> std::function<void()> {
                        std::string why;
                        (void)runner->ready(s, &why);  // (said by the next run)
                        return {};
                    });
                done(v);
            };
        });
    }

    // (Ended on a worker: it may take a moment.)
    void drop_runner() {
        if (!runner_) return;
        tasks_.job([runner = std::move(runner_)](std::stop_token) mutable -> std::function<void()> {
            runner.reset();
            return {};
        });
        runner_.reset();
    }

    TaskRunner& tasks_;
    MatlabAccess& matlab_;
    Workspace& workspace_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);  // (what a worker gives back after this has gone is dropped)
    std::shared_ptr<MatliveRunner> runner_;
    std::string copy_;             // the workspace's copy: this, .mat and .path
    u64 copied_ = 0;               // of which workspace (matlab_workspace_stamp)
    std::vector<std::string> copied_names_;
};

}  // namespace

std::unique_ptr<ProjLanguage> proj_matlab(TaskRunner& tasks, MatlabAccess& matlab, Workspace& workspace) { return std::make_unique<ProjMatlab>(tasks, matlab, workspace); }

}  // namespace blit
