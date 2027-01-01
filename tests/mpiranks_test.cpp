// MPI programs by rank: how each launcher is told to label its ranks'
// lines (mpilaunch.hpp), those labels read back, whole and cut in two
// (mpioutput.hpp), where the ranks waited, cut into steps, and who for
// (mpiwait.hpp), and a value compared across them (mpivalues.hpp).
//
//   blit_mpiranks_test              the tests
//   blit_mpiranks_test read FILE... what blit makes of records of its recorder's
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>

#include "mpilaunch.hpp"
#include "mpioutput.hpp"
#include "mpivalues.hpp"
#include "mpiwait.hpp"
#include "process.hpp"
#include "strutil.hpp"
#include "viewtext.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void check(const char* what, bool ok) { check(what, ok ? "yes" : "no", "yes"); }

// ---- launchers

static MpiFound found(const std::string& version, const std::string& system = "Linux") {
    return mpi_found("==blit== system\n" + system + "\n==blit== version\n" + version + "\n==blit== cc\n/usr/bin/mpicc\n");
}

static void launchers() {
    const MpiFound open = found("mpirun (Open MPI) 5.0.10\n\nReport bugs to https://www.open-mpi.org/community/help/");
    const MpiFound mpich = found("HYDRA build details:\n    Version:                                 5.0.1\n    CC:   gcc");
    const MpiFound intel = found("Intel(R) MPI Library for Linux* OS, Version 2021.11 Build 20231005");
    const MpiFound slurm = found("slurm-wlm 23.11.4");
    const auto name = [](const MpiFound& f) { return std::string(f.launcher ? f.launcher->name : "none"); };
    check("the launchers told apart", name(open) + " " + name(mpich) + " " + name(intel) + " " + name(slurm) + " " + name(found("mpirun 9 of nobody's")), "Open MPI MPICH Intel MPI Slurm none");
    check("the compiler beside it", open.cc + " " + open.system, "/usr/bin/mpicc Linux");
    check("none there", !mpi_found("==blit== none\n").launcher && mpi_found("==blit== none\n").version.empty());

    const auto with = [](std::string_view command, const MpiFound& f, bool record) {
        return mpi_command_for(command, mpi_command(command), f, record ? "/p/r.so" : "", "/p");
    };
    check("Open MPI labels", with("mpirun -np 8 ./solver -n 3", open, false), "mpirun --tag-output -np 8 ./solver -n 3");
    check("MPICH labels", with("mpiexec -n 8 ./solver", mpich, false), "mpiexec -prepend-pattern '<blit:%r>' -n 8 ./solver");
    check("Intel MPI labels", with("mpirun -n 8 ./solver", intel, false), "mpirun -prepend-rank -n 8 ./solver");
    check("Slurm labels", with("srun -n 8 ./solver", slurm, false), "srun --label -n 8 ./solver");
    check("a label of its own kept", with("mpirun --tag-output -np 2 ./a", open, false), "mpirun --tag-output -np 2 ./a");
    check("Open MPI records", with("mpirun -np 8 ./solver", open, true), "mpirun --tag-output -x LD_PRELOAD=/p/r.so -x BLIT_MPI_WAITS=/p/waits -np 8 ./solver");
    check("MPICH records", with("mpirun -np 8 ./solver", mpich, true), "mpirun -prepend-pattern '<blit:%r>' -genv LD_PRELOAD /p/r.so -genv BLIT_MPI_WAITS /p/waits -np 8 ./solver");
    check("Slurm records", with("srun -n 8 ./solver", slurm, true), "srun --label --export=ALL,LD_PRELOAD=/p/r.so,BLIT_MPI_WAITS=/p/waits -n 8 ./solver");
    check("a Mac's way in", with("mpirun ./a", found("mpirun (Open MPI) 5.0.6", "Darwin"), true), "mpirun --tag-output -x DYLD_INSERT_LIBRARIES=/p/r.so -x BLIT_MPI_WAITS=/p/waits ./a");

    const auto word = [](std::string_view c) { return mpi_command(c).launcher; };
    check("the launcher after what comes before it", word("cd build && OMP_NUM_THREADS=2 time /opt/mpich/bin/mpiexec.hydra -n 2 ./a"), "/opt/mpich/bin/mpiexec.hydra");
    check("Debian's names", word("mpirun.openmpi ./a") + word(" env A=1 srun ./a"), "mpirun.openmpisrun");
    check("none in an argument", word("./mpirunner; echo mpirun && ./a --with mpirun"), "");
    check("the ranks asked for", std::to_string(mpi_ranks_asked("mpirun -np 8 ./a")) + std::to_string(mpi_ranks_asked("srun --ntasks=4 ./a")) + std::to_string(mpi_ranks_asked("mpirun ./a")), "840");
}

