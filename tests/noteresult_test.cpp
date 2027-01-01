// A note's live results (src/editor/noteresult.hpp, noteresultread.hpp,
// noteresultdraw.hpp): blocks read and written, frozen and let go; builds,
// tests of two runners, FPGA timing, CSV and TSV plots, pictures, and a
// stretch of the same simulation as a VCD and as an FST, each read from
// files made here; what is kept shown where the project is gone, older or
// broken, and said to be; and the pictures' text drawn.
// argv[1]: tests/wave.
#include "noteresult.hpp"

#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <random>
#include <string>

#include "blitstate.hpp"
#include "chart.hpp"
#include "diagram.hpp"
#include "fpgahistory.hpp"
#include "fsio.hpp"
#include "markdown.hpp"
#include "moduleuse.hpp"
#include "noteembed.hpp"
#include "noteresultdraw.hpp"
#include "noteresultread.hpp"
#include "provlog.hpp"
#include "runfeed.hpp"
#include "scratch.hpp"
#include "statedb.hpp"

using namespace blit;

namespace {

int failures = 0;
std::string waves;  // tests/wave
void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failures;
    std::printf("FAILED %s\n  got:\n%s\n  want:\n%s\n", what.c_str(), got.c_str(), want.c_str());
}
void has(const std::string& what, const std::string& got, const std::string& part) {
    if (got.contains(part)) return;
    ++failures;
    std::printf("FAILED %s\n  got:\n%s\n  without:\n%s\n", what.c_str(), got.c_str(), part.c_str());
}
void hasnt(const std::string& what, const std::string& got, const std::string& part) {
    if (!got.contains(part)) return;
    ++failures;
    std::printf("FAILED %s\n  got:\n%s\n  with:\n%s\n", what.c_str(), got.c_str(), part.c_str());
}

void write(const std::string& path, const std::string& text, i64 at = 0) {
    std::filesystem::create_directories(std::filesystem::path(path).parent_path());
    if (std::FILE* f = std::fopen(path.c_str(), "wb")) std::fwrite(text.data(), 1, text.size(), f), std::fclose(f);
    const timeval t[2] = {{static_cast<time_t>(at), 0}, {static_cast<time_t>(at), 0}};
    if (at) (void)::utimes(path.c_str(), t);
}
std::string read(const std::string& path) {
    std::string text;
    (void)fs_read(path, &text, 1u << 20);
    return text;
}
size_t files_in(const std::string& dir) {
    size_t n = 0;
    std::error_code no;
    for (const auto& e : std::filesystem::directory_iterator(dir, no)) (void)e, ++n;
    return n;
}

constexpr i64 kDay = 1'766'516'710;  // Dec 23 2025, 19:05:10 UTC

std::string how(const NoteResultShown& s) {
    static constexpr const char* kHow[] = {"reading", "wrong", "none", "live", "saved", "frozen"};
    return kHow[s.how];
}

// ---------------------------------------------------------------- the block

std::string asked(const std::string& block) {
    NoteResultAsk a;
    std::string why;
    return note_result_ask(block, &a, &why) ? note_result_block(a) : why;
}

