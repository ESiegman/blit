// The files finished runs made (runresults.hpp), in a folder of its own
// under /tmp: a project's state.db from before them brought up with its runs
// kept; files copied beside it and found again once it is opened anew; the
// oldest run's let go first when the limit is reached, and never a pinned
// one's, nor the run itself; what is too large, or has no room beside what is
// pinned, not kept, and said; a copy that fails or is stopped; a run dropped
// by the feed's own cap; what a cleanup takes; a folder moved there, and put
// back where it cannot be. Work that is no task's handed over as it ends
// (finishedruns.hpp). And the filter of the runs (runfilter.hpp).
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <stop_token>
#include <string>
#include <vector>

#include "blitstate.hpp"
#include "finishedruns.hpp"
#include "runfeed.hpp"
#include "runfilter.hpp"
#include "runresults.hpp"
#include "scratch.hpp"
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

static std::string read(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

static FeedRun run(const char* kind, const char* name, int status = 0) {
    FeedRun r;
    r.kind = kind, r.name = name, r.cmd = std::string("do ") + name, r.dir = "/p", r.commit = "aaaa1111", r.branch = "main";
    r.started = 99, r.ended = 100, r.status = status, r.seconds = 1;
    return r;
}

// The runs whose files are there, the oldest first: "a b".
static std::string with_files(StateDb& db) {
    std::string out;
    const std::vector<FeedRun> all = feed_recent(db, 5000);
    for (size_t i = all.size(); i-- > 0;)
        if (all[i].files) out += (out.empty() ? "" : " ") + all[i].name;
    return out;
}

static i64 added(StateDb& db, const char* name, size_t bytes, u64 limit, std::string* why, bool pinned = false) {
    FeedRun r = run("sweep", name);
    r.pinned = pinned;
    check("run added", feed_add(db, r));
    (void)results_keep(db, r.id, {{"out.txt", {}, std::string(bytes, name[0])}}, limit, {}, why);
    return r.id;
}

static void test_old_form(const std::string& dir) {
    const std::string path = dir + "/old/state.db";
    std::string why;
    {
        StateSchema old = project_state_schema("");
        old.migrations.resize(4);
        old.caps.clear();
        const std::unique_ptr<StateDb> db = StateDb::open(path, old, &why);
        if (!db) return check("old opens", why, "");
        check("old version", db->version(), 4);
        check("a run of before", db->exec("INSERT INTO feed(kind, name, cmd, dir, commit_id, branch, started, ended, seconds, status, stopped, errors, warnings, summary, log) "
                                          "VALUES ('test', 'unit', 'ctest', '/p', 'abcd', 'main', 1, 2, 1.5, 3, 0, 1, 0, 'exit 3', 'its output')"));
    }
    const std::unique_ptr<StateDb> db = StateDb::open(path, project_state_schema(""), &why);
    if (!db) return check("opens", why, "");
    check("version", db->version(), 7);
    const std::vector<FeedRun> runs = feed_recent(*db, 10);
    check("its run is there", static_cast<i64>(runs.size()), 1);
    if (runs.empty()) return;
    const std::optional<FeedRun> r = feed_get(*db, runs[0].id);
    check("as it was", r ? r->name + " " + r->cmd + " " + std::to_string(r->status) + " " + r->log : "", "unit ctest 3 its output");
    check("a command's, not pinned, with no files", r && r->maker.empty() && r->ask.empty() && !r->pinned && !r->files && !r->bytes);
    check("and can be given files", results_keep(*db, runs[0].id, {{"a.txt", {}, "a"}}, 100, {}, &why));
}

static void test_kept(const std::string& dir) {
    const std::string path = dir + "/kept/state.db";
    std::string why;
    i64 id = 0;
    {
        const std::unique_ptr<StateDb> db = StateDb::open(path, project_state_schema(""), &why);
        if (!db) return check("opens", why, "");
        std::ofstream(dir + "/table.csv") << "N,seconds\n1,0.5\n";
        FeedRun r = run("sweep", "rate");
        r.maker = "sweep", r.ask = "{\"v\":1}";
        check("added", feed_add(*db, r));
        id = r.id;
        check("kept", results_keep(*db, id, {{"table.csv", dir + "/table.csv"}, {"a/b.txt", {}, "text"}, {"table.csv", {}, "two"}}, 1000, {}, &why));
        check("why", why, "");
    }
    // (As after a restart: what ran it and its files are read from the disk.)
    const std::unique_ptr<StateDb> db = StateDb::open(path, project_state_schema(""), &why);
    const std::optional<FeedRun> r = feed_get(*db, id);
    check("what runs it again", r ? r->maker + " " + r->ask : "", "sweep {\"v\":1}");
    check("how many, and how large", r ? std::to_string(r->files) + " " + std::to_string(r->bytes) : "", "3 23");
    const std::vector<RunFile> files = results_of(*db, id);
    check("files", static_cast<i64>(files.size()), 3);
    if (files.size() != 3) return;
    check("copied", read(files[0].path), "N,seconds\n1,0.5\n");
    check("a name that is a path is one file's", files[1].name + "=" + read(files[1].path), "a_b.txt=text");
    check("a name there is twice", files[2].name + "=" + read(files[2].path), "2-table.csv=two");
    check("in the folder beside the state", files[0].path.starts_with(dir + "/kept/results/"));
    check("in words", run_file_words(files[1]), "a_b.txt (4 B)");
}

static void test_limit(const std::string& dir) {
    std::string why;
    const std::unique_ptr<StateDb> db = StateDb::open(dir + "/limit/state.db", project_state_schema(""), &why);
    if (!db) return check("opens", why, "");
    const i64 a = added(*db, "a", 40, 100, &why, true);
    const i64 b = added(*db, "b", 40, 100, &why);
    check("both are there", with_files(*db), "a b");
    added(*db, "c", 30, 100, &why);
    check("the oldest that is not pinned goes", with_files(*db), "a c");
    check("with its file", !std::filesystem::exists(results_of(*db, b)[0].path));
    check("what it was stays", run_file_words(results_of(*db, b)[0]), "out.txt (40 B, let go)");
    const std::optional<FeedRun> was = feed_get(*db, b);
    check("and the run", was ? was->cmd + " " + was->commit : "", "do b aaaa1111");
    added(*db, "d", 20, 100, &why);
    check("nothing goes while there is room", with_files(*db), "a c d");
    check("nothing was wrong", why, "");

    // (What cannot be kept takes nothing else's place.)
    const i64 e = added(*db, "e", 101, 100, &why);
    check("larger than the limit", why, "they are 101 B, and the limit is 100 B");
    check("said of the run", run_file_words(results_of(*db, e)[0]), "out.txt (101 B, not kept: no room)");
    check("the others stay", with_files(*db), "a c d");
    why.clear();
    added(*db, "f", 70, 100, &why);
    check("no room beside what is pinned", why, "they are 70 B, and the pinned runs' take 40 B of the 100 B there are");
    check("the others still stay", with_files(*db), "a c d");

    // (A lower limit: all that is not pinned goes, and the pinned are over it.)
    check("let go for it", static_cast<i64>(results_trim(*db, 30)), 50);
    check("the pinned one's are there", with_files(*db), "a");
    check("its file too", read(results_of(*db, a)[0].path), std::string(40, 'a'));
    const ResultsUse use = results_use(*db, 30);
    check("pinned past the limit", use.over() && use.pinned == 40 && use.pinned_runs == 1 && use.runs == 1);
    check("not pinned: it goes", run_pin(*db, a, false) && results_trim(*db, 30) == 40 && with_files(*db).empty());

    // (Pinned in the list too: the feed's own cap passes it over.)
    run_pin(*db, a, true);
    const i64 g = added(*db, "g", 10, 100, &why);
    const std::string file = results_of(*db, g)[0].path;
    db->transaction([&] {
        for (int i = 0; i < 2010; ++i) {
            FeedRun x = run("run", "x");
            feed_add(*db, x);
        }
        return true;
    });
    db->trim();
    check("the pinned run is still there", feed_get(*db, a).has_value());
    check("one that is not has gone", !feed_get(*db, g).has_value());
    check("the cap is of the others", db->one("SELECT count(*) FROM feed WHERE pinned = 0")->integer(), 2000);
    check("its file was there until now", std::filesystem::exists(file));
    check("and goes with it", results_trim(*db, 100) == 10 && !std::filesystem::exists(file) && results_of(*db, g).empty());
}

static void test_not_whole(const std::string& dir) {
    std::string why;
    const std::unique_ptr<StateDb> db = StateDb::open(dir + "/part/state.db", project_state_schema(""), &why);
    if (!db) return check("opens", why, "");
    added(*db, "a", 50, 100, &why);
    FeedRun r = run("profile", "p");
    feed_add(*db, r);
    check("one of its files is not there", !results_keep(*db, r.id, {{"ok.txt", {}, "ok"}, {"gone.bin", dir + "/none"}}, 100, {}, &why));
    check("why", !why.empty());
    check("the run says so", run_file_words(results_of(*db, r.id)[1]), "gone.bin (0 B, not written whole)");
    std::stop_source stop;
    stop.request_stop();
    check("stopped", !results_keep(*db, r.id, {{"ok.txt", {}, "ok"}}, 100, stop.get_token(), &why));
    check("nothing else went", with_files(*db), "a");

    // (What a blit that ended meanwhile left; and a folder of a state.db moved aside.)
    const std::string folder = results_folder(*db);
    std::filesystem::create_directories(folder + "/20200101-000000-7");
    std::ofstream(folder + "/20200101-000000-7/big.bin") << std::string(300, 'x');
    const ResultsUse use = results_use(*db, 100);
    check("strays are counted", static_cast<i64>(use.strays), 300);
    check("and are no run's", static_cast<i64>(use.kept), 50);
    check("a trim leaves them", results_trim(*db, 100) == 0 && std::filesystem::exists(folder + "/20200101-000000-7"));
    check("a cleanup takes them alone", results_clean(*db, ResultsClean::kStrays, 1000) == 300 && with_files(*db) == "a");

    const i64 p = added(*db, "p", 10, 100, &why, true);
    FeedRun late = run("sweep", "l");
    late.ended = 100 + 31 * 86400;
    feed_add(*db, late);
    (void)results_keep(*db, late.id, {{"l", {}, "llll"}}, 100, {}, &why);
    const i64 now = late.ended + 5;
    check("older than 30 days: how much", static_cast<i64>(results_cleanable(*db, ResultsClean::kOld, now)), 50);
    check("and only those", results_clean(*db, ResultsClean::kOld, now) == 50 && with_files(*db) == "p l");
    check("all but the pinned", results_clean(*db, ResultsClean::kAll, now) == 4 && with_files(*db) == "p");
    check("the pinned one's file", read(results_of(*db, p)[0].path), std::string(10, 'p'));
}

// A folder that goes to the run's files in place of a copy (a recording), and
// stays where it was where they are not kept.
static void test_moved(const std::string& dir) {
    namespace fs = std::filesystem;
    std::string why;
    const std::unique_ptr<StateDb> db = StateDb::open(dir + "/moved/state.db", project_state_schema(""), &why);
    if (!db) return check("opens", why, "");
    const std::string from = dir + "/rec-20270101-101500";
    fs::create_directories(from + "/mmaps");
    std::ofstream(from + "/events") << std::string(30, 'e');
    std::ofstream(from + "/mmaps/a") << std::string(20, 'm');
    FeedRun r = run("test", "r");
    feed_add(*db, r);
    const auto whole = [&] { return read(from + "/events").size() == 30 && read(from + "/mmaps/a").size() == 20; };
    check("no room", !results_keep(*db, r.id, {{.name = "rec", .from = from, .moved = true}}, 40, {}, &why) && whole());
    check("the others are kept without it", !results_keep(*db, r.id, {{"a.json", {}, "{}"}, {.name = "rec", .from = from, .moved = true}}, 40, {}, &why) && whole() && results_of(*db, r.id).size() == 1 && read(results_of(*db, r.id)[0].path) == "{}");
    check("and where it is said", why.ends_with("Left where it was: " + from));
    FeedRun s = run("test", "s");
    feed_add(*db, s);
    check("another file is not there: put back", !results_keep(*db, s.id, {{.name = "rec", .from = from, .moved = true}, {"gone", dir + "/none"}}, 1000, {}, &why) && whole());
    FeedRun t = run("test", "t");
    feed_add(*db, t);
    check("moved", results_keep(*db, t.id, {{"a.json", {}, "{}"}, {.name = "rec", .from = from, .moved = true}}, 1000, {}, &why));
    check("not where it was", !fs::exists(from));
    const std::vector<RunFile> files = results_of(*db, t.id);
    check("its files with it", files.size() == 2 && read(files[1].path + "/events").size() == 30 && read(files[1].path + "/mmaps/a").size() == 20);
    check("counted whole", files.size() == 2 ? static_cast<i64>(files[1].bytes) : 0, 50);
    check("let go whole", results_clean(*db, ResultsClean::kAll, 1000) == 54 && !fs::exists(files[1].path));
}

static void test_handed_over() {
    FinishedRuns runs;
    std::string heard;
    runs.on_begin = [&](const RunHandle& r) { heard += "begin " + r->run.name + " in " + r->run.dir + "; "; };
    runs.on_end = [&](const RunHandle& r) { heard += "end " + std::to_string(r->run.status) + "; "; };
    FeedRun a;
    a.name = "a", a.maker = "sweep";
    const RunHandle h = runs.begin("/p", a);
    h->run.status = 2;
    runs.end(h);
    runs.end(h);
    check("told of each once", heard, "begin a in /p; end 2; ");
    check("its times", h->run.started > 0 && h->run.ended >= h->run.started && h->run.seconds >= 0);
    std::string again;
    runs.maker("sweep", {.again = [&](const FeedRun& r) { again = r.name; }});
    check("none of another name", runs.maker("mpi") == nullptr);
    if (const RunMaker* m = runs.maker("sweep")) m->again(h->run);
    check("run again by its maker", again, "a");
    runs.in_terminal(7);
    check("the terminal one runs in", runs.has_terminal(7) && !runs.has_terminal(8));
}

static void test_filter() {
    std::vector<FeedRun> runs(5);
    runs[0] = run("build", "app");
    runs[1] = run("sweep", "blocks", 1), runs[1].cmd = "N=1,2 : ./bench {N}", runs[1].seconds = 700, runs[1].pinned = true;
    runs[2] = run("mpi", "solver", 139), runs[2].commit = "bbbb2222", runs[2].branch = "fix/halo";
    runs[3] = run("check", "steps"), runs[3].stopped = true, runs[3].status = -1;
    runs[4] = run("run", "notes"), runs[4].commit.clear(), runs[4].ended = 4000, runs[4].errors = 2, runs[4].dir = "/p/sub";
    const auto names = [&](const char* typed) {
        RunFilter f;
        std::string why, out;
        if (!RunFilter::read(typed, &f, &why)) return "no: " + why;
        for (const FeedRun& r : runs)
            if (f.pass(r, "aaaa1111", 7600)) out += (out.empty() ? "" : " ") + r.name;
        return out;
    };
    check("nothing typed", names("  "), "app blocks solver steps notes");
    check("failed at the commit checked out", names("status == failed and commit == HEAD"), "blocks");
    check("failed", names("status = failed"), "blocks solver");
    check("another word for it", names("status is failure"), "blocks solver");
    check("not ok", names("status != ok"), "blocks solver steps");
    check("an exit status", names("status == 139"), "solver");
    check("more than one", names("status > 1"), "solver");
    check("kinds", names("kind = sweep or kind = MPI"), "blocks solver");
    check("the first letters of a commit", names("commit == BBBB2"), "solver");
    check("another commit", names("commit != head"), "solver notes");
    check("no commit", names("commit = null"), "notes");
    check("a branch", names("branch ~ ^fix/"), "solver");
    check("a folder", names("folder ~ sub$"), "notes");
    check("the command", names("command contains ./BENCH"), "blocks");
    check("how long it took", names("took > 10m"), "blocks");
    check("how long ago", names("age <= 1h"), "notes");
    check("longer ago", names("age > 2h"), "app blocks solver steps");
    check("errors", names("errors > 0"), "notes");
    check("pinned", names("pinned"), "blocks");
    check("not pinned", names("pinned = no kind = sweep"), "");
    check("a word", names("bench"), "blocks");
    check("a word of how it ended", names("stopped"), "steps");
    check("the start of a commit, as a word", names("bbbb"), "solver");
    check("text and a field", names("!app status = ok"), "notes");
    check("no such field", names("stauts == failed"), "no: A run has no \"stauts\". It has status, kind, name, command, commit, branch, folder, took, age, errors, warnings, pinned");
    check("no such status", names("status == broken"), "no: A run's status is ok, failed or stopped, or the number it exited with");
    check("no such kind", names("kind == swep"), "no: A run's kind is one of build, flash, sim, bench, test, sweep, mpi, check, profile, run");
    check("no commit", names("commit == main"), "no: A commit is HEAD, or the first letters of its hash, 4 or more");
    check("commits have no order", names("commit < HEAD"), "no: Commits are compared with == or !=");
    check("no time", names("took > long"), "no: Not a length of time: long (90, 1.5s, 20m, 2h, 3d)");
    RunFilter f;
    std::string why;
    check("HEAD is asked for", RunFilter::read("commit != HEAD", &f, &why) && f.asks_head());
    check("with none known, no run is at it", RunFilter::read("commit == HEAD", &f, &why) && !f.pass(runs[0], "", 0) && !f.pass(runs[4], "", 0));
    check("a GPU profile's kind", feed_kind("gpu-profile", "Kernels", "rocprofv3 ./app"), "profile");
    for (const std::string_view k : run_kinds()) check("each kind can be asked for", names(("kind = " + std::string(k)).c_str()).starts_with("no:") ? std::string(k) : std::string(), "");
}

int main() {
    std::string name = scratch_name("blit-runresults-XXXXXX");
    const char* const made = ::mkdtemp(name.data());
    if (!made) return 1;
    const std::string dir = made;
    test_old_form(dir);
    test_kept(dir);
    test_limit(dir);
    test_not_whole(dir);
    test_moved(dir);
    test_handed_over();
    test_filter();
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("runresults: all passed\n");
    return failed ? 1 : 0;
}
