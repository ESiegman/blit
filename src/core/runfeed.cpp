// The Recent Runs feed and the numbers kept at each commit (runfeed.hpp).
#include "runfeed.hpp"

#include <sys/stat.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <map>
#include <utility>

#include "blitstate.hpp"
#include "fsio.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "statedb.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

std::string trimmed(std::string s) { return std::string(str_trim(s)); }

// A path's folder ("" for one with no slash).
std::string folder_of(const std::string& p) { return std::string(path_dir(p)); }

// A ref's commit: the loose file in the worktree's git folder or the
// common one, else packed-refs' line for it.
std::string ref_commit(const std::string& gitdir, const std::string& common, const std::string& ref) {
    std::string text;
    for (const std::string& d : {gitdir, common})
        if (fs_read(d + "/" + ref, &text, 4096)) {
            text = trimmed(text);
            if (!text.empty() && !text.starts_with("ref:")) return text;
        }
    if (!fs_read(common + "/packed-refs", &text, 64u << 20)) return {};
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        const std::string_view line(text.data() + at, end - at);
        if (const size_t sp = line.find(' '); sp != std::string_view::npos && line[0] != '#' && line[0] != '^' && trimmed(std::string(line.substr(sp + 1))) == ref)
            return std::string(line.substr(0, sp));
        at = end + 1;
    }
    return {};
}

std::string number_text(double v, const std::string& unit) {
    char b[64];
    if (std::fabs(v - std::round(v)) < 1e-9 && std::fabs(v) < 1e15) std::snprintf(b, sizeof b, "%lld", static_cast<long long>(std::llround(v)));
    else std::snprintf(b, sizeof b, "%.4g", v);
    return unit.empty() ? std::string(b) : std::string(b) + " " + unit;
}

std::string short_commit(const std::string& c) { return c.substr(0, 10); }

std::string outcome_text(int status) { return status == 0 ? std::string("ok") : "failed (" + std::to_string(status) + ")"; }

}  // namespace

GitHead git_head_read(const std::string& dir) {
    GitHead h;
    std::string at = dir;
    bool found = false;
    for (int up = 0; !at.empty() && up < 64; ++up) {
        if (const int k = fs_kind(path_join(at, ".git")); k == 1 || k == 2) {
            found = true;
            break;
        }
        if (std::string host, there; at == "/" || (split_remote(at, &host, &there) && there.size() <= 1)) break;
        at = folder_of(at);
    }
    std::string gitdir, common, text;
    if (!found || !git_dirs(at, &gitdir, &common)) return h;
    if (!fs_read(gitdir + "/HEAD", &text, 4096)) return h;
    struct stat st{};
    if (::stat((gitdir + "/logs/HEAD").c_str(), &st) == 0 || ::stat((gitdir + "/HEAD").c_str(), &st) == 0) h.moved = static_cast<i64>(st.st_mtime);
    text = trimmed(text);
    if (text.starts_with("ref:")) {
        const std::string ref = trimmed(text.substr(4));
        if (ref.starts_with("refs/heads/")) h.branch = ref.substr(11);
        h.commit = ref_commit(gitdir, common, ref);
    } else {
        h.commit = text;
    }
    return h;
}

namespace {

// The words of a task's name, in lower case: "RunTests", "run-tests" and
// "Run tests" are each run, tests.
std::vector<std::string> name_words(std::string_view s) {
    auto up = [](char c) { return c >= 'A' && c <= 'Z'; };
    auto low = [](char c) { return c >= 'a' && c <= 'z'; };
    std::vector<std::string> out;
    bool on = false;
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (!up(c) && !low(c)) {
            on = false;
            continue;
        }
        if (!on || (up(c) && low(s[i - 1]))) out.emplace_back();
        out.back() += up(c) ? static_cast<char>(c - 'A' + 'a') : c;
        on = true;
    }
    return out;
}

