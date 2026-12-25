// Benchmark results in the table view (benchres.hpp): a run kept beside the
// project (project_state's bench/, named by when, the commit and whether the tree
// was dirty, with the machine's power state then: on a Mac whether it ran
// on battery and in Low Power Mode, on Linux the CPU's governor and the
// platform profile), and two compared: each benchmark's base, new and
// change, said to be faster or slower only beyond the noise. A comparison
// of runs made in different power states says so in its tab's name.
#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <ctime>
#include <mutex>

#include <sys/stat.h>

#include "appvariant.hpp"
#include "doc.hpp"
#include "benchres.hpp"
#include "engine.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "remote.hpp"
#include "runfeed.hpp"
#include "termtabs.hpp"

namespace blit {

namespace {

std::string trim_nl(std::string s) {
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
    return s;
}

// A number as a table shows it: 4 significant digits.
std::string num(double v) {
    if (std::isnan(v)) return "";
    char b[32];
    std::snprintf(b, sizeof b, "%.4g", v);
    return b;
}

// A program's output, waited for (5 s at most): pmset, git.
void capture(std::vector<std::string> argv, std::string* out) {
    EngineSpec spec;
    spec.argv = std::move(argv);
    spec.timeout_ms = 5000;
    std::mutex m;
    auto e = Engine::run(
        std::move(spec),
        [&](std::string_view line, Engine::Stream st) {
            std::lock_guard l(m);
            if (st != Engine::kErr) out->append(line).push_back('\n');
        },
        [](const EngineExit&) {});
    while (!e->wait(50)) {}
}

std::string csv_field(const std::string& s) {
    if (s.find_first_of(",\"\n") == std::string::npos) return s;
    std::string o = "\"";
    for (const char c : s) o += c == '"' ? std::string("\"\"") : std::string(1, c);
    return o + "\"";
}

}  // namespace

// The machine's power state now, in a few words ("AC", "battery, Low Power
// Mode"; on Linux "governor performance, AC").
std::string VariantFeature::bench_power() {
    std::string out;
#if defined(__APPLE__)
    std::string batt, all;
    capture({"pmset", "-g", "batt"}, &batt);
    capture({"pmset", "-g"}, &all);
    out = batt.find("'Battery Power'") != std::string::npos ? "battery" : batt.find("'AC Power'") != std::string::npos ? "AC" : "";
    for (size_t at = all.find("lowpowermode"); at != std::string::npos; at = all.find("lowpowermode", at + 1)) {
        const size_t v = all.find_first_of("01", at);
        if (v != std::string::npos && all[v] == '1') out += std::string(out.empty() ? "" : ", ") + "Low Power Mode";
        break;
    }
#else
    std::string gov, profile;
    fs_read("/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor", &gov);
    fs_read("/sys/firmware/acpi/platform_profile", &profile);
    gov = trim_nl(gov), profile = trim_nl(profile);
    if (!gov.empty()) out = "governor " + gov;
    if (!profile.empty()) out += std::string(out.empty() ? "" : ", ") + "profile " + profile;
    for (const FsEntry& e : fs_list("/sys/class/power_supply")) {
        std::string type, online;
        fs_read("/sys/class/power_supply/" + e.name + "/type", &type);
        if (trim_nl(type) != "Mains" || !fs_read("/sys/class/power_supply/" + e.name + "/online", &online)) continue;
        out += std::string(out.empty() ? "" : ", ") + (trim_nl(online) == "1" ? "AC" : "battery");
        break;
    }
#endif
    return out.empty() ? "unknown" : out;
}

BenchAt VariantFeature::bench_at(const std::string& root) {
    BenchAt at;
    // (In a folder not trusted, with what keeps its own git settings from running anything: git.hpp.)
    auto git = [&](std::vector<std::string> args) {
        std::vector<std::string> argv = git_guard("git", root);
        argv.insert(argv.begin(), "git");
        argv.insert(argv.end(), {"-C", root});
        argv.insert(argv.end(), args.begin(), args.end());
        return argv;
    };
    std::string dirty;
    capture(git({"rev-parse", "--short=10", "HEAD"}), &at.commit);
    capture(git({"status", "--porcelain", "--untracked-files=no"}), &dirty);
    at.commit = trim_nl(at.commit);
    at.dirty = !trim_nl(dirty).empty();
    at.power = bench_power();
    return at;
}

bool VariantFeature::bench_store(const std::string& root, const std::string& from, const std::string& text, const char* ext, const BenchAt& at, const std::string& note, std::string* name, std::string* err) {
    const std::string dir = project_state(root, "bench");
    std::string why;
    if (!fs_mkdirs(dir, &why)) return *err = "Could not make " + dir + ": " + why, false;
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    ::localtime_r(&now, &local);
    char when[32];
    std::strftime(when, sizeof when, "%Y-%m-%d-%H%M%S", &local);
    *name = std::string(when) + (at.commit.empty() ? "" : "-" + at.commit + (at.dirty ? "+dirty" : ""));
    if (!fs_write(dir + "/" + *name + ext, text, &why)) return *err = "Could not write " + dir + "/" + *name + ext + ": " + why, false;
    // (a note beside the results, which are kept: without it they show no commit)
    (void)fs_write(dir + "/" + *name + ".meta", "from " + from + "\ncommit " + (at.commit.empty() ? "none" : at.commit) + (at.dirty ? " dirty" : "") + "\npower " + at.power + "\n" + note, &why);
    return true;
}

// "Keep the benchmark results…": a results file (the one in front, else one
// asked for) copied into the project's bench/, with the commit, whether the tree was
// dirty, the file it came from and the power state now beside it.
void VariantFeature::bench_keep() {
    std::string path = docs_.front_doc() ? full_path(docs_.front_doc()->ed.path) : std::string();
    if (path.empty() || !(path.ends_with(".json") || path.ends_with(".jsonl")))
        return status_.ask("Benchmark results (a file)", {}, [this](const std::string& typed) {
            if (typed.empty()) return;
            const std::string* root = workspace_.open_folder();
            const std::string full = typed[0] == '/' || !root ? typed : *root + "/" + typed;
            std::string text;
            if (!fs_read(full, &text, 256u << 20)) return status_.notify("No such file: " + full, 1);
            bench_keep_text(full, text);
        });
    std::string text;
    if (!fs_read(path, &text, 256u << 20)) return status_.notify("Could not read " + path, 1);
    bench_keep_text(path, text);
}

void VariantFeature::bench_keep_text(const std::string& from, const std::string& text, bool lines) {
    std::vector<BenchRun> runs;
    std::vector<std::string> names;
    std::string why;
    if (!bench_read(text, &runs, &names, &why)) return status_.notify(from + ": " + why, 1);
    const std::string* root = workspace_.open_folder();
    const BenchAt at = root ? bench_at(*root) : BenchAt{"", bench_power()};
    std::string name, err;
    if (!bench_store(root ? *root : workspace_.default_workdir(), from, text, lines || from.ends_with(".jsonl") ? ".jsonl" : ".json", at,
                     bench_variants_.empty() ? std::string() : "variants " + bench_variants_ + "\n", &name, &err))
        return status_.notify(err, 1);
    status_.notify("Kept as " + name + " (" + runs.front().tool + ", " + std::to_string(runs.front().rows.size()) + " benchmarks; " + at.power + ")" + bench_failed_words(runs.back()), runs.back().failed.empty() ? 0 : 1);
    // (Its numbers kept at the commit too, for "What changed": the last run's.)
    if (root && !is_remote(*root)) {
        std::vector<FeedMetric> m;
        for (const BenchRow& row : runs.back().rows) m.push_back({"bench: " + row.name, row.value, row.unit});
        tasks_.job([proj = *root, m = std::move(m)](std::stop_token) -> std::function<void()> {
            feed_keep_metrics(proj, m);
            return nullptr;
        });
    }
}

// A task's run has ended well (Builds' bench_ended): the benchmark results it
// wrote kept by themselves, as "Keep the benchmark results…" keeps them,
// with the power state as it ends. From the files its command names for
// them (Google Benchmark's --benchmark_out, hyperfine's --export-json,
// pytest-benchmark's --benchmark-json) where it wrote them in this run,
// else from its output where that is a run's JSON (--benchmark_format=json)
// or blit's bench tool's lines. Another machine's runs are left alone.
void VariantFeature::bench_task_ended(u64 term, const std::string& dir, const std::string& cmd, const std::string& name, i64 started) {
    if (is_remote(dir)) return;
    // (the command's words, quotes taken off, as the shell would split it)
    std::vector<std::string> words;
    std::string w;
    bool in_word = false;
    for (size_t i = 0; i < cmd.size(); ++i) {
        const char c = cmd[i];
        if (c == '\'' || c == '"') {
            const size_t end = cmd.find(c, i + 1);
            w += cmd.substr(i + 1, (end == std::string::npos ? cmd.size() : end) - i - 1);
            i = end == std::string::npos ? cmd.size() : end;
            in_word = true;
        } else if (c == ' ' || c == '\t' || c == ';' || c == '&' || c == '|') {
            if (in_word) words.push_back(std::exchange(w, {}));
            in_word = false;
        } else {
            w += c, in_word = true;
        }
    }
    if (in_word) words.push_back(w);
    // (The variants its scripts have active, noted with what it keeps.)
    struct Noted {
        std::string& v;
        ~Noted() { v.clear(); }
    } noted{bench_variants_};
    for (const std::string& word : words)
        if (!word.empty() && word[0] != '-')
            if (const std::string v = variants_active(word[0] == '/' ? word : dir + "/" + word); !v.empty()) bench_variants_ += (bench_variants_.empty() ? "" : "; ") + v;
    bool kept = false;
    for (size_t i = 0; i < words.size(); ++i)
        for (const std::string_view flag : {"--benchmark_out", "--export-json", "--benchmark-json"}) {
            std::string file;
            if (words[i] == flag && i + 1 < words.size()) file = words[i + 1];
            else if (words[i].starts_with(std::string(flag) + "=")) file = words[i].substr(flag.size() + 1);
            if (file.empty() || file == "-") continue;
            if (file[0] != '/') file = dir + "/" + file;
            struct stat st{};
            if (::stat(file.c_str(), &st) != 0 || st.st_mtime + 1 < started) continue;  // (not written by this run)
            std::string text;
            std::vector<BenchRun> runs;
            std::vector<std::string> names;
            std::string why;
            if (!fs_read(file, &text, 256u << 20) || !bench_read(text, &runs, &names, &why)) continue;
            bench_keep_text(file, text);
            kept = true;
        }
    if (kept) return;
    const Doc* d = docs_.find_doc(term);
    TermLines lines;
    if (!d || !d->term || !panels_.term_lines(*d, &lines)) return;
    // (its output from the first line that starts a JSON object to the last that ends one)
    const std::string& out = lines.text;
    size_t a = std::string::npos, b = std::string::npos;
    for (size_t at = 0; at < out.size();) {
        size_t nl = out.find('\n', at);
        if (nl == std::string::npos) nl = out.size();
        const size_t s = out.find_first_not_of(" \t", at);
        if (s < nl && a == std::string::npos && out[s] == '{') a = s;
        if (a != std::string::npos) {
            const size_t e = out.find_last_not_of(" \t\r", nl - 1);
            if (e != std::string::npos && e >= at && e < nl && out[e] == '}') b = e + 1;
        }
        at = nl + 1;
    }
    if (a == std::string::npos || b == std::string::npos || b <= a) return;
    const std::string text = out.substr(a, b - a);
    if (text.find("\"benchmarks\"") == std::string::npos && text.find("\"results\"") == std::string::npos && text.find("\"side\"") == std::string::npos) return;
    std::vector<BenchRun> runs;
    std::vector<std::string> names;
    std::string why;
    if (!bench_read(text, &runs, &names, &why)) return;
    bench_keep_text("the output of " + name, text, text.find("}\n{") != std::string::npos);
}

// "Compare benchmark results…": a base and a new run, each from the runs
// kept (the newest first) or a file (or a file of blit's bench tool, its
// two sides); their comparison in the table view.
void VariantFeature::bench_compare_pick() {
    const std::string* root = workspace_.open_folder();
    const std::string dir = project_state(root ? *root : workspace_.default_workdir(), "bench");
    std::vector<std::string> kept;
    for (const FsEntry& e : fs_list(dir))
        if (!e.dir && (e.name.ends_with(".json") || e.name.ends_with(".jsonl"))) kept.push_back(dir + "/" + e.name);
    std::ranges::sort(kept, std::greater<>());
    std::vector<std::string> rows;
    for (const std::string& k : kept) {
        std::string meta;
        fs_read(k.substr(0, k.rfind('.')) + ".meta", &meta);
        std::string power;
        if (const size_t at = meta.find("power "); at != std::string::npos) power = meta.substr(at + 6, meta.find('\n', at) - at - 6);
        rows.push_back(k.substr(k.rfind('/') + 1) + (power.empty() ? "" : "  \xC2\xB7 " + power));
    }
    rows.push_back("A file\xE2\x80\xA6");
    auto pick = [this, kept](const std::string& prompt, std::vector<std::string> list, std::function<void(std::string)> then) {
        status_.choose(prompt, std::move(list), [this, kept, then](int i) {
            if (i < 0) return;
            if (static_cast<size_t>(i) < kept.size()) return then(kept[static_cast<size_t>(i)]);
            status_.ask("Benchmark results (a file)", {}, [this, then](const std::string& typed) {
                if (typed.empty()) return;
                const std::string* r = workspace_.open_folder();
                then(typed[0] == '/' || !r ? typed : *r + "/" + typed);
            });
        });
    };
    pick("The base", rows, [this, pick, rows](std::string base) {
        // (a file of blit's bench tool with its two sides: those, compared)
        std::string text;
        std::vector<BenchRun> runs;
        std::vector<std::string> names;
        std::string why;
        if (fs_read(base, &text, 256u << 20) && bench_read(text, &runs, &names, &why) && runs.size() >= 2) return bench_compare_files(base, base);
        pick("Compared with", rows, [this, base](std::string now) { bench_compare_files(base, now); });
    });
}

// Two runs' comparison, as a table in a tab of its own.
void VariantFeature::bench_compare_files(const std::string& base_path, const std::string& now_path) {
    auto read_one = [this](const std::string& path, std::vector<BenchRun>* runs, std::vector<std::string>* names, std::string* power) {
        std::string text, why;
        if (!fs_read(path, &text, 256u << 20)) return status_.notify("Could not read " + path, 1), false;
        if (!bench_read(text, runs, names, &why)) return status_.notify(path + ": " + why, 1), false;
        std::string meta;
        if (fs_read(path.substr(0, path.rfind('.')) + ".meta", &meta))
            if (const size_t at = meta.find("power "); at != std::string::npos) *power = meta.substr(at + 6, meta.find('\n', at) - at - 6);
        return true;
    };
    std::vector<BenchRun> b, n;
    std::vector<std::string> bn, nn;
    std::string bpower, npower;
    if (!read_one(base_path, &b, &bn, &bpower)) return;
    BenchRun base = b.front(), now;
    std::string base_name = base_path.substr(base_path.rfind('/') + 1), now_name;
    if (base_path == now_path && b.size() >= 2) {  // (the sides of one file: the first against the last)
        now = b.back();
        now_name = base_name + " " + nn.emplace_back(bn.back());
        base_name += " " + bn.front();
        npower = bpower;
    } else {
        if (!read_one(now_path, &n, &nn, &npower)) return;
        now = n.back();
        now_name = now_path.substr(now_path.rfind('/') + 1);
    }
    const std::vector<BenchChange> changes = bench_compare(base, now);
    std::string csv = "benchmark,base,new,unit,change %,verdict,by\n";
    int faster = 0, slower = 0;
    // (the change's and the verdict's cells: faster in the added lines' colour, slower in the errors', the same muted)
    std::vector<std::array<u64, 3>> inks;
    for (u64 row = 0; row < changes.size(); ++row) {
        const BenchChange& c = changes[row];
        const bool both = !std::isnan(c.base) && !std::isnan(c.now);
        char change[32] = "";
        if (both) std::snprintf(change, sizeof change, "%+.1f", c.change * 100.0);
        const char* verdict = !both ? "" : c.verdict < 0 ? "faster" : c.verdict > 0 ? "slower" : "same";
        faster += c.verdict < 0, slower += c.verdict > 0;
        if (both) {
            const u64 ink = c.verdict < 0 ? kInkAdded : c.verdict > 0 ? kInkDiagnostic : kInkMuted;
            inks.push_back({row, 4, ink});
            inks.push_back({row, 5, ink});
        }
        csv += csv_field(c.name) + "," + num(c.base) + "," + num(c.now) + "," + c.unit + "," + change + "," + verdict + "," + csv_field(c.how) + "\n";
    }
    const std::string dir = cache_dir() + "/bench";
    std::string err;
    if (!fs_mkdirs(dir, &err)) return status_.notify(err, 1);
    const std::string out = dir + "/compare-" + std::to_string(++bench_compares_) + ".csv";
    if (!fs_write(out, csv, &err)) return status_.notify(err, 1);
    if (!docs_.open_file(out.c_str())) return;
    std::string title = "Bench: " + base_name + " \xE2\x86\x92 " + now_name + " (" + std::to_string(faster) + " faster, " + std::to_string(slower) + " slower)";
    if (!bpower.empty() && !npower.empty() && bpower != npower) title += " \xC2\xB7 power differs: " + bpower + " \xE2\x86\x92 " + npower;
    docs_.front_doc()->title = title;
    panels_.table_cell_inks(docs_.front_doc()->id, inks);
    status_.redraw();
}

}  // namespace blit
