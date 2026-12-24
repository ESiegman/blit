#include "matlabparallel.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <initializer_list>
#include <utility>

#include "json.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr double kWorking = 0.15;  // (a processor's share: an idle worker still looks for work now and then)

size_t columns(std::string_view s) { return static_cast<size_t>(std::ranges::count_if(s, [](char c) { return (static_cast<u8>(c) & 0xC0) != 0x80; })); }
std::string padded(std::string s, size_t n) {
    if (const size_t w = columns(s); w < n) s.append(n - w, ' ');
    return s;
}
std::string first_line(std::string_view s) {
    s = str_trim(s);
    return std::string(str_trim(s.substr(0, s.find('\n'))));
}

// An error's first line; of code that could not be read, the one after its
// place ("File: ... Line: 4 Column: 9"), which is shown apart.
std::string reason_of(std::string_view error) {
    const std::string l = first_line(error);
    if (l.find("File: ") == std::string::npos || l.find(" Line: ") == std::string::npos) return l;
    const size_t nl = str_trim(error).find('\n');
    return nl == std::string_view::npos ? l : first_line(str_trim(error).substr(nl));
}

// MATLAB's jsonencode writes a list of one as the one itself in places.
template <class F>
void each_of(json::Value v, F&& f) {
    if (v.is_array()) {
        for (const json::Value x : v) f(x);
    } else if (v.is_object() || v.is_string()) {
        f(v);
    }
}
std::string text_of(json::Value v) { return std::string(v.str()); }
int count_of(json::Value v) { return static_cast<int>(v.integer()); }

MlTask task_of(json::Value v) {
    MlTask t;
    t.id = v["id"].integer();
    t.error = text_of(v["error"]);
    t.host = text_of(v["host"]);
    each_of(v["stack"], [&](json::Value f) { t.stack.push_back({text_of(f["name"]), text_of(f["file"]), count_of(f["line"])}); });
    return t;
}

MlJob job_of(json::Value v) {
    MlJob j;
    j.id = v["id"].integer();
    j.name = text_of(v["name"]), j.type = text_of(v["type"]), j.state = text_of(v["state"]), j.user = text_of(v["user"]);
    j.submitted = v["submitted"].integer(), j.started = v["started"].integer(), j.finished = v["finished"].integer();
    j.tasks = count_of(v["tasks"]), j.done = count_of(v["done"]), j.running = count_of(v["running"]), j.failed = count_of(v["failed"]);
    each_of(v["failures"], [&](json::Value t) { j.failures.push_back(task_of(t)); });
    return j;
}

MlPool pool_of(json::Value v) {
    MlPool p;
    if (!v.is_object()) return p;
    p.there = true;
    p.profile = text_of(v["profile"]);
    p.workers = count_of(v["workers"]);
    if (v["busy"].type() == json::Type::Bool) p.busy = v["busy"].boolean();
    p.idle_minutes = static_cast<int>(v["idle"].number());
    p.threads = v["threads"].boolean(), p.here = v["here"].boolean();
    p.waiting = count_of(v["waiting"]);
    each_of(v["list"], [&](json::Value w) {
        MlWorker x;
        x.host = text_of(w["host"]);
        x.pid = w["pid"].integer();
        p.list.push_back(std::move(x));
    });
    each_of(v["calls"], [&](json::Value c) { p.calls.push_back({text_of(c["function"]), c["state"].str() == "running", c["started"].integer()}); });
    return p;
}

std::string clock_of(i64 at, i64 now) {
    if (at <= 0) return "-";
    std::tm t{}, today{};
    const std::time_t a = at, n = now;
    localtime_r(&a, &t), localtime_r(&n, &today);
    char b[40];
    std::strftime(b, sizeof b, t.tm_yday == today.tm_yday && t.tm_year == today.tm_year ? "%H:%M" : t.tm_year == today.tm_year ? "%b %e, %H:%M" : "%Y-%m-%d", &t);
    return b;
}

std::string took_of(i64 from, i64 to) {
    if (from <= 0 || to < from) return "-";
    const i64 s = to - from;
    char b[48];
    if (s >= 3600) std::snprintf(b, sizeof b, "%lld:%02lld:%02lld", static_cast<long long>(s / 3600), static_cast<long long>(s / 60 % 60), static_cast<long long>(s % 60));
    else std::snprintf(b, sizeof b, "%lld:%02lld", static_cast<long long>(s / 60), static_cast<long long>(s % 60));
    return b;
}

