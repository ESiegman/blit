// Two versions of a project built and tested in trees of their own
// (comparerun.hpp): how each can end, told apart; stopped between the copy
// and the build; what its programs can reach; what is kept and read again;
// the page. The project is a few lines of sh, made here.
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <stop_token>
#include <string>
#include <system_error>
#include <vector>

#include "comparerun.hpp"
#include "confine.hpp"
#include "disposable.hpp"
#include "fsio.hpp"
#include "process.hpp"
#include "tests.hpp"
#include "trust.hpp"

using namespace blit;
namespace fs = std::filesystem;

static int failed = 0;
static std::string self, dir, top, in;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
static void yes(const std::string& what, bool ok, const std::string& more = {}) { check(what, ok ? "yes" : "no" + (more.empty() ? more : ": " + more), "yes"); }

static std::string slurp(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}
static void put(const std::string& path, const std::string& text) {
    fs::create_directories(fs::path(path).parent_path());
    std::ofstream(path, std::ios::binary) << text;
}
static void sh(const std::string& script) {
    ProcessSpec spec;
    spec.argv = {"/bin/sh", "-ec", script};
    spec.cwd = top;
    spec.err = Stdio::kOut;
    std::string out;
    if (process_run(spec, &out, 60000) != 0) std::printf("FAIL: %s: %s\n", script.c_str(), out.c_str()), ++failed;
}

// --reach: whether this can begin to reach another machine (an address of
// nobody's, RFC 5737, never waited for).
static int reach() {
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return std::printf("held: %s\n", std::strerror(errno)), 0;
    (void)::fcntl(fd, F_SETFL, O_NONBLOCK);
    sockaddr_in a{};
    a.sin_family = AF_INET, a.sin_port = htons(9);
    ::inet_pton(AF_INET, "192.0.2.1", &a.sin_addr);
    const bool held = ::connect(fd, reinterpret_cast<const sockaddr*>(&a), sizeof a) != 0 && (errno == EPERM || errno == EACCES);
    std::printf(held ? "held\n" : "let\n");
    ::close(fd);
    return 0;
}

static void verdicts() {
    const auto how = [](int code, bool asked, const char* xml) {
        const std::vector<TestOutcome> o = xml ? parse_junit(xml) : std::vector<TestOutcome>{};
        constexpr const char* kSaid[] = {"passed", "failed", "none", "broken"};
        return std::string(kSaid[static_cast<size_t>(test_run_end(code, asked, xml ? &o : nullptr))]);
    };
    const char *pass = "<testsuite><testcase name=\"a\" classname=\"m\" time=\"0\"/></testsuite>",
               *fail = "<testsuite><testcase name=\"a\" classname=\"m\"/><testcase name=\"b\" classname=\"m\"><failure message=\"no\">x</failure></testcase></testsuite>",
               *skip = "<testsuite><testcase name=\"a\" classname=\"m\"><skipped/></testcase></testsuite>",
               *gone = "<testsuite><testcase name=\"a\" classname=\"a\" status=\"notrun\"><skipped message=\"Unable to find executable\"/></testcase></testsuite>";
    check("tests that passed", how(0, true, pass), "passed");
    check("one that failed", how(8, true, fail), "failed");
    check("whatever the status says", how(0, true, fail), "failed");
    check("all skipped is no pass", how(0, true, skip), "none");
    check("nor is none", how(0, true, "<testsuite/>"), "none");
    check("a program that is not there is no failed test", how(8, true, gone), "broken");
    check("a crash after the last", how(139, true, pass), "broken");
    check("no report", how(1, true, nullptr) + " " + how(0, true, nullptr), "broken broken");
    check("none asked for", how(0, false, nullptr) + " " + how(1, false, nullptr) + " " + how(127, false, nullptr), "passed failed broken");
}