// ---- their output

static std::string lines_of(const MpiOutput& o) {
    std::string s;
    for (const MpiLine& l : o.lines()) s += (l.rank < 0 ? std::string("-") : std::to_string(l.rank)) + (l.error ? "!" : ":") + l.text + "|";
    return s;
}
static std::string read(const char* text) {
    MpiOutput o;
    for (const std::string_view l : str_split(text, '\n')) o.add(l, false);
    return lines_of(o);
}

static MpiFilter filter_of(std::string_view typed) {
    MpiFilter f;
    std::string why;
    check("a filter", mpi_filter(typed, &f, &why) ? "" : why, "");
    return f;
}

static void output() {
    check("Open MPI 5's", read("[1,0]<stdout>: hello\n[1,12]<stderr>: oh no\nprterun: note"), "0:hello|12!oh no|-:prterun: note|");
    check("Open MPI 4's, with where it runs", read("[1,0]<stdout>:hello\n[1,3][node7:4242]<stdout>:x [1] y\n[4]<stdout>: z"), "0:hello|3:x [1] y|4:z|");
    check("MPICH's own", read("[0] a\n[1] b\n[1]"), "0:a|1:b|1:|");
    check("Slurm's", read(" 3: a\n11: b"), "3:a|11:b|");
    check("blit's to MPICH", read("<blit:0>a [1] b\n<blit:1>"), "0:a [1] b|1:|");
    check("a line cut by another's, put together", read("<blit:1>part<blit:0>whole\n<blit:1>ial\n<blit:0>next"), "1:partial|0:whole|0:next|");
    check("and Open MPI's last ones, with no newline", read("[1,0]<stdout>: end[1,1]<stdout>: end"), "0:end|1:end|");
    check("plain output is no rank's", read("[2024-01-02] started\nresult: 3"), "-:[2024-01-02] started|-:result: 3|");
    check("labelled", mpi_labelled("x\n[1,0]<stdout>: a\ny\nz") && mpi_labelled("[0] a\n[1] b\n") && !mpi_labelled("[12:30] a\nb\nc\n") && !mpi_labelled(""));

    const auto said = [](std::string_view typed) { return mpi_filter_words(filter_of(typed)) + " / " + mpi_filter_typed(filter_of(typed)); };
    check("ranks", said("0,3-5"), "ranks 0, 3-5 / 0,3-5");
    check("a rank and a text", said("rank 3 Error at"), "rank 3, lines with \"Error at\" / 3 Error at");
    check("a text", said("3rd step"), "lines with \"3rd step\" / 3rd step");
    check("from a rank on", said("6-"), "ranks 6 and up / 6-");
    check("all", !filter_of("  ").any());
    check("ranks in words", mpi_ranks_words({7, 0, 1, 2, 3, 5, 6}), "0-3, 5-7");

    MpiOutput o;
    for (int r = 0; r < 4; ++r) {
        o.add("[1," + std::to_string(r) + "]<stdout>: start", false);
        o.add("[1," + std::to_string(r) + "]<stdout>: " + (r == 2 ? "failed" : "ok"), false);
    }
    MpiOutputShown shown;
    shown.heading = "mpirun -np 4 ./a";
    shown.by_rank = true;
    ViewText t;
    std::vector<int> rank;
    mpi_output_text(&t, &rank, o, shown);
    check("a part for each, the same ones together", t.text,
          "mpirun -np 4 ./a\nRanks 0-3\n\nRanks 0, 1, 3 \xC2\xB7 2 lines, the same from each\n  start\n  ok\n\nRank 2 \xC2\xB7 2 lines\n  start\n  failed\n\n");
    check("each line's rank", rank.size() == 11 && rank[3] == 0 && rank[7] == 2 && rank[9] == 2 && rank[0] == -1);
    shown.by_rank = false, shown.filter = filter_of("1-2 FAIL");
    t = {};
    mpi_output_text(&t, &rank, o, shown);
    check("filtered", t.text, "mpirun -np 4 ./a\nRanks 0-3 \xC2\xB7 only ranks 1-2, lines with \"FAIL\" (1 of 8 lines)\n\n2 \xE2\x94\x82 failed\n");
}