std::string plural(int n, const char* what) { return std::to_string(n) + " " + what + (n == 1 ? "" : "s"); }

// A process's time as ps has it: [[DD-]HH:]MM:SS[.CC].
double ps_seconds(std::string_view s) {
    double days = 0;
    if (const size_t dash = s.find('-'); dash != std::string_view::npos) {
        days = std::atof(std::string(s.substr(0, dash)).c_str());
        s.remove_prefix(dash + 1);
    }
    double t = 0;
    for (const std::string_view part : str_split(s, ':')) t = t * 60 + std::atof(std::string(part).c_str());
    return days * 86400 + t;
}

std::vector<std::string_view> words_of(std::string_view l) {
    std::vector<std::string_view> w;
    for (const std::string_view x : str_split(l, ' '))
        if (!x.empty()) w.push_back(x);
    return w;
}

i64 whole(std::string_view s) { return std::atoll(std::string(s).c_str()); }

std::string slashed(std::string_view path) {
    std::string s(path);
    if (s.find('/') == std::string::npos) std::ranges::replace(s, '\\', '/');  // (a Windows worker's)
    return s;
}

}  // namespace

const MlJob* MlParallel::job(i64 id) const {
    const auto it = std::ranges::find(jobs, id, &MlJob::id);
    return it == jobs.end() ? nullptr : &*it;
}

bool matlab_parallel_read(const std::string& text, const MlParallel& before, MlParallel* out) {
    json::Doc doc;
    if (!doc.parse(text) || !doc.root().is_object()) return false;
    const json::Value r = doc.root();
    MlParallel p;
    p.heard = true;
    p.missing = text_of(r["missing"]);
    p.unlicensed = r["unlicensed"].boolean();
    each_of(r["profiles"], [&](json::Value v) { p.profiles.push_back(text_of(v)); });
    p.standard = text_of(r["standard"]), p.profile = text_of(r["profile"]);
    p.local = r["local"].boolean(), p.takes_jobs = r["takes_jobs"].boolean(true);
    p.root = text_of(r["root"]);
    p.pool = pool_of(r["pool"]);
    p.older = count_of(r["older"]);
    p.error = text_of(r["error"]);
    each_of(r["jobs"], [&](json::Value v) {
        if (!v["known"].boolean()) return p.jobs.push_back(job_of(v));
        if (const MlJob* had = before.profile == p.profile ? before.job(v["id"].integer()) : nullptr) p.jobs.push_back(*had);
    });
    std::ranges::stable_sort(p.jobs, std::ranges::greater{}, &MlJob::id);
    *out = std::move(p);
    return true;
}

std::string matlab_parallel_known(const MlParallel& p) {
    std::string s;
    for (const MlJob& j : p.jobs)
        if (j.over()) s += (s.empty() ? "" : ",") + std::to_string(j.id);
    return s;
}

std::vector<MlJob> matlab_jobs_ended(const MlParallel& before, const MlParallel& now) {
    std::vector<MlJob> out;
    if (before.profile != now.profile) return out;
    for (const MlJob& j : now.jobs)
        if (const MlJob* had = before.job(j.id); had && !had->over() && j.over()) out.push_back(j);
    return out;
}

// ---------------------------------------------------------------- the workers' processes

std::string worker_use_script(const std::vector<MlWorker>& workers) {
    std::string list, commas;
    for (const MlWorker& w : workers) {
        if (w.pid <= 0) continue;
        list += " " + std::to_string(w.pid);
        commas += (commas.empty() ? "" : ",") + std::to_string(w.pid);
    }
    if (list.empty()) return {};
    return "if [ -r /proc/self/stat ]; then echo \"units $(getconf CLK_TCK) $(getconf PAGESIZE)\"; for p in" + list +
           "; do cat /proc/$p/stat 2>/dev/null; done; else ps -o pid=,time=,rss= -p " + commas + "; fi; true";
}