static SidesAsk ask_for(std::vector<SideStep> steps) {
    SidesAsk a;
    a.sides = {{.name = "base", .rev = "v1"}, {.name = "candidate"}};
    a.steps = std::move(steps);
    a.jobs = 2, a.blit = self;
    return a;
}
static const std::vector<SideStep> kBoth = {{.command = "sh build.sh {build} {jobs}"}, {.test = true, .command = "sh test.sh {build} {junit}"}};

static SidesState run(const SidesAsk& a, std::string* id = nullptr, const std::stop_token& stop = {}, const std::function<void(const SidesState&)>& tell = {}) {
    std::string why;
    const std::shared_ptr<Disposable> d = Disposable::make(in, top, "v1 and the files as they are", &why);
    yes("a run made", d != nullptr, why);
    if (id) *id = d->record().id;
    return sides_run(*d, a, stop, tell);
}
static DisposableRecord kept(const std::string& id) {
    for (DisposableRecord& r : disposables(in))
        if (r.id == id) return std::move(r);
    return {};
}
static void clean(const std::string& id) {
    std::string why;
    yes("cleaned", disposable_clean(in, id, &why), why);
}

// What the project's test.sh writes: a and b, the second failing where the file `broken` says so.
constexpr const char* kTest = "cat $1/made >/dev/null || exit 3\n"
                              "if [ -f fails ]; then f='<failure message=\"no\">x</failure>'; c=1; else f=; c=0; fi\n"
                              "echo \"<testsuite><testcase name='a' classname='m'/><testcase name='b' classname='m'>$f</testcase></testsuite>\" >$2\n"
                              "exit $c\n";

static void ends() {
    std::string id;
    SidesState s = run(ask_for(kBoth), &id);
    check("both pass", sides_sum(s), "base: 2 tests passed; candidate: 2 tests passed");
    const DisposableRecord r = kept(id);
    check("built in folders of their own, with so many jobs", slurp(r.path("base-build/made")) + slurp(r.path("candidate-build/made")), "one 2\none 2\n");
    yes("nothing in the project's", !fs::exists(top + "/made"));
    clean(id);

    put(top + "/fails", "");
    s = run(ask_for(kBoth), &id);
    check("a test fails in the candidate", sides_sum(s), "base: 2 tests passed; candidate: 1 of 2 tests failed");
    check("which", sides_new_failures(s).empty() ? "" : sides_new_failures(s)[0], "m.b");
    const SidesPage p = [&] {
        SidesAsk a;
        SidesState t;
        const DisposableRecord at = kept(id);
        yes("read again", sides_read(at, &a, &t));
        check("as it was", sides_json(a, t), sides_json(ask_for(kBoth), s));
        return sides_page(at, a, t);
    }();
    yes("the page says so", p.text.contains("Fails in candidate and not in base: m.b\n") && p.text.contains("  test   1 of 2 tests failed"), p.text);
    check("a log for each line", std::to_string(p.logs.size()), std::to_string(std::ranges::count(p.text, '\n') + 1 - 1));
    clean(id);
    fs::remove(top + "/fails");

    put(top + "/build.sh", "echo 'main.c:1: error: no'\nexit 1\n");
    s = run(ask_for(kBoth), &id);
    check("one that does not build is no failed test", sides_sum(s), "base: 2 tests passed; candidate: does not build");
    yes("its tests are not run", s.sides[1].steps[1].state == StepRun::kWaiting && s.sides[1].end == SideEnd::kNotBuilt && sides_new_failures(s).empty());
    check("its last words", s.sides[1].steps[0].last.empty() ? "" : s.sides[1].steps[0].last[0], "main.c:1: error: no");
    check("and its output", slurp(s.sides[1].steps[0].log), "main.c:1: error: no\n");
    clean(id);

    SidesAsk a = ask_for({{.test = true, .command = "./nothing-here {junit}"}});
    s = run(a, &id);
    check("tests that could not be run", sides_sum(s), "base: could not be tested: the command wrote no report (exit status 127); candidate: could not be tested: the command wrote no report (exit status 127)");
    clean(id);

    a = ask_for({{.command = "exec sleep 600", .seconds = 1}});
    a.sides.resize(1);
    s = run(a, &id);
    check("too long", sides_sum(s), "base: took too long");
    clean(id);

    a = ask_for(kBoth);
    a.sides[1].change = [](const std::string&, const std::stop_token&, std::string* why) { return *why = "the patch does not apply", false; };
    s = run(a, &id);
    check("one that could not be made", sides_sum(s), "base: 2 tests passed; candidate: could not be copied: the patch does not apply");
    clean(id);
    put(top + "/build.sh", "echo one $2 >$1/made\n");
}

