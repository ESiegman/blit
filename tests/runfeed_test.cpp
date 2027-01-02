// The Recent Runs feed (runfeed.hpp), in a folder of its own under /tmp: a
// project's state.db brought up from the schema before the feed (its runs
// kept); runs kept, newest first, their output's end kept and their numbers
// with them; the commits in the order last seen, and the one before; the
// last of each number at a commit; the feed's cap; the commit and branch
// read from git's files (a branch's loose ref, packed-refs, a detached
// HEAD, a worktree's .git file and commondir); the kinds of runs; and the
// "what changed" digest and its page.
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include "scratch.hpp"
#include "blitstate.hpp"
#include "fpgaresults.hpp"
#include "fsio.hpp"
#include "runfeed.hpp"
#include "shell.hpp"
#include "sizemap.hpp"
#include "statedb.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void check(const char* what, i64 got, i64 want) { check(what, std::to_string(got), std::to_string(want)); }
static void check(const char* what, bool got) { check(what, got ? "true" : "false", "true"); }

static void write(const std::string& path, const std::string& text) {
    std::filesystem::create_directories(std::filesystem::path(path).parent_path());
    std::FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return;
    std::fwrite(text.data(), 1, text.size(), f);
    std::fclose(f);
}

static FeedRun run(const char* kind, const char* name, const char* commit, i64 ended, int status, double secs, u32 warnings = 0) {
    FeedRun r;
    r.kind = kind, r.name = name, r.cmd = std::string("do ") + name, r.dir = "/p", r.commit = commit, r.branch = "main";
    r.started = ended - 1, r.ended = ended, r.status = status, r.seconds = secs, r.warnings = warnings;
    return r;
}