std::map<i64, MlUsed> worker_use_read(std::string_view out) {
    std::map<i64, MlUsed> all;
    double ticks = 0, page = 0;
    for (const std::string_view l : str_split(out, '\n')) {
        // "PID (NAME) STATE ...": the name may have spaces and brackets of its own.
        const size_t close = l.rfind(')');
        std::vector<std::string_view> w = words_of(close == std::string_view::npos || ticks <= 0 ? l : l.substr(close + 1));
        if (w.size() == 3 && w[0] == "units") {
            ticks = static_cast<double>(whole(w[1])), page = static_cast<double>(whole(w[2]));
        } else if (ticks > 0) {
            if (close == std::string_view::npos || w.size() < 22) continue;  // (proc(5): utime, stime and rss are its fields 14, 15 and 24, STATE its 3rd)
            all[whole(l)] = {static_cast<double>(whole(w[11]) + whole(w[12])) / ticks, static_cast<i64>(static_cast<double>(whole(w[21])) * page / 1024)};
        } else if (w.size() == 3 && whole(w[0]) > 0) {
            all[whole(w[0])] = {ps_seconds(w[1]), whole(w[2])};
        }
    }
    return all;
}

void worker_use_take(std::vector<MlWorker>* workers, const std::map<i64, MlUsed>& before, const std::map<i64, MlUsed>& now, double seconds) {
    for (MlWorker& w : *workers) {
        const auto n = now.find(w.pid), b = before.find(w.pid);
        w.rss_kb = n == now.end() ? -1 : n->second.rss_kb;
        w.cpu = n == now.end() || b == before.end() || seconds <= 0 ? -1 : std::max(0.0, (n->second.cpu_s - b->second.cpu_s) / seconds);
    }
}

// ---------------------------------------------------------------- the page