// ---- where they wait

constexpr u64 kMs = 1'000'000;

// Eight ranks' records of `steps` steps: each works, meets its neighbours and then all, as `work` says how long (ms).
static MpiWaits run_of(int steps, const std::function<double(int, int)>& work, int ranks = 8, int joined_on = -1) {
    MpiWaits w;
    std::vector<u64> now(static_cast<size_t>(ranks));
    std::vector<std::string> text;
    for (int r = 0; r < ranks; ++r)
        text.push_back("rank " + std::to_string(r) + " " + std::to_string(ranks) + "\n@threads 0\njoined " + (r == joined_on ? "2" : "1") +
                       "\nsite 0 40 1000 10 0 MPI_Init ?\nsite " + std::to_string(r + 1) + " 40 1000 10 4660 MPI_Allreduce_c /p/solver\nsite 20 1 1 1 4700 MPI_Finalize /p/solver\n");
    u64 at = 0;
    std::vector<std::vector<std::pair<u64, u64>>> rounds(static_cast<size_t>(ranks));
    for (int s = 0; s < steps; ++s) {
        u64 last = 0;
        for (size_t r = 0; r < now.size(); ++r) now[r] = at + static_cast<u64>(work(static_cast<int>(r), s) * static_cast<double>(kMs)), last = std::max(last, now[r]);
        at = last + kMs / 10;
        for (size_t r = 0; r < now.size(); ++r) rounds[r].emplace_back(at, at - now[r]);
    }
    for (size_t r = 0; r < now.size(); ++r) {
        std::string& t = text[r];
        t.replace(t.find('@'), 1, "span " + std::to_string(at + kMs) + "\n");
        const std::string site = std::to_string(r + 1);
        const bool two = static_cast<int>(r) == joined_on;
        for (size_t i = 0; i < rounds[r].size(); i += two ? 2 : 1) {
            const size_t j = two && i + 1 < rounds[r].size() ? i + 1 : i;
            t += "r " + std::to_string(rounds[r][j].first) + " " + std::to_string(rounds[r][i].second + (j > i ? rounds[r][j].second : 0)) + " 0 " + site + " - 0\n";
        }
        t += "r " + std::to_string(at + kMs) + " 1000 0 20 - 0\nslots " + std::to_string(r % 2 ? 4 * kMs : 8 * kMs) + "\n";
        for (u64 s = 0; s < at + kMs; s += r % 2 ? 4 * kMs : 8 * kMs) t += "s 1000 " + site + "\n";
        std::string why;
        if (!mpi_waits_add(&w, "blit-mpi 1\n" + t + "end\n", &why)) std::printf("FAIL: a record refused: %s\n", why.c_str()), ++failed;
    }
    mpi_waits_done(&w);
    return w;
}
static MpiMap best(const MpiWaits& w, size_t most = kMpiColumns) {
    const std::vector<MpiStepRule> rules = mpi_step_rules(w);
    return mpi_map(w, rules[mpi_step_rule_best(w, rules)], most);
}