void test_blocks() {
    check("a build", asked("build: ~/lab/cpu/\ntask: firmware\n"), "```result\nbuild: ~/lab/cpu\ntask: firmware\n```\n");
    check("waves", asked("Waves: ~/tb.vcd\r\n\r\n signal: tb.count (unsigned)\nsignal: tb.clk\nto: 240 ns\nfrom: 100 ns\n"),
          "```result\nwaves: ~/tb.vcd\nsignal: tb.count (unsigned)\nsignal: tb.clk\nfrom: 100 ns\nto: 240 ns\n```\n");
    check("a plot", asked("plot: a b.csv\nx: time\ny: temp: in\ny: v\nas: points"), "```result\nplot: a b.csv\nx: time\ny: temp: in\ny: v\nas: points\n```\n");
    check("frozen", asked("test: ~/p\nrun: 2025-12-23 14:05:10 -0500"), "```result\ntest: ~/p\nrun: " + note_result_time(kDay) + "\n```\n");
    check("nothing in it", asked("\n\n"), "line 1: a result begins with build:, test:, timing:, plot: or waves:");
    check("another word first", asked("task: x"), "line 1: a result begins with build:, test:, timing:, plot: or waves:");
    check("no folder", asked("build:"), "line 1: the project's folder goes after build:");
    check("no file", asked("plot: "), "line 1: the file goes after plot:");
    check("a word of another kind", asked("build: ~/p\nsignal: clk"), "line 2: a build result has no signal:");
    check("no word", asked("build: ~/p\n\nfirmware"), "line 3: a line is a word, a colon and what it is");
    check("no time", asked("build: ~/p\nrun: yesterday"), "line 2: run: takes a time, as 2026-12-23 14:05:10");
    check("a word with nothing", asked("build: ~/p\ntask:"), "line 2: nothing after task:");
    check("no such look", asked("plot: a.csv\nas: bars"), "line 2: as: takes points or line");

    check("a time, read in any zone", std::to_string(note_result_time_read("2025-12-23 14:05:10 -0500")), std::to_string(kDay));
    check("the other way", std::to_string(note_result_time_read("2025-12-24 00:35:10 +0530")), std::to_string(kDay));
    check("written and read", std::to_string(note_result_time_read(note_result_time(kDay))), std::to_string(kDay));
    for (const char* no : {"2025-13-23 14:05:10", "2025-12-23", "2025-12-23 14:05:10 EST", "", "1969-01-01 00:00:00 +0000"}) check(std::string("no time: ") + no, std::to_string(note_result_time_read(no)), "0");

    NoteResultAsk a, b;
    std::string why;
    (void)note_result_ask("build: ~/lab/cpu\ntask: a b", &a, &why), b = a, b.run = kDay;
    has("a name for what is kept", note_result_key(a), "build-cpu-a-b-");
    check("frozen: the same, and its run", note_result_key(b), note_result_key(a) + "-20251223T190510Z");
    b = a, b.task = "other";
    check("another task: another", note_result_key(a) == note_result_key(b) ? "same" : "other", "other");
}

std::string frozen(const std::string& note, u32 line, i64 run) {
    const std::optional<NoteResultEdit> e = note_result_freeze(note, line, run);
    return e ? note.substr(0, e->from) + e->text + note.substr(e->to) : "nothing";
}

void test_freeze() {
    const std::string run = "run: " + note_result_time(kDay), note = "Text\n\n```result\nbuild: ~/p\ntask: a\n```\nMore\n";
    check("the block a line is in", note_result_at(note, 3).value_or("none"), "build: ~/p\ntask: a\n");
    check("its fence too", note_result_at(note, 2).value_or("none"), "build: ~/p\ntask: a\n");
    check("a line in none", note_result_at(note, 0).value_or("none"), "none");
    check("another block", note_result_at("```cpp\nbuild: x\n```\n", 1).value_or("none"), "none");
    const std::string cold = frozen(note, 2, kDay);
    check("frozen", cold, "Text\n\n```result\nbuild: ~/p\ntask: a\n" + run + "\n```\nMore\n");
    check("frozen at the same: nothing to do", frozen(cold, 4, kDay), "nothing");
    has("at another", frozen(cold, 4, kDay + 60), "task: a\nrun: " + note_result_time(kDay + 60) + "\n```");
    check("let go", frozen(cold, 4, 0), note);
    check("not frozen: nothing to let go", frozen(note, 4, 0), "nothing");
    check("in a quote", frozen("> ```result\n> build: ~/p\n> ```\n", 1, kDay), "> ```result\n> build: ~/p\n> " + run + "\n> ```\n");
    check("in a list", frozen("- a\n  ```result\n  build: ~/p\n  ```\n", 1, kDay), "- a\n  ```result\n  build: ~/p\n  " + run + "\n  ```\n");
    check("no end yet", frozen("```result\nbuild: ~/p", 0, kDay), "```result\nbuild: ~/p\n" + run);
    u32 line = 0;
    i64 at = 0;
    check("a link", note_result_link("result:freeze:12:1766516710", &line, &at) ? std::to_string(line) + " " + std::to_string(at) : "no", "12 1766516710");
    for (const char* no : {"result:freeze:12", "result:freeze:12:5x", "result:freeze:12:-5", "note:a", ""}) check(std::string("no link: ") + no, note_result_link(no, &line, &at) ? "yes" : "no", "no");
}