static void test_store(const std::string& dir) {
    const std::string path = dir + "/state.db";
    // (The schema as it was before the feed: a runs line kept there survives.)
    {
        StateSchema old = project_state_schema("");
        old.migrations.resize(1);
        std::string why;
        std::unique_ptr<StateDb> db = StateDb::open(path, old, &why);
        check("old schema opens", db != nullptr);
        if (!db) return;
        check("old version", db->version(), 1);
        db->exec("INSERT INTO runs(line) VALUES ('{\"name\":\"old\"}')");
    }
    std::string why;
    std::unique_ptr<StateDb> db = StateDb::open(path, project_state_schema(""), &why);
    check("opens", db != nullptr);
    if (!db) return;
    check("version", db->version(), 6);
    check("runs kept", db->one("SELECT count(*) FROM runs")->integer(), 1);

    FeedRun a = run("build", "app", "aaaa", 100, 0, 12.5, 3);
    a.log = std::string(kFeedLogBytes, 'x') + "\nlast line\n";
    check("add a", feed_add(*db, a, &why));
    check("a's id", a.id > 0);
    check("a's summary", a.summary, "ok \xC2\xB7 3 warnings");
    FeedRun t = run("test", "unit", "aaaa", 110, 1, 2);
    t.errors = 1;
    check("add t", feed_add(*db, t));
    FeedRun b = run("build", "app", "bbbb", 200, 0, 10.0, 1);
    check("add b", feed_add(*db, b));
    FeedRun t2 = run("test", "unit", "bbbb", 210, 0, 2.5);
    check("add t2", feed_add(*db, t2));
    FeedRun s = run("flash", "board", "bbbb", 220, 0, 4);
    s.stopped = true;
    check("add s", feed_add(*db, s));

    const std::vector<FeedRun> recent = feed_recent(*db, 3);
    check("recent count", static_cast<i64>(recent.size()), 3);
    if (recent.size() == 3) {
        check("newest first", recent[0].name, "board");
        check("then", recent[1].name, "unit");
        check("stopped kept", recent[0].stopped);
        check("stopped summary", recent[0].summary, "stopped");
        check("no log in the list", recent[0].log, "");
        check("seconds kept", recent[2].seconds == 10.0);
        check("commit kept", recent[2].commit, "bbbb");
    }
    const std::optional<FeedRun> got = feed_get(*db, a.id);
    check("get", got.has_value());
    if (got) {
        check("log's end kept", got->log.ends_with("last line\n"));
        check("log capped", got->log.size() <= kFeedLogBytes);
        check("log from a line's start", got->log.front() == 'l');
    }
    check("get none", !feed_get(*db, 9999).has_value());

    // (Numbers: the runs' own, then one measured later at bbbb, then again.)
    check("metrics add", feed_metrics_add(*db, "bbbb", "main", 0, 230, {{"size: FLASH", 4096, "B"}, {"fpga: LUT", 120, ""}}));
    check("metrics again", feed_metrics_add(*db, "bbbb", "main", 0, 231, {{"size: FLASH", 4000, "B"}}));
    check("no commit: nothing", feed_metrics_add(*db, "", "", 0, 1, {{"x", 1, ""}}));
    const std::vector<FeedMetric> mb = feed_metrics_of(*db, "bbbb");
    auto find = [](const std::vector<FeedMetric>& m, const std::string& name) -> const FeedMetric* {
        for (const FeedMetric& x : m)
            if (x.name == name) return &x;
        return nullptr;
    };
    check("build time kept", find(mb, "build time: app") && find(mb, "build time: app")->value == 10.0);
    check("warnings kept", find(mb, "warnings: app") && find(mb, "warnings: app")->value == 1);
    check("last of a name", find(mb, "size: FLASH") && find(mb, "size: FLASH")->value == 4000);
    check("unit kept", find(mb, "size: FLASH") && find(mb, "size: FLASH")->unit == "B");
    check("failed run: no time", find(feed_metrics_of(*db, "aaaa"), "test time: unit") == nullptr);
    check("stopped run: no numbers", find(mb, "flash time: board") == nullptr);

    const std::vector<std::string> commits = feed_commits(*db);
    check("commits", static_cast<i64>(commits.size()), 2);
    if (commits.size() == 2) check("last seen first", commits[0], "bbbb");
    check("before b", feed_commit_before(commits, "bbbb"), "aaaa");
    check("before a", feed_commit_before(commits, "aaaa"), "");
    check("before one not kept", feed_commit_before(commits, "cccc"), "bbbb");
    check("runs of a", static_cast<i64>(feed_runs_of(*db, "aaaa").size()), 2);

    // (The cap: the oldest runs go.)
    for (int i = 0; i < 2010; ++i) {
        FeedRun x = run("run", "x", "", 300 + i, 0, 0);
        feed_add(*db, x);
    }
    db->trim();
    check("feed capped", db->one("SELECT count(*) FROM feed")->integer(), 2000);
    check("oldest went", !feed_get(*db, a.id).has_value());
}