static void waits() {
    const auto slow5 = [](int r, int) { return r == 5 ? 20.0 : 5.0; };
    MpiWaits w = run_of(40, slow5);
    check("one site, whatever each rank numbers it", std::to_string(w.sites.size()) + " " + w.sites[1].call + " " + std::to_string(w.sites[1].calls), "3 MPI_Allreduce 320");
    const std::vector<MpiAsk> ask = mpi_sites_ask(w);
    check("its lines asked for", ask.size() == 1 && ask[0].module == "/p/solver" && ask[0].sites.size() == 2);
    const std::string script = mpi_sites_script(ask, w);
    check("by addr2line, and by atos on a Mac", script.find("-f -C -e /p/solver 0x1234 0x125c") != std::string::npos && script.find("atos -fullPath -o /p/solver -l 0x100000000 0x100001234") != std::string::npos);
    mpi_sites_place(&w, ask, "==blit== 0\nstep(double*, int)\n/p/solver.c:45 (discriminator 3)\nmain\n??:0\n");
    check("placed", mpi_site_words(w.sites[1]) + "; " + mpi_site_words(w.sites[2]) + "; " + mpi_site_words(w.sites[0]), "MPI_Allreduce at solver.c:45; MPI_Finalize in main(); MPI_Init");
    MpiWaits mac = w;
    mpi_sites_place(&mac, ask, "==blit== 0\nstep(double*) (in solver) (/p/a b.c:7)\nmain (in solver) + 12\n");
    check("as atos says it", mac.sites[1].function + " " + mac.sites[1].file + " " + std::to_string(mac.sites[1].line) + " " + mac.sites[2].function, "step(double*) /p/a b.c 7 main");

    MpiMap m = best(w);
    check("eight ranks, one slow: it is named", mpi_verdict_words(w, m).substr(0, 78), "Rank 5 is slow: the others wait for it 65% of the run (525 ms each), most of i");
    check("where", mpi_verdict_words(w, m).ends_with("most of it in MPI_Allreduce at solver.c:45"));
    check("its steps", std::to_string(m.steps) + " " + m.rule.words, "41 each MPI_Allreduce at solver.c:45");
    check("held up by it, each", m.late[0] == 5 && m.late[39] == 5 && m.verdict.held == 40);
    check("a cell", mpi_cell_words(w, m, 0, 0), "rank 0, step 1: waited 15.1 ms of 20.1 ms (75%), most in MPI_Allreduce at solver.c:45");
    check("the slow one's", mpi_cell_words(w, m, 5, 0), "rank 5, step 1: waited 100 \xC2\xB5s of 20.1 ms (0%), most in MPI_Allreduce at solver.c:45 \xC2\xB7 the others waited for it");

    m = best(run_of(40, [](int r, int) { return r >= 6 ? 9.0 : 5.0; }));
    check("two slow", mpi_verdict_words(w, m).starts_with("Ranks 6, 7 are slow: the others wait for them "));
    m = best(run_of(40, [](int r, int s) { return s % 8 == r ? 20.0 : 5.0; }));
    check("another one each time", mpi_verdict_words(w, m).starts_with("The ranks wait for one another ") && m.verdict.kind == MpiVerdict::kMoves);
    m = best(run_of(40, [](int, int) { return 5.0; }));
    check("even", mpi_verdict_words(w, m), "The work is even: the ranks wait for one another less than 1% of the run");
    m = best(run_of(40, [](int, int) { return 0.05; }));
    check("all alike", m.verdict.kind == MpiVerdict::kAlike);
    m = best(run_of(40, [](int r, int) { return r == 0 ? 1.0 : 20.0; }));
    check("one early is not the others late", m.verdict.kind != MpiVerdict::kSlow);
    // (A spike in a run that is even: said of that step, not of the run.)
    w = run_of(200, [](int r, int s) { return r == 2 && s == 100 ? 9.0 : 5.0; });
    m = best(w);
    check("the step held up most", m.verdict.kind == MpiVerdict::kEven && m.per == 2 && mpi_worst_step(m, -1) == 50 && m.late[50] == 2);
    check("steps to a column", mpi_step_words(m, 50) + "; " + mpi_step_words(m, m.steps - 1), "steps 101-102; step 201");

    w = run_of(41, slow5, 8, 3);
    m = best(w);
    check("a rank whose rounds were joined: all of them", w.joined == 2 && w.ranks[0].rounds.size() == 21 && w.ranks[3].rounds.size() == 21 && mpi_verdict_words(w, m).starts_with("Rank 5 is slow"));
    check("no call to end a step then", m.rule.words, "every 2 operations of all the ranks");
    check("slices as wide on each", w.ranks[1].slot_ns == 8 * kMs && w.ranks[1].slots.size() == w.ranks[0].slots.size());
    w = run_of(1, slow5);
    m = best(w);
    check("no steps: slices of time", m.rule.time && mpi_step_words(m, 1) == "8 ms to 16 ms");

    MpiWaits none;
    std::string why;
    check("no record", !mpi_waits_add(&none, "hello\n", &why) && why == "it is not a record of blit's");
    check("cut short", !mpi_waits_add(&none, "blit-mpi 1\nrank 0 2\nspan 5\nr 1 2", &why) && why == "rank 0's is cut short" && none.ranks.empty());
    check("damaged", !mpi_waits_add(&none, "blit-mpi 1\nrank 0 2\nspan x\nend\n", &why) && why == "a line of it is damaged: span x");
    mpi_waits_done(&none);
    check("nothing at all", best(run_of(0, slow5)).verdict.kind == MpiVerdict::kEven);
}

