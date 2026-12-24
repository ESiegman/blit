#include "appteststress.hpp"

#include <SDL3/SDL.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <random>
#include <utility>

#include "build.hpp"
#include "buildaccess.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "jstests.hpp"
#include "look.hpp"
#include "panelhost.hpp"
#include "projenv.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "termaccess.hpp"
#include "workspace.hpp"

namespace blit {

namespace {

constexpr u64 kReportMost = 64u << 20;
constexpr size_t kReadAsItGoes = 300;  // (failures: the rest are read once it has ended)
constexpr std::string_view kSeedWord = "$BLIT_TEST_SEED";

// A path as its own machine names it: without ssh://host.
std::string on_host(const std::string& path) {
    std::string host, there;
    return split_remote(path, &host, &there) ? there : path;
}

std::string here(const std::string& path) { return sh_word(on_host(path)); }

std::string env_words(const std::vector<std::string>& env) {
    std::string out;
    for (const std::string& e : env) out += " " + sh_word(e);
    return out.empty() ? out : "env" + out + " ";
}

// Why a test cannot be run beside itself ("": it can).
std::string why_not(const TestCase& t) {
    switch (t.runner) {
        case TestCase::kCTest:
        case TestCase::kFramework: return t.command.empty() ? t.name + " has no program to run" : "";
        case TestCase::kPytest:
        case TestCase::kSuite: return "";
        case TestCase::kHardware: return t.name + " has one board, which one run at a time can use: Run the test until it fails runs it again and again";
        case TestCase::kOutput: return t.name + " is a task's: blit cannot run it by itself";
        case TestCase::kFormal:
        case TestCase::kHdl: break;
    }
    if (t.adapter && !t.adapter->suite) return t.adapter->build(t).empty() ? t.name + " has no program of its own to run (a documentation test)" : "";
    return t.name + "'s runner builds and runs in one folder, so two runs at once would spoil each other's: Run the test until it fails runs it again and again";
}

}  // namespace

TestStress::TestStress(PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, TermAccess& terms, StressHooks hooks)
    : panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), terms_(terms), hooks_(std::move(hooks)) {}

std::string TestStress::name() const {
    if (of_.tests.empty()) return {};
    const std::string& n = of_.tests[0].name;
    if (of_.tests.size() == 1) return n;
    return n.substr(0, n.find('[')) + " (" + std::to_string(of_.tests.size()) + " tests)";
}

// The folder for temporary files where the tests run, as blit names it.
std::string TestStress::tmp() const {
    std::string host, there;
    if (split_remote(of_.root, &host, &there)) {
        std::string in;
        const std::shared_ptr<Remote> r = remote_for(of_.root, &in);
        return remote_path(host, r && !r->cache().empty() ? r->cache() : std::string("/tmp"));
    }
    std::error_code ec;
    std::string t = std::filesystem::temp_directory_path(ec).string();
    while (t.size() > 1 && t.ends_with('/')) t.pop_back();
    return t.empty() ? "/tmp" : t;
}

// The folder of the pytest plugin that takes the seed: in blit's cache there,
// kept (a seed is debugged after the runs' own folder has gone).
std::string TestStress::seed_plugin() const { return (is_remote(of_.root) ? tmp() : cache_dir()) + "/pytest-seed"; }

void TestStress::work(std::function<std::function<void()>(std::stop_token)> job) {
    if (!is_remote(of_.root) || !tasks_.remote_errand(job)) tasks_.job(std::move(job));
}

// ---------------------------------------------------------------- asked for