// A task's last run, the one before it and one by when it ended, and the
// sizes a build gave: with no commit too, and never another build's.
static void test_last(const std::string& dir) {
    std::string why;
    const std::shared_ptr<StateDb> db = StateDb::open(dir + "/last.db", project_state_schema({}), &why);
    if (!db) return check("last: opened", why, "");
    const auto add = [&](const char* kind, const char* name, const char* commit, i64 ended, bool stopped = false) {
        FeedRun r;
        r.kind = kind, r.name = name, r.commit = commit, r.ended = ended, r.stopped = stopped, r.log = std::string("log of ") + std::to_string(ended);
        (void)feed_add(*db, r);
        return r;
    };
    const FeedRun a = add("build", "fw", "", 100), b = add("build", "fw", "cccc", 200), c = add("build", "app", "cccc", 300);
    (void)add("test", "fw", "cccc", 400), (void)add("build", "fw", "cccc", 500, true);
    const auto ended = [](const std::optional<FeedRun>& r) { return r ? r->ended : i64{-1}; };
    check("last: a task's, one stopped left out", ended(feed_last(*db, "build", "fw")), 200);
    check("last: any task's", ended(feed_last(*db, "build", "")), 300);
    check("last: the one before", ended(feed_last(*db, "build", "fw", 0, b.id)), 100);
    check("last: none before", ended(feed_last(*db, "build", "fw", 0, a.id)), -1);
    check("last: by when it ended, its log with it", feed_last(*db, "build", "", 100).value_or(FeedRun{}).log, "log of 100");
    check("last: none of that kind", ended(feed_last(*db, "bench", "")), -1);
    (void)feed_metrics_add(*db, "", "", a.id, 100, {{"program size: fw", 10, "B"}});
    (void)feed_metrics_add(*db, "cccc", "main", b.id, 200, {{"program size: fw", 20, "B"}, {"build time: fw", 2, "s"}});
    (void)feed_metrics_add(*db, "cccc", "main", 0, 210, {{"size: FLASH", 5, "B"}});
    (void)feed_metrics_add(*db, "cccc", "main", 0, 310, {{"size: FLASH", 6, "B"}});
    const auto sizes = [&](const FeedRun& r) {
        std::string s;
        for (const FeedMetric& m : feed_sizes_of(*db, r)) s += m.name + " " + std::to_string(static_cast<int>(m.value)) + "; ";
        return s;
    };
    check("sizes: with no commit", sizes(a), "program size: fw 10; ");
    check("sizes: and those measured until the next build", sizes(b), "program size: fw 20; size: FLASH 5; ");
    check("sizes: the next build's", sizes(c), "size: FLASH 6; ");
}

// A number's spread, kept with it: and a project's numbers from before there
// was one, which say they have none.
static void test_spread(const std::string& dir) {
    const std::string path = dir + "/spread.db";
    std::string why;
    {
        StateSchema old = project_state_schema("");
        old.migrations.resize(5);
        std::unique_ptr<StateDb> db = StateDb::open(path, old, &why);
        if (!db) return check("spread: old schema opens", why, "");
        db->exec("INSERT INTO telemetry(commit_id, branch, run_id, at, metric, value, unit) VALUES ('aaaa', 'main', 0, 1, 'bench: fft', 100, 'ms')");
    }
    std::unique_ptr<StateDb> db = StateDb::open(path, project_state_schema(""), &why);
    if (!db) return check("spread: brought up", why, "");
    const std::vector<FeedMetric> was = feed_metrics_of(*db, "aaaa");
    check("spread: an old number kept, with none", was.size() == 1 && was[0].value == 100 && was[0].error == -1 && was[0].samples.empty());
    std::vector<double> many(5000, 2.5);
    many[7] = 1, many[9] = 9;
    check("spread: added", feed_metrics_add(*db, "bbbb", "main", 0, 2, {{"bench: fft", 104, "ms", 0.25}, {"bench: ls", 1.5, "s", -1, {1.5, 1.25, 1.75}}, {"bench: many", 2.5, "s", -1, many}}, &why));
    const std::vector<FeedMetric> m = feed_metrics_of(*db, "bbbb");
    check("spread: all three", static_cast<i64>(m.size()), 3);
    for (const FeedMetric& x : m) {
        if (x.name == "bench: fft") check("spread: its error", x.error == 0.25 && x.samples.empty());
        if (x.name == "bench: ls") check("spread: its runs", x.error == -1 && x.samples == std::vector<double>{1.5, 1.25, 1.75});
        if (x.name == "bench: many") check("spread: many runs, 1,000 of them", x.samples.size() == 1000 && x.samples.front() == 1 && x.samples.back() == 9);
    }
}

