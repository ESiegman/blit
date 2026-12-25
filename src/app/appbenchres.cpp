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
#include <optional>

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

constexpr u64 kMostRead = 256u << 20;  // (of a results file)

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
    // (Two kept in one second, as a task that writes two files keeps them:
    // the second is NAME_02, which sorts as the newer of the two.)
    static std::mutex naming;
    std::lock_guard l(naming);
    const std::string base = std::string(when) + (at.commit.empty() ? "" : "-" + at.commit + (at.dirty ? "+dirty" : ""));
    auto taken = [&dir](const std::string& n) { return std::ranges::any_of(std::array{".json", ".jsonl", ".meta"}, [&](const char* e) { return fs_kind(dir + "/" + n + e) != 0; }); };
    *name = base;
    for (int n = 2; taken(*name); ++n) *name = base + (n < 10 ? "_0" : "_") + std::to_string(n);
    if (!fs_write(dir + "/" + *name + ext, text, &why)) return *err = "Could not write " + dir + "/" + *name + ext + ": " + why, false;
    // (a note beside the results, which are kept: without it they show no commit)
    (void)fs_write(dir + "/" + *name + ".meta", "from " + from + "\ncommit " + (at.commit.empty() ? "none" : at.commit) + (at.dirty ? " dirty" : "") + "\npower " + at.power + "\n" + note, &why);
    return true;
}

// "Keep the benchmark results…": a results file (the one in front, else one
// asked for) copied into the project's bench/, with the commit, whether the tree was
// dirty, the file it came from and the power state now beside it.
void VariantFeature::bench_keep() {
    const std::string path = docs_.front_doc() ? full_path(docs_.front_doc()->ed.path) : std::string();
    if (path.ends_with(".json") || path.ends_with(".jsonl")) return bench_keep_all({{path, {}, false}}, {}, {});
    status_.ask("Benchmark results (a file)", {}, [this](const std::string& typed) {
        if (typed.empty()) return;
        const std::string* root = workspace_.open_folder();
        const std::string full = typed[0] == '/' || !root ? typed : *root + "/" + typed;
        if (fs_kind(full) != 1) return status_.notify("No such file: " + full, 1);
        bench_keep_all({{full, {}, false}}, {}, {});
    });
}

// Results kept, and said, on a worker: files of hundreds of megabytes are
// read, and git is asked for the commit. With `none`, what is not a run's
// results is passed over without a word, and `none` called when nothing was.
void VariantFeature::bench_keep_all(std::vector<BenchFrom> from, const std::string& note, std::function<void()> none) {
    const std::string* open = workspace_.open_folder();
    tasks_.job([this, from = std::move(from), note, none = std::move(none), root = open ? *open : std::string(), dir = open ? *open : workspace_.default_workdir()](std::stop_token stop) -> std::function<void()> {
        std::vector<std::pair<std::string, int>> said;
        std::optional<BenchAt> at;  // (asked once: every file is of this moment)
        bool kept = false;
        for (const BenchFrom& f : from) {
            if (stop.stop_requested()) break;
            std::string read, why;
            if (f.text.empty() && !fs_read(f.name, &read, kMostRead)) {
                if (!none) said.emplace_back("Could not read " + f.name, 1);
                continue;
            }
            const std::string& text = f.text.empty() ? read : f.text;
            std::vector<BenchRun> runs;
            std::vector<std::string> names;
            if (!bench_read(text, &runs, &names, &why)) {
                if (!none) said.emplace_back(f.name + ": " + why, 1);
                continue;
            }
            kept = true;
            if (!at) at = root.empty() ? BenchAt{"", bench_power()} : bench_at(root);
            std::string name, err;
            if (!bench_store(dir, f.name, text, f.lines || f.name.ends_with(".jsonl") ? ".jsonl" : ".json", *at, note, &name, &err)) {
                said.emplace_back(err, 1);
                continue;
            }
            said.emplace_back("Kept as " + name + " (" + runs.front().tool + ", " + std::to_string(runs.front().rows.size()) + " benchmarks; " + at->power + ")" + bench_failed_words(runs.back()), runs.back().failed.empty() ? 0 : 1);
            // (Its numbers kept at the commit too, for "What changed": the last run's.)
            if (root.empty() || is_remote(root)) continue;
            std::vector<FeedMetric> m;
            for (const BenchRow& row : runs.back().rows) m.push_back({"bench: " + row.name, row.value, row.unit});
            feed_keep_metrics(root, m);
        }
        return [this, said, none = kept ? std::function<void()>() : none] {
            for (const auto& [text, level] : said) status_.notify(text, level);
            if (none) none();
        };
    });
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
    std::string variants;
    for (const std::string& word : words)
        if (!word.empty() && word[0] != '-')
            if (const std::string v = variants_active(word[0] == '/' ? word : dir + "/" + word); !v.empty()) variants += (variants.empty() ? "" : "; ") + v;
    const std::string note = variants.empty() ? std::string() : "variants " + variants + "\n";
    std::vector<BenchFrom> files;
    for (size_t i = 0; i < words.size(); ++i)
        for (const std::string_view flag : {"--benchmark_out", "--export-json", "--benchmark-json"}) {
            std::string file;
            if (words[i] == flag && i + 1 < words.size()) file = words[i + 1];
            else if (words[i].starts_with(std::string(flag) + "=")) file = words[i].substr(flag.size() + 1);
            if (file.empty() || file == "-") continue;
            if (file[0] != '/') file = dir + "/" + file;
            struct stat st{};
            if (::stat(file.c_str(), &st) != 0 || st.st_mtime + 1 < started) continue;  // (not written by this run)
            files.push_back({file, {}, false});
        }
    if (files.empty()) return bench_keep_output(term, name, note);
    bench_keep_all(std::move(files), note, [this, term, name, note] { bench_keep_output(term, name, note); });
}