bool one_of(std::string_view w, std::initializer_list<std::string_view> words) { return std::ranges::find(words, w) != words.end(); }
bool bench_word(std::string_view w) { return w.starts_with("bench") || (w.ends_with("bench") && w != "testbench" && w != "workbench"); }

// The commands of a command line, in lower case: each its words from the
// program on, its folder taken off (what only sets things up first, cd,
// VAR=value and env, passed over).
std::vector<std::vector<std::string>> line_commands(std::string_view line) {
    std::vector<std::vector<std::string>> out(1);
    bool env = false, skip = false;
    for (const ShWord& w : sh_line(line)) {
        if (w.op && w.text.find_first_of("<>") != std::string::npos) continue;
        if (w.op || w.first) {
            if (!out.back().empty()) out.emplace_back();
            env = skip = false;
            if (w.op) continue;
        }
        if (skip) continue;
        std::vector<std::string>& cmd = out.back();
        if (cmd.empty()) {
            if (const size_t eq = w.text.find('='); eq != std::string::npos && eq > 0 && w.text.find('/') > eq && !w.text.starts_with('-')) continue;
            if (env && (w.text.starts_with('-') || std::ranges::all_of(w.text, [](char c) { return c >= '0' && c <= '9'; }))) continue;  // (nice -n 10)
            if (one_of(w.text, {"cd", "export", "source", ".", "set", "pushd", "popd"})) {
                skip = true;
                continue;
            }
            const std::string program = str_lower(w.text.substr(w.text.rfind('/') + 1));
            if (one_of(program, {"env", "exec", "time", "nice", "sudo"})) {
                env = true;
                continue;
            }
            cmd.push_back(program);
        } else {
            cmd.push_back(str_lower(w.text));
        }
    }
    if (out.back().empty()) out.pop_back();
    return out;
}

}  // namespace

std::string feed_kind(std::string_view task_kind, std::string_view name, std::string_view cmd) {
    if (task_kind == "flash" || task_kind == "program") return "flash";
    if (task_kind == "simulation") return "sim";
    if (task_kind == "synthesis") return "build";
    const std::vector<std::string> n = name_words(name);
    const std::vector<std::vector<std::string>> cmds = line_commands(cmd);
    auto named = [&](std::initializer_list<std::string_view> words) { return std::ranges::any_of(n, [&](const std::string& w) { return one_of(w, words); }); };
    // Whether any command of the line is one of these programs, or has one of
    // these phrases as whole words in it.
    auto in = [&](std::initializer_list<std::string_view> words) { return std::ranges::any_of(cmds, [&](const std::vector<std::string>& c) { return one_of(c[0], words); }); };
    auto has = [&](std::initializer_list<std::string_view> phrases) {
        return std::ranges::any_of(cmds, [&](const std::vector<std::string>& c) {
            std::string all = " ";
            for (const std::string& w : c) all += w + " ";
            return std::ranges::any_of(phrases, [&](std::string_view p) { return all.find(" " + std::string(p) + " ") != std::string::npos; });
        });
    };
    const bool bench = std::ranges::any_of(cmds, [](const std::vector<std::string>& c) {
        return std::ranges::any_of(c, [](const std::string& w) { return std::ranges::any_of(name_words(w), bench_word); });
    });
    if (std::ranges::any_of(n, bench_word) || bench || in({"hyperfine"})) return "bench";
    if (named({"test", "tests", "testing", "unittest", "unittests", "selftest", "pytest", "ctest", "gtest", "doctest"}) || in({"ctest", "pytest", "tox", "nox"}) ||
        has({"cargo test", "go test", "npm test", "make test", "ninja test", "meson test", "-m pytest", "-m unittest"}))
        return "test";
    if (named({"flash", "reflash", "upload"}) || in({"st-flash", "esptool", "esptool.py", "openfpgaloader", "picotool", "dfu-util", "avrdude", "bossac", "teensy_loader_cli", "wlink", "wchisp", "mspdebug", "nrfjprog"}) ||
        has({"idf.py flash", "-t upload", "--target upload", "probe-rs download", "pyocd flash", "program_flash"}))
        return "flash";
    if (named({"sim", "sims", "simulate", "simulation"}) || in({"iverilog", "vvp", "verilator", "ghdl", "xsim", "vsim"})) return "sim";
    if (named({"build", "builds", "rebuild", "prebuild", "compile", "make", "cmake"}) ||
        in({"make", "gmake", "ninja", "cmake", "meson", "scons", "bazel", "gradle", "msbuild", "xcodebuild", "gcc", "g++", "cc", "c++", "clang", "clang++", "latexmk", "typst", "yosys", "nextpnr-ice40", "nextpnr-ecp5", "vivado"}) ||
        has({"cargo build", "go build", "npm run build", "idf.py build", "pio run"}))
        return "build";
    return "run";
}