void test_kept() {
    NoteResult r;
    r.title = "Build \"a\"", r.how = '+', r.said = "ok, 1.0 s", r.facts = {{"flash", "11.8 KB"}}, r.list = {"one", "two"}, r.picture = "noteresult plot\nseries line a\n1 2\n";
    r.at = kDay, r.commit = "0123456789abcdef", r.branch = "main", r.made_by = "Plot", r.stamp = "1.2 3", r.file = "a.png";
    NoteResult back;
    check("kept and read", note_result_parse(note_result_json(r), &back) ? note_result_json(back) : "no", note_result_json(r));
    for (const char* no : {"", "{", "[]", "{}", "{\"title\":\"a\"}", "{\"title\":\"a\",\"at\":5,\"file\":\"../../x.png\"}"}) check(std::string("not one: ") + no, note_result_parse(no, &back) ? "yes" : "no", "no");
    NoteResultShown s;
    s.how = NoteResultShown::kLive, s.ask.target = "~/a_b*c", s.result = r, s.result.picture.clear(), s.result.file.clear(), s.result.title = "Build *x* `y`";
    const std::string md = note_result_markdown(s, 7);
    has("what a run says is text", md, "\\*x\\*");
    has("a link that freezes it", md, "[Freeze](result:freeze:7:1766516710)");
    hasnt("in a note embedded: none", note_result_markdown(s, -1), "result:freeze");
    std::string rows;
    r.said = "[a](b) f(x) + g[1]", r.facts = {{"[ram]", "2.0 KB (+1.0 KB)"}}, r.list = {"[1] f(2)"}, r.picture.clear();
    s.result = r, s.result.file.clear();
    for (const MdRow& row : md_render(note_result_markdown(s, 7), 100)) rows += md_row_text(row) + "\n";
    has("brackets are no links and no math", rows, "[a](b) f(x) + g[1]");
    has("in what it measured", rows, "[ram]: 2.0 KB (+1.0 KB)");
    has("in a test's name", rows, "[1] f(2)");
    has("its commit and branch", md, "commit 0123456789 on main, by Plot");
}

// ---------------------------------------------------------------- read

struct Place {
    std::string top, home, notes;
    Place() {
        std::string name = scratch_name("blit-noteresult-XXXXXX");
        top = std::filesystem::canonical(::mkdtemp(name.data())).string();
        home = top + "/home", notes = home + "/notes";
        std::filesystem::create_directories(notes);
        (void)::setenv("HOME", home.c_str(), 1);
    }
    ~Place() {
        std::error_code no;
        std::filesystem::remove_all(top, no);
    }
    [[nodiscard]] NoteResultShown get(const std::string& block, bool keep = true) const { return note_result_get(block, notes, keep, {}); }
    [[nodiscard]] std::string kept() const { return note_results_folder(notes); }
};

FeedRun run(StateDb& db, const std::string& kind, const std::string& name, i64 at, int status, const std::string& log = {}, std::vector<FeedMetric> sizes = {}) {
    FeedRun r;
    r.kind = kind, r.name = name, r.cmd = "x", r.commit = "0123456789abcdef0123456789abcdef01234567", r.branch = "main", r.log = log;
    r.started = at - 2, r.ended = at, r.status = status, r.seconds = 2.5;
    r.summary = feed_summary(r);
    std::string why;
    if (!feed_add(db, r, &why) || (!sizes.empty() && !feed_metrics_add(db, r.commit, r.branch, r.id, at, sizes, &why))) check("a run kept", why, "");
    return r;
}