void TestStress::ask(StressOf of) {
    if (of.tests.empty()) return;
    for (const TestCase& t : of.tests)
        if (const std::string why = why_not(t); !why.empty()) return status_.notify(why, 1);
    const TestCase& a = of.tests[0];
    if (std::ranges::any_of(of.tests, [&](const TestCase& t) { return t.runner != a.runner || t.dir != a.dir || t.group != a.group || t.framework != a.framework || (t.runner == TestCase::kFramework && t.command[0] != a.command[0]); }))
        return status_.notify("Stress one test (the cursor on it, or it chosen in the Tests tab)");
    if (of.tests.size() > 1 && a.adapter) return status_.notify("Stress one test (the cursor on it, or it chosen in the Tests tab)");
    asked_ = std::move(of);
    StressAsk offered = ask_;
    if (!has_ask_) {
        const Config& c = workspace_.config();
        offered.runs = static_cast<u32>(c.test_stress_runs);
        offered.per_core = c.test_stress_jobs == 0;
        offered.at_once = static_cast<u32>(std::max(1, c.test_stress_jobs));
        offered.seconds = static_cast<u32>(c.test_stress_seconds);
    }
    // (A test that CTest keeps from running beside others: offered one at a time.)
    std::string alone;
    for (const auto& [prop, value] : asked_.tests[0].ctest_shared)
        if (prop == "RESOURCE_LOCK" || (prop == "RUN_SERIAL" && value != std::vector<std::string>{"FALSE"})) alone = prop;
    if (!alone.empty()) offered.per_core = false, offered.at_once = 1;
    question(stress_ask_text(offered), {});
    if (!alone.empty()) status_.find_ask_footer("one at a time, as it has " + alone);
}

void TestStress::question(const std::string& typed, const std::string& wrong) {
    status_.ask("Stress " + asked_.tests[0].name, typed, [this](const std::string& answer) {
        StressAsk a = has_ask_ ? ask_ : StressAsk{};
        std::string why;
        if (!stress_ask_read(answer, &a, &why)) return question(answer, why);
        ask_ = a;
        has_ask_ = true;
        if (readying_ || reading_ || ending_ || !hooks_.may_run()) return;
        of_ = asked_;
        begin(a, std::random_device{}() % kStressSeeds + 1, false);
    });
    if (wrong.empty()) status_.find_ask_footer("or: 8 at once, 4 busy, count every failure");
    else status_.find_ask_footer(wrong, true);
}

// Run: what it needs built first, then its files written, then the terminal.
void TestStress::begin(StressAsk ask, u32 seed, bool same, int again) {
    if (busy() || running() || !hooks_.may_run()) return;
    Going g;
    g.plan.ask = ask;
    g.plan.seed = seed;
    g.plan.same = same;
    g.plan.show = again >= 0;
    g.plan.before = of_.before, g.plan.after = of_.after;
    g.plan.mark = "blit-" + std::to_string(::getpid()) + "-" + std::to_string(++made_);
    g.dir = tmp() + "/blit-stress-" + std::to_string(::getpid()) + "-" + std::to_string(made_);
    g.plan.dir = on_host(g.dir);
    g.again = again;
    const TestCase& t = of_.tests[0];
    // (Vitest and Jest compile what they run; an HDL design's folder's build
    // is its bitstream's, which no pytest test waits for.)
    if (t.runner == TestCase::kSuite || t.adapter || (t.runner == TestCase::kPytest && build_.lab_hdl())) return make(std::move(g));
    build_.build_first("the test", [this, g] { make(g); });
}

// An adapter's test (Rust's): its program built, to be run by itself.
void TestStress::make(Going g) {
    readying_ = true;
    const TestCase t = of_.tests[0];
    if (!t.adapter) return write(std::move(g), {}, {});
    std::string host, there;
    split_remote(t.dir, &host, &there);
    status_.notify("Building " + t.group + "\xE2\x80\xA6");
    const std::string cmd = project_env_exports(project_env(t.dir).vars) + "cd " + here(t.dir) + " && " + t.adapter->build(t);
    tasks_.host_run(host, {"sh", "-c", cmd}, host.empty() ? t.dir : std::string(), [this, t, g = std::move(g)](int status, const std::string& out, const std::string& err) {
        std::vector<std::string> env;
        const std::string program = t.adapter->built(t, out, &env);
        if (status == 0 && !program.empty()) return write(g, program, std::move(env));
        readying_ = false;
        status_.notify("Cannot run " + t.name + ", its program does not build: " + runner_said_line(err.empty() ? out : err), 1);
    });
}

