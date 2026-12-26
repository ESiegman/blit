// Commands timed against each other (cmdbench.hpp): how many runs and whose
// turn, outliers and noise, the order, results written as hyperfine's and
// both read back, a slowdown against an earlier commit; and commands with a
// known difference really timed.
#include <cstdio>
#include <string>
#include <vector>

#include "benchres.hpp"
#include "cmdbench.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void check(const char* what, bool ok) { check(what, ok ? "yes" : "no", "yes"); }
static bool has(const std::string& text, std::string_view part) {
    if (text.find(part) != std::string::npos) return true;
    std::printf("no \"%s\" in:\n%s\n", std::string(part).c_str(), text.c_str());
    return false;
}

static std::string args(const std::vector<std::string>& a) {
    CmdBenchPlan p;
    std::string why;
    if (!cmdbench_args(a, &p, &why)) return why;
    std::string out = std::to_string(p.warmup) + " " + std::to_string(p.runs) + " " + std::to_string(static_cast<int>(p.seconds * 10)) + " " + p.out + ":";
    for (const std::string& c : p.commands) out += " <" + c + ">";
    return out;
}

static std::string turns(std::vector<u32> wanted) {
    std::vector<u32> done(wanted.size());
    std::string out;
    for (int at = cmdbench_next(done, wanted); at >= 0; at = cmdbench_next(done, wanted)) ++done[static_cast<size_t>(at)], out += static_cast<char>('a' + at);
    return out;
}

static std::string stats(const std::vector<double>& t) {
    const CmdStats s = cmdbench_stats(t);
    std::string out = cmdbench_time(s.median);
    for (const size_t o : s.outliers) out += " " + std::to_string(o + 1);
    return out + (s.noisy ? " noisy" : "") + (s.cold ? " cold" : "");
}

static const std::vector<double> kFast = {0.100, 0.101, 0.099, 0.102, 0.100, 0.098, 0.101, 0.100};
static const std::vector<double> kSlow = {0.150, 0.152, 0.149, 0.151, 0.150, 0.153, 0.148, 0.150};
static const std::vector<double> kWild = {0.100, 0.180, 0.110, 0.240, 0.100, 0.170, 0.105, 0.210};

static CmdBenchKept kept(const char* file, std::vector<CmdTimes> commands, const char* power = "AC") {
    CmdBenchKept k;
    if (!cmdbench_kept_name(file, &k)) std::printf("FAIL: a kept name: %s\n", file), ++failed;
    k.bench.commands = std::move(commands);
    k.power = power;
    return k;
}

static int run(std::vector<std::string> a) {
    a.insert(a.begin(), {"blit", "--bench-commands"});
    std::vector<char*> v;
    for (std::string& s : a) v.push_back(s.data());
    return cmdbench_main(static_cast<int>(v.size()), v.data());
}