static void test_git(const std::string& dir) {
    const std::string repo = dir + "/repo";
    write(repo + "/.git/HEAD", "ref: refs/heads/main\n");
    write(repo + "/.git/refs/heads/main", "1111111111111111111111111111111111111111\n");
    std::filesystem::create_directories(repo + "/src/deep");
    GitHead h = git_head_read(repo + "/src/deep");
    check("loose ref commit", h.commit, "1111111111111111111111111111111111111111");
    check("loose ref branch", h.branch, "main");
    // (packed)
    write(repo + "/.git/HEAD", "ref: refs/heads/feature/x\n");
    write(repo + "/.git/packed-refs", "# pack-refs with: peeled fully-peeled sorted\n2222222222222222222222222222222222222222 refs/heads/feature/x\n^3333\n");
    h = git_head_read(repo);
    check("packed commit", h.commit, "2222222222222222222222222222222222222222");
    check("packed branch", h.branch, "feature/x");
    // (detached)
    write(repo + "/.git/HEAD", "4444444444444444444444444444444444444444\n");
    h = git_head_read(repo);
    check("detached commit", h.commit, "4444444444444444444444444444444444444444");
    check("detached branch", h.branch, "");
    // (a worktree: .git a file, its git folder's commondir back to the repository's)
    write(repo + "/.git/HEAD", "ref: refs/heads/main\n");
    write(repo + "/.git/worktrees/wt/HEAD", "ref: refs/heads/topic\n");
    write(repo + "/.git/worktrees/wt/commondir", "../..\n");
    write(repo + "/.git/refs/heads/topic", "5555555555555555555555555555555555555555\n");
    write(dir + "/wt/.git", "gitdir: " + repo + "/.git/worktrees/wt\n");
    h = git_head_read(dir + "/wt");
    check("worktree commit", h.commit, "5555555555555555555555555555555555555555");
    check("worktree branch", h.branch, "topic");
    // (none)
    std::filesystem::create_directories(dir + "/plain");
    check("not in git", git_head_read(dir + "/plain").commit, "");
    write(dir + "/nohead/.git/HEAD", "ref: refs/heads/new\n");
    h = git_head_read(dir + "/nohead");
    check("no commit yet", h.commit, "");
    check("no commit yet: branch", h.branch, "new");
}

static void test_kinds() {
    check("flash task", feed_kind("flash", "x", "y"), "flash");
    check("program task", feed_kind("program", "x", "y"), "flash");
    check("simulation task", feed_kind("simulation", "x", "y"), "sim");
    check("synthesis task", feed_kind("synthesis", "x", "y"), "build");
    check("build by name", feed_kind("", "Build app", "sh go.sh"), "build");
    check("build by command", feed_kind("", "all", "/usr/bin/ninja -C build"), "build");
    check("cargo build", feed_kind("", "x", "cargo build --release"), "build");
    check("test by name", feed_kind("", "Run tests", "sh go.sh"), "test");
    check("ctest", feed_kind("", "check", "ctest --test-dir b"), "test");
    check("pytest module", feed_kind("", "check", "python3 -m pytest -q"), "test");
    check("bench", feed_kind("", "check", "./build/bench --benchmark_out=b.json"), "bench");
    check("hyperfine", feed_kind("", "time it", "hyperfine 'ls'"), "bench");
    check("esptool", feed_kind("", "write", "esptool.py write_flash 0x0 a.bin"), "flash");
    check("idf flash", feed_kind("", "go", "idf.py flash"), "flash");
    check("iverilog", feed_kind("", "tb", "iverilog -o tb tb.v"), "sim");
    check("other", feed_kind("", "Run app", "./app"), "run");
    check("a folder first", feed_kind("", "fw", "cd fw && make"), "build");
    check("variables first", feed_kind("", "all", "CC=/usr/bin/clang V=1 make -j8"), "build");
    check("env first", feed_kind("", "all", "env CC=clang ninja"), "build");
    check("nice first", feed_kind("", "all", "nice -n 10 make"), "build");
    check("built, then tested", feed_kind("", "all", "make && ctest"), "test");
    check("latest is no test", feed_kind("", "Fetch latest", "./fetch latest"), "run");
    check("contest is no test", feed_kind("", "contest", "./contest"), "run");
    check("a testbench is no benchmark", feed_kind("", "testbench", "vvp tb"), "sim");
    check("a simple app is no simulation", feed_kind("", "simple", "./simple"), "run");
    check("a name in one word", feed_kind("", "RunTests", "sh go.sh"), "test");
    check("a benchmark by its program", feed_kind("", "go", "./build/app_bench"), "bench");
}