// One run's command, as sh takes it.
std::string TestStress::command(const Going& g, const std::string& program, const std::vector<std::string>& env) const {
    const TestCase& t = of_.tests[0];
    const BuildTask* const config = build_.run_config();
    const std::string given = config ? env_words(config->env) : std::string();
    const auto cd = [](const std::string& dir) { return "cd " + here(dir) + " && "; };
    std::string seed;
    for (const std::string& a : stress_seed_args(of_.framework, std::string(kSeedWord))) seed += " \"" + a + "\"";
    if (t.runner == TestCase::kPytest) {
        const std::string mine = std::string(kRunFolder.substr(0, kRunFolder.size() - 1));  // ("$BLIT_RUN_DIR, its quote still open)
        std::string out = cd(of_.root) + given + "PYTHONPATH=" + here(seed_plugin()) + "\"${PYTHONPATH:+:$PYTHONPATH}\" HYPOTHESIS_STORAGE_DIRECTORY=" + mine + "/hypothesis\" " + of_.pytest +
                          " -q -p blit_seed --basetemp=" + mine + "/pytest\" -o cache_dir=" + mine + "/cache\"";
        if (const std::string& more = workspace_.config().python_pytest_args; !more.empty()) out += " " + more;
        for (const TestCase& one : of_.tests) out += " " + sh_word(one.id);
        return out;
    }
    if (t.runner == TestCase::kSuite) {
        const JsRunner* const r = js_runner(t.framework);
        if (!r) return "false";
        std::vector<std::vector<std::string>> names;
        for (const TestCase& one : of_.tests) names.push_back(one.names);
        static constexpr std::string_view kReport = "BLIT-RUN-DIR";  // (put in after the words are quoted)
        std::string out = cd(t.dir) + js_path_sh() + given + r->package;
        for (std::string a : r->run({t.file}, js_names_pattern(names), std::string(kReport) + "/report.json", {})) {
            if (const size_t at = a.find(kReport); at != std::string::npos) out += " \"" + a.replace(at, kReport.size(), "$BLIT_RUN_DIR") + "\"";
            else out += " " + sh_word(a);
        }
        return out + seed;
    }
    if (t.adapter) {
        std::string out = cd(t.home.empty() ? t.dir : t.home) + given + env_words(env) + sh_word(program);
        for (size_t i = 1; i < t.command.size(); ++i) out += " " + sh_word(t.command[i]);
        return out;
    }
    if (t.runner == TestCase::kFramework) {
        std::vector<std::string> ids;
        for (const TestCase& one : of_.tests) ids.push_back(one.id);
        std::string out = cd(t.cwd.empty() ? t.dir : t.cwd) + given + ctest_env_words(t) + here(t.command[0]);
        for (const std::string& a : framework_args(t.framework, ids, {})) out += " " + sh_word(a);
        return out + seed;
    }
    const std::string own = std::string(kRunFolder) + "/ctest";
    return "mkdir -p " + own + " && cp " + sh_word(g.plan.dir + "/CTestTestfile.cmake") + " " + own + "/ && " + given + "ctest --test-dir " + own + " --output-on-failure";
}