// ---- a value across them

static std::shared_ptr<DebugValue> value(const std::string& name, const std::string& v, std::vector<std::shared_ptr<DebugValue>> kids = {}) {
    auto d = std::make_shared<DebugValue>();
    d->name = name, d->value = v, d->kids = std::move(kids);
    return d;
}
static RankValue at(int rank, std::shared_ptr<DebugValue> v) {
    RankValue r;
    r.rank = rank, r.name = "rank " + std::to_string(rank), r.asked = false, r.function = "step", r.path = "/p/solver.c", r.line = 45, r.value = std::move(v);
    return r;
}
static std::string table(const std::string& expr, const std::vector<RankValue>& of) {
    ViewText t;
    std::vector<int> rank;
    ranks_values_text(&t, &rank, expr, of);
    if (rank.size() != static_cast<size_t>(std::ranges::count(t.text, '\n'))) std::printf("FAIL: %zu ranks of lines\n", rank.size()), ++failed;
    std::ranges::replace(t.text, '\n', '|');
    return t.text;
}

static void values() {
    std::vector<RankValue> of;
    for (int r = 0; r < 8; ++r) of.push_back(at(r, value("n", r == 5 ? "nan(0x8000000000000)" : "0.5")));
    check("one differs", table("residual", of), "residual \xC2\xB7 Rank 5 differs from the others|Ranks 0-7 in step at solver.c:45||ranks 0-4, 6, 7   0.5|rank 5            nan(0x8000000000000)|");
    of[5].value = value("n", "0.5"), of[3].line = 60;
    of[7].value = nullptr, of[7].why = "running, not paused", of[7].function.clear();
    check("the same, one elsewhere, one not paused", table("residual", of),
          "residual \xC2\xB7 The same on ranks 0-6|Ranks 0-2, 4-6 in step at solver.c:45|Rank 3 in step at solver.c:60||ranks 0-6   0.5||Rank 7: running, not paused|");
    of.clear();
    for (int r = 0; r < 8; ++r) of.push_back(at(r, value("n", std::to_string(r == 6 ? 900 : 100 + r))));
    const std::string own = table("cells", of);
    check("each its own, one far off", own.starts_with("cells \xC2\xB7 Rank 6 differs from the others|") && own.find("|rank 6   900   \xE2\x96\x86") != std::string::npos);
    check("the numbers' range", own.find("smallest 100 (rank 0), largest 900 (rank 6), mean 202.75|") != std::string::npos);
    of.pop_back();
    of.erase(of.begin() + 6);
    check("each its own, none far off", table("cells", of).starts_with("cells \xC2\xB7 Not the same on every rank|"));
    of.clear();
    for (int r = 0; r < 4; ++r) {
        auto next = value("next", "0x5555" + std::to_string(r) + "0");
        next->pointer = true, next->points = r == 2 ? 0 : 0x55550 + static_cast<u64>(r);
        of.push_back(at(r, value("g", "{...}", {value("nx", "64"), value("u", "", {value("[0]", "1"), value("[1]", r == 1 ? "7" : "2")}), next})));
    }
    check("a struct by its members, addresses not compared", table("grid", of),
          "grid \xC2\xB7 Ranks 1, 2 differ from the others|Ranks 0-3 in step at solver.c:45||u[1]|  ranks 0, 2, 3   2|  rank 1          7|  smallest 2 (rank 0), largest 7 (rank 1), mean 3.25|next|  ranks 0, 1, 3   not null|  rank 2          null||2 members are the same on every rank:|  nx     64|  u[0]   1|");
    of.clear();
    for (int r = 0; r < 4; ++r) of.push_back(at(r, value("p", "{...}", {value("first", std::to_string(r * 10)), value("cells", r == 1 ? "4000" : "1000")})));
    const std::string part = table("part", of);
    check("the member a rank is apart in first, one that is each rank's own after it", part.find("||cells|") != std::string::npos && part.find("||cells|") < part.find("|first|"));
    check("sessions' names", std::to_string(rank_of_session("rank 12")) + std::to_string(rank_of_session("solver")) + std::to_string(rank_of_session("rank x")), "12-1-1");
    of.assign(1, {});
    of[0].name = "rank 0", of[0].rank = 0;
    check("not answered yet", table("x", of), "x \xC2\xB7 Asking the ranks\xE2\x80\xA6|||Rank 0: asked\xE2\x80\xA6|");
}