static void test_summary() {
    FeedRun r;
    check("ok", feed_summary(r), "ok");
    r.status = 2, r.errors = 1;
    check("exit", feed_summary(r), "exit 2 \xC2\xB7 1 error");
    r.warnings = 2;
    check("both", feed_summary(r), "exit 2 \xC2\xB7 1 error, 2 warnings");
    r.status = -11, r.errors = 0, r.warnings = 0;
    check("signal", feed_summary(r), "failed (-11)");
    r.stopped = true;
    check("stopped", feed_summary(r), "stopped");
}

static void test_digest() {
    const std::vector<FeedMetric> before = {{"build time: app", 10, "s"}, {"size: FLASH", 4096, "B"}, {"warnings: app", 2, ""}, {"gone", 1, ""}};
    const std::vector<FeedMetric> now = {{"build time: app", 13.5, "s"}, {"size: FLASH", 4096, "B"}, {"warnings: app", 0, ""}, {"bench: fft", 3.5, "ms"}};
    const std::vector<FeedRun> rb = {run("build", "app", "a", 1, 0, 1), run("test", "unit", "a", 2, 1, 1), run("test", "lint", "a", 3, 0, 1), run("run", "old", "a", 3, 0, 1)};
    std::vector<FeedRun> rn = {run("build", "app", "b", 4, 0, 1), run("test", "unit", "b", 5, 1, 1), run("test", "unit", "b", 6, 0, 1), run("test", "lint", "b", 7, 2, 1),
                               run("sim", "tb", "b", 8, 0, 1), run("flash", "board", "b", 9, 3, 1)};
    rn.back().stopped = true;
    const FeedDigest d = feed_digest("bbbbbbbbbbbbbbbb", now, rn, "aaaaaaaaaaaaaaaa", before, rb);
    check("metric names", static_cast<i64>(d.metrics.size()), 5);
    for (const FeedDelta& x : d.metrics) {
        if (x.name == "build time: app") check("delta", x.now - x.before == 3.5);
        if (x.name == "gone") check("gone", x.had && !x.has);
        if (x.name == "bench: fft") check("new", !x.had && x.has);
    }
    check("runs now (stopped left out)", d.runs_now, 5);
    check("failed now", d.failed_now, 2);
    check("runs before", d.runs_before, 4);
    check("failed before", d.failed_before, 1);
    // unit: failed then ok (last run wins) -> changed; lint ok -> failed; tb new; old gone; app unchanged.
    check("changes", static_cast<i64>(d.runs.size()), 4);
    std::string names;
    for (const FeedStatusChange& c : d.runs) names += c.name + ",";
    check("which changed", names, "unit,lint,old,tb,");
    const std::string md = feed_digest_markdown(d);
    check("title", md.starts_with("# What changed"));
    check("commits short", md.find("`bbbbbbbbbb` against `aaaaaaaaaa`") != std::string::npos);
    check("percent row", md.find("| build time: app | 10 s | 13.5 s | +35.0% | **worse** |") != std::string::npos);
    check("zero base row", md.find("| warnings: app | 2 | 0 | -100.0% | better |") != std::string::npos);
    check("new row", md.find("| bench: fft | - | 3.5 ms | new | |") != std::string::npos);
    check("gone row", md.find("| gone | 1 | - | gone | |") != std::string::npos);
    check("same counted", md.find("1 number is the same at both.") != std::string::npos);
    check("run row", md.find("| test: lint | ok | failed (2) |") != std::string::npos);
    check("new run row", md.find("| sim: tb | not run | ok |") != std::string::npos);
    check("gone run row", md.find("| run: old | ok | not run |") != std::string::npos);
    check("runs line", md.find("- Runs at `bbbbbbbbbb`: 5 runs (2 failed)") != std::string::npos);
    // (Nothing before: only its own.)
    const std::string alone = feed_digest_markdown(feed_digest("cc", {}, {}, "", {}, {}));
    check("alone", alone.find("Nothing was kept at a commit before") != std::string::npos);
    check("alone: no numbers", alone.find("No numbers were measured") != std::string::npos);
    check("alone: no runs changed", alone.find("No task's outcome changed.") != std::string::npos);
}

