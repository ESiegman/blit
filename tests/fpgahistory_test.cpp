// FPGA builds by commit (fpgahistory.hpp) and the commit a run's sources
// were (sourcestate.hpp): in a git repository made here, a design built
// before each change is committed, a module made larger in one commit, and
// that one found, with the module; commits not built between; a merge; a
// build of what is never committed. git is the one on PATH, kept from the
// user's own settings.
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include "blitstate.hpp"
#include "fpgahistory.hpp"
#include "fpgaresults.hpp"
#include "process.hpp"
#include "scratch.hpp"
#include "statedb.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static void write(const std::string& path, const std::string& text) {
    std::filesystem::create_directories(std::filesystem::path(path).parent_path());
    if (std::FILE* f = std::fopen(path.c_str(), "wb")) std::fwrite(text.data(), 1, text.size(), f), std::fclose(f);
}

static ModuleUse design(double mac, double buffer) {
    ModuleUse m;
    m.tool = "yosys";
    m.add(0, "top", "top"), m.add(0, "u_mac", "mac"), m.add(0, "u_buf", "buffer");
    m.nodes[0].own[0] = 10, m.nodes[1].own[0] = mac, m.nodes[2].own[0] = buffer;
    module_use_total(&m);
    return m;
}

struct Repo {
    std::string top;
    GitRunner git;
    std::vector<FpgaRun> runs;
    std::unique_ptr<StateDb> db;
    std::string say(const std::vector<std::string>& args) {
        std::string out;
        if (git(args, {}, &out) != 0) check("git " + args[0], "failed", "");
        while (!out.empty() && out.back() == '\n') out.pop_back();
        return out;
    }
    std::string commit(const std::string& subject) {
        (void)say({"add", "-A"});
        (void)say({"commit", "-q", "-m", subject});
        return say({"rev-parse", "HEAD"});
    }
    // A build of the sources as they are.
    void build(double mac, double buffer, double mhz) {
        FpgaRun r;
        r.task = "synth", r.at = 1'700'000'000 + static_cast<i64>(runs.size());
        r.sources = source_state_read(top, git);
        if (r.sources.clean()) r.commit = r.sources.base;
        const ModuleUse m = design(mac, buffer);
        FpgaResults f;
        f.clocks.push_back({"clk", false, 0, 0, 0, 0, mhz, 100});
        r.numbers = fpga_run_numbers(f, m);
        std::string why;
        check("kept", fpga_run_add(*db, r, m, &why) ? "" : why, "");
        runs.push_back(r);
    }
    FpgaTrend trend(std::vector<HistoryCommit>* history) {
        std::vector<FpgaRun> all = fpga_runs_of(*db);
        std::vector<std::string> also;
        for (const FpgaRun& r : all) also.push_back(r.commit.empty() ? r.sources.base : r.commit);
        *history = history_read(git, also);
        for (FpgaRun& r : all)
            if (r.commit.empty() && !(r.commit = source_state_commit(r.sources, *history, git)).empty()) (void)fpga_run_settled(*db, r.id, r.commit);
        return fpga_trend("synth", all, *history, say({"rev-parse", "HEAD"}));
    }
};

static std::string points(const FpgaTrend& t) {
    std::string out;
    for (const TrendPoint& p : t.points) out += (out.empty() ? "" : " | ") + p.subject + " " + use_words(p.value[0]);
    return out;
}
static std::string steps(const FpgaTrend& t, const std::vector<HistoryCommit>& h) {
    std::string out;
    for (const TrendStep& s : t.worse) {
        out += (out.empty() ? "" : " | ") + t.metrics[s.metric].name + " " + trend_change(t.metrics[s.metric], s.before, s.now) + ":";
        for (size_t i = 0; i < s.suspects.size(); ++i) {
            const auto it = std::ranges::find(h, s.suspects[i], &HistoryCommit::hash);
            out += " [" + (it == h.end() ? std::string("now") : it->subject) + (!s.touch.empty() && !s.touch[i] ? ", not the design" : "") + "]";
        }
    }
    return out;
}

