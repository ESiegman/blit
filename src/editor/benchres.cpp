#include "benchres.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>
#if !defined(_WIN32)
#include <unistd.h>
#endif

#include "json.hpp"
#include "numberchange.hpp"
#include "process.hpp"
#include "runfeed.hpp"

namespace blit {

namespace {

double mean_of(const std::vector<double>& v) {
    double s = 0;
    for (const double x : v) s += x;
    return v.empty() ? 0 : s / static_cast<double>(v.size());
}

double stddev_of(const std::vector<double>& v) {
    if (v.size() < 2) return -1;
    const double m = mean_of(v);
    double s = 0;
    for (const double x : v) s += (x - m) * (x - m);
    return std::sqrt(s / static_cast<double>(v.size() - 1));
}

void finish(BenchRow& r) {
    if (r.samples.empty()) return;
    r.value = mean_of(r.samples);
    r.stddev = stddev_of(r.samples);
    r.n = static_cast<u32>(r.samples.size());
}

// Google Benchmark: its "benchmarks", each repetition a run of its own
// (run_type "iteration"), the aggregates (mean, stddev) where there are no
// runs of it.
bool google(const json::Value& root, BenchRun* run) {
    if (!root["benchmarks"].is_array() || !root["context"].is_object()) return false;
    run->tool = "google benchmark";
    std::map<std::string, size_t> at;
    std::map<std::string, std::map<std::string, double>> aggs;
    for (const json::Value b : root["benchmarks"]) {
        const std::string name(b["run_name"].is_string() ? b["run_name"].str() : b["name"].str());
        const std::string unit(b["time_unit"].is_string() ? b["time_unit"].str() : "ns");
        // (One that failed has a time of 0 and says so; one skipped, in later versions, has no time either.)
        if (b["error_occurred"].boolean()) {
            if (std::ranges::find(run->failed, name) == run->failed.end()) run->failed.push_back(name);
            continue;
        }
        if (b["skipped"].boolean()) continue;
        if (b["run_type"].str() == "aggregate") {
            aggs[name][std::string(b["aggregate_name"].str())] = b["real_time"].number();
            if (!at.contains(name)) at[name] = run->rows.size(), run->rows.push_back({name, unit});
            continue;
        }
        if (!at.contains(name)) at[name] = run->rows.size(), run->rows.push_back({name, unit});
        run->rows[at[name]].samples.push_back(b["real_time"].number());
    }
    // (Failed in one repetition: its others' times are not a result of it.)
    std::erase_if(run->rows, [&](const BenchRow& r) { return std::ranges::find(run->failed, r.name) != run->failed.end(); });
    for (BenchRow& r : run->rows) {
        finish(r);
        if (r.samples.empty() && aggs.contains(r.name)) {
            const auto& a = aggs[r.name];
            if (a.contains("mean")) r.value = a.at("mean");
            if (a.contains("stddev")) r.stddev = a.at("stddev");
        }
    }
    return true;
}

// hyperfine: its "results", each command's times in seconds.
bool hyperfine(const json::Value& root, BenchRun* run) {
    if (!root["results"].is_array()) return false;
    for (const json::Value r : root["results"])
        if (!r["command"].is_string() || !r["mean"].exists()) return false;
    run->tool = "hyperfine";
    for (const json::Value r : root["results"]) {
        BenchRow row{std::string(r["command"].str()), "s"};
        for (const json::Value t : r["times"]) row.samples.push_back(t.number());
        finish(row);
        if (row.samples.empty()) row.value = r["mean"].number(), row.stddev = r["stddev"].exists() ? r["stddev"].number() : -1;
        run->rows.push_back(std::move(row));
    }
    return true;
}

// pytest-benchmark: its "benchmarks", each one's "stats" (seconds), and its rounds' times where it kept them.
bool pytest_bench(const json::Value& root, BenchRun* run) {
    if (!root["benchmarks"].is_array() || !root["machine_info"].is_object()) return false;
    run->tool = "pytest-benchmark";
    for (const json::Value b : root["benchmarks"]) {
        BenchRow row{std::string(b["fullname"].is_string() ? b["fullname"].str() : b["name"].str()), "s"};
        const json::Value st = b["stats"];
        for (const json::Value t : st["data"]) row.samples.push_back(t.number());
        finish(row);
        if (row.samples.empty()) {
            row.value = st["mean"].number();
            row.stddev = st["stddev"].exists() ? st["stddev"].number() : -1;
            row.n = static_cast<u32>(st["rounds"].integer());
        }
        run->rows.push_back(std::move(row));
    }
    return true;
}

}  // namespace

bool bench_read(std::string_view text, std::vector<BenchRun>* runs, std::vector<std::string>* names, std::string* why) {
    runs->clear();
    names->clear();
    const size_t lead = text.find_first_not_of(" \t\r\n");
    if (lead == std::string_view::npos) return *why = "it is empty", false;
    json::Doc doc;
    if (text[lead] == '{' && doc.parse(std::string(text)) && doc.root().is_object()) {
        BenchRun run;
        if (google(doc.root(), &run) || hyperfine(doc.root(), &run) || pytest_bench(doc.root(), &run)) {
            runs->push_back(std::move(run));
            names->push_back("");
            return true;
        }
        if (!doc.root()["case"].is_string() && !doc.root()["bench"].is_string())  // (else a file of one line, blit's own: below)
            return *why = "not benchmark results blit knows (Google Benchmark's JSON, hyperfine's, pytest-benchmark's, blit's bench JSONL)", false;
    }
    // blit's bench tool: a JSON object a line; each of its "*_us" timings'
    // mean a row ("case: timing"), each of its "ms" (a start's parts) too,
    // or its one "value", where that is a time; its sides runs of their own.
    // A line with no case is named by its file and its bench ("log.txt
    // scroll"). The suite runs a scenario of one name several times with
    // other settings, always in the same order: "log.txt scroll #2".
    std::map<std::string, size_t> side_at;
    std::map<std::string, u32> times;  // (a row's name in its side: how often so far)
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string_view line = text.substr(at, nl - at);
        at = nl + 1;
        if (line.find_first_not_of(" \t\r") == std::string_view::npos) continue;
        json::Doc l;
        if (!l.parse(std::string(line)) || !l.root().is_object() || (!l.root()["case"].is_string() && !l.root()["bench"].is_string()))
            return *why = "not benchmark results blit knows (Google Benchmark's JSON, hyperfine's, pytest-benchmark's, blit's bench JSONL)", false;
        const json::Value v = l.root();
        const std::string side(v["side"].is_string() ? v["side"].str() : "");
        std::string name(v["case"].str());
        if (!v["case"].is_string()) name = std::string(v["file"].str()) + (v["file"].str().empty() ? "" : " ") + std::string(v["bench"].str());
        std::vector<BenchRow> rows;
        const auto row = [&](const std::string& timing, std::string_view unit, double value) {
            BenchRow r{timing.empty() ? name : name + ": " + timing, std::string(unit)};
            r.value = value;
            rows.push_back(std::move(r));
        };
        for (const json::Value m : v) {
            const std::string_view key = m.key();
            if (key.ends_with("_us") && m.is_object() && m["mean"].exists()) row(std::string(key.substr(0, key.size() - 3)), "us", m["mean"].number());
            else if (key == "ms" && m.is_object())
                for (const json::Value part : m)
                    if (part.is_number()) row(std::string(part.key()), "ms", part.number());
        }
        const std::string_view unit = v["unit"].str();
        if (v["value"].is_number() && (unit == "ns" || unit == "us" || unit == "ms" || unit == "s")) row({}, unit, v["value"].number());
        if (rows.empty()) continue;  // (a rate, a count: nothing timed)
        if (!side_at.contains(side)) {
            side_at[side] = runs->size();
            runs->push_back({"blit bench", {}, {}});
            names->push_back(side);
        }
        BenchRun& run = (*runs)[side_at[side]];
        for (BenchRow& r : rows) {
            if (const u32 n = ++times[side + "\n" + r.name]; n > 1) r.name += " #" + std::to_string(n);
            run.rows.push_back(std::move(r));
        }
    }
    if (runs->empty()) return *why = "it holds no results", false;
    return true;
}