// Numbers that moved within the noise are named, not listed; units people
// read; and a slack that no longer meets timing, however little it moved.
static void test_digest_noise() {
    const auto page = [](const std::vector<FeedMetric>& before, const std::vector<FeedMetric>& now) { return feed_digest_markdown(feed_digest("b", now, {}, "a", before, {})); };
    std::string md = page({{"bench: fft", 100, "ms"}, {"build time: app", 10, "s"}, {"size: RAM", 5, "B"}}, {{"bench: fft", 101, "ms"}, {"build time: app", 9.5, "s"}, {"size: RAM", 5, "B"}});
    check("noise: no row", md.find("None changed.") != std::string::npos && md.find("| bench") == std::string::npos);
    check("noise: named", md.find("2 numbers moved by no more than the noise: bench: fft (+1.0%), build time: app (-5.0%).\n\n1 number is the same at both.") != std::string::npos);
    std::vector<FeedMetric> a, b;
    for (char c = 'a'; c <= 'h'; ++c) a.push_back({std::string("bench: ") + c, 100, "ms"}), b.push_back({std::string("bench: ") + c, 101, "ms"});
    md = page(a, b);
    check("noise: no more than six named", md.find("bench: f (+1.0%) and 2 more.") != std::string::npos);

    md = page({{"synth: WNS", 0.01, "ns"}, {"energy a pass: radio", 0.000165, "J", 0.000001}, {"energy: fft (pkg)", 12.5, "J", 0.1}, {"line coverage", 75, "%"}, {"bench: a | b", 1, "s"}, {"size: new", 0, "B"}},
              {{"synth: WNS", -0.01, "ns"}, {"energy a pass: radio", 0.00018, "J", 0.000001}, {"energy: fft (pkg)", 10, "J", 0.1}, {"line coverage", 72.5, "%"}, {"bench: a | b", 2, "s"}, {"size: new", 8, "B"}});
    const auto row = [&](const char* what, const char* line) { check(what, md.find(line) != std::string::npos ? std::string(line) : md, line); };
    row("slack that fails now", "| synth: WNS | 0.01 ns | -0.01 ns | -200.0% | **worse** |");
    row("microjoules", "| energy a pass: radio | 165 \xC2\xB5J | 180 \xC2\xB5J | +9.1% | **worse** |");
    row("joules", "| energy: fft (pkg) | 12.5 J | 10 J | -20.0% | better |");
    row("points", "| line coverage | 75 % | 72.5 % | -2.5 points | **worse** |");
    row("a command with a pipe", "| bench: a \\| b | 1 s | 2 s | +100.0% | **worse** |");
    row("from none", "| size: new | 0 B | 8 B | +8 | **worse** |");

    // (Another unit is another number, not one 1,000 times the other.)
    md = page({{"bench: x", 1, "ms"}}, {{"bench: x", 1000, "us"}});
    row("another unit: gone", "| bench: x | 1 ms | - | gone | |");
    row("another unit: new", "| bench: x | - | 1000 us | new | |");
}