std::string feed_summary(const FeedRun& r) {
    std::string s = r.stopped ? std::string("stopped") : r.status == 0 ? std::string("ok") : r.status > 0 ? "exit " + std::to_string(r.status) : "failed (" + std::to_string(r.status) + ")";
    if (r.errors || r.warnings) {
        s += " \xC2\xB7 ";
        if (r.errors) s += std::to_string(r.errors) + (r.errors == 1 ? " error" : " errors");
        if (r.errors && r.warnings) s += ", ";
        if (r.warnings) s += std::to_string(r.warnings) + (r.warnings == 1 ? " warning" : " warnings");
    }
    return s;
}

std::vector<FeedMetric> feed_run_metrics(const FeedRun& r) {
    std::vector<FeedMetric> m;
    if (r.stopped || r.name.empty()) return m;
    if (r.status == 0 && r.seconds > 0) m.push_back({r.kind + " time: " + r.name, r.seconds, "s"});
    if (r.kind == "build") {
        m.push_back({"warnings: " + r.name, static_cast<double>(r.warnings), ""});
        m.push_back({"errors: " + r.name, static_cast<double>(r.errors), ""});
    }
    return m;
}

bool feed_add(StateDb& db, FeedRun& r, std::string* why) {
    if (r.summary.empty()) r.summary = feed_summary(r);
    std::string log = r.log;
    if (log.size() > kFeedLogBytes) {  // (its end, from a line's start)
        log = log.substr(log.size() - kFeedLogBytes);
        if (const size_t nl = log.find('\n'); nl != std::string::npos && nl + 1 < log.size()) log = log.substr(nl + 1);
    }
    return db.transaction(
        [&] {
            if (!db.exec("INSERT INTO feed(kind, name, cmd, dir, commit_id, branch, started, ended, seconds, status, stopped, errors, warnings, summary, log) "
                         "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
                         {StateValue(r.kind), StateValue(r.name), StateValue(r.cmd), StateValue(r.dir), StateValue(r.commit), StateValue(r.branch), StateValue(r.started),
                          StateValue(r.ended), StateValue(r.seconds), StateValue(r.status), StateValue(r.stopped ? 1 : 0), StateValue(static_cast<i64>(r.errors)),
                          StateValue(static_cast<i64>(r.warnings)), StateValue(r.summary), StateValue(log)},
                         why))
                return false;
            r.id = db.last_id();
            return r.commit.empty() || feed_metrics_add(db, r.commit, r.branch, r.id, r.ended, feed_run_metrics(r), why);
        },
        why);
}

bool feed_metrics_add(StateDb& db, const std::string& commit, const std::string& branch, i64 run_id, i64 at, const std::vector<FeedMetric>& m, std::string* why) {
    if ((commit.empty() && !run_id) || m.empty()) return true;
    return db.transaction(
        [&] {
            for (const FeedMetric& x : m)
                if (std::isfinite(x.value) &&
                    !db.exec("INSERT INTO telemetry(commit_id, branch, run_id, at, metric, value, unit) VALUES (?, ?, ?, ?, ?, ?, ?)",
                             {StateValue(commit), StateValue(branch), StateValue(run_id), StateValue(at), StateValue(x.name), StateValue(x.value), StateValue(x.unit)}, why))
                    return false;
            return true;
        },
        why);
}