// ---- the shell's part: the probe and the recorder's script, with launchers made up here

static std::string sh(const std::string& script, std::string_view input = {}) {
    std::string said;
    ProcessSpec spec;
    spec.argv = {"/bin/sh", "-c", script};
    spec.in = Stdio::kPipe;
    process_run(spec, &said, 60'000, {}, input);
    return said;
}

static void scripts() {
    const std::string dir(str_trim(sh("cd \"$(mktemp -d)\" && pwd -P")));
    const auto put = [&](const std::string& name, const std::string& text) {
        std::ofstream(dir + "/" + name) << text;
        sh("chmod +x '" + dir + "/" + name + "'");
    };
    put("mpirun.a", "#!/bin/sh\necho 'mpirun (Open MPI) 5.0.1'\n");
    put("mpicc.a", "#!/bin/sh\nwhile [ $# -gt 0 ]; do [ \"$1\" = -o ] && : > \"$2\" && echo built >> " + dir + "/log; shift; done\n");
    sh("ln -s mpirun.a '" + dir + "/mpirun'");
    const MpiFound f = mpi_found(sh(mpi_probe(dir + "/mpirun")));
    check("the launcher a link leads to, and its own compiler", f.version + " " + f.cc, "mpirun (Open MPI) 5.0.1 " + dir + "/mpicc.a");
    check("one not there", mpi_found(sh(mpi_probe(dir + "/srun"))).version, "");
    const std::string made = mpi_recorder_script(dir + "/a b", f);
    const std::string lib(str_trim(sh(made, mpi_recorder_source())));
    check("the recorder's library", lib.starts_with(dir + "/a b/blit_mpiwait."));
    check("built with it", std::string(str_trim(sh("cat " + dir + "/log"))), "built");
    sh("rm " + dir + "/log; echo old > '" + dir + "/a b/waits/rank-0'; ");
    check("kept, the records emptied", std::string(str_trim(sh(made, mpi_recorder_source()))) == lib && sh("cat " + dir + "/log; ls '" + dir + "/a b/waits'").find("built") == std::string::npos);
    sh("rm -r '" + dir + "'");
}

int main(int argc, char** argv) {
    if (argc > 2 && std::string(argv[1]) == "read") {
        MpiWaits w;
        for (int i = 2; i < argc; ++i) {
            std::ifstream in(argv[i], std::ios::binary);
            std::string why;
            if (!mpi_waits_add(&w, std::string(std::istreambuf_iterator<char>(in), {}), &why)) std::printf("%s: %s\n", argv[i], why.c_str());
        }
        mpi_waits_done(&w);
        if (const std::vector<MpiAsk> ask = mpi_sites_ask(w); !ask.empty()) mpi_sites_place(&w, ask, sh(mpi_sites_script(ask, w)));
        const std::vector<MpiStepRule> rules = mpi_step_rules(w);
        for (const MpiStepRule& r : rules) std::printf("%zu %s\n", r.steps, r.words.c_str());
        const MpiMap m = best(w);
        std::printf("%s\n%s, %zu columns of %zu\n", mpi_verdict_words(w, m).c_str(), m.rule.words.c_str(), m.steps, m.all);
        return 0;
    }
    launchers();
    output();
    waits();
    values();
    scripts();
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("mpiranks: all passed\n");
    return failed ? 1 : 0;
}