// The results in a task's output, where that is a run's JSON.
void VariantFeature::bench_keep_output(u64 term, const std::string& name, const std::string& note) {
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
    bench_keep_all({{"the output of " + name, text, text.find("}\n{") != std::string::npos}}, note, [] {});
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
    pick("The base", rows, [this, pick, rows](const std::string& path) {
        tasks_.job([this, pick, rows, path](std::stop_token) -> std::function<void()> {
            return [this, pick, rows, base = bench_file(path)] {
                if (!base->why.empty()) return status_.notify(base->why, 1);
                // (a file of blit's bench tool with its two sides: those, compared)
                if (base->runs.size() >= 2) return bench_compare_files(base, {});
                pick("Compared with", rows, [this, base](const std::string& now) { bench_compare_files(base, now); });
            };
        });
    });
}

// A results file read: its runs, and the power state noted beside it; `why`
// when it could not be. (On a worker.)
std::shared_ptr<const VariantFeature::BenchFile> VariantFeature::bench_file(const std::string& path) {
    auto f = std::make_shared<BenchFile>();
    f->name = path.substr(path.rfind('/') + 1);
    std::string text, why, meta;
    if (!fs_read(path, &text, kMostRead)) f->why = "Could not read " + path;
    else if (!bench_read(text, &f->runs, &f->names, &why)) f->why = path + ": " + why;
    else if (fs_read(path.substr(0, path.rfind('.')) + ".meta", &meta))
        if (const size_t at = meta.find("power "); at != std::string::npos) f->power = meta.substr(at + 6, meta.find('\n', at) - at - 6);
    return f;
}

// Two runs' comparison, as a table in a tab of its own: a file's against
// another's, or (no other) the sides of one, the first against the last.
void VariantFeature::bench_compare_files(const std::shared_ptr<const BenchFile>& b, const std::string& now_path) {
    tasks_.job([this, b, now_path, nth = ++bench_compares_](std::stop_token) -> std::function<void()> {
        const std::shared_ptr<const BenchFile> n = now_path.empty() ? b : bench_file(now_path);
        if (!n->why.empty()) return [this, n] { status_.notify(n->why, 1); };
        return bench_compared(*b, *n, nth);
    });
}

// (On a worker: the table written, and what shows it.)
std::function<void()> VariantFeature::bench_compared(const BenchFile& b, const BenchFile& n, u32 nth) {
    const bool sides = &b == &n;
    const BenchRun &base = b.runs.front(), &now = n.runs.back();
    const std::string base_name = b.name + (sides ? " " + b.names.front() : ""), now_name = n.name + (sides ? " " + n.names.back() : "");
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
    const std::string dir = cache_dir() + "/bench", out = dir + "/compare-" + std::to_string(nth) + ".csv";
    std::string err;
    if (!fs_mkdirs(dir, &err) || !fs_write(out, csv, &err)) return [this, err] { status_.notify(err, 1); };
    std::string title = "Bench: " + base_name + " \xE2\x86\x92 " + now_name + " (" + std::to_string(faster) + " faster, " + std::to_string(slower) + " slower)";
    if (!b.power.empty() && !n.power.empty() && b.power != n.power) title += " \xC2\xB7 power differs: " + b.power + " \xE2\x86\x92 " + n.power;
    return [this, out, title, inks = std::move(inks)] {
        if (!docs_.open_file(out)) return;
        docs_.front_doc()->title = title;
        panels_.table_cell_inks(docs_.front_doc()->id, inks);
        status_.redraw();
    };
}

}  // namespace blit