static void test_fpga() {
    FpgaResults r;
    r.use.push_back({"Slice LUTs", "LUT", 120, 20800});
    r.use.push_back({"Slice Registers", "FF", 64, 41600});
    r.timing = true, r.wns = 1.25, r.whs = 0.05;
    r.clocks.push_back({"clk", false, 0, 0, 0, 0, 0, 100});  // (no fastest said: none kept)
    r.clocks.push_back({"sys", false, 0, 0, 0, 0, 87.5, 100});
    r.power = true, r.watts = 0.25;
    const std::vector<FeedMetric> m = fpga_results_metrics(r, "synth");
    std::string all;
    for (const FeedMetric& x : m) {
        char v[32];
        std::snprintf(v, sizeof v, "%g", x.value);
        all += x.name + "=" + v + x.unit + ";";
    }
    check("fpga metrics", all, "synth: Slice LUTs=120;synth: Slice Registers=64;synth: WNS=1.25ns;synth: WHS=0.05ns;synth: Fmax sys=87.5MHz;synth: power=0.25W;");
    check("fpga no task", fpga_results_metrics(r, "").front().name, "fpga: Slice LUTs");
}

static void test_size() {
    SizeTree t;
    t.nodes.push_back({});
    t.nodes[0].size = 5000;
    check("size: whole", size_metrics(t).front().name, "size: total");
    check("size: whole's bytes", size_metrics(t).front().value == 5000);
    t.regions.push_back({"FLASH", 0x8000000, 1u << 20, 4096});
    t.regions.push_back({"RAM", 0x20000000, 1u << 17, 1024});
    t.regions.push_back({"CCM", 0x10000000, 1u << 16, 0});  // (unused: none kept)
    const std::vector<FeedMetric> m = size_metrics(t);
    check("size: regions", static_cast<i64>(m.size()), 2);
    if (m.size() == 2) {
        check("size: flash", m[0].name, "size: FLASH");
        check("size: flash bytes", m[0].value == 4096 && m[0].unit == "B");
        check("size: ram", m[1].name, "size: RAM");
    }
}

// A run's command run again by a later blit, whose folder of its own is another.
static void test_again() {
    std::string plugins;
    check("a command as it was", feed_command_again("make -j8 all", "/tmp/blit-NEW123", &plugins), "make -j8 all");
    check("no modules of blit's in it", plugins, "");
    check("tests': the folder this blit has", feed_command_again("PYTHONPATH=/tmp/blit-aB3k9Q/blit-pytest-77\"${PYTHONPATH:+:$PYTHONPATH}\" python3 -m pytest --junitxml=/tmp/blit-aB3k9Q/r-1.xml", "/tmp/blit-NEW123", &plugins),
          "PYTHONPATH=/tmp/blit-NEW123/blit-pytest-77\"${PYTHONPATH:+:$PYTHONPATH}\" python3 -m pytest --junitxml=/tmp/blit-NEW123/r-1.xml");
    check("and the modules' folder", plugins, "/tmp/blit-NEW123/blit-pytest-77");
    check("a folder that is not one of those", feed_command_again("cat /tmp/blit-reduce-Xb3k9Q/a /tmp/blit-ab/c", "/tmp/blit-NEW123", &plugins), "cat /tmp/blit-reduce-Xb3k9Q/a /tmp/blit-ab/c");
    check("on another machine: as it is there", feed_command_again("PYTHONPATH='/home/a b/.cache/blit/blit-pytest-9' python3", "", &plugins), "PYTHONPATH='/home/a b/.cache/blit/blit-pytest-9' python3");
}