void test_runs(const Place& p) {
    const std::string cpu = p.home + "/lab/cpu";
    write(cpu + "/main.c", "int main;\n");
    const std::string build = "build: ~/lab/cpu\ntask: firmware\n";
    check("no run yet", how(p.get(build)), "none");
    has("said so", p.get(build).why, "this machine has no build of it named \"firmware\"");
    check("nothing made for the asking", std::to_string(fs_kind(project_state(cpu, "state.db"))), "0");
    check("nothing kept of nothing", std::to_string(fs_kind(p.kept())), "0");
    check("no such folder", p.get("build: ~/nowhere").why, "the project's folder is not on this machine");
    check("another machine's", p.get("build: ssh://box/lab").why, "it is on another machine, which a note does not ask");
    check("no whole path", p.get("build: lab/cpu").why, "a whole path is wanted, or one from ~/");
    check("no block", how(p.get("bild: x")), "wrong");

    std::filesystem::create_directories(std::filesystem::path(project_state(cpu, "state.db")).parent_path());
    std::string why;
    const std::shared_ptr<StateDb> db = StateDb::open(project_state(cpu, "state.db"), project_state_schema({}), &why);
    if (!db) return check("a project's state", why, "open");
    run(*db, "build", "firmware", kDay, 0, {}, {{"program size: flash", 11000, "B"}, {"program size: ram", 2048, "B"}});
    run(*db, "build", "other", kDay + 5, 1);
    NoteResultShown s = p.get(build);
    check("the newest", how(s) + " " + s.result.title + " " + std::string(1, s.result.how), "live Build firmware +");
    has("how long it took", s.result.said, "2.5 s");
    check("its sizes", s.result.facts.size() == 2 ? s.result.facts[0].first + " " + s.result.facts[0].second : "none", "flash 10.7 KB");
    run(*db, "build", "firmware", kDay + 60, 0, {}, {{"program size: flash", 12024, "B"}, {"program size: ram", 2048, "B"}});
    s = p.get(build);
    check("a newer one", how(s) + " " + std::to_string(s.result.at - kDay), "live 60");
    has("against the one before", s.result.facts[0].second, "(+");
    check("the same as before: only it", s.result.facts[1].second, "2 KB");
    check("whichever was last", p.get("build: ~/lab/cpu").result.title, "Build firmware");
    check("one that failed", p.get("build: ~/lab/cpu\ntask: other").result.how == '-' ? "failed" : "ok", "failed");

    // Frozen at the first, with a newer one said to be there.
    const std::string cold = build + "run: " + note_result_time(kDay);
    s = p.get(cold);
    check("frozen", how(s) + " " + std::to_string(s.result.at - kDay) + " " + std::to_string(s.newer - kDay), "frozen 0 60");
    has("said so", note_result_markdown(s, 3), "**Frozen** at this run; there is a newer one, of Dec");
    has("and let go", note_result_markdown(s, 3), "[Follow the newest](result:freeze:3:0)");
    const std::vector<NoteResultRun> all = note_result_runs(cold, p.notes);
    check("the runs it can be frozen at", std::to_string(all.size()) + " " + std::to_string(all.empty() ? 0 : all[0].at - kDay), "2 60");
    check("a run that is not there", p.get(build + "run: " + note_result_time(kDay + 1)).why, "that run is no longer kept on this machine");

    // Two runners' tests.
    run(*db, "test", "unit", kDay + 100, 8, "50% tests passed, 1 tests failed out of 2\n\nThe following tests FAILED:\n\t  2 - lexer_*x* (Failed)\n");
    run(*db, "test", "py", kDay + 101, 0, "===== 7 passed, 1 skipped in 0.10s =====\n");
    s = p.get("test: ~/lab/cpu\ntask: unit");
    check("CTest's", s.result.said + "; " + (s.result.list.empty() ? "" : s.result.list[0]), "1 passed, 1 failed, 2.5 s; lexer_*x*");
    has("named", note_result_markdown(s, 0), "- lexer\\_\\*x\\*");
    check("pytest's", p.get("test: ~/lab/cpu\ntask: py").result.said, "7 passed, 1 skipped, 2.5 s");

    // The timing of two tools' builds: slack, and fastest clocks.
    FpgaRun f;
    f.task = "hold alone", f.at = kDay + 150, f.numbers = {{"WHS", 0.05, "ns"}};
    (void)fpga_run_add(*db, f, {});
    f.task = "Vivado", f.commit = "abcdef0123456789", f.at = kDay + 200, f.numbers = {{"LUT", 100, ""}, {"WNS", -0.112, "ns"}, {"WHS", 0.05, "ns"}};
    (void)fpga_run_add(*db, f, {});
    f.task = "nextpnr", f.at = kDay + 201, f.numbers = {{"LUT", 90, ""}, {"Fmax clk", 83.25, "MHz"}};
    (void)fpga_run_add(*db, f, {});
    f.task = "synthesis", f.at = kDay + 202, f.numbers = {{"LUT", 90, ""}};
    (void)fpga_run_add(*db, f, {});
    s = p.get("timing: ~/lab/cpu\ntask: Vivado");
    check("slack", s.result.said + "; " + s.result.facts[0].first + " " + s.result.facts[0].second + "; " + s.result.facts[1].second, "not met, by 0.112 ns; Worst setup slack -0.112 ns; +0.050 ns");
    check("hold's alone: no word that the timing was met", p.get("timing: ~/lab/cpu\ntask: hold alone").result.said, "hold met, setup not known");
    s = p.get("timing: ~/lab/cpu");
    check("the last with timing, its clock", s.result.title + ": " + s.result.facts[0].first + " " + s.result.facts[0].second, "Timing nextpnr: Fastest clock, clk 83.2 MHz");

    std::string found;
    for (const NoteResultFound& r : note_results_of(cpu)) found += std::string(note_result_word(r.ask.kind)) + " " + r.ask.target + " " + r.ask.task + "\n";
    check("what a project has", found, "test ~/lab/cpu py\ntest ~/lab/cpu unit\nbuild ~/lab/cpu firmware\nbuild ~/lab/cpu other\ntiming ~/lab/cpu nextpnr\ntiming ~/lab/cpu Vivado\ntiming ~/lab/cpu hold alone\n");
    check("a folder with nothing", std::to_string(note_results_of(p.home + "/lab").size()), "0");

    // On another machine: the notes are there, the project is not.
    const std::string away = p.top + "/away";
    std::filesystem::create_directories(away);
    std::filesystem::copy(p.notes, away + "/notes", std::filesystem::copy_options::recursive);
    (void)::setenv("HOME", away.c_str(), 1);
    s = note_result_get(build, away + "/notes", true, {});
    check("elsewhere: what was saved", how(s) + " " + std::to_string(s.result.at - kDay) + ", " + s.why, "saved 60, the project's folder is not on this machine");
    has("marked", note_result_markdown(s, 0), "**Saved copy**: the project");
    s = note_result_get(cold, away + "/notes", true, {});
    check("elsewhere: frozen", how(s) + " " + std::to_string(s.result.at - kDay), "frozen 0");
    // The project there too, with an older build: the newer copy is what is shown.
    const std::string theirs = away + "/lab/cpu";
    std::filesystem::create_directories(theirs);
    std::filesystem::create_directories(std::filesystem::path(project_state(theirs, "state.db")).parent_path());
    if (const std::shared_ptr<StateDb> older = StateDb::open(project_state(theirs, "state.db"), project_state_schema({}), &why)) {
        run(*older, "build", "firmware", kDay + 30, 0);
        s = note_result_get(build, away + "/notes", true, {});
        check("an older one there: the copy", how(s) + " " + std::to_string(s.result.at - kDay), "saved 60");
        has("and why", s.why, "this machine's newest is older");
        run(*older, "build", "firmware", kDay + 90, 0);
        s = note_result_get(build, away + "/notes", true, {});
        check("a newer one there: it", how(s) + " " + std::to_string(s.result.at - kDay), "live 90");
    }
    // Of a folder that may not show what is outside it: what is saved there, and nothing kept there of any other.
    NoteResultHome shut(away + "/notes");
    shut.shut = "Papers may not show what is outside it";
    s = note_result_get(build, shut, true, {});
    check("not let out: the copy", how(s) + " " + std::to_string(s.result.at - kDay) + ", " + s.why, "saved 90, " + shut.shut);
    std::filesystem::remove_all(note_results_folder(away + "/notes"));
    s = note_result_get(build, shut, true, {});
    check("no copy: nothing of it", how(s) + ", " + s.why, "none, no copy of it is saved with these notes, and " + shut.shut);
    check("nor its runs, nor is it watched", std::to_string(note_result_runs(build, shut).size()) + std::to_string(note_result_watched(build, shut).size()), "01");
    check("and nothing kept", std::to_string(fs_kind(note_results_folder(away + "/notes"))), "0");
    write(away + "/notes/data.csv", "a,b\n1,2\n2,3\n");
    write(away + "/secret.csv", "a,b\n1,2\n2,3\n");
    std::filesystem::create_symlink(away + "/secret.csv", away + "/notes/link.csv");
    check("a file of the folder itself", how(note_result_get("plot: ~/notes/data.csv\nx: a\ny: b\n", shut, true, {})), "live");
    check("not one it only links to", how(note_result_get("plot: ~/notes/link.csv\nx: a\ny: b\n", shut, true, {})), "none");
    check("whose", note_result_home_of(NoteFolders(std::vector<NoteFolder>{{"/n", "Notes", true, true, false, {}}, {"/p", "Papers", true, false, true, {}}}), "Papers:a.md").shut, shut.shut);
    check("a folder that may", note_result_home_of(NoteFolders("/n"), "a.md").shut, "");
    (void)::setenv("HOME", p.home.c_str(), 1);
}