void TestStress::write(Going g, std::string program, std::vector<std::string> env) {
    readying_ = true;
    const bool ctest = of_.tests[0].runner == TestCase::kCTest;
    g.plan.command = command(g, program, env);
    const std::string plugin = seed_plugin();
    work([this, g = std::move(g), of = of_, ctest, plugin](std::stop_token) -> std::function<void()> {
        std::string err, framework = of.framework;
        std::vector<std::pair<std::string, std::string>> files = stress_files(g.plan);
        if (ctest) {
            // (Which framework its program is, by the words in it: GoogleTest
            // takes its seed from the environment, the others as an argument.)
            std::vector<TestCase> there = of.tests;
            for (TestCase& t : there) {
                for (std::string& w : t.command) w = on_host(w);
                t.cwd = on_host(t.cwd);
            }
            const std::vector<std::string>& cmd = there[0].command;
            std::vector<std::string> unused;
            std::string emulator;
            if (const size_t at = ctest_launcher(cmd, &unused, &emulator); at < cmd.size()) {
                std::string said;
                fs_run(of.root, "p=" + sh_word(cmd[at]) + "; if grep -a -q gtest_list_tests \"$p\"; then echo GoogleTest; elif grep -a -q list-test-cases \"$p\"; then echo doctest; "
                                "elif grep -a -q -e --rng-seed \"$p\"; then echo Catch2; fi 2>/dev/null; true", &said);
                while (!said.empty() && said.back() == '\n') said.pop_back();
                framework = said;
            }
            std::vector<const TestCase*> which;
            for (const TestCase& t : there) which.push_back(&t);
            files.emplace_back("CTestTestfile.cmake", stress_ctest_file(which, stress_seed_args(framework, "$ENV{BLIT_TEST_SEED}")));
        }
        // (Here, in a folder that others can write in: a new one, never one already there.)
        bool ok = is_remote(g.dir) ? fs_mkdirs(g.dir, &err) : ::mkdir(g.dir.c_str(), 0700) == 0;
        if (!ok && err.empty()) err = std::strerror(errno);
        for (const auto& [file, text] : files) ok = ok && fs_write(g.dir + "/" + file, text, &err);
        if (ok && of.tests[0].runner == TestCase::kPytest) ok = fs_mkdirs(plugin, &err) && fs_write(plugin + "/blit_seed.py", kStressPytest, &err);
        return [this, g, ok, err, framework] {
            readying_ = false;
            if (!ok) return status_.notify("Cannot write the runs' folder " + g.dir + ": " + err, 1);
            of_.framework = framework;
            going_ = g;
            if (g.again < 0) {
                state_ = {};
                state_.name = name();
                state_.ask = g.plan.ask;
                state_.seed = g.plan.same ? g.plan.seed : 0;
                open();
            }
            term_ = terms_.term_run(of_.root, "sh " + here(g.dir + "/run.sh"), "Stress: " + name());
            if (!term_) return;
            hooks_.began(term_);
        };
    });
}

// ---------------------------------------------------------------- as it goes

void TestStress::heard(const std::string& count) {
    StressCount c;
    if (!term_ || going_.again >= 0 || !stress_count_read(count, &c)) return;
    state_.count = c;
    if (c.failed > state_.failures.size()) read_more();
    fill();
}

// The failures written down since, read while the runs go on.
void TestStress::read_more() {
    if (reading_ || ending_ || state_.failures.size() >= kReadAsItGoes) return;
    reading_ = true;
    work([this, dir = going_.dir, made = made_](std::stop_token) -> std::function<void()> {
        std::string text;
        fs_read(dir + "/report", &text, kReportMost);
        std::vector<StressFailure> found = stress_report_read(text);
        return [this, found = std::move(found), made]() mutable {
            reading_ = false;
            if (made != made_ || !term_ || found.size() <= state_.failures.size()) return;
            state_.failures = std::move(found);
            fill();
        };
    });
}