std::string bench_failed_words(const BenchRun& run) {
    if (run.failed.empty()) return {};
    std::string out = " (" + std::to_string(run.failed.size()) + " failed: ";
    constexpr size_t kNamed = 3;
    for (size_t i = 0; i < std::min(kNamed, run.failed.size()); ++i) out += (i ? ", " : "") + run.failed[i];
    return out + (run.failed.size() > kNamed ? ", \xE2\x80\xA6)" : ")");
}

namespace {

constexpr std::string_view kBenchName = "bench: ";  // (what its numbers are kept under begins with)

Measured measured(const BenchRow& r) { return {r.value, r.stddev >= 0 ? r.stddev / std::sqrt(std::max<double>(1, r.n)) : -1, r.samples}; }

}  // namespace

std::vector<FeedMetric> bench_metrics(const BenchRun& run) {
    std::vector<FeedMetric> m;
    for (const BenchRow& r : run.rows) {
        Measured x = measured(r);
        m.push_back({std::string(kBenchName) + r.name, x.value, r.unit, x.error, std::move(x.samples)});
    }
    return m;
}

std::vector<BenchChange> bench_compare(const BenchRun& base, const BenchRun& now) {
    std::vector<BenchChange> out;
    std::map<std::string, const BenchRow*> by_name;
    for (const BenchRow& r : now.rows) by_name[r.name] = &r;
    std::map<std::string, bool> seen;
    for (const BenchRow& b : base.rows) {
        BenchChange c{b.name, b.unit, b.value, std::nan(""), 0, 0, "only in the base"};
        if (std::ranges::find(now.failed, b.name) != now.failed.end()) c.how = "failed in the new";
        const auto it = by_name.find(b.name);
        if (it != by_name.end()) {
            const BenchRow& n = *it->second;
            seen[b.name] = true;
            c.now = n.value;
            c.change = b.value != 0 ? (n.value - b.value) / b.value : 0;
            const NumberChange told = number_change(measured(b), measured(n), number_rule(kBenchName, b.unit));
            c.verdict = told.verdict == NumberVerdict::kWorse ? 1 : told.verdict == NumberVerdict::kBetter ? -1 : 0;
            char how[64];
            if (told.p < 0) std::snprintf(how, sizeof how, "band %.1f%%", told.band * 100.0);
            // (Sure, and still no more than such runs differ by from one time to another: by how much.)
            else if (told.p < 0.05 && !c.verdict) std::snprintf(how, sizeof how, "U p=%.3f, band %.1f%%", told.p, told.band * 100.0);
            else std::snprintf(how, sizeof how, "U p=%.3f", told.p);
            c.how = how;
        }
        out.push_back(std::move(c));
    }
    for (const BenchRow& n : now.rows)
        if (!seen.contains(n.name))
            out.push_back({n.name, n.unit, std::nan(""), n.value, 0, 0, std::ranges::find(base.failed, n.name) != base.failed.end() ? "failed in the base" : "only in the new"});
    return out;
}