namespace {

constexpr const char* kRunColumns = "id, kind, name, cmd, dir, commit_id, branch, started, ended, seconds, status, stopped, errors, warnings, summary";

FeedRun run_of(const StateRow& row) {
    FeedRun r;
    r.id = row[0].integer();
    r.kind = row[1].text(), r.name = row[2].text(), r.cmd = row[3].text(), r.dir = row[4].text();
    r.commit = row[5].text(), r.branch = row[6].text();
    r.started = row[7].integer(), r.ended = row[8].integer();
    r.seconds = row[9].kind == StateValue::kReal ? row[9].r : static_cast<double>(row[9].integer());
    r.status = static_cast<int>(row[10].integer());
    r.stopped = row[11].integer() != 0;
    r.errors = static_cast<u32>(row[12].integer()), r.warnings = static_cast<u32>(row[13].integer());
    r.summary = row[14].text();
    if (row.size() > 15) r.log = row[15].text();
    return r;
}

}  // namespace

std::vector<FeedRun> feed_recent(StateDb& db, size_t most) {
    std::vector<FeedRun> out;
    (void)db.query(std::string("SELECT ") + kRunColumns + " FROM feed ORDER BY id DESC LIMIT ?", {StateValue(static_cast<i64>(most))}, [&](const StateRow& row) {
        out.push_back(run_of(row));
        return true;
    });
    return out;
}

std::optional<FeedRun> feed_get(StateDb& db, i64 id) {
    std::optional<FeedRun> out;
    (void)db.query(std::string("SELECT ") + kRunColumns + ", log FROM feed WHERE id = ?", {StateValue(id)}, [&](const StateRow& row) {
        out = run_of(row);
        return false;
    });
    return out;
}

std::optional<FeedRun> feed_last(StateDb& db, const std::string& kind, const std::string& name, i64 ended, i64 before) {
    std::optional<FeedRun> out;
    (void)db.query(std::string("SELECT ") + kRunColumns + ", log FROM feed WHERE kind = ?1 AND stopped = 0 AND (?2 = '' OR name = ?2) AND (?3 = 0 OR ended = ?3) AND (?4 = 0 OR id < ?4) ORDER BY id DESC LIMIT 1",
                   {StateValue(kind), StateValue(name), StateValue(ended), StateValue(before)}, [&](const StateRow& row) {
                       out = run_of(row);
                       return false;
                   });
    return out;
}

std::vector<FeedMetric> feed_sizes_of(StateDb& db, const FeedRun& r) {
    std::vector<FeedMetric> out;
    (void)db.query("SELECT metric, value, unit, MAX(id) FROM telemetry WHERE unit = 'B' AND (run_id = ?1 OR (run_id = 0 AND commit_id = ?2 AND at >= ?3 AND "
                   "at < COALESCE((SELECT MIN(ended) FROM feed WHERE id > ?1 AND kind = 'build'), 9223372036854775807))) GROUP BY metric ORDER BY MIN(id)",
                   {StateValue(r.id), StateValue(r.commit), StateValue(r.ended)}, [&](const StateRow& row) {
                       out.push_back({row[0].text(), row[1].kind == StateValue::kReal ? row[1].r : static_cast<double>(row[1].integer()), row[2].text()});
                       return true;
                   });
    return out;
}

std::vector<std::string> feed_commits(StateDb& db) {
    std::vector<std::string> out;
    (void)db.query(
        "SELECT c FROM (SELECT commit_id AS c, ended AS at, id AS n FROM feed UNION ALL SELECT commit_id, at, run_id FROM telemetry) "
        "WHERE c <> '' GROUP BY c ORDER BY MAX(at) DESC, MAX(n) DESC",
        {}, [&](const StateRow& row) {
            out.push_back(row[0].text());
            return true;
        });
    return out;
}