void test_files(const Place& p) {
    const std::string csv = p.home + "/lab/load.csv";
    write(csv, "time,temp,name,\"a, b\"\n0,20.5,x,1\n1,21,y,2\n2,,z,3\n3,19,w,4\n", kDay);
    NoteResultShown s = p.get("plot: ~/lab/load.csv");
    check("a plot", how(s) + " " + s.result.title + ": " + s.result.said, "live load.csv: temp, a, b over time, 4 rows");
    Chart c;
    check("its numbers", note_plot_read(s.result.picture, &c) ? std::to_string(c.series.size()) + " " + std::to_string(c.series[0].x.size()) + " " + c.x.title : "no", "2 3 time");
    has("drawn", note_result_markdown(s, 0), "```noteresult\nnoteresult plot\n");
    has("a file is not a run", note_result_markdown(s, 0), "The file as it is now");
    s = p.get("plot: ~/lab/load.csv\nx: a, b\ny: temp\nas: points");
    check("the columns named", s.result.said, "temp over a, b, 4 rows");
    check("the rows along", p.get("plot: ~/lab/load.csv\nx: row\ny: time").result.said, "time over row, 4 rows");
    check("no such column", p.get("plot: ~/lab/load.csv\ny: tmp").why, "there is no column \"tmp\" in it");
    check("no numbers in it", p.get("plot: ~/lab/load.csv\ny: name").why, "the column \"name\" has no numbers");
    const std::string tsv = p.home + "/lab/t.tsv";
    write(tsv, "# made by a script\n1\t5\n2\t6\n");
    check("a TSV with no names", p.get("plot: ~/lab/t.tsv").result.said, "column 2 over column 1, 2 rows");
    write(p.home + "/lab/none.csv", "a,b\n");
    check("no rows", p.get("plot: ~/lab/none.csv").why, "there are no rows in it");

    // Written again: a new one, and the frozen copy stays.
    const std::string cold = "plot: ~/lab/load.csv\nrun: " + note_result_time(kDay);
    check("frozen as it was", how(p.get(cold)), "frozen");
    write(csv, "time,temp\n0,1\n1,2\n", kDay + 10);
    s = p.get("plot: ~/lab/load.csv");
    check("written again", how(s) + " " + s.result.said, "live temp over time, 2 rows");
    s = p.get(cold);
    check("the copy stays", how(s) + " " + s.result.said + " " + std::to_string(s.newer - kDay), "frozen temp, a, b over time, 4 rows 10");
    check("a time never kept", p.get("plot: ~/lab/load.csv\nrun: " + note_result_time(kDay + 3)).why, "the file has been written again since");
    // Broken now, and gone: the copy, and why.
    write(csv, "", kDay + 20);
    s = p.get("plot: ~/lab/load.csv");
    check("broken: the copy", how(s) + ", " + s.why, "saved, there are no rows in it");
    (void)::unlink(csv.c_str());
    s = p.get("plot: ~/lab/load.csv");
    check("gone: the copy", how(s) + " " + s.result.said + ", " + s.why, "saved temp over time, 2 rows, the file is not on this machine");

    // A picture's file: kept beside, one for each time it is another.
    const std::string png = p.home + "/lab/eye.png";
    write(png, "\x89PNG one", kDay);
    const size_t before = files_in(p.kept());
    s = p.get("plot: ~/lab/eye.png");
    check("a picture kept", read(s.picture), "\x89PNG one");
    has("shown", note_result_markdown(s, 0), "<img src=\"");
    const std::string first = s.picture;
    write(png, "\x89PNG two", kDay + 1);
    s = p.get("plot: ~/lab/eye.png");
    check("another picture, another name", first != s.picture && read(s.picture) == "\x89PNG two" ? "yes" : "no", "yes");
    check("the one before it gone", std::to_string(files_in(p.kept()) - before), "2");
    (void)p.get("plot: ~/lab/eye.png\nrun: " + note_result_time(kDay + 1));
    (void)::unlink(png.c_str());
    s = p.get("plot: ~/lab/eye.png");
    check("gone: the copy", how(s) + " " + read(s.picture), "saved \x89PNG two");
    check("only looked at: nothing kept", std::to_string((write(p.home + "/lab/n.csv", "a,b\n1,2\n"), (void)p.get("plot: ~/lab/n.csv", false), files_in(p.kept())) - before), "4");
}