int bench_bisect(int argc, char** argv) {
    constexpr int kSkip = 125;
    if (argc < 5) {
        std::printf("usage: blit --bisect-bench BASE RESULTS COMMAND...\n");
        return kSkip;
    }
    auto read = [](const char* path, std::vector<BenchRun>* runs) {
        std::ifstream in(path, std::ios::binary);
        if (!in) return std::printf("bench: %s could not be read\n", path), false;
        std::stringstream text;
        text << in.rdbuf();
        std::vector<std::string> names;
        std::string why;
        if (!bench_read(text.str(), runs, &names, &why) || runs->empty()) return std::printf("bench: %s: %s\n", path, why.c_str()), false;
        return true;
    };
    std::vector<BenchRun> base, now;
    if (!read(argv[2], &base)) return kSkip;
    std::remove(argv[3]);  // (not last commit's, read again)
    std::fflush(stdout);
#if defined(_WIN32)
    std::printf("bench: not on Windows\n");
    return kSkip;
#else
    ProcessSpec run;
    run.argv.assign(argv + 4, argv + argc);
    run.in = run.out = run.err = Stdio::kInherit;
    const int status = process_run(run, nullptr, 0);
    if (status != 0) {
        std::printf("bench: the run failed (%d): skipped\n", status);
        return kSkip;
    }
#endif
    if (!read(argv[3], &now)) return kSkip;
    int slower = 0, faster = 0, same = 0, failed = 0;
    for (const BenchChange& c : bench_compare(base.front(), now.back())) {
        if (std::isnan(c.now) && std::ranges::find(now.back().failed, c.name) != now.back().failed.end()) {
            ++failed;
            std::printf("bench: %s failed\n", c.name.c_str());
            continue;
        }
        if (std::isnan(c.base) || std::isnan(c.now)) continue;
        if (c.verdict == 0) {
            ++same;
            continue;
        }
        (c.verdict > 0 ? slower : faster) += 1;
        std::printf("bench: %s %s %+.1f%% (%s)\n", c.name.c_str(), c.verdict > 0 ? "slower" : "faster", c.change * 100.0, c.how.c_str());
    }
    // (One that failed has no time to tell by: the commit is neither, unless
    // another is slower. Nor where no benchmark is in both: nothing was compared.)
    const bool compared = slower + faster + same > 0;
    const char* const verdict = slower ? "bad" : failed ? "skipped, as some failed" : !compared ? "skipped, as no benchmark is in both" : "good";
    std::printf("bench: %d slower, %d faster, %d the same: %s\n", slower, faster, same, verdict);
    return slower ? 1 : failed || !compared ? kSkip : 0;
}

}  // namespace blit