// A run configuration's environment: its names are kept, its values never.
static void test_environment() {
    const std::string dots = "\xE2\x80\xA6", secret = "hunter2's horse";
    const std::vector<std::string> env = {"TOKEN=" + secret, "MODE=1"};
    const std::string cmd = "env " + sh_word(env[0]) + " " + sh_word(env[1]) + " ./app --fast";
    const std::string kept = command_without_values(cmd, env);
    check("the values are taken out", kept, "env 'TOKEN=" + dots + "' 'MODE=" + dots + "' ./app --fast");
    check("and put back, as they are now", command_with_values(kept, {"MODE=2", "TOKEN=new"}), "env 'TOKEN=new' 'MODE=2' ./app --fast");
    check("as they were", command_with_values(kept, env), cmd);
    check("a command without any", command_without_values("make -j8", env), "make -j8");
    check("the same name with another value is not the configuration's", command_without_values("env 'MODE=3' ./app", env), "env 'MODE=3' ./app");
    check("one that names the file in front", command_without_values("env 'FILE=/w/a b.c' ./app", {"FILE=${file}"}), "env 'FILE=" + dots + "' ./app");
    check("a value somewhere else in it: none of it is kept", command_without_values("sh -c 'x=sw0rdfish ./app'", {"KEY=sw0rdfish"}), "");
    check("a name set twice: each in its turn", command_with_values(command_without_values("env 'A=one' 'A=two' ./app", {"A=one", "A=two"}), {"A=1", "A=2"}), "env 'A=1' 'A=2' ./app");

    const std::string ask = "{\"v\":1," + kept_env_json(kept_env("app", env)) + "}";
    check("what is kept of them", ask, "{\"v\":1,\"config\":\"app\",\"vars\":[\"TOKEN\",\"MODE\"]}");
    const KeptEnv k = kept_env_read(ask);
    std::vector<std::string> now;
    std::string said;
    check("the configuration as it is now", kept_env_now(k, &env, &now, &said) && now == env && said.empty());
    check("gone", !kept_env_now(k, nullptr, &now, &said) && said.find("\"app\" is gone") != std::string::npos && said.find("TOKEN, MODE") != std::string::npos);
    const std::vector<std::string> fewer = {"MODE=1"}, more = {"TOKEN=b", "MODE=2", "NEW=3"}, with = {"TOKEN=b", "MODE=2"};
    check("one it no longer sets", !kept_env_now(k, &fewer, &now, &said) && said.find("no longer sets TOKEN") != std::string::npos);
    check("one it sets now too", kept_env_now(k, &more, &now, &said) && now == with && said.find("it sets NEW too") != std::string::npos);
    check("none was set", kept_env_now({}, nullptr, &now, &said) && now.empty() && said.empty());
}

// The runs of a project on another machine, kept on this one.
static void test_elsewhere(const std::string& dir) {
    ::setenv("BLIT_STATE_DIR", (dir + "/state").c_str(), 1);
    const std::string root = "ssh://box/home/a/p";
    check("none of its other state here", project_state_db(root) == nullptr);
    const std::shared_ptr<StateDb> db = project_runs_db(root);
    check("a store of its runs", db != nullptr);
    if (!db) return;
    FeedRun r;
    r.kind = "build", r.name = "Build", r.cmd = "make", r.dir = root, r.commit = "c1";
    check("one kept", feed_add(*db, r));
    check("and read", feed_recent(*db, 9).size() == 1 && feed_recent(*db, 9)[0].cmd == "make");
    check("another machine's of the same path: its own", feed_recent(*project_runs_db("ssh://other/home/a/p"), 9).empty());
    check("a throwaway container's: none", project_runs_db("docker://blit-throwaway-3f2a/work") == nullptr);
    check("in blit's state folder", std::filesystem::exists(project_state_here(root, "state.db")));
}

int main() {
    std::string tmpl_name = scratch_name("blit-runfeed-XXXXXX");
    char* const tmpl = tmpl_name.data();
    const char* made = ::mkdtemp(tmpl);
    if (!made) return 1;
    const std::string dir = made;
    test_store(dir);
    test_last(dir);
    test_spread(dir);
    test_git(dir);
    test_kinds();
    test_summary();
    test_digest();
    test_digest_noise();
    test_again();
    test_environment();
    test_elsewhere(dir);
    test_fpga();
    test_size();
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("runfeed: all passed\n");
    return failed ? 1 : 0;
}
