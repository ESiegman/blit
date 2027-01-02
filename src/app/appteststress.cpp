#include "appteststress.hpp"

#include <SDL3/SDL.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <random>
#include <utility>

#include "build.hpp"
#include "buildaccess.hpp"
#include "cpptests.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "jstests.hpp"
#include "look.hpp"
#include "panelhost.hpp"
#include "paths.hpp"
#include "projenv.hpp"
#include "remote.hpp"
#include "runresults.hpp"
#include "shell.hpp"
#include "status.hpp"
#include "strutil.hpp"
#include "taskrunner.hpp"
#include "termaccess.hpp"
#include "testresults.hpp"
#include "unittests.hpp"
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

// Why these can only be run one at a time, by their own runner ("": any way).
std::string why_alone(const std::vector<TestCase>& tests) {
    if (tests.empty()) return {};
    const TestCase& a = tests[0];
    if (std::ranges::any_of(tests, [&](const TestCase& t) { return t.runner != a.runner || t.dir != a.dir || t.group != a.group || t.framework != a.framework || (t.runner == TestCase::kFramework && !t.command.empty() && !a.command.empty() && t.command[0] != a.command[0]); }) || (tests.size() > 1 && a.adapter))
        return "these tests are not one program's: one at a time alone";
    switch (a.runner) {
        case TestCase::kCTest:
        case TestCase::kFramework:
            if (!a.command.empty()) return {};
            break;
        case TestCase::kPytest:
        case TestCase::kSuite: return {};
        default: break;
    }
    if (a.adapter && !a.adapter->suite && !a.adapter->build(a).empty()) return {};
    return "its runner builds and runs in one folder: one at a time alone";
}

// Why rr cannot record them ("": nothing known against it; whether it is let to is found out as they start).
std::string why_no_rr(const StressOf& of) {
    for (const TestCase& t : of.tests)
        if (t.runner != TestCase::kFramework && t.runner != TestCase::kCTest) return "rr records a program's own tests or CTest's (C and C++)";
    if (is_remote(of.root)) return "rr records on this machine, and the tests are on another";
    if (!program_on_path("rr").empty()) return {};
#if defined(__APPLE__)
    return "rr records on Linux alone";
#else
    return "rr is not installed";
#endif
}

// A name as one word of a file's.
std::string file_word(const std::string& name) {
    std::string out = name.substr(0, 60);
    for (char& c : out)
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '-' && c != '_') c = '_';
    return out.empty() ? "test" : out;
}

constexpr const char* kWays[] = {"One at a time", "Many at once", "Under rr"};
constexpr const char* kKeptFile = "stress.json";

}  // namespace

std::string test_tmp(const std::string& root) { return private_tmp_on(root); }

TestStress::TestStress(PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, TermAccess& terms, StressHooks hooks)
    : panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), terms_(terms), hooks_(std::move(hooks)) {
    finished_runs().maker("stress", {.again = [this](const FeedRun& r) { again(r); }, .open = [this](const FeedRun& r, const RunFile& f) { open_kept(r, f); }});
}

std::string TestStress::name() const {
    if (!of_.program.empty()) return std::string(path_base(of_.program[0]));
    if (of_.tests.empty()) return state_.name;
    const std::string& n = of_.tests[0].name;
    if (of_.tests.size() == 1) return n;
    return n.substr(0, n.find('[')) + " (" + std::to_string(of_.tests.size()) + " tests)";
}

std::string TestStress::tmp() const { return test_tmp(of_.root); }

// The folder of the pytest plugin that takes the seed: in blit's cache there,
// kept (a seed is debugged after the runs' own folder has gone).
std::string TestStress::seed_plugin() const { return (is_remote(of_.root) ? tmp() : cache_dir()) + "/pytest-seed"; }

void TestStress::work(std::function<std::function<void()>(std::stop_token)> job) {
    if (!is_remote(of_.root) || !tasks_.remote_errand(job)) tasks_.job(std::move(job));
}

// ---------------------------------------------------------------- asked for