MlJobsPage matlab_jobs_page(const MlParallel& p, const std::string& running, bool asked, i64 now) {
    MlJobsPage g;
    using Row = MlJobsPage::Row;
    const auto line = [&g](Row row, std::initializer_list<std::pair<std::string_view, u8>> runs) {
        for (const auto& [t, st] : runs) {
            if (t.empty()) continue;
            g.off.push_back(static_cast<u32>(g.text.size()));
            g.style.push_back(st);
            g.text += t;
        }
        g.text += '\n';
        g.rows.push_back(row);
    };
    line({}, {{"Enter: a failed task's line, a job's actions   c: output   o: results   x: cancel   d: delete", 4}});
    line({}, {{"b: send a file   s: start or stop the pool   p: another profile   r: look again", 4}});
    line({}, {});
    if (!running.empty()) line({}, {{"MATLAB is running " + running + (p.heard ? ": what is below is from before it" : ": it answers once that is done"), 4}});
    else if (!p.heard && asked) line({}, {{"Asking MATLAB\xE2\x80\xA6", 4}});
    if (!p.heard) return g;
    if (!p.missing.empty()) {
        line({}, {{p.unlicensed ? "This MATLAB's license has no " + p.missing + ", which pools and batch jobs take" : "Pools and batch jobs take " + p.missing + ", which this MATLAB does not have", 2}});
        if (!p.unlicensed) line({}, {{"\"Install a MATLAB toolbox\xE2\x80\xA6\" (\\ m I) adds it", 4}});
        return g;
    }

    // The pool, and a row for each of its workers.
    const MlPool& pool = p.pool;
    Row on;
    on.kind = Row::kPool;
    if (!pool.there) {
        line(on, {{"Pool", 3}, {"   none running", 4}});
    } else {
        std::string more = "   " + pool.profile + (pool.profile.empty() ? "" : ", ") + plural(pool.workers, pool.threads ? "thread of MATLAB's" : "worker");
        if (pool.threads && pool.workers != 1) more = "   " + pool.profile + (pool.profile.empty() ? "" : ", ") + std::to_string(pool.workers) + " threads of MATLAB's";
        // (What the workers use is newer than what MATLAB said: it answers nothing while its own parfor runs.)
        const bool at_work = std::ranges::any_of(pool.list, [](const MlWorker& w) { return w.cpu >= kWorking; });
        if (pool.busy >= 0 || at_work) more += pool.busy > 0 || at_work ? ", working" : ", idle";
        if (pool.idle_minutes > 0) more += ", stops after " + plural(pool.idle_minutes, "minute") + " without work";
        line(on, {{"Pool", 3}, {more, 0}});
        const bool called = std::ranges::any_of(pool.calls, &MlPoolCall::running);
        size_t hw = 0;
        for (const MlWorker& w : pool.list) hw = std::max(hw, columns(w.host));
        for (size_t i = 0; i < pool.list.size(); ++i) {
            const MlWorker& w = pool.list[i];
            std::string doing, load;
            if (w.cpu >= 0) {
                doing = w.cpu < kWorking ? "idle" : !running.empty() ? "working on " + running : called ? "working on a call below" : "working";
                char b[64];
                std::snprintf(b, sizeof b, "%4.0f%%  %5lld MB  ", w.cpu * 100, static_cast<long long>(w.rss_kb / 1024));
                load = b;
            } else if (pool.busy >= 0) {  // (another machine's, or not measured yet: only what the pool says)
                doing = pool.busy ? "its pool is working" : "idle";
            }
            line(on, {{"  " + padded(std::to_string(i + 1), 4) + padded(w.host, hw) + (w.pid > 0 ? "  " + padded(std::to_string(w.pid), 8) : std::string("  ")), 0}, {load, 4}, {doing, static_cast<u8>(doing == "idle" ? 4 : 0)}});
        }
        for (const MlPoolCall& c : pool.calls)
            line(on, {{"  parfeval  ", 4}, {c.function, 0}, {c.running ? "  running for " + took_of(c.started, now) : "  waiting for a worker", 4}});
        if (const int more_waiting = pool.waiting - static_cast<int>(std::ranges::count_if(pool.calls, [](const MlPoolCall& c) { return !c.running; })); more_waiting > 0)
            line(on, {{"  and " + std::to_string(more_waiting) + " more waiting", 4}});
    }

    line({}, {});
    line({}, {{"Batch jobs", 3}, {"   " + p.profile + (p.profile == p.standard ? ", MATLAB's default profile" : "") + (p.local ? ", on MATLAB's own machine (they end with MATLAB)" : ""), 4}});
    if (!p.error.empty()) return line({}, {{"  " + first_line(p.error), 2}}), g;
    if (!p.takes_jobs) return line({}, {{"  This profile takes no batch jobs: p chooses another", 4}}), g;
    if (p.jobs.empty()) return line({}, {{"  None: b sends the file in front", 4}}), g;
    struct Cells {
        std::string c[6];
    };
    std::vector<Cells> cells;
    size_t w[6] = {};
    for (const MlJob& j : p.jobs) {
        Cells x;
        x.c[0] = std::to_string(j.id);
        x.c[1] = j.name;
        x.c[2] = j.over() && j.went_wrong() ? "failed" : j.state;
        x.c[3] = j.tasks == 1 ? "" : std::to_string(j.done) + " of " + plural(j.tasks, "task") + " done" + (j.failed ? ", " + std::to_string(j.failed) + " failed" : "") + (j.running ? ", " + std::to_string(j.running) + " running" : "");
        x.c[4] = clock_of(j.started ? j.started : j.submitted, now);
        x.c[5] = took_of(j.started, j.over() ? j.finished : now);
        for (size_t k = 0; k < 6; ++k) w[k] = std::max(w[k], std::min<size_t>(columns(x.c[k]), 48));
        cells.push_back(std::move(x));
    }
    for (size_t i = 0; i < p.jobs.size(); ++i) {
        const MlJob& j = p.jobs[i];
        const Cells& x = cells[i];
        Row r;
        r.kind = Row::kJob, r.job = j.id;
        line(r, {{"  " + padded(x.c[0], w[0]) + "  " + padded(x.c[1], w[1]) + "  ", 0},
                 {padded(x.c[2], w[2]) + "  ", static_cast<u8>(j.over() && j.went_wrong() ? 2 : j.state == "running" ? 3 : 4)},
                 {(w[3] ? padded(x.c[3], w[3]) + "  " : std::string()) + padded(x.c[4], w[4]) + "  " + x.c[5], 4}});
        for (const MlTask& t : j.failures) {
            r.kind = Row::kTask, r.task = t.id;
            const std::vector<MlFrame> at = matlab_task_places(t, p.root);
            const std::string where = at.empty() ? std::string() : std::string(path_base(at[0].file)) + ":" + std::to_string(at[0].line) + "  ";
            line(r, {{"      task " + std::to_string(t.id) + "  ", 4}, {where, 0}, {reason_of(t.error), 2}});
        }
        if (const int more = j.failed - static_cast<int>(j.failures.size()); more > 0) {
            r.kind = Row::kJob, r.task = 0;
            line(r, {{"      and " + std::to_string(more) + " more failed", 4}});
        }
    }
    if (p.older > 0) line({}, {{"  and " + std::to_string(p.older) + " older", 4}});
    return g;
}