std::string rows(const NoteResultShown& s) {
    NoteWaves w;
    if (!note_waves_read(s.result.picture, &w)) return how(s) + ": " + s.why;
    std::string out = std::to_string(w.from) + " " + std::to_string(w.to) + "\n";
    for (const NoteWaveRow& r : w.rows) {
        out += r.name + " " + static_cast<char>(r.kind) + ":";
        for (size_t k = 0; k < r.changes.size() && k < 4; ++k) out += " " + std::to_string(r.changes[k].first) + "=" + r.changes[k].second;
        out += "\n";
    }
    return out;
}

void test_waves(const Place& p) {
    // The same run as a VCD and as an FST; the task that wrote it named.
    const std::string block = "\nsignal: tb.count (unsigned)\nsignal: tb.clk\nsignal: tb.count[1]\nsignal: tb.temp\nsignal: tb.count (unsigned, curve)\nfrom: 10 ns\nto: 35 ns\n";
    const std::string want = "10000 35000\ncount v: 10000=0 15000=1 25000=2\nclk b: 10000=0 15000=1 20000=0 25000=1\ncount[1] b: 10000=0 25000=1\ntemp n: 10000=0 32000=1.5\ncount n: 10000=0 15000=1 25000=2\n";
    for (const char* name : {"icarus.vcd", "icarus.fst"}) {
        const std::string to = p.home + "/lab/" + name;
        std::error_code no;
        std::filesystem::copy_file(waves + "/" + name, to, std::filesystem::copy_options::overwrite_existing, no);
        const NoteResultShown s = p.get("waves: ~/lab/" + std::string(name) + block);
        check(std::string("waves of ") + name, rows(s), want);
        check(std::string("said, ") + name, s.result.said, "10 ns to 35 ns, in tb");
        const std::string all = rows(p.get("waves: ~/lab/" + std::string(name)));
        check(std::string("none named: the first there are, ") + name, std::to_string(std::ranges::count(all, '\n')), "9");
    }
    check("no such signal", p.get("waves: ~/lab/icarus.vcd\nsignal: tb.nope").why, "there is no signal tb.nope in it");
    check("no such time", p.get("waves: ~/lab/icarus.vcd\nfrom: noon").why, "from: \"noon\" is no time of it (as 100 ns)");
    check("nothing between", p.get("waves: ~/lab/icarus.vcd\nfrom: 20 ns\nto: 10 ns").why, "to: is not after from:");
    has("after its end", p.get("waves: ~/lab/icarus.vcd\nfrom: 2 s\nto: 3 s").why, "it ends at ");

    // By a run of a project's.
    const std::string sim = p.home + "/sim", dump = sim + "/tb.vcd";
    write(dump, read(waves + "/icarus.vcd"), kDay);
    std::filesystem::create_directories(std::filesystem::path(project_state(sim, "state.db")).parent_path());
    std::string why;
    if (const std::shared_ptr<StateDb> db = StateDb::open(project_state(sim, "state.db"), project_state_schema({}), &why)) {
        ProvRun r;
        r.name = "Simulate", r.cmd = "vvp tb", r.dir = sim, r.commit = "fedcba9876543210", r.started = kDay - 5, r.ended = kDay + 1;
        ProvFile f;
        f.path = dump;
        r.written.push_back(f);
        (void)db->exec("INSERT INTO runs(line) VALUES (?)", {StateValue(prov_line(r))}, &why);
    }
    const NoteResultShown s = p.get("waves: ~/sim/tb.vcd\nsignal: tb.clk");
    check("the run that wrote it", s.result.made_by + " " + s.result.commit, "Simulate fedcba9876543210");
    check("watched: the file and the project's runs", std::to_string(note_result_watched("waves: ~/sim/tb.vcd", p.notes).size()), "3");

    // More changes than can be drawn apart.
    std::string busy = "$timescale 1ns $end\n$var wire 8 ! n $end\n$var wire 1 % c $end\n$enddefinitions $end\n";
    for (int k = 0; k < 50'000; ++k) {
        std::string bits;
        for (int b = 7; b >= 0; --b) bits += (k >> b) & 1 ? '1' : '0';
        busy += "#" + std::to_string(k) + "\nb" + bits + " !\n" + (k % 2 ? "1%" : "0%") + "\n";
    }
    write(p.home + "/lab/busy.vcd", busy);
    NoteWaves w;
    const NoteResultShown b = p.get("waves: ~/lab/busy.vcd");
    check("a busy one read", note_waves_read(b.result.picture, &w) ? "yes" : b.why, "yes");
    check("and small", b.result.picture.size() < 40'000 && !w.rows.empty() && w.rows[0].changes.size() < 1000 ? "yes" : std::to_string(b.result.picture.size()), "yes");
}

// ---------------------------------------------------------------- drawn

void test_drawn() {
    NoteWaves w;
    w.from = 5, w.to = 100, w.rows = {{"clk", NoteWaveRow::kBit, {{5, "0"}, {50, "1"}, {60, "x"}}}, {"a b", NoteWaveRow::kValues, {{5, "12 34"}, {40, "~"}}}, {"t", NoteWaveRow::kNumbers, {{5, "1.5"}, {40, "x"}, {60, "-2"}}}};
    NoteWaves back;
    check("waves written and read", note_waves_read(note_waves_text(w), &back) ? note_waves_text(back) : "no", note_waves_text(w));
    for (const char* no : {"", "noteresult waves\n", "noteresult waves\nfrom 5\nto 5\nrow b a\n", "noteresult waves\nfrom 1\nto 5\nrow q a\n", "noteresult waves\nfrom 1\nto 5\n3 1\n"}) check(std::string("no waves: ") + no, note_waves_read(no, &back) ? "yes" : "no", "no");
    // Drawn, wide and narrow: each signal a row under the one before it, its
    // values in what they last, the ruler in the unit that fits.
    DiagramFont font;  // (not opened)
    DiagramStyle st;
    st.font = &font, st.size = 13;
    for (const float room : {900.0f, 100.0f}) {
        st.room = room;
        Drawing d;
        DiagramGeometry geo;
        std::string err, texts;
        check("waves drawn", (note_result_layout(note_waves_text(w), st, &d, &err, &geo) ? "yes" : "no ") + err, "yes");
        for (const DiagramItem& it : d.items)
            if (it.kind == DiagramItem::kText) texts += it.text + "|";
        std::string names;
        for (size_t k = 0; k < geo.boxes.size(); ++k) names += geo.boxes[k].name + (k && geo.boxes[k].y < geo.boxes[k - 1].y + geo.boxes[k - 1].h ? " over the one before|" : "|");
        check("a row for each", names, "clk|a b|t|");
        check("in the picture", geo.boxes.back().y + geo.boxes.back().h <= d.h && geo.boxes[0].x + geo.boxes[0].w <= d.w ? "yes" : "no", "yes");
        if (room > 500) has("a value written", texts, "12 34|"), has("the time", texts, " ns|");
    }
    Drawing d;
    std::string err;
    Chart c;
    check("a plot drawn", (note_result_layout("noteresult plot\nx t\nseries line a\n1 2\n2 3\n", st, &d, &err, nullptr) ? "yes" : "no ") + err, "yes");
    check("no picture of either: said", note_result_layout("noteresult waves\nrow", st, &d, &err, nullptr) || err.empty() ? "drawn" : "said", "said");
    // A shown note: each block in a frame, a line of the note's for each of
    // its own, and scrambled ones that end.
    const std::string note = "One\n\n```result\nbuild: ~/p\n```\n\n- in a list\n  ```result\n  plot: a.csv\n  ```\nEnd\n";
    NoteLookup at;
    std::string blocks;
    at.result = [&](const std::string& block, i64 line) {
        blocks += std::to_string(line) + " " + block;
        return std::string("**shown**\n\nof it");
    };
    const NoteShown s = note_shown(note, "a.md", at);
    check("the blocks, and where they are", blocks, "2 build: ~/p\n7 plot: a.csv\n");
    check("known by their lines", std::to_string(s.results.size()), "2");
    has("in a frame", s.text, "> [!embed]");
    has("in the list's", s.text, "  > **shown**");
    has("what is after it", s.text, "\nEnd");
    check("each line's own", std::to_string(static_cast<size_t>(std::ranges::count(s.text, '\n')) + 1), std::to_string(s.lines.size()));
    std::mt19937 rng(7);
    const std::string waves_text = note_waves_text(w), plot = "noteresult plot\nx t\nseries line a\n1 2\n2 3e5\n";
    for (int round = 0; round < 3000; ++round) {
        std::string t = round % 3 == 0 ? note : round % 3 == 1 ? waves_text : plot;
        for (int k = 0; k < 8 && !t.empty(); ++k) {
            const size_t to = rng() % t.size();
            if (rng() % 2) t.erase(to, rng() % 9);
            else t.insert(to, 1, "`>- :\n0123456789xe"[rng() % 18]);
        }
        NoteResultAsk a;
        std::string why;
        (void)note_shown(t, "a.md", at), (void)note_result_ask(t, &a, &why), (void)note_result_freeze(t, rng() % 12, kDay), (void)note_waves_read(t, &back), (void)note_plot_read(t, &c);
    }
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) return std::printf("noteresult_test tests/wave\n"), 2;
    waves = argv[1];
    test_blocks();
    test_freeze();
    test_kept();
    {
        const Place p;
        test_runs(p);
        test_files(p);
        test_waves(p);
    }
    test_drawn();
    if (failures) std::printf("%d failed\n", failures);
    return failures ? 1 : 0;
}