static void stopped() {
    // Between the copy and the build: nothing is built, and it can all be cleaned.
    std::stop_source stop;
    std::string id;
    bool copied = false;
    SidesState s = run(ask_for(kBoth), &id, stop.get_token(), [&](const SidesState& now) {
        if (!now.doing.starts_with("building")) return;
        copied = true;
        stop.request_stop();
    });
    yes("stopped once the trees were made", copied && s.over && s.stopped);
    check("both so", sides_sum(s), "base: stopped; candidate: stopped");
    DisposableRecord r = kept(id);
    yes("the trees are there", r.trees.size() == 2 && r.trees[0].ready() && r.trees[1].ready() && fs::exists(r.path("base") + "/build.sh"));
    yes("and nothing was built", fs::is_empty(r.path("base-build")) && fs::is_empty(r.path("candidate-build")) && s.sides[0].steps[0].state == StepRun::kWaiting);
    clean(id);
    yes("cleaned away", !fs::exists(r.folder));

    // In the middle of a build: its program is ended with it.
    std::stop_source later;
    SidesAsk a = ask_for({{.command = "echo began; exec sleep 600"}});
    const u64 began = now_ns();
    s = run(a, &id, later.get_token(), [&](const SidesState& now) {
        if (now.sides[0].steps[0].state == StepRun::kRunning) later.request_stop();
    });
    yes("a build stopped", s.sides[0].end == SideEnd::kStopped && s.sides[1].end == SideEnd::kStopped && now_ns() - began < 300'000'000'000);
    clean(id);

    // Cut short with blit: the record says that it goes on, and nobody has it.
    std::shared_ptr<Disposable> d = Disposable::make(in, top, "cut short", &a.blit);
    SidesState half;
    half.doing = "building base";
    half.sides = {{.name = "base"}};
    std::string why;
    yes("kept", d->keep(sides_json(a, half), &why), why);
    id = d->record().id;
    d.reset();
    SidesAsk b;
    SidesState t;
    yes("read", sides_read(kept(id), &b, &t) && t.over && t.stopped);
    check("as stopped", sides_sum(t), "base: stopped");
    clean(id);
}

static void held() {
    put(dir + "/mine", "mine\n");
    std::string id;
    const std::string script = "echo spoilt >" + top + "/main.c; rm -f " + dir + "/mine; echo no >../run.json; case $PWD in */base) echo no >../candidate/main.c ;; esac; touch ../new; echo in >here && echo tmp >\"$TMPDIR/t\" && printf '#!/bin/sh\\necho ran\\n' >x && chmod +x x && ./x; \"" + self + "\" --reach";
    SidesAsk a = ask_for({{.command = script}});
    const std::string was = slurp(top + "/main.c");
    SidesState s = run(a, &id);
    std::string out = slurp(s.sides[0].steps[0].log);
    yes("writes in its own folders", out.contains("ran\n"), out);
    check("and not in the project", slurp(top + "/main.c") + slurp(dir + "/mine"), was + "mine\n");
    const DisposableRecord r = kept(id);
    yes("nor in the other tree, nor in the record", slurp(r.path("candidate/main.c")) == was && !r.what.empty() && !fs::exists(r.path("new")));
    yes("nothing outside is reached", out.contains("held"), out);
    clean(id);
    a.outside = true;
    s = run(a, &id);
    out = slurp(s.sides[0].steps[0].log);
    yes("unless it is let", out.contains("let\n"), out);
    check("and then it writes no more than before", slurp(top + "/main.c") + slurp(dir + "/mine"), was + "mine\n");
    clean(id);
}

static void untrusted() {
    trust_projects_set(true);
    std::string id;
    const SidesState s = run(ask_for(kBoth), &id);
    check("a folder not trusted", sides_sum(s), top + " is not trusted, so nothing of it is built or run (\"Trust this folder\")");
    yes("has not even a tree made of it", kept(id).trees.empty() && !fs::exists(kept(id).path("base")));
    clean(id);
    trust_projects_set(false);
}

static void proposals() {
    const std::string p = dir + "/kinds";
    const auto said = [&](const char* file, const std::string& text) {
        fs::remove_all(p);
        put(p + "/" + file, text);
        const SidesCommands c = sides_commands(p);
        return c.build + " | " + c.test;
    };
    check("make", said("Makefile", "all:\n\ttrue\ntest:\n\ttrue\n"), "make -j {jobs} | make test");
    check("make with no tests", said("Makefile", "all:\n\ttrue\n"), "make -j {jobs} | ");
    check("Rust", said("Cargo.toml", ""), "cargo test --no-run --target-dir {build} | cargo test --target-dir {build}");
    check("nothing known", said("notes.txt", ""), " | ");
    fs::remove_all(p);
    put(p + "/CMakeLists.txt", "");
    put(p + "/build/CMakeCache.txt", "CMAKE_BUILD_TYPE:STRING=Debug\nCMAKE_TOOLCHAIN_FILE:FILEPATH=" + p + "/cmake/arm.cmake\nCMAKE_GENERATOR:INTERNAL=Unix Makefiles\n");
    check("CMake, as it is configured", sides_commands(p).build,
          "cmake -S . -B {build} -G 'Unix Makefiles' -DCMAKE_BUILD_TYPE=Debug -DCMAKE_TOOLCHAIN_FILE=cmake/arm.cmake && cmake --build {build} --parallel {jobs}");
    put(p + "-tree/src/x", "");
    put(p + "/src/x", "");
    std::string env;
    for (const std::string& e : sides_env({"PYTHONPATH=" + p + "/src:/usr/lib:" + p + "/.venv", "A=b=c", "none"}, p, p + "-tree")) env += e + "\n";
    check("the project's paths are the tree's, where it has them", env, "PYTHONPATH=" + p + "-tree/src:/usr/lib:" + p + "/.venv\nA=b=c\n");
}

int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "--confined") return confined_main(argc, argv);
    if (argc > 1 && std::string(argv[1]) == "--reach") return reach();
    std::error_code ec;
    self = fs::absolute(argv[0]).string();
    dir = fs::canonical(fs::temp_directory_path(ec)).string() + "/blit-comparerun-" + std::to_string(::getpid());
    top = dir + "/project";
    fs::create_directories(top);
    ::setenv("BLIT_CACHE_DIR", (dir + "/cache").c_str(), 1);
    ::setenv("GIT_CONFIG_GLOBAL", "/dev/null", 1);
    trust_projects_set(false);
    in = disposable_dir();
    put(top + "/build.sh", "echo one $2 >$1/made\n"), put(top + "/test.sh", kTest), put(top + "/main.c", "main\n");
    sh("git init -q -b main; git add -A; git -c user.name=Ann -c user.email=ann@example.com commit -q -m One; git tag v1");
    verdicts(), ends(), stopped(), held(), untrusted(), proposals();
    yes("nothing is left of any", disposables(in).empty());
    fs::remove_all(dir, ec);
    if (!failed) std::printf("comparerun: ok\n");
    return failed ? 1 : 0;
}