// ---------------------------------------------------------------- where an error is

std::vector<MlFrame> matlab_task_places(const MlTask& t, std::string_view root) {
    std::vector<MlFrame> out;
    // "File: /p/solve.m Line: 3 Column: 5": what could not be read as code has run nothing, and its stack is the caller's.
    if (const size_t f = t.error.find("File: "); f != std::string::npos) {
        const size_t l = t.error.find(" Line: ", f);
        if (l != std::string::npos)
            if (const int n = std::atoi(t.error.c_str() + l + 7); n > 0) out.push_back({"", slashed(std::string_view(t.error).substr(f + 6, l - f - 6)), n});
    }
    for (const MlFrame& s : t.stack) {
        MlFrame f = s;
        f.file = slashed(f.file);
        const auto its = [&](std::string_view folder) { return f.file.find(folder) != std::string::npos; };
        if (f.file.empty() || f.line <= 0) continue;
        if (!root.empty() && f.file.starts_with(std::string(root) + "/")) continue;
        if (its("/toolbox/matlab/") || its("/toolbox/parallel/") || its("/toolbox/shared/")) continue;  // (a cluster's MATLAB is in a folder of its own)
        out.push_back(std::move(f));
    }
    return out;
}

std::string matlab_place_pick(std::string_view file, const std::vector<std::string>& found) {
    const std::string whole_path = slashed(file);
    const std::vector<std::string_view> a = str_split(whole_path, '/');
    std::string best;
    size_t most = 0;
    for (const std::string& f : found) {
        const std::vector<std::string_view> b = str_split(f, '/');
        size_t n = 0;
        while (n < a.size() && n < b.size() && a[a.size() - 1 - n] == b[b.size() - 1 - n]) ++n;
        if (n > most || (n == most && n && f.size() < best.size())) most = n, best = f;
    }
    return best;
}

// ---------------------------------------------------------------- a file to send

MlRunFile matlab_file_read(std::string_view path, std::string_view source) {
    MlRunFile m;
    std::string_view dir = path_dir(path);
    m.name = std::string(path_base(path));
    if (const size_t dot = m.name.rfind('.'); dot != std::string::npos) m.name.resize(dot);
    while (path_base(dir).starts_with('+')) {
        m.name = std::string(path_base(dir).substr(1)) + "." + m.name;
        dir = path_dir(dir);
    }
    m.folder = std::string(dir);
    // The first line of code says what the file is.
    int block = 0;
    std::string code;
    for (const std::string_view raw : str_split(source, '\n')) {
        std::string_view l = str_trim(raw);
        if (l == "%{") ++block;
        if (block) {
            if (l == "%}") --block;
            continue;
        }
        if (l.empty() || l.starts_with('%')) continue;
        const size_t on = l.find("...");
        code += std::string(l.substr(0, on)) + " ";
        if (on == std::string_view::npos) break;
    }
    std::string_view c = code;
    const std::string_view word = c.substr(0, c.find_first_of(" \t("));
    if (word == "classdef") m.kind = MlRunFile::kClass;
    if (word != "function") return m;
    m.kind = MlRunFile::kFunction;
    c = c.substr(0, c.find('%'));
    c.remove_prefix(8);
    const size_t eq = c.find('='), open = c.find('(');
    if (eq == std::string_view::npos || (open != std::string_view::npos && open < eq)) return m;  // (function f(x): none)
    std::string gives(c.substr(0, eq));
    for (char& x : gives)
        if (x == '[' || x == ']' || x == ',') x = ' ';
    for (const std::string_view v : words_of(gives)) m.outputs += v != "varargout";
    return m;
}

}  // namespace blit