int main() {
    check("the arguments", args({"--warmup", "0", "--runs", "5", "--seconds", "0.5", "--export-json", "o.json", "--", "a b", "--c"}), "0 5 5 o.json: <a b> <--c>");
    check("with none given", args({"make", "ls"}), "3 10 30 : <make> <ls>");
    check("no command", args({"--runs", "5"}), "no command to time");
    check("an empty one", args({"--", "ls", " "}), "a command is empty");
    check("not a number", args({"--runs", "few", "--", "ls"}), "--runs cannot be few");
    check("part of a run", args({"--warmup", "1.5", "--", "ls"}), "--warmup cannot be 1.5");
    check("no value", args({"--runs"}), "--runs needs a value");
    check("unknown", args({"--fast", "--", "ls"}), "unknown option --fast");
    check("said and read back", args(cmdbench_argv({{"x 'y'", "--z"}, 2, 7, 1.5, "f"})), "2 7 15 f: <x 'y'> <--z>");

    const CmdBenchPlan plan;
    check("a slow command's runs", std::to_string(cmdbench_runs(plan, 2)), "10");
    check("a quick one's fill the time", std::to_string(cmdbench_runs(plan, 0.1)), "30");
    check("but not without end", std::to_string(cmdbench_runs(plan, 0.0001)), "1000");
    check("they take turns", turns({3, 3}), "ababab");
    check("each spread over the whole", turns({2, 6}), "abbbabbb");
    check("none", turns({}), "");

    check("steady runs", stats(kFast), "100 ms");
    check("one far run is an outlier, and makes it noisy", stats({0.1, 0.101, 0.1, 0.3, 0.099, 0.1, 0.1, 0.1}), "100 ms 4 noisy");
    check("a small bump in many runs is no noise", stats({0.1, 0.101, 0.1, 0.12, 0.099, 0.1, 0.1, 0.1}), "100 ms 4");
    check("a cold first run", stats({0.2, 0.101, 0.1, 0.1, 0.099, 0.1, 0.1, 0.1}), "100 ms 1 noisy cold");
    check("runs all over", cmdbench_stats(kWild).noisy);
    check("equal but for a hair", stats({0.1, 0.1, 0.1, 0.1, 0.1, 0.1001}), "100 ms");
    check("one run", stats({0.5}), "500 ms");
    check("no run", stats({}), "0.00 \xC2\xB5s");

    check("times", cmdbench_time(0.0000123) + ", " + cmdbench_time(0.000999) + ", " + cmdbench_time(0.0123) + ", " + cmdbench_time(0.9999) + ", " + cmdbench_time(75.5) + ", " + cmdbench_time(312.25),
          "12.3 \xC2\xB5s, 999 \xC2\xB5s, 12.3 ms, 1.000 s, 75.500 s, 312.2 s");

    CmdBench b;
    b.commands = {{"slow", kSlow, 0.14, 0.01}, {"fast | tee x", kFast, 0.09, 0.005}, {"twin", kFast, -1, -1}};
    b.warmup = 3, b.shell = 0.001;
    const std::vector<CmdRank> rank = cmdbench_rank(b);
    check("the order", b.commands[rank[0].at].command + ", " + b.commands[rank[1].at].command + ", " + b.commands[rank[2].at].command, "fast | tee x, twin, slow");
    check("the same as the fastest", rank[1].against.verdict == 0 && !rank[1].against.few);
    check("slower, by half", rank[2].against.verdict == 1 && rank[2].against.ratio > 1.49 && rank[2].against.ratio < 1.51);
    check("too few to tell", cmdbench_against({"a", {1, 1}, 0, 0}, {"b", {2, 2}, 0, 0}, true).few);
    check("sure, but too small to matter", cmdbench_against({"a", {1.001, 1.001, 1.001, 1.001, 1.001, 1.001}, 0, 0}, {"b", {1, 1, 1, 1, 1, 1}, 0, 0}, true).verdict == 0);

    // (Its runs vary by about 15% each time, and all of them took 20% longer.)
    const std::vector<double> loose = {0.100, 0.110, 0.090, 0.120, 0.080, 0.105, 0.095, 0.115, 0.085, 0.100, 0.110, 0.090, 0.120, 0.080, 0.105, 0.095, 0.115, 0.085, 0.100, 0.100};
    std::vector<double> later;
    for (const double x : loose) later.push_back(x * 1.2);
    check("a drift no wider than the noise, timed together", cmdbench_against({"a", later, 0, 0}, {"a", loose, 0, 0}, true).verdict == 1);
    check("and at another time: not the command's doing", cmdbench_against({"a", later, 0, 0}, {"a", loose, 0, 0}, false).verdict == 0);

    // Written, and read back by this and by the reader of every benchmark tool's.
    CmdBench again;
    check("read back", cmdbench_read(cmdbench_json(b), &again) && again.commands.size() == 3 && again.commands[0].times == kSlow && again.commands[2].user < 0 && again.warmup == 3 && again.shell == 0.001);
    std::vector<BenchRun> runs;
    std::vector<std::string> names;
    std::string why;
    check("read as hyperfine's", bench_read(cmdbench_json(b), &runs, &names, &why) && runs[0].tool == "hyperfine" && runs[0].rows[1].name == "fast | tee x" && runs[0].rows[1].samples == kFast);
    CmdBench hyper;
    check("hyperfine's own", cmdbench_read(R"({"results": [{"command": "sleep 0.1", "mean": 0.1, "stddev": 0.001, "median": 0.1, "user": 0.001, "system": 0.002, "min": 0.099, "max": 0.101, "times": [0.1, 0.101, 0.099], "exit_codes": [0, 0, 0]}]})", &hyper) &&
                                  hyper.commands[0].command == "sleep 0.1" && hyper.warmup == -1 && hyper.shell < 0);
    check("another tool's", !cmdbench_read(R"({"benchmarks": []})", &hyper) && !cmdbench_read("no", &hyper) && !cmdbench_read(R"({"results": 1})", &hyper));

    CmdBenchKept k;
    check("a kept name", cmdbench_kept_name("2026-12-22-140205-1a2b3c4d5e+dirty.json", &k) && k.when == "2026-12-22 14:02" && k.commit == "1a2b3c4d5e" && k.dirty);
    check("in no commit", cmdbench_kept_name("2026-12-22-140205.json", &k) && k.commit.empty() && !k.dirty);
    check("the second of one second", cmdbench_kept_name("2026-12-22-140205-1a2b3c4d5e+dirty_02.json", &k) && k.when == "2026-12-22 14:02" && k.commit == "1a2b3c4d5e" && k.dirty);
    check("in no commit, the third", cmdbench_kept_name("2026-12-22-140205_03.json", &k) && k.commit.empty() && !k.dirty);
    check("other names", !cmdbench_kept_name("notes.json", &k) && !cmdbench_kept_name("2026-12-22-140205-1a.meta", &k));

    // The commits before: the newest of each, not the one it is at.
    const std::vector<CmdTimes> now = {{"a", kSlow, -1, -1}, {"b", kFast, -1, -1}};
    const CmdBenchKept at = kept("2026-12-22-150000-ccc.json", now);
    const std::vector<CmdBenchKept> before = {
        kept("2026-12-22-140000-ccc.json", {{"a", kFast, -1, -1}}),
        kept("2026-12-22-130000-bbb+dirty.json", {{"other", kFast, -1, -1}}),
        kept("2026-12-22-120000-bbb.json", {{"a", kFast, -1, -1}}, "battery"),
        kept("2026-12-22-110000-bbb.json", {{"a", kSlow, -1, -1}, {"b", kFast, -1, -1}}),
        kept("2026-12-22-100000-aaa.json", {{"a", kSlow, -1, -1}}),
    };
    std::string since;
    for (const CmdSince& s : cmdbench_since(at, before)) since += now[s.command].command + ":" + before[s.kept].when.substr(11) + ":" + std::to_string(s.against.verdict) + " ";
    check("against the commits before", since, "a:12:00:1 a:10:00:0 b:11:00:0 ");
    bool slower = false;
    check("the slowdown in a line", cmdbench_headline(at, before, &slower), "b is fastest, a takes 1.50 times as long; a went from 100 ms at bbb to 150 ms (50% slower)");
    check("and known as one", slower);
    check("one far slower, in times", cmdbench_headline(kept("2026-12-22-150000-ccc.json", {{"b", {0.35, 0.35, 0.35, 0.35, 0.35, 0.35}, -1, -1}}), before), "b takes 350 ms; b went from 100 ms at bbb to 350 ms (3.50 times as long)");
    check("none", cmdbench_headline(kept("2026-12-22-150000-ccc.json", {{"b", kFast, -1, -1}}), before, &slower), "b takes 100 ms");
    check("known as none", !slower);
    check("two the same", cmdbench_headline(kept("2026-12-22-150000.json", {{"x", kFast, -1, -1}, {"y", kFast, -1, -1}}), {}), "x and y are as fast, within the noise");
    check("a noisy one", cmdbench_headline(kept("2026-12-22-150000.json", {{"x", kWild, -1, -1}}), {}).ends_with("(noisy)"));

    const std::string page = cmdbench_report(at, before);
    check("the page: the fastest", has(page, "**`b` is the fastest.** The next, `a`, takes 1.50 times as long."));
    check("the page: the slowdown", has(page, "**Slower than before:** `a` went from 100 ms at bbb to 150 ms (50% slower)."));
    check("the page: the commit, and its power then", has(page, "| bbb | 2026-12-22 12:00 | 100 ms | **50% slower** (power then: battery) |"));
    check("the page: no noise", page.find("## Noise") == std::string::npos);
    CmdBenchKept other = kept("2026-12-22-150000-ccc+dirty.json", {});
    other.bench = b;
    other.bench.commands.push_back({"wild", kWild, -1, -1});
    other.bench.shell = 0.03;
    const std::string more = cmdbench_report(other, {});
    check("the page: a | in a command does not end its cell", has(more, "| `fast \\| tee x` | 100 ms |"));
    check("the page: noisy, marked", has(more, "%, **noisy** |"));
    check("the page: and explained", has(more, "A noisy command's runs differ by more than 10%"));
    check("the page: sh's own start", has(more, "is so short that starting sh (30.0 ms)"));
    check("the page: the first kept", has(more, "These are the first results kept for these commands."));
    check("the page: where", has(more, "At ccc with changes, 2026-12-22 15:00, power: AC. Each command had 3 warm-up runs that are not counted."));

    // Really timed: a known difference in the right order; a command whose
    // every third run is far slower marked noisy; one that fails, not timed.
    // (Known by far: a loaded machine takes 0.1 s more or less to start sh.)
    const std::string file = "cmdbench_test." + std::to_string(reinterpret_cast<std::uintptr_t>(&b) % 1000003) + ".json", count = file + ".n";
    auto timed = [&](CmdBench* out) {
        std::string text;
        if (std::FILE* f = std::fopen(file.c_str(), "rb")) {
            char buf[65536];
            text.assign(buf, std::fread(buf, 1, sizeof buf, f));
            std::fclose(f);
        }
        std::remove(file.c_str());
        return cmdbench_read(text, out);
    };
    CmdBench t;
    check("timed", run({"--warmup", "1", "--runs", "6", "--seconds", "0", "--export-json", file, "--", "sleep 0.6", "sleep 0.02"}) == 0 && timed(&t) && t.commands.size() == 2 && t.commands[0].times.size() == 6);
    if (t.commands.size() == 2) {
        const std::vector<CmdRank> r = cmdbench_rank(t);
        check("the quicker first, the slower known to be", r[0].at == 1 && r[1].against.verdict == 1);
    }
    const std::string uneven = "echo x >> " + count + "; if [ $(($(wc -l < " + count + ") % 3)) = 0 ]; then sleep 0.3; fi; sleep 0.02";
    check("an uneven one", run({"--warmup", "0", "--runs", "9", "--seconds", "0", "--export-json", file, "--", uneven}) == 0 && timed(&t) && cmdbench_stats(t.commands[0].times).noisy);
    std::remove(count.c_str());
    check("one that fails", run({"--warmup", "1", "--runs", "5", "--export-json", file, "--", "exit 3"}) == 1 && !timed(&t));

    if (!failed) std::printf("cmdbench: all passed\n");
    return failed ? 1 : 0;
}