std::vector<FeedMetric> feed_metrics_of(StateDb& db, const std::string& commit) {
    std::vector<FeedMetric> out;
    (void)db.query("SELECT metric, value, unit FROM telemetry WHERE id IN (SELECT MAX(id) FROM telemetry WHERE commit_id = ? GROUP BY metric) ORDER BY metric", {StateValue(commit)},
                   [&](const StateRow& row) {
                       out.push_back({row[0].text(), row[1].kind == StateValue::kReal ? row[1].r : static_cast<double>(row[1].integer()), row[2].text()});
                       return true;
                   });
    return out;
}

std::vector<FeedRun> feed_runs_of(StateDb& db, const std::string& commit) {
    std::vector<FeedRun> out;
    (void)db.query(std::string("SELECT ") + kRunColumns + " FROM feed WHERE commit_id = ? ORDER BY id", {StateValue(commit)}, [&](const StateRow& row) {
        out.push_back(run_of(row));
        return true;
    });
    return out;
}

std::string feed_commit_before(const std::vector<std::string>& commits, const std::string& commit) {
    const auto it = std::ranges::find(commits, commit);
    if (it == commits.end()) return commits.empty() ? std::string() : commits.front();  // (nothing kept at it yet: the last one that has)
    return it + 1 == commits.end() ? std::string() : *(it + 1);
}

std::string feed_root(const std::string& dir, const std::string* folder) {
    return folder && !folder->empty() && (dir == *folder || dir.starts_with(*folder + "/")) ? *folder : dir;
}

void feed_keep_metrics(const std::string& root, const std::vector<FeedMetric>& m) {
    if (m.empty() || root.empty()) return;
    const GitHead h = git_head_read(root);
    if (h.commit.empty()) return;
    if (const std::shared_ptr<StateDb> db = project_runs_db(root)) {
        (void)feed_metrics_add(*db, h.commit, h.branch, 0, static_cast<i64>(std::time(nullptr)), m);
        db->trim();
    }
}

std::string feed_command_again(std::string cmd, const std::string& tmp, std::string* plugins) {
    const auto word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0; };
    // (/tmp/blit-Xb3k9Q/..., as private_tmp names them.)
    constexpr size_t kRandom = 6;
    if (tmp.size() > kRandom) {
        const std::string head = tmp.substr(0, tmp.size() - kRandom);
        for (size_t at = 0; (at = cmd.find(head, at)) != std::string::npos;) {
            const size_t end = at + tmp.size();
            const bool one = end < cmd.size() && cmd[end] == '/' && std::ranges::all_of(cmd.substr(at + head.size(), kRandom), word);
            if (one) cmd.replace(at, tmp.size(), tmp);
            at += one ? tmp.size() : head.size();
        }
    }
    constexpr std::string_view kPlugins = "/blit-pytest-";
    plugins->clear();
    if (const size_t at = cmd.find(kPlugins); at != std::string::npos) {
        size_t from = at, to = at + kPlugins.size();
        while (from && !std::string_view(" ='\":;").contains(cmd[from - 1])) --from;
        while (to < cmd.size() && std::isdigit(static_cast<unsigned char>(cmd[to]))) ++to;
        if (cmd[from] == '/' && to > at + kPlugins.size()) *plugins = cmd.substr(from, to - from);
    }
    return cmd;
}