void TestStress::ask(StressOf of) {
    if (of.empty()) return;
    for (const TestCase& t : of.tests)
        if (t.runner == TestCase::kOutput) return status_.notify(t.name + " is a task's: blit cannot run it by itself", 1);
    asked_ = std::move(of);
    alone_ = why_alone(asked_.tests), no_rr_ = why_no_rr(asked_);
    const Config& c = workspace_.config();
    // (How long one may take: ten times what it last took where that is more; an hour where its runner builds it too.)
    double took = 0;
    for (const TestCase& t : asked_.tests) took += t.seconds;
    const u32 seconds = std::max({static_cast<u32>(std::max(1, c.test_stress_seconds)), static_cast<u32>(std::min(took * 10, 86'400.0)), alone_.empty() ? 1u : 3600u});
    // (A test that CTest keeps from running beside others: one at a time first.)
    std::string serial;
    for (const TestCase& t : asked_.tests)
        for (const auto& [prop, value] : t.ctest_shared)
            if (prop == "RESOURCE_LOCK" || (prop == "RUN_SERIAL" && value != std::vector<std::string>{"FALSE"})) serial = prop;
    std::vector<StressWay> ways = {StressWay::kOne, StressWay::kMany, StressWay::kRr};
    if (const auto last = std::ranges::find(ways, last_); serial.empty() && !(last_ == StressWay::kMany ? alone_ : last_ == StressWay::kRr ? no_rr_ : std::string()).size()) std::rotate(ways.begin(), last, last + 1);
    std::vector<StressAsk> offered;
    std::vector<std::string> items, notes;
    for (const StressWay w : ways) {
        StressAsk a;
        const bool many = w == StressWay::kMany;
        a.runs = static_cast<u32>(std::max(1, many ? c.test_stress_runs : c.test_repeat));
        a.per_core = many && c.test_stress_jobs == 0;
        a.at_once = static_cast<u32>(many ? std::max(1, c.test_stress_jobs) : 1);
        a.seconds = seconds;
        a.rr = w == StressWay::kRr;
        // (One set to run one at a time is no second way: two, then.)
        if (many && !a.per_core && a.at_once == 1) a.at_once = 2;
        if (const auto had = answers_.find(w); had != answers_.end()) a = had->second, a.seconds = std::max(a.seconds, seconds);
        const std::string& why = many ? alone_ : w == StressWay::kRr ? no_rr_ : std::string();
        offered.push_back(a);
        items.emplace_back(kWays[static_cast<size_t>(w)]);
        std::string note = why.empty() ? stress_ask_text(a) : why;
        // (What the row's own name says is not said again beside it.)
        for (const std::string_view named : {", one at a time", ", under rr"})
            if (const size_t at = note.find(named); why.empty() && !many && at != std::string::npos) note.erase(at, named.size());
        notes.push_back(std::move(note));
    }
    if (!asked_.other.empty()) items.push_back("The program " + std::string(path_base(asked_.other[0])) + ", as F5 runs it"), notes.emplace_back();
    const std::string of_what = asked_.tests.empty() ? std::string(path_base(asked_.program[0])) : asked_.tests.size() == 1 ? asked_.tests[0].name : std::to_string(asked_.tests.size()) + " tests";
    status_.choose("Run " + of_what + " many times", std::move(items), [this, offered](int i) {
        if (i < 0) return;
        if (static_cast<size_t>(i) >= offered.size()) {
            StressOf program;
            program.root = is_remote(asked_.other[0]) == is_remote(asked_.root) ? asked_.root : asked_.other_cwd;
            program.program = asked_.other, program.cwd = asked_.other_cwd;
            return ask(std::move(program));
        }
        if (const std::string why = start(offered[static_cast<size_t>(i)]); !why.empty()) status_.notify(why, 1);
    });
    status_.find_notes(std::move(notes));
    status_.choose_typed([this, offered](const std::string& answer) -> std::string {
        StressAsk a;
        std::string why;
        return stress_answer_read(answer, offered, &a, &why) ? start(a) : why;
    });
    status_.find_ask_footer(serial.empty() ? "or type how: 20 runs, 8 at once, 4 busy, count every failure" : "one at a time first, as it has " + serial);
}

std::string TestStress::start(const StressAsk& a) {
    const StressWay way = stress_way(a);
    if ((way == StressWay::kMany || a.at_once > 1 || a.per_core) && !alone_.empty()) return alone_;
    if (a.rr && !no_rr_.empty()) return no_rr_;
    answers_[way] = a;
    last_ = way;
    if (busy()) return "the last runs are still being read: ask again in a moment";
    if (running() || !hooks_.may_run()) return {};
    of_ = asked_;
    from_file_ = false;
    begin(a, std::random_device{}() % kStressSeeds + 1, false);
    return {};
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
    if (ask.rr) g.plan.rr_dir = cache_dir() + "/rr", g.plan.rr_name = file_word(name());
    g.plan.mark = "blit-" + std::to_string(::getpid()) + "-" + std::to_string(++made_);
    const std::string in = tmp();
    if (in.empty()) return status_.notify("The runs were not started: no folder for what they write (not connected?)", 1);
    g.dir = in + "/blit-stress-" + std::to_string(::getpid()) + "-" + std::to_string(made_);
    g.plan.dir = on_host(g.dir);
    g.again = again;
    if (!of_.program.empty()) return build_.build_first("the program", [this, g] { write(g, {}, {}); });
    if (!why_alone(of_.tests).empty())
        return hooks_.command(of_, [this, g](std::string command) {
            Going theirs = g;
            theirs.given = std::move(command);
            write(std::move(theirs), {}, {});
        });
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
    if (!g.given.empty()) return g.given;
    const std::string rr = g.plan.ask.rr ? std::string(kRrRecord) : std::string();
    if (!of_.program.empty()) {
        std::string out = "cd " + here(of_.cwd) + " && " + rr + here(of_.program[0]);
        for (size_t i = 1; i < of_.program.size(); ++i) out += " " + sh_word(of_.program[i]);
        return out;
    }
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
        std::string out = cd(t.cwd.empty() ? t.dir : t.cwd) + given + ctest_env_words(t, config ? config->env : std::vector<std::string>{}) + rr + here(t.command[0]);
        for (const std::string& a : framework_args(t.framework, ids, {})) out += " " + sh_word(a);
        return out + seed;
    }
    const std::string own = std::string(kRunFolder) + "/ctest";
    return "mkdir -p " + own + " && cp " + sh_word(g.plan.dir + "/CTestTestfile.cmake") + " " + own + "/ && " + given + rr + "ctest --test-dir " + own + " --output-on-failure";
}

void TestStress::write(Going g, std::string program, std::vector<std::string> env) {
    readying_ = true;
    const TestCase::Runner runner = of_.tests.empty() ? TestCase::kOutput : of_.tests[0].runner;  // (kOutput: no test)
    const bool ctest = g.given.empty() && runner == TestCase::kCTest;
    g.plan.command = command(g, program, env);
    const std::string plugin = seed_plugin();
    work([this, g = std::move(g), of = of_, ctest, python = g.given.empty() && runner == TestCase::kPytest, plugin](std::stop_token) -> std::function<void()> {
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
                fs_run(of.root, "p=" + sh_word(cmd[at]) + "; " + cpp_tests_which() + " 2>/dev/null; true", &said);
                framework = said.substr(0, said.find(' '));
            }
            std::vector<const TestCase*> which;
            for (const TestCase& t : there) which.push_back(&t);
            files.emplace_back("CTestTestfile.cmake", stress_ctest_file(which, stress_seed_args(framework, "$ENV{BLIT_TEST_SEED}")));
        }
        // (Here, in a folder that others can write in: a new one, never one already there.)
        bool ok = is_remote(g.dir) ? fs_mkdirs(g.dir, &err) : ::mkdir(g.dir.c_str(), 0700) == 0;
        if (!ok && err.empty()) err = std::strerror(errno);
        for (const auto& [file, text] : files) ok = ok && fs_write(g.dir + "/" + file, text, &err);
        if (ok && !g.plan.rr_dir.empty()) ok = fs_mkdirs(g.plan.rr_dir, &err);
        if (ok && python) ok = fs_mkdirs(plugin, &err) && fs_write(plugin + "/blit_seed.py", kStressPytest, &err) && fs_write(plugin + "/blit_unittest.py", kUnittestModule, &err);
        return [this, g, ok, err, framework] {
            readying_ = false;
            if (!ok) return status_.notify("Cannot write the runs' folder " + g.dir + ": " + err, 1);
            of_.framework = framework;
            going_ = g;
            if (g.again < 0) {
                const std::string called = name();  // (read before what its tab shows goes)
                kept_ = {};
                state_.name = called;
                state_.ask = g.plan.ask;
                state_.seed = g.plan.same ? g.plan.seed : 0;
                kept_.seed = g.plan.seed, kept_.same = g.plan.same, kept_.framework = framework;
                for (const TestCase& t : of_.tests) kept_.tests.push_back(test_result_key(t));
                kept_.program = of_.program, kept_.cwd = of_.cwd;
                recordings_.clear();
                open();
            }
            term_ = terms_.term_run(of_.root, "sh " + here(g.dir + "/run.sh"), "Stress: " + name());
            if (!term_) return status_.notify("The runs were not started: no terminal could be opened", 1);
            finished_runs().in_terminal(term_);
            if (g.again < 0) began();
            hooks_.began(term_);
        };
    });
}

// ---------------------------------------------------------------- a finished run

// (What it is run again from, and read of it: no variable's value is in it.)
void TestStress::began() {
    FeedRun r;
    r.kind = "test", r.name = state_.name, r.maker = "stress";
    r.cmd = (kept_.program.empty() ? state_.name : sh_join(kept_.program)) + ": " + stress_ask_text(state_.ask) + (kept_.same ? ", seed " : ", first seed ") + std::to_string(kept_.seed);
    r.ask = stress_kept_json(kept_, false);
    run_ = finished_runs().begin(of_.root, std::move(r));
}

// Over: its failures, their seeds, output and recordings go with it.
void TestStress::keep() {
    const RunHandle r = std::exchange(run_, nullptr);
    if (!r) return;
    const StressCount& c = state_.count;
    r->run.status = c.failed || c.how == 'b' || c.how == 'n' ? 1 : 0;
    r->run.stopped = c.how == 's';
    r->run.summary = c.how == 'n' ? "rr cannot record here" : c.how == 'b' ? "what it needs set up first failed" : stress_sum(c) + (c.how == 's' ? ", then stopped" : "");
    r->run.log = stress_log(state_);
    r->results.push_back({.name = kKeptFile, .text = stress_kept_json(kept_, true)});
    for (const StressFailure& f : state_.failures)
        if (!f.recording.empty()) {
            recordings_[f.recording] = cache_dir() + "/rr/" + f.recording;
            r->results.push_back({.name = f.recording, .from = recordings_[f.recording], .moved = true});
        }
    ++keeping_;
    r->kept = [this](const std::vector<RunFile>& files) {
        --keeping_;
        for (const RunFile& f : files)
            if (const auto at = recordings_.find(f.name); at != recordings_.end() && f.state == RunFile::kKept) at->second = f.path;
    };
    finished_runs().end(r);
}

// The same runs once more, with the same seeds.
void TestStress::again(const FeedRun& r) {
    StressKept k;
    std::string why;
    if (!stress_kept_read(r.ask, &k, &why)) return status_.notify(r.name + " cannot be run again: " + why, 1);
    if (busy() || running() || !hooks_.may_run()) return;
    const auto go = [this, k](StressOf of) {
        if (busy() || running()) return;
        asked_ = std::move(of);
        alone_ = why_alone(asked_.tests), no_rr_ = why_no_rr(asked_);
        if (k.state.ask.rr && !no_rr_.empty()) return status_.notify(no_rr_, 1);
        if (stress_way(k.state.ask) == StressWay::kMany && !alone_.empty()) return status_.notify(alone_, 1);
        of_ = asked_;
        if (of_.framework.empty()) of_.framework = k.framework;
        from_file_ = false;
        begin(k.state.ask, k.seed, k.same);
    };
    if (k.program.empty()) return hooks_.find(k.tests, go);
    StressOf of;
    of.root = r.dir, of.program = k.program, of.cwd = k.cwd;
    if (!trusted(of)) return;
    go(std::move(of));
}

// A program named in a state.db that is among the project's own files (anyone's, then): asked about first.
bool TestStress::trusted(const StressOf& of) {
    const std::string root = workspace_.open_folder() ? *workspace_.open_folder() : std::string();
    if (root.empty() || is_remote(root) || !project_state(root, "state.db").starts_with(root + "/")) return true;
    return build_.trusted_to_run(root, std::string(path_base(of.program[0])), sh_join(of.program));
}

// Opened from Recent runs: its tab as it was, each failure to be run again,
// debugged or replayed; or one of its recordings.
void TestStress::open_kept(const FeedRun& r, const RunFile& f) {
    if (f.name != kKeptFile) return fs_kind(f.path) == 2 ? hooks_.replay(f.path) : status_.notify(f.name + " is no recording", 1);
    if (busy() || running()) return status_.notify("Tests are running many times: their tab is in use until they end", 1);
    ending_ = true;
    tasks_.job([this, f, root = r.dir](std::stop_token) -> std::function<void()> {
        StressKept k;
        std::string text, why;
        const bool ok = fs_read(f.path, &text, kReportMost) && stress_kept_read(text, &k, &why);
        // (Each recording: beside it, or where it was left for want of room.)
        std::map<std::string, std::string> there;
        for (StressFailure& x : k.state.failures) {
            if (x.recording.empty()) continue;
            for (const std::string& dir : {std::string(path_dir(f.path)), cache_dir() + "/rr"})
                if (!there.contains(x.recording) && fs_kind(dir + "/" + x.recording) == 2) there[x.recording] = dir + "/" + x.recording;
            if (!there.contains(x.recording)) x.recording.clear();
        }
        return [this, ok, why, name = f.name, root, k = std::move(k), there = std::move(there)]() mutable {
            ending_ = false;
            if (!ok) return status_.notify("Cannot read the runs kept: " + (why.empty() ? name + " could not be read" : why), 1);
            if (running()) return;
            kept_ = std::move(k);
            recordings_ = std::move(there);
            of_ = {};
            of_.root = root, of_.framework = kept_.framework, of_.program = kept_.program, of_.cwd = kept_.cwd;
            going_ = {};
            from_file_ = true;
            open();
        };
    });
}

void TestStress::with_tests(std::function<void()> go) {
    if (from_file_ && !of_.program.empty()) {
        if (!trusted(of_)) return;
        from_file_ = false;
    }
    if (!of_.empty()) return go();
    if (kept_.tests.empty()) return status_.notify("Nothing has been run yet");
    hooks_.find(kept_.tests, [this, go = std::move(go), keys = kept_.tests](StressOf of) {
        if (kept_.tests != keys) return;  // (another run's tab by now)
        of_ = std::move(of);
        if (of_.framework.empty() || of_.tests[0].runner == TestCase::kCTest) of_.framework = kept_.framework;  // (found in a CTest test's program as it ran)
        from_file_ = false;
        go();
    });
}

void TestStress::replay(const StressFailure& f) {
    if (keeping_) return status_.notify("The recording is being put with its finished run: ask again in a moment");
    const auto at = recordings_.find(f.recording);
    if (f.recording.empty() || at == recordings_.end())
        return status_.notify("Run " + std::to_string(f.run) + (state_.ask.rr ? " has no recording: the first " + std::to_string(kRrMost) + " failures' are kept" : std::string(" was not recorded: e asks how to run it, and \"Under rr\" records it")));
    hooks_.replay(at->second);
}

// What a failing run said: a test's failure, or (a program's, a finished run's) a tab of its own.
void TestStress::show(const StressFailure& f) {
    if (!of_.tests.empty()) return hooks_.show(one_of(f), f);
    Doc* const d = panels_.view_open(&said_, "Run's output");
    if (!d) return;
    d->title = "Run " + std::to_string(f.run) + ": " + state_.name;
    panels_.view_fill(said_, "Run " + std::to_string(f.run) + ", seed " + std::to_string(f.seed) + ": " + f.message + "\n\n" + f.output + "\n", {}, {}, 0, 0);
}

// Of several tests run together, the one a failure names.
const TestCase& TestStress::one_of(const StressFailure& f) const {
    const auto t = std::ranges::find_if(of_.tests, [&](const TestCase& x) { return f.output.find(x.id) != std::string::npos; });
    return t == of_.tests.end() ? of_.tests[0] : *t;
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
        std::string sum, report, out, said;
        fs_run(root, "sh " + here(dir + "/sweep.sh"), &out, 30'000);
        fs_read(dir + "/sum", &sum, 4096);
        fs_read(dir + "/report", &report, kReportMost);
        fs_read(dir + "/why", &said, 4096);
        fs_run(root, "d=" + here(dir) + "; chmod -R u+rwx \"$d\"; rm -rf \"$d\"", &out, 60'000);
        std::vector<StressFailure> found = stress_report_read(report);
        return [this, sum, found = std::move(found), said = runner_said_line(said)]() mutable {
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
            state_.why = said;
            keep();
            hooks_.took(of_, state_);
            if (c.how == 'n') status_.notify("rr cannot record here, so " + name() + " was not run" + (said.empty() ? std::string() : ": " + said), 1);
            else status_.notify(c.how == 'b' ? "What " + name() + " needs set up first failed: it was not run" : name() + ": " + stress_sum(c) + (c.how == 's' ? ", then stopped" : ""), c.failed ? 1 : 0);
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
    if (!enter && k.key != SDLK_X && k.key != SDLK_D && k.key != SDLK_V && k.key != SDLK_S && k.key != SDLK_A && k.key != SDLK_E && k.key != SDLK_R) return false;
    panels_.key_taken();
    if (k.key == SDLK_S) {
        if (running()) hooks_.stop();
        else status_.notify("No runs are going on");
        return true;
    }
    if (k.key == SDLK_E) return with_tests([this] { ask(of_); }), true;
    if (k.key == SDLK_A) return with_tests([this] { begin(state_.ask, state_.seed ? state_.seed : std::random_device{}() % kStressSeeds + 1, state_.seed != 0); }), true;
    const i64 at = panels_.tab_cursor_line(page_);
    const int which = at >= 0 && static_cast<size_t>(at) < rows_.size() ? rows_[static_cast<size_t>(at)].failure : -1;
    if (which < 0 || static_cast<size_t>(which) >= state_.failures.size()) return status_.notify(state_.failures.empty() ? "No run has failed" : "Put the cursor on a failure's line"), true;
    const StressFailure f = state_.failures[static_cast<size_t>(which)];
    if (k.key == SDLK_R) return replay(f), true;
    if (k.key == SDLK_V) return show(f), true;
    with_tests([this, f, key = k.key, enter] {
        if (key == SDLK_D) {
            const std::string seed = std::to_string(f.seed);
            if (of_.tests.empty()) hooks_.debug_program(of_, stress_seed_env(seed));
            else hooks_.debug(one_of(f), {stress_seed_args(of_.framework, seed), stress_seed_env(seed), seed_plugin()});
        } else if (enter) {
            StressAsk one = state_.ask;
            one.runs = one.at_once = 1, one.per_core = one.rr = false, one.busy = 0;
            begin(one, f.seed, true, static_cast<int>(f.run));
        } else {
            begin(state_.ask, f.seed, true);
        }
    });
    return true;
}

std::string TestStress::dump() const { return page_ && panels_.tab_open(page_) ? panels_.tab_text(page_) : std::string("no stress test shown"); }

}  // namespace blit