int main() {
    std::string dir = scratch_name("blit-fpgahistory-XXXXXX");
    if (!::mkdtemp(dir.data())) return std::printf("no temporary folder\n"), 1;
    Repo r;
    r.top = dir + "/p";
    std::filesystem::create_directories(r.top);
    ::setenv("GIT_CONFIG_GLOBAL", "/dev/null", 1), ::setenv("GIT_CONFIG_SYSTEM", "/dev/null", 1);
    r.git = [&](const std::vector<std::string>& args, std::string_view input, std::string* out) {
        ProcessSpec s;
        s.argv = {"git", "-C", r.top, "-c", "user.name=Ada", "-c", "user.email=ada@example.com", "-c", "commit.gpgsign=false"};
        s.argv.insert(s.argv.end(), args.begin(), args.end());
        if (!input.empty()) s.in = Stdio::kPipe;
        out->clear();
        return process_run(std::move(s), out, 20'000, {}, input);
    };
    std::string why;
    r.db = StateDb::open(dir + "/state.db", project_state_schema(""), &why);
    if (!r.db) return std::printf("FAIL: no database: %s\n", why.c_str()), 1;
    std::vector<HistoryCommit> h;

    check("not in git: nothing said of its sources", source_state_read(r.top, r.git).known ? "known" : "not known", "not known");
    (void)r.say({"init", "-q", "-b", "main"});
    write(r.top + "/mac.v", "module mac; endmodule\n"), write(r.top + "/buffer.v", "module buffer; endmodule\n"), write(r.top + "/README.md", "one\n");
    write(r.top + "/.gitignore", "build/\n");
    (void)r.commit("Start");
    r.build(100, 50, 120);

    // Each change built first, committed after: its run is its commit's, not the one before's.
    write(r.top + "/buffer.v", "module buffer; // two\nendmodule\n");
    r.build(100, 51, 121);
    check("built before it is committed: no commit's yet", points(r.trend(&h)), "Start 160 | not committed yet 161");
    (void)r.commit("Buffer");
    check("and once it is, that commit's", points(r.trend(&h)), "Start 160 | Buffer 161");
    write(r.top + "/mac.v", "module mac; // wider\nendmodule\n"), write(r.top + "/wide.v", "module wide; endmodule\n"), write(r.top + "/README.md", "changed, not committed with it\n");
    r.build(160, 51, 96);
    (void)r.say({"add", "mac.v", "wide.v"});
    (void)r.say({"commit", "-q", "-m", "Widen the MAC"});
    write(r.top + "/README.md", "two\n");
    (void)r.commit("Words");
    r.build(160, 50, 97);
    FpgaTrend t = r.trend(&h);
    check("a new file and a document apart from it do not hide the commit", points(t), "Start 160 | Buffer 161 | Widen the MAC 221 | Words 220");
    check("the planted regression: its commit, on every number it made worse", steps(t, h), "LUT +60 (+37.3%): [Widen the MAC] | Fmax clk \xE2\x88\x92" "25.0 (\xE2\x88\x92" "20.7%): [Widen the MAC]");
    {
        ModuleUse now, was;
        const TrendStep& s = t.worse[0];
        const bool got = fpga_run_modules(*r.db, t.points[s.point].run, &now) && fpga_run_modules(*r.db, t.points[s.from].run, &was);
        check("and its module", got ? modules_grown_words(modules_grown(now, was, UseKind::kLut), 4) : "not kept", "u_mac (mac) +60");
        t.worse[0].grown = modules_grown(now, was, UseKind::kLut);
        const TrendText text = fpga_trend_text(t, h, {"", "", "u_mac (mac) +60", ""}, 1);
        std::string shown = text.text.substr(0, text.text.find("commit    date"));
        for (const std::string& c : {t.points[2].commit.substr(0, 8)})
            for (size_t p; (p = shown.find(c)) != std::string::npos;) shown.replace(p, 8, "HASH");
        for (size_t p; (p = shown.find("Ada, 2")) != std::string::npos;) shown.replace(p, 15, "WHO");
        check("in words", shown,
              "synth  4 commits built\n\nWhat made it worse\n  LUT       161 \xE2\x86\x92 221  +60 (+37.3%)  by HASH Widen the MAC  WHO\n      grew: u_mac (mac) +60\n"
              "  Fmax clk  121.0 MHz \xE2\x86\x92 96.0 MHz  \xE2\x88\x92" "25.0 (\xE2\x88\x92" "20.7%)  by HASH Widen the MAC  WHO\n\n");
        check("a line for each point and what it is of", std::to_string(text.point.size()) + " " + std::to_string(text.commit.size()), std::to_string(std::ranges::count(text.text, '\n')) + " " + std::to_string(text.point.size()));
    }

    // Mended, and it is no longer said.
    write(r.top + "/mac.v", "module mac; endmodule\n");
    (void)r.commit("Narrow it again");
    r.build(100, 50, 121);
    check("mended: nothing is worse", steps(r.trend(&h), h), "");

    // Commits not built: any of them, but only one changed the design.
    write(r.top + "/README.md", "three\n");
    (void)r.commit("More words");
    write(r.top + "/buffer.v", "module buffer; // deep\nendmodule\n");
    (void)r.commit("Deepen the buffer");
    write(r.top + "/README.md", "four\n");
    (void)r.commit("Last words");
    r.build(100, 90, 121);
    t = r.trend(&h);
    check("commits not built between: each may be it", steps(t, h), "LUT +40 (+25.0%): [Last words] [Deepen the buffer] [More words]");
    trend_suspects(&t.worse[0], commits_files(r.git, t.worse[0].suspects));
    check("those that did not change the design are told apart", steps(t, h), "LUT +40 (+25.0%): [Last words, not the design] [Deepen the buffer] [More words, not the design]");
    check("so the one is known", fpga_trend_text(t, h, {}, 1).text.find("the only one of the 3 since") != std::string::npos ? "said" : "not said", "said");

    // A branch made worse, then merged: the branch's commit, not the merge.
    (void)r.say({"checkout", "-q", "-b", "side"});
    write(r.top + "/wide.v", "module wide; // very\nendmodule\n");
    (void)r.commit("On the side");
    r.build(300, 90, 121);
    (void)r.say({"checkout", "-q", "main"});
    check("another branch's runs are left out", points(r.trend(&h)), "Start 160 | Buffer 161 | Widen the MAC 221 | Words 220 | Narrow it again 160 | Last words 200 | On the side 400");
    write(r.top + "/other.v", "module other; endmodule\n");
    (void)r.commit("On main");
    r.build(100, 90, 121);
    t = r.trend(&h);
    check("(it is not after the one checked out now)", points(t) + ", " + std::to_string(t.elsewhere), "Start 160 | Buffer 161 | Widen the MAC 221 | Words 220 | Narrow it again 160 | Last words 200 | On main 200, 1");
    (void)r.say({"merge", "-q", "--no-ff", "-m", "Merge side", "side"});
    r.build(300, 90, 121);
    check("a merge is not blamed for what it brought in", steps(r.trend(&h), h), "LUT +200 (+100.0%): [On the side]");

    // Built and never committed as it was.
    write(r.top + "/mac.v", "module mac; // tried\nendmodule\n");
    r.build(900, 90, 121);
    check("what is not committed is the last point", steps(r.trend(&h), h), "LUT +600 (+150.0%): [now]");
    write(r.top + "/mac.v", "module mac; // tried again, and kept\nendmodule\n");
    (void)r.commit("Another way");
    r.build(300, 90, 121);
    t = r.trend(&h);
    check("never committed: left out, and counted", std::to_string(t.unsettled) + " " + steps(t, h), "1 LUT +200 (+100.0%): [On the side]");

    const TrendMetric lut{"LUT", "", true, true, UseKind::kLut}, wns{"WNS", "ns", false, false, UseKind::kLut}, clk{"Fmax clk", "MHz", false, false, UseKind::kLut};
    std::string said;
    for (const bool w : {trend_worse(lut, 1000, 1010), trend_worse(lut, 1000, 1030), trend_worse(lut, 0, 1), trend_worse(lut, 1030, 1000), trend_worse(wns, 0.5, 0.48), trend_worse(wns, 0.5, 0.4),
                         trend_worse(wns, 0.01, -0.01), trend_worse(clk, 100, 99), trend_worse(clk, 100, 95), trend_worse(clk, NAN, 95)})
        said += w ? '1' : '0';
    check("worse by enough to say", said, "0110011010");
    // A slack that is not known is no number of a run's: kept as none, and a gap in the trend, not a 0.
    {
        std::vector<FpgaRun> slacks;
        std::vector<HistoryCommit> line;
        for (const double setup : {0.5, std::nan(""), 0.0, -0.3}) {
            FpgaResults f;
            f.timing = true, f.wns = setup, f.whs = 0.1;
            FpgaRun run;
            run.task = "slack", run.commit = "c" + std::to_string(line.size()), run.at = 1;
            run.numbers = fpga_run_numbers(f, {});
            check("kept", fpga_run_add(*r.db, run, {}, &why) ? "" : why, "");
            HistoryCommit c;
            c.hash = run.commit;
            if (!line.empty()) c.parents = {line.front().hash};
            line.insert(line.begin(), c);
        }
        for (const FpgaRun& run : fpga_runs_of(*r.db))
            if (run.task == "slack") slacks.push_back(run);
        const FpgaTrend s = fpga_trend("slack", slacks, line, line.front().hash);
        const auto at = std::ranges::find(s.metrics, std::string("WNS"), &TrendMetric::name);
        std::string values;
        for (const TrendPoint& p : s.points) {
            const double v = at == s.metrics.end() ? std::nan("") : p.value[static_cast<size_t>(at - s.metrics.begin())];
            char b[32];
            std::snprintf(b, sizeof b, "%+.1f ", v);
            values += std::isnan(v) ? "? " : b;
        }
        check("the trend of a slack not always known", values, "+0.5 ? +0.0 -0.3 ");
    }
    r.db.reset();
    std::filesystem::remove_all(dir);
    if (!failed) std::printf("fpgahistory: ok\n");
    return failed ? 1 : 0;
}