FeedDigest feed_digest(const std::string& commit, const std::vector<FeedMetric>& now, const std::vector<FeedRun>& runs_now, const std::string& base,
                       const std::vector<FeedMetric>& before, const std::vector<FeedRun>& runs_before) {
    FeedDigest d;
    d.commit = commit, d.base = base;
    std::map<std::string, FeedDelta> by;
    for (const FeedMetric& m : before) {
        FeedDelta& x = by[m.name];
        x.name = m.name, x.unit = m.unit, x.before = m.value, x.had = true;
    }
    for (const FeedMetric& m : now) {
        FeedDelta& x = by[m.name];
        x.name = m.name, x.unit = m.unit, x.now = m.value, x.has = true;
    }
    for (auto& [name, x] : by) d.metrics.push_back(std::move(x));
    // (Each task's last run at either, those stopped left out.)
    std::vector<FeedStatusChange> tasks;
    auto take = [&](const std::vector<FeedRun>& runs, bool is_now) {
        for (const FeedRun& r : runs) {
            if (r.stopped) continue;
            auto it = std::ranges::find_if(tasks, [&](const FeedStatusChange& t) { return t.kind == r.kind && t.name == r.name; });
            if (it == tasks.end()) {
                tasks.push_back({r.kind, r.name, 0, 0, false, false});
                it = tasks.end() - 1;
            }
            (is_now ? it->now : it->before) = r.status;
            (is_now ? it->has : it->had) = true;
            ++(is_now ? d.runs_now : d.runs_before);
            if (r.status != 0) ++(is_now ? d.failed_now : d.failed_before);
        }
    };
    take(runs_before, false);
    take(runs_now, true);
    for (const FeedStatusChange& t : tasks)
        if (t.has != t.had || (t.before == 0) != (t.now == 0)) d.runs.push_back(t);
    return d;
}

std::string feed_digest_markdown(const FeedDigest& d) {
    const std::string now = d.commit.empty() ? std::string("the working tree") : "`" + short_commit(d.commit) + "`";
    const std::string was = d.base.empty() ? std::string() : "`" + short_commit(d.base) + "`";
    std::string md = "# What changed\n\n";
    if (d.base.empty()) {
        md += "Nothing was kept at a commit before " + now + ": only its own numbers are shown.\n\n";
    } else {
        md += now + " against " + was + ".\n\n";
    }
    auto runs_line = [](u32 n, u32 failed) { return std::to_string(n) + (n == 1 ? " run" : " runs") + (failed ? " (" + std::to_string(failed) + " failed)" : std::string()); };
    md += "- Runs at " + now + ": " + runs_line(d.runs_now, d.failed_now) + "\n";
    if (!d.base.empty()) md += "- Runs at " + was + ": " + runs_line(d.runs_before, d.failed_before) + "\n";
    std::vector<const FeedDelta*> changed;
    size_t same = 0;
    for (const FeedDelta& x : d.metrics) {
        if (x.had && x.has && x.before == x.now) ++same;
        else changed.push_back(&x);
    }
    md += "\n## Numbers\n\n";
    if (changed.empty()) {
        md += d.metrics.empty() ? "No numbers were measured at either commit (builds, sizes, FPGA results and benchmarks keep them as they end).\n"
                                : "None changed.\n";
    } else {
        md += "| | " + (d.base.empty() ? std::string("Before") : was) + " | " + now + " | Change |\n|---|---|---|---|\n";
        for (const FeedDelta* x : changed) {
            std::string change;
            if (x->had && x->has) {
                char b[48];
                if (x->before != 0) std::snprintf(b, sizeof b, "%+.1f%%", (x->now - x->before) / std::fabs(x->before) * 100.0);
                else std::snprintf(b, sizeof b, "%+.4g", x->now - x->before);
                change = b;
            } else {
                change = x->has ? "new" : "gone";
            }
            md += "| " + x->name + " | " + (x->had ? number_text(x->before, x->unit) : std::string("-")) + " | " + (x->has ? number_text(x->now, x->unit) : std::string("-")) + " | " + change + " |\n";
        }
    }
    if (same) md += "\n" + std::to_string(same) + (same == 1 ? " number is" : " numbers are") + " the same at both.\n";
    md += "\n## Runs\n\n";
    if (d.runs.empty()) {
        md += "No task's outcome changed.\n";
    } else {
        md += "| Task | Before | Now |\n|---|---|---|\n";
        for (const FeedStatusChange& t : d.runs)
            md += "| " + t.kind + ": " + t.name + " | " + (t.had ? outcome_text(t.before) : std::string("not run")) + " | " + (t.has ? outcome_text(t.now) : std::string("not run")) + " |\n";
    }
    return md;
}

}  // namespace blit