// Its terminal has ended: whatever is left of the runs ended (run.sh has,
// unless it was killed), what they wrote read, and their folder taken away.
void TestStress::ended() {
    if (!term_) return;
    term_ = 0;
    ending_ = true;
    work([this, dir = going_.dir, root = of_.root](std::stop_token) -> std::function<void()> {
        std::string sum, report, out;
        fs_run(root, "sh " + here(dir + "/sweep.sh"), &out, 30'000);
        fs_read(dir + "/sum", &sum, 4096);
        fs_read(dir + "/report", &report, kReportMost);
        fs_run(root, "d=" + here(dir) + "; chmod -R u+rwx \"$d\"; rm -rf \"$d\"", &out, 60'000);
        std::vector<StressFailure> found = stress_report_read(report);
        return [this, sum, found = std::move(found)]() mutable {
            ending_ = false;
            StressCount c = going_.again >= 0 ? StressCount{} : state_.count;
            if (!stress_count_read(sum, &c)) c.how = 's';  // (killed: as far as it had said)
            if (going_.again >= 0) {
                const std::string how = c.failed ? "failed" : c.ended ? "passed" : "stopped";
                const u32 run = static_cast<u32>(going_.again);
                std::erase_if(state_.again, [&](const auto& a) { return a.first == run; });
                state_.again.emplace_back(run, how);
                status_.notify(name() + " with seed " + std::to_string(going_.plan.seed) + ": " + how);
                return fill();
            }
            state_.count = c;
            state_.failures = std::move(found);
            hooks_.took(of_, state_);
            status_.notify(c.how == 'b' ? "What " + name() + " needs set up first failed: it was not run" : name() + ": " + stress_sum(c) + (c.how == 's' ? ", then stopped" : ""), c.failed ? 1 : 0);
            fill();
        };
    });
}

// ---------------------------------------------------------------- its tab

void TestStress::open() {
    Doc* const d = panels_.view_open(&page_, "Stress test");
    if (!d) return;
    d->title = "Stress: " + name();
    d->no_numbers = true;
    d->style_bits[5] = kInkAdded << kCellInkShift;
    d->style_bits[6] = kInkDiagnostic << kCellInkShift;
    rows_.clear();
    fill();
}

void TestStress::fill() {
    if (!page_ || !panels_.tab_open(page_)) return;
    // (The first failure's seed chosen as it comes, unless the cursor is on one.)
    const i64 at = panels_.tab_cursor_line(page_);
    const bool chosen = at >= 0 && static_cast<size_t>(at) < rows_.size() && rows_[static_cast<size_t>(at)].failure >= 0;
    StressPage p = stress_page(state_);
    i64 line = -1;
    if (!chosen)
        for (size_t i = 1; i < p.rows.size() && line < 0; ++i)
            if (p.rows[i].failure >= 0 && p.rows[i - 1].failure >= 0) line = static_cast<i64>(i);
    rows_ = std::move(p.rows);
    panels_.view_fill(page_, std::move(p.text), std::move(p.off), std::move(p.style), line, 0);
    status_.redraw();
}

bool TestStress::key(const SDL_KeyboardEvent& k) {
    if (!page_ || !panels_.tab_in_front(page_)) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT) || !panels_.view_keys()) return false;
    const bool enter = k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER;
    if (!enter && k.key != SDLK_X && k.key != SDLK_D && k.key != SDLK_V && k.key != SDLK_S && k.key != SDLK_A && k.key != SDLK_E) return false;
    panels_.key_taken();
    if (k.key == SDLK_S) {
        if (running()) hooks_.stop();
        else status_.notify("No runs are going on");
        return true;
    }
    if (k.key == SDLK_E) return ask(of_), true;
    if (k.key == SDLK_A) return begin(state_.ask, state_.seed ? state_.seed : std::random_device{}() % kStressSeeds + 1, state_.seed != 0), true;
    const i64 at = panels_.tab_cursor_line(page_);
    const int which = at >= 0 && static_cast<size_t>(at) < rows_.size() ? rows_[static_cast<size_t>(at)].failure : -1;
    if (which < 0 || static_cast<size_t>(which) >= state_.failures.size()) return status_.notify(state_.failures.empty() ? "No run has failed" : "Put the cursor on a failure's line"), true;
    const StressFailure& f = state_.failures[static_cast<size_t>(which)];
    if (k.key == SDLK_V) {
        hooks_.show(of_.tests[0], f);
    } else if (k.key == SDLK_D) {
        const std::string seed = std::to_string(f.seed);
        hooks_.debug(of_.tests[0], {stress_seed_args(of_.framework, seed), stress_seed_env(seed), seed_plugin()});
    } else if (enter) {
        StressAsk one = state_.ask;
        one.runs = one.at_once = 1, one.per_core = false, one.busy = 0;
        begin(one, f.seed, true, static_cast<int>(f.run));
    } else {
        begin(state_.ask, f.seed, true);
    }
    return true;
}

std::string TestStress::dump() const { return page_ && panels_.tab_open(page_) ? panels_.tab_text(page_) : std::string("no stress test shown"); }

}  // namespace blit
