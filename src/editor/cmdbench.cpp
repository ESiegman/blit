// "Benchmark commands": what the runs' times say (cmdbench.hpp).
#include "cmdbench.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <utility>

#include "benchres.hpp"
#include "json.hpp"

namespace blit {

namespace {

constexpr double kMatters = 0.02;     // a difference smaller than this is not called one, however sure
constexpr double kNoisy = 0.10;       // runs that differ by more than this part of their mean are noisy
constexpr double kFar = 3.5;          // an outlier: this many robust standard deviations from the median
constexpr double kFarLeast = 0.05;    // and at least this part of the median away
constexpr size_t kEnough = 5;         // the runs a side needs for the test to say anything
constexpr u32 kMostRuns = 1000;       // of a quick command, by itself
constexpr size_t kMostCommits = 10;   // a command's earlier commits listed
constexpr size_t kOutliersNamed = 6;  // in the page

// A number with that many digits after the point.
std::string fixed(double v, int digits) {
    char b[48];
    std::snprintf(b, sizeof b, "%.*f", digits, v);
    return b;
}

std::string percent(double part) { return fixed(part * 100, part < 0.0995 ? 1 : 0) + "%"; }

double median_of(std::vector<double> v) {
    if (v.empty()) return 0;
    std::ranges::sort(v);
    const size_t n = v.size();
    return n % 2 ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) / 2;
}

// The robust standard deviation, as a part of the median: the median distance
// from it, 1.4826 of which is a normal spread's. A few far runs do not move it.
double usual_spread(const std::vector<double>& times) {
    const double m = median_of(times);
    std::vector<double> away;
    for (const double t : times) away.push_back(std::abs(t - m));
    return m > 0 ? 1.4826 * median_of(std::move(away)) / m : 0;
}

// A command in one line of at most `most` bytes, a character never cut.
std::string one_line(std::string_view s, size_t most) {
    std::string out;
    for (const char c : s) {
        const bool space = c == '\n' || c == '\t' || c == '\r' || c == ' ';
        if (space && (out.empty() || out.back() == ' ')) continue;
        out += space ? ' ' : c;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    if (out.size() <= most) return out;
    size_t cut = most;
    while (cut > 0 && (static_cast<unsigned char>(out[cut]) & 0xC0) == 0x80) --cut;
    return out.substr(0, cut) + "\xE2\x80\xA6";
}

// A command in Markdown: as code, or escaped where code would not hold it (a table's | too).
std::string md_command(std::string_view command) {
    const std::string s = one_line(command, 80);
    if (s.find_first_of("`|\\") == std::string::npos) return "`" + s + "`";
    std::string out;
    for (const char c : s) {
        if (std::string_view("\\`*_{}[]()<>#+-.!|~$&").find(c) != std::string_view::npos) out += '\\';
        out += c;
    }
    return out;
}

std::string place(const CmdBenchKept& k) {
    if (k.commit.empty()) return k.when;
    return k.commit + (k.dirty ? " with changes" : "");
}

std::string p_text(double p) { return p < 0.001 ? "p < 0.001" : "p = " + fixed(p, 3); }

// "1.53 times as long (p < 0.001)", against the fastest.
std::string against_text(const CmdAgainst& a) {
    if (a.few) return fixed(a.ratio, 2) + " times as long, with too few runs to be sure";
    if (a.verdict == 0) return "the same, within the noise (" + p_text(a.p) + ")";
    return fixed(a.ratio, 2) + " times as long (" + p_text(a.p) + ")";
}

// "21% slower" or "3.40 times as long", now against then.
std::string change_text(const CmdAgainst& a) {
    const std::string by = a.ratio >= 2 ? fixed(a.ratio, 2) + " times as long" : percent(std::abs(a.ratio - 1)) + (a.ratio >= 1 ? " slower" : " faster");
    if (a.few) return by + ", with too few runs to be sure";
    if (a.verdict == 0) return "the same, within the noise";
    return by;
}

// "`make` went from 1.200 s at 1a2b3c4d5e to 1.500 s (25% slower)".
std::string slower_text(const std::string& command, const CmdSince& s, const CmdBenchKept& then) {
    return command + " went from " + cmdbench_time(s.was) + " at " + place(then) + " to " + cmdbench_time(s.was * s.against.ratio) + " (" + change_text(s.against) + ")";
}

bool number_arg(const std::string& s, double low, double high, double* v) {
    char* end = nullptr;
    *v = std::strtod(s.c_str(), &end);
    return !s.empty() && *end == 0 && *v >= low && *v <= high;
}

}  // namespace

bool cmdbench_args(const std::vector<std::string>& args, CmdBenchPlan* plan, std::string* why) {
    *plan = {};
    size_t i = 0;
    for (; i < args.size() && args[i].starts_with("--"); ++i) {
        const std::string& a = args[i];
        if (a == "--") {
            ++i;
            break;
        }
        const bool warmup = a == "--warmup", runs = a == "--runs", seconds = a == "--seconds", out = a == "--export-json";
        if (!warmup && !runs && !seconds && !out) return *why = "unknown option " + a, false;
        if (++i == args.size()) return *why = a + " needs a value", false;
        double v = 0;
        if (out) {
            plan->out = args[i];
            continue;
        }
        const bool ok = warmup ? number_arg(args[i], 0, 1000, &v) : runs ? number_arg(args[i], 1, 10000, &v) : number_arg(args[i], 0, 3600, &v);
        if (!ok || (!seconds && v != std::floor(v))) return *why = a + " cannot be " + args[i], false;
        if (warmup) plan->warmup = static_cast<u32>(v);
        else if (runs) plan->runs = static_cast<u32>(v);
        else plan->seconds = v;
    }
    plan->commands.assign(args.begin() + static_cast<std::ptrdiff_t>(i), args.end());
    for (const std::string& c : plan->commands)
        if (c.find_first_not_of(" \t\r\n") == std::string::npos) return *why = "a command is empty", false;
    if (plan->commands.empty()) return *why = "no command to time", false;
    return true;
}

std::vector<std::string> cmdbench_argv(const CmdBenchPlan& plan) {
    std::vector<std::string> a = {"--warmup", std::to_string(plan.warmup), "--runs", std::to_string(plan.runs), "--seconds", fixed(plan.seconds, 3)};
    if (!plan.out.empty()) a.insert(a.end(), {"--export-json", plan.out});
    a.emplace_back("--");
    a.insert(a.end(), plan.commands.begin(), plan.commands.end());
    return a;
}

u32 cmdbench_runs(const CmdBenchPlan& plan, double one) {
    const double fill = one > 0 ? std::ceil(plan.seconds / one) : kMostRuns;
    return std::max(plan.runs, static_cast<u32>(std::min<double>(fill, kMostRuns)));
}

int cmdbench_next(const std::vector<u32>& done, const std::vector<u32>& wanted) {
    int best = -1;
    double least = 1;
    for (size_t i = 0; i < done.size() && i < wanted.size(); ++i) {
        if (done[i] >= wanted[i]) continue;
        const double part = static_cast<double>(done[i]) / wanted[i];
        if (part < least) least = part, best = static_cast<int>(i);
    }
    return best;
}

CmdStats cmdbench_stats(const std::vector<double>& times) {
    CmdStats s;
    if (times.empty()) return s;
    s.median = median_of(times);
    s.low = *std::ranges::min_element(times), s.high = *std::ranges::max_element(times);
    double sum = 0;
    for (const double t : times) sum += t;
    const double n = static_cast<double>(times.size());
    s.mean = sum / n;
    if (times.size() < 2) return s;
    double squares = 0;
    for (const double t : times) squares += (t - s.mean) * (t - s.mean);
    if (s.mean > 0) s.spread = std::sqrt(squares / (n - 1)) / s.mean;
    const double far = std::max(kFar * usual_spread(times), kFarLeast) * s.median;
    for (size_t i = 0; i < times.size(); ++i)
        if (std::abs(times[i] - s.median) > far) s.outliers.push_back(i);
    s.noisy = s.spread > kNoisy || (s.outliers.size() > 1 && static_cast<double>(s.outliers.size()) > kNoisy * n);
    s.cold = s.outliers.size() == 1 && s.outliers[0] == 0 && times[0] > s.median;
    return s;
}

CmdAgainst cmdbench_against(const CmdTimes& a, const CmdTimes& other, bool together) {
    CmdAgainst r;
    const double was = median_of(other.times);
    if (was > 0) r.ratio = median_of(a.times) / was;
    r.few = a.times.size() < kEnough || other.times.size() < kEnough;
    if (r.few) return r;
    r.p = mann_whitney_p(a.times, other.times);
    // (At another time the whole machine may be slower, all the runs with it, which the test takes for the command's doing.)
    const double least = together ? kMatters : std::max({kMatters, 2 * usual_spread(a.times), 2 * usual_spread(other.times)});
    if (r.p < 0.05 && std::abs(r.ratio - 1) >= least) r.verdict = r.ratio > 1 ? 1 : -1;
    return r;
}

std::vector<CmdRank> cmdbench_rank(const CmdBench& b) {
    std::vector<CmdRank> out;
    for (size_t i = 0; i < b.commands.size(); ++i) out.push_back({i, cmdbench_stats(b.commands[i].times), {}});
    std::ranges::stable_sort(out, {}, [](const CmdRank& r) { return r.stats.median; });
    for (size_t i = 1; i < out.size(); ++i) out[i].against = cmdbench_against(b.commands[out[i].at], b.commands[out[0].at], true);
    return out;
}

std::string cmdbench_json(const CmdBench& b) {
    json::Writer w;
    w.begin_object().key("results").begin_array();
    for (const CmdTimes& c : b.commands) {
        const CmdStats s = cmdbench_stats(c.times);
        w.begin_object().member("command", c.command).member("mean", s.mean).member("stddev", s.spread * s.mean).member("median", s.median);
        if (c.user >= 0) w.member("user", c.user);
        if (c.system >= 0) w.member("system", c.system);
        w.member("min", s.low).member("max", s.high).key("times").begin_array();
        for (const double t : c.times) w.value(t);
        w.end_array().end_object();
    }
    w.end_array();
    if (b.warmup >= 0 || b.shell >= 0) {  // (blit's own, beside what hyperfine writes)
        w.key("blit").begin_object();
        if (b.warmup >= 0) w.member("warmup", b.warmup);
        if (b.shell >= 0) w.member("shell", b.shell);
        w.end_object();
    }
    w.end_object();
    return w.out + "\n";
}

bool cmdbench_read(std::string_view text, CmdBench* b) {
    *b = {};
    json::Doc doc;
    if (!doc.parse(std::string(text)) || !doc.root().is_object() || !doc.root()["results"].is_array()) return false;
    for (const json::Value r : doc.root()["results"]) {
        if (!r["command"].is_string() || !r["times"].is_array()) return false;
        CmdTimes c{std::string(r["command"].str()), {}, r["user"].number(-1), r["system"].number(-1)};
        for (const json::Value t : r["times"]) c.times.push_back(t.number());
        if (c.times.empty()) return false;
        b->commands.push_back(std::move(c));
    }
    const json::Value own = doc.root()["blit"];
    b->warmup = static_cast<i32>(own["warmup"].integer(-1));
    b->shell = own["shell"].number(-1);
    return !b->commands.empty();
}

bool cmdbench_kept_name(std::string_view file, CmdBenchKept* k) {
    file = file.substr(file.rfind('/') + 1);
    if (!file.ends_with(".json")) return false;
    file.remove_suffix(5);
    constexpr std::string_view kShape = "0000-00-00-000000";
    if (file.size() < kShape.size()) return false;
    for (size_t i = 0; i < kShape.size(); ++i)
        if (kShape[i] == '0' ? file[i] < '0' || file[i] > '9' : file[i] != kShape[i]) return false;
    // (The second kept in one second: NAME_02.)
    if (const size_t nth = file.rfind('_'); nth != std::string_view::npos) file = file.substr(0, nth);
    const std::string s(file);
    k->when = s.substr(0, 10) + " " + s.substr(11, 2) + ":" + s.substr(13, 2);
    k->commit = s.size() > 18 && s[17] == '-' ? s.substr(18) : "";
    k->dirty = k->commit.ends_with("+dirty");
    if (k->dirty) k->commit.resize(k->commit.size() - 6);
    return true;
}

std::vector<CmdSince> cmdbench_since(const CmdBenchKept& now, const std::vector<CmdBenchKept>& kept) {
    std::vector<CmdSince> out;
    for (size_t c = 0; c < now.bench.commands.size(); ++c) {
        const CmdTimes& mine = now.bench.commands[c];
        std::vector<std::pair<std::string, bool>> seen;
        if (!now.commit.empty()) seen.emplace_back(now.commit, now.dirty);
        size_t listed = 0;
        for (size_t i = 0; i < kept.size() && listed < kMostCommits; ++i) {
            const CmdBenchKept& k = kept[i];
            const std::pair<std::string, bool> state{k.commit, k.dirty};
            if (!k.commit.empty() && std::ranges::find(seen, state) != seen.end()) continue;
            const auto was = std::ranges::find(k.bench.commands, mine.command, &CmdTimes::command);
            if (was == k.bench.commands.end()) continue;
            seen.push_back(state);
            out.push_back({c, i, median_of(was->times), cmdbench_against(mine, *was, false)});
            ++listed;
        }
    }
    return out;
}

std::string cmdbench_time(double s) {
    // (Three digits at least, and as many as a second's milliseconds.)
    auto digits = [](double v) { return v < 9.995 ? 2 : v < 99.95 ? 1 : 0; };
    if (s < 0.9995e-3) return fixed(s * 1e6, digits(s * 1e6)) + " \xC2\xB5s";
    if (s < 0.9995) return fixed(s * 1e3, digits(s * 1e3)) + " ms";
    return fixed(s, s < 99.95 ? 3 : 1) + " s";
}

std::string cmdbench_headline(const CmdBenchKept& now, const std::vector<CmdBenchKept>& kept, bool* slower) {
    if (slower) *slower = false;
    const std::vector<CmdRank> rank = cmdbench_rank(now.bench);
    if (rank.empty()) return "nothing was timed";
    auto name = [&](size_t at) { return one_line(now.bench.commands[at].command, 40); };
    std::string out;
    if (rank.size() == 1) {
        out = name(rank[0].at) + " takes " + cmdbench_time(rank[0].stats.median);
    } else {
        const CmdAgainst& next = rank[1].against;
        if (next.verdict > 0) out = name(rank[0].at) + " is fastest, " + name(rank[1].at) + " takes " + fixed(next.ratio, 2) + " times as long";
        else out = name(rank[0].at) + " and " + name(rank[1].at) + (next.few ? " had too few runs to tell apart" : " are as fast, within the noise");
    }
    size_t noisy = 0;
    for (const CmdRank& r : rank) noisy += r.stats.noisy;
    if (noisy) out += rank.size() == 1 ? " (noisy)" : " (" + std::to_string(noisy) + " noisy)";
    // (Each command against the commit before: the first of its own.)
    size_t last = now.bench.commands.size();
    for (const CmdSince& s : cmdbench_since(now, kept)) {
        if (s.command == last) continue;
        last = s.command;
        if (s.against.verdict <= 0) continue;
        if (slower) *slower = true;
        out += "; " + slower_text(name(s.command), s, kept[s.kept]);
    }
    return out;
}

std::string cmdbench_report(const CmdBenchKept& now, const std::vector<CmdBenchKept>& kept) {
    const CmdBench& b = now.bench;
    const std::vector<CmdRank> rank = cmdbench_rank(b);
    const std::vector<CmdSince> since = cmdbench_since(now, kept);
    std::string md = "# Benchmark\n\n";
    if (rank.empty()) return md + "Nothing was timed.\n";

    if (rank.size() == 1) {
        md += "**" + md_command(b.commands[0].command) + " takes " + cmdbench_time(rank[0].stats.median) + ".**";
    } else if (rank[1].against.verdict > 0) {
        md += "**" + md_command(b.commands[rank[0].at].command) + " is the fastest.** The next, " + md_command(b.commands[rank[1].at].command) + ", takes " + fixed(rank[1].against.ratio, 2) +
              " times as long.";
    } else {
        md += "**No single fastest:** " + md_command(b.commands[rank[0].at].command) + " and " + md_command(b.commands[rank[1].at].command) +
              (rank[1].against.few ? " had too few runs to tell them apart." : " are the same, within the noise.");
    }
    for (size_t i = 0, last = b.commands.size(); i < since.size(); ++i) {
        const CmdSince& s = since[i];
        if (s.command == last) continue;
        last = s.command;
        if (s.against.verdict > 0) md += "\n\n**Slower than before:** " + slower_text(md_command(b.commands[s.command].command), s, kept[s.kept]) + ".";
    }

    // (Few columns each: beside the text, the page has half the window.)
    md += "\n\n| Command | Median | Spread | Against the fastest |\n|---|--:|--:|---|\n";
    std::string runs = "\n## The runs\n\n| Command | Runs | Mean | From | To | CPU |\n|---|--:|--:|--:|--:|--:|\n";
    for (size_t i = 0; i < rank.size(); ++i) {
        const CmdTimes& c = b.commands[rank[i].at];
        const CmdStats& s = rank[i].stats;
        md += "| " + md_command(c.command) + " | " + cmdbench_time(s.median) + " | \xC2\xB1" + percent(s.spread) + (s.noisy ? ", **noisy**" : "") + " | " + (i == 0 ? "" : against_text(rank[i].against)) + " |\n";
        runs += "| " + md_command(c.command) + " | " + std::to_string(c.times.size()) + " | " + cmdbench_time(s.mean) + " | " + cmdbench_time(s.low) + " | " + cmdbench_time(s.high) + " | " +
                (c.user >= 0 && c.system >= 0 ? cmdbench_time(c.user + c.system) : std::string()) + " |\n";
    }

    std::string notes;
    bool any_noisy = false;
    for (const CmdRank& r : rank) {
        const CmdTimes& c = b.commands[r.at];
        const CmdStats& s = r.stats;
        any_noisy |= s.noisy;
        if (!s.outliers.empty()) {
            notes += "- " + md_command(c.command) + ": " + (s.outliers.size() == 1 ? "an outlier, " : std::to_string(s.outliers.size()) + " outliers of " + std::to_string(c.times.size()) + " runs, ");
            for (size_t i = 0; i < s.outliers.size() && i < kOutliersNamed; ++i)
                notes += (i ? ", " : "") + std::string("run ") + std::to_string(s.outliers[i] + 1) + " (" + cmdbench_time(c.times[s.outliers[i]]) + ")";
            if (s.outliers.size() > kOutliersNamed) notes += " and " + std::to_string(s.outliers.size() - kOutliersNamed) + " more";
            notes += s.cold ? ". Only the first run was slow, so a cache was still cold: more warm-up runs would leave it out.\n" : ".\n";
        }
        if (b.shell > 0 && s.median < 5 * b.shell)
            notes += "- " + md_command(c.command) + " is so short that starting sh (" + cmdbench_time(b.shell) + ") is a good part of its time. Have it do its work many times over for a clearer answer.\n";
    }
    if (any_noisy) notes += "- A noisy command's runs differ by more than " + percent(kNoisy) + ", so a small difference cannot be seen. Close what else is running, or time more runs.\n";
    if (!notes.empty()) md += "\n## Noise\n\n" + notes;

    md += "\n## Against earlier commits\n\n";
    if (since.empty()) md += "These are the first results kept for " + std::string(b.commands.size() == 1 ? "this command" : "these commands") + ". Benchmark the same commands again at another commit to see what changed.\n";
    for (size_t i = 0, last = b.commands.size(); i < since.size(); ++i) {
        const CmdSince& s = since[i];
        const CmdBenchKept& k = kept[s.kept];
        if (s.command != last) md += (i ? "\n" : "") + md_command(b.commands[s.command].command) + "\n\n| Commit | When | Median then | Now |\n|---|---|--:|---|\n";
        last = s.command;
        const std::string change = change_text(s.against);
        md += "| " + (k.commit.empty() ? std::string("none") : place(k)) + " | " + k.when + " | " + cmdbench_time(s.was) + " | " + (s.against.verdict > 0 ? "**" + change + "**" : change) +
              (!k.power.empty() && !now.power.empty() && k.power != now.power ? " (power then: " + k.power + ")" : "") + " |\n";
    }

    md += runs + "\n## How it was timed\n\n";
    md += (now.commit.empty() ? "In no commit" : "At " + place(now)) + ", " + now.when;
    if (!now.power.empty() && now.power != "unknown") md += ", power: " + now.power;
    if (b.warmup >= 0) md += ". Each command had " + std::to_string(b.warmup) + (b.warmup == 1 ? " warm-up run" : " warm-up runs") + " that " + (b.warmup == 1 ? "is" : "are") + " not counted";
    md += ".\n";
    return md;
}

std::string cmdbench_table(const CmdBench& b) {
    std::string out;
    const std::vector<CmdRank> rank = cmdbench_rank(b);
    for (size_t i = 0; i < rank.size(); ++i) {
        const CmdStats& s = rank[i].stats;
        out += std::to_string(i + 1) + ". " + one_line(b.commands[rank[i].at].command, 100) + "\n   " + cmdbench_time(s.median) + " \xC2\xB1" + percent(s.spread) + ", " + std::to_string(b.commands[rank[i].at].times.size()) + " runs";
        if (!s.outliers.empty()) out += ", " + std::to_string(s.outliers.size()) + (s.outliers.size() == 1 ? " outlier" : " outliers");
        if (s.noisy) out += ", noisy";
        out += i == 0 ? (rank.size() > 1 ? ", the fastest\n" : "\n") : ", " + against_text(rank[i].against) + "\n";
    }
    return out;
}

}  // namespace blit
