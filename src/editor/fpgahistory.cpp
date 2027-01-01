// FPGA builds by commit (fpgahistory.hpp).
#include "fpgahistory.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <map>
#include <set>
#include <unordered_map>

#include "fpgaresults.hpp"
#include "json.hpp"
#include "statedb.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

const double kNoValue = std::nan("");

// A metric by its name, as fpga_run_numbers names them.
TrendMetric metric_of(const FeedMetric& m) {
    TrendMetric t{m.name, m.unit, true, false, UseKind::kLut};
    for (size_t k = 0; k < kUseKinds; ++k)
        if (use_kind_name(static_cast<UseKind>(k)) == m.name) t.resource = true, t.kind = static_cast<UseKind>(k);
    if (m.unit == "ns" || m.unit == "MHz") t.more_is_worse = false;
    return t;
}

// Where a metric goes among them: resources, slacks, clocks, power.
int place_of(const TrendMetric& m) { return m.resource ? static_cast<int>(m.kind) : m.name == "WNS" ? 10 : m.name == "WHS" ? 11 : m.unit == "MHz" ? 12 : 13; }

std::string number(double v, int places) {
    char b[48];
    std::snprintf(b, sizeof b, "%.*f", places, v);
    return b;
}

// (An FPGA's power is told to the milliwatt; a small design's cells take less in all.)
int places_of(const TrendMetric& m, double v) { return m.unit == "W" && std::fabs(v) < 0.01 ? 6 : 3; }

// With its sign, always.
std::string signed_number(double v, int places) {
    char b[48];
    std::snprintf(b, sizeof b, "%+.*f", places, v);
    std::string s = b;
    if (s.starts_with('-')) s.replace(0, 1, "\xE2\x88\x92");
    return s;
}

std::string short_hash(const std::string& c) { return c.substr(0, 8); }

size_t width(std::string_view s) {
    return static_cast<size_t>(std::ranges::count_if(s, [](char c) { return (static_cast<u8>(c) & 0xC0) != 0x80; }));
}

std::string cut(std::string s, size_t most) {
    if (width(s) <= most) return s;
    while (width(s) >= most)
        do s.pop_back();
        while (!s.empty() && (static_cast<u8>(s.back()) & 0xC0) == 0x80);
    return s + "\xE2\x80\xA6";
}

std::string day(i64 at) {
    const std::time_t t = at;
    std::tm tm{};
    ::localtime_r(&t, &tm);
    char b[32];
    std::strftime(b, sizeof b, "%Y-%m-%d", &tm);
    return b;
}

}  // namespace

std::vector<FeedMetric> fpga_run_numbers(const FpgaResults& r, const ModuleUse& modules) {
    std::vector<FeedMetric> out;
    for (size_t k = 0; k < kUseKinds; ++k) {
        const std::string name(use_kind_name(static_cast<UseKind>(k)));
        double sum = 0;
        bool said = false;
        for (const FpgaUse& u : r.use)
            if (u.kind == name) sum += u.used, said = true;
        if (!said && !modules.empty() && modules.has[k]) sum = modules.nodes[0].all[k], said = true;
        if (said) out.push_back({name, sum, ""});
    }
    if (r.timing && !std::isnan(r.wns)) out.push_back({"WNS", r.wns, "ns"});  // (one not known is no number of the run's: the trend has a gap there)
    if (r.timing && !std::isnan(r.whs)) out.push_back({"WHS", r.whs, "ns"});
    for (const FpgaClock& c : r.clocks)
        if (c.mhz > 0 && !r.timing) out.push_back({"Fmax " + c.name, c.mhz, "MHz"});  // (Vivado's are what was asked for)
    if (r.power) out.push_back({"power", r.watts, "W"});
    return out;
}

bool fpga_run_add(StateDb& db, FpgaRun& r, const ModuleUse& modules, std::string* why) {
    json::Writer w;
    w.begin_array();
    for (const FeedMetric& m : r.numbers)
        if (std::isfinite(m.value)) w.begin_array().value(m.name).value(m.value).value(m.unit).end_array();
    w.end_array();
    if (!db.exec("INSERT INTO fpga_runs(task, commit_id, sources, at, numbers, modules) VALUES (?, ?, ?, ?, ?, ?)",
                 {StateValue(r.task), StateValue(r.commit), StateValue(source_state_json(r.sources)), StateValue(r.at), StateValue(w.out),
                  StateValue(modules.empty() ? std::string() : module_use_json(modules))},
                 why))
        return false;
    r.id = db.last_id();
    r.modules = !modules.empty();
    return true;
}

bool fpga_run_settled(StateDb& db, i64 id, const std::string& commit) { return db.exec("UPDATE fpga_runs SET commit_id = ? WHERE id = ?", {StateValue(commit), StateValue(id)}); }

std::vector<FpgaRun> fpga_runs_of(StateDb& db) {
    std::vector<FpgaRun> out;
    (void)db.query("SELECT id, task, commit_id, sources, at, numbers, length(modules) > 0 FROM fpga_runs ORDER BY id", {}, [&](const StateRow& row) {
        FpgaRun r;
        r.id = row[0].integer(), r.task = row[1].text(), r.commit = row[2].text(), r.at = row[4].integer(), r.modules = row[6].integer() != 0;
        (void)source_state_parse(row[3].text(), &r.sources);
        json::Doc d;
        if (d.parse(row[5].text()))
            for (const json::Value m : d.root()) r.numbers.push_back({std::string(m.at(0).str()), m.at(1).number(), std::string(m.at(2).str())});
        out.push_back(std::move(r));
        return true;
    });
    return out;
}

bool fpga_run_modules(StateDb& db, i64 id, ModuleUse* out) {
    const std::optional<StateValue> v = db.one("SELECT modules FROM fpga_runs WHERE id = ?", {StateValue(id)});
    return v && !v->text().empty() && module_use_parse(v->text(), out);
}

// ---------------------------------------------------------------- the trend

bool trend_worse(const TrendMetric& m, double before, double now) {
    if (std::isnan(before) || std::isnan(now)) return false;
    const double by = m.more_is_worse ? now - before : before - now;
    if (by <= 0) return false;
    if (m.unit == "ns") return by >= 0.05 || (before >= 0 && now < 0);
    if (m.resource && by < 1 && before >= 1) return false;
    return by >= 0.02 * std::fabs(before);
}

FpgaTrend fpga_trend(const std::string& task, const std::vector<FpgaRun>& runs, const std::vector<HistoryCommit>& history, const std::string& head) {
    FpgaTrend t;
    t.task = task;
    std::unordered_map<std::string_view, u32> place;  // a commit's in `history`
    for (u32 i = 0; i < history.size(); ++i) place.emplace(history[i].hash, i);
    std::vector<std::vector<u32>> parents(history.size()), kids(history.size());
    for (u32 i = 0; i < history.size(); ++i)
        for (const std::string& p : history[i].parents)
            if (const auto it = place.find(p); it != place.end()) parents[i].push_back(it->second), kids[it->second].push_back(i);
    // Those before the one checked out, itself and those after it.
    auto reach = [&](u32 from, const std::vector<std::vector<u32>>& by, std::vector<char>* got) {
        std::vector<u32> todo{from};
        (*got)[from] = 1;
        while (!todo.empty()) {
            const u32 c = todo.back();
            todo.pop_back();
            for (const u32 n : by[c])
                if (!(*got)[n]) (*got)[n] = 1, todo.push_back(n);
        }
    };
    std::vector<char> ours(history.size(), 0);
    const auto at_head = place.find(head);
    if (at_head != place.end()) {
        std::vector<char> after(history.size(), 0);
        reach(at_head->second, parents, &ours);
        reach(at_head->second, kids, &after);
        for (size_t i = 0; i < ours.size(); ++i) ours[i] = static_cast<char>(ours[i] | after[i]);
    }

    // The last run at each commit, and the last of what is not committed yet.
    std::map<u32, const FpgaRun*, std::greater<>> of;  // (by place in the history: the oldest commit first)
    const FpgaRun* pending = nullptr;
    for (const FpgaRun& r : runs) {
        if (r.task != task) continue;
        if (r.commit.empty()) {
            if (r.sources.known && r.sources.base == head) {
                if (pending) ++t.unsettled;
                pending = &r;
            } else {
                ++t.unsettled;
            }
            continue;
        }
        const auto it = place.find(r.commit);
        if (it == place.end() || !ours[it->second]) ++t.elsewhere;
        else of[it->second] = &r;
    }
    if (pending && at_head != place.end())
        if (const auto it = of.find(at_head->second); it != of.end() && it->second->id > pending->id) pending = nullptr, ++t.unsettled;  // (tried, and undone)

    std::vector<const FpgaRun*> run_of;
    std::map<u32, u32> point_of;
    for (const auto& [c, r] : of) {
        point_of[c] = static_cast<u32>(t.points.size());
        const HistoryCommit& h = history[c];
        t.points.push_back({h.hash, h.hash, h.author, h.subject, h.at, r->id, {}, {}, {}});
        run_of.push_back(r);
    }
    if (pending) t.points.push_back({"", head, "", "not committed yet", pending->at, pending->id, {}, {}, {}}), run_of.push_back(pending);

    for (const FpgaRun* r : run_of)
        for (const FeedMetric& m : r->numbers)
            if (std::ranges::find(t.metrics, m.name, &TrendMetric::name) == t.metrics.end()) t.metrics.push_back(metric_of(m));
    std::ranges::stable_sort(t.metrics, [](const TrendMetric& a, const TrendMetric& b) { return place_of(a) < place_of(b); });
    for (size_t p = 0; p < t.points.size(); ++p)
        for (const TrendMetric& m : t.metrics) {
            const auto it = std::ranges::find(run_of[p]->numbers, m.name, &FeedMetric::name);
            t.points[p].value.push_back(it == run_of[p]->numbers.end() ? kNoValue : it->value);
        }

    // Each point's nearest before it, and what was not built since the first of them.
    auto nearest = [&](u32 p) {
        TrendPoint& x = t.points[p];
        std::vector<u32> todo, passed;
        std::vector<char> seen(history.size(), 0);
        if (x.commit.empty()) {
            if (at_head == place.end()) return;
            todo.push_back(at_head->second);
        } else {
            const std::vector<u32>& up = parents[place.at(x.commit)];
            todo.assign(up.rbegin(), up.rend());
        }
        std::vector<u32> found;
        while (!todo.empty()) {  // (the first parent's line first)
            const u32 c = todo.back();
            todo.pop_back();
            if (std::exchange(seen[c], 1)) continue;
            if (const auto it = point_of.find(c); it != point_of.end()) {
                x.before.push_back(it->second);
                found.push_back(c);
                continue;
            }
            passed.push_back(c);
            todo.insert(todo.end(), parents[c].rbegin(), parents[c].rend());
        }
        if (found.empty()) return;
        std::vector<char> old(history.size(), 0);  // (what those have too is not since them)
        for (const u32 c : found)
            if (!old[c]) reach(c, parents, &old);
        std::ranges::sort(passed);
        for (const u32 c : passed)
            if (!old[c]) x.between.push_back(history[c].hash);
    };
    for (u32 p = 0; p < t.points.size(); ++p) nearest(p);

    if (t.points.empty()) return t;
    // The steps: each number against the worst it was before, wherever it was last said.
    for (u32 m = 0; m < t.metrics.size(); ++m) {
        const TrendMetric& metric = t.metrics[m];
        auto worse_of = [&](double a, double b) { return metric.more_is_worse ? a > b : a < b; };
        TrendStep best;
        double most = 0;
        for (u32 p = 0; p < t.points.size(); ++p) {
            const double now = t.points[p].value[m];
            if (std::isnan(now)) continue;
            TrendStep s{m, p, kTrendNone, kNoValue, now, {}, {}, {}};
            if (!t.points[p].commit.empty()) s.suspects.push_back(t.points[p].commit);
            else s.suspects.emplace_back();
            s.suspects.insert(s.suspects.end(), t.points[p].between.begin(), t.points[p].between.end());
            for (u32 q : t.points[p].before) {
                std::vector<std::string> further;
                while (std::isnan(t.points[q].value[m]) && !t.points[q].before.empty()) {
                    further.push_back(t.points[q].commit);
                    further.insert(further.end(), t.points[q].between.begin(), t.points[q].between.end());
                    q = t.points[q].before[0];
                }
                const double was = t.points[q].value[m];
                if (std::isnan(was) || (s.from != kTrendNone && !worse_of(was, s.before))) continue;
                s.from = q, s.before = was;
                s.suspects.resize(1 + t.points[p].between.size());
                s.suspects.insert(s.suspects.end(), further.begin(), further.end());
            }
            if (s.from == kTrendNone || !trend_worse(metric, s.before, now)) continue;
            // (Not mended since: every point after it is worse than before it too, up to the last.)
            std::vector<char> after(t.points.size(), 0);
            after[p] = 1;
            bool mended = false;
            for (u32 q = p + 1; q < t.points.size(); ++q) {
                after[q] = std::ranges::any_of(t.points[q].before, [&](u32 b) { return after[b] != 0; });
                mended |= after[q] && !std::isnan(t.points[q].value[m]) && !trend_worse(metric, s.before, t.points[q].value[m]);
            }
            if (mended || !after.back()) continue;
            if (const double by = std::fabs(now - s.before); by > most) most = by, best = std::move(s);
        }
        if (most > 0) t.worse.push_back(std::move(best));
    }
    return t;
}

bool design_file(std::string_view path) {
    const std::string name = str_lower(path_base(path));
    if (name == "makefile" || name == "gnumakefile" || name == "cmakelists.txt" || name == "tasks.json") return true;
    const size_t dot = name.rfind('.');
    if (dot == std::string::npos) return false;
    static const std::set<std::string_view> kEnds = {"v",   "vh",  "sv",  "svh", "vhd", "vhdl", "vo",  "vm",  "xdc", "sdc", "pcf", "lpf", "pdc", "ccf", "cst", "ldc", "fdc", "qsf", "tcl",  "ys", "f",
                                                     "mem", "hex", "coe", "mif", "xci", "xpr",  "bd",  "ip",  "rdf", "ldf", "prj", "core", "py",  "scala", "mk", "blif", "edf", "edif", "eblif", "bin"};
    return kEnds.contains(std::string_view(name).substr(dot + 1));
}

void trend_suspects(TrendStep* s, const std::vector<std::vector<std::string>>& files) {
    s->touch.clear();
    for (size_t i = 0; i < s->suspects.size(); ++i) s->touch.push_back(i >= files.size() || std::ranges::any_of(files[i], design_file) || s->suspects[i].empty());
}

std::string trend_value(const TrendMetric& m, double v) {
    if (std::isnan(v)) return "\xC2\xB7";
    if (m.resource) return use_words(v);
    if (m.unit == "ns") return signed_number(v, 3) + " ns";
    if (m.unit == "MHz") return number(v, 1) + " MHz";
    return number(v, places_of(m, v)) + " " + m.unit;
}

std::string trend_change(const TrendMetric& m, double before, double now) {
    const double by = now - before;
    std::string s = m.resource ? use_change(by) : signed_number(by, m.unit == "MHz" ? 1 : places_of(m, std::max(std::fabs(before), std::fabs(now))));
    if (before != 0 && m.unit != "ns") s += " (" + signed_number(100 * by / std::fabs(before), 1) + "%)";
    return s;
}

TrendText fpga_trend_text(const FpgaTrend& t, const std::vector<HistoryCommit>& history, const std::vector<std::string>& grown, size_t tasks) {
    TrendText out;
    u8 last = 0;
    auto add = [&](std::string_view s, u8 style) {
        if (s.empty()) return;
        if (style != last || out.off.empty()) out.off.push_back(static_cast<u32>(out.text.size())), out.style.push_back(style), last = style;
        out.text += s;
    };
    auto end = [&](u32 point = kTrendNone, std::string commit = {}) {
        out.text += '\n';
        out.point.push_back(point), out.commit.push_back(std::move(commit));
    };
    auto known = [&](const std::string& hash) -> const HistoryCommit* {
        const auto it = std::ranges::find(history, hash, &HistoryCommit::hash);
        return it == history.end() ? nullptr : &*it;
    };
    size_t commits = 0;
    for (const TrendPoint& p : t.points) commits += !p.commit.empty();
    add(t.task, 3);
    add("  " + std::to_string(commits) + (commits == 1 ? " commit" : " commits") + " built", 0);
    if (tasks > 1) add("  (t: another of the " + std::to_string(tasks) + " tasks)", 4);
    end();
    if (t.elsewhere || t.unsettled) {
        std::string s;
        if (t.elsewhere) s = std::to_string(t.elsewhere) + (t.elsewhere == 1 ? " run" : " runs") + " of commits on other branches";
        if (t.unsettled) s += (s.empty() ? "" : ", ") + std::to_string(t.unsettled) + (t.unsettled == 1 ? " run" : " runs") + " of changes never committed as they were";
        add("left out: " + s, 4);
        end();
    }
    end();

    add(t.worse.empty() ? (commits > 1 || t.points.size() > 1 ? "Nothing is worse than it was" : "Nothing to set it against yet: build another commit") : "What made it worse", 3);
    end();
    size_t name_w = 0;
    for (const TrendStep& s : t.worse) name_w = std::max(name_w, width(cut(t.metrics[s.metric].name, 24)));
    for (const TrendStep& s : t.worse) {
        const TrendMetric& m = t.metrics[s.metric];
        const TrendPoint& p = t.points[s.point];
        const std::string name = cut(m.name, 24);
        add("  " + name + std::string(name_w - width(name) + 2, ' '), 0);
        add(trend_value(m, s.before) + " \xE2\x86\x92 " + trend_value(m, s.now) + "  ", 0);
        add(trend_change(m, s.before, s.now), 2);
        // The one commit it can have been, where that is known.
        std::vector<size_t> may;
        for (size_t i = 0; i < s.suspects.size(); ++i)
            if (s.touch.empty() || s.touch[i]) may.push_back(i);
        const bool one = may.size() == 1;
        const std::string blamed = one ? s.suspects[may[0]] : std::string();
        if (one && blamed.empty()) {
            add("  by what is not committed yet", 0);
        } else if (one) {
            const HistoryCommit* c = known(blamed);
            add("  by ", 0);
            add(short_hash(blamed), 3);
            if (c) add(" " + cut(c->subject, 60), 0), add("  " + c->author + ", " + day(c->at), 4);
        } else {
            const std::string upto = p.commit.empty() ? std::string("what is not committed yet") : short_hash(p.commit);
            add("  after " + short_hash(t.points[s.from].commit) + ", by " + upto, 0);
        }
        end(s.point, blamed);
        if (one && s.suspects.size() > 1) {
            const size_t others = s.suspects.size() - 1;
            add("      the only one of the " + std::to_string(others + 1) + " since " + short_hash(t.points[s.from].commit) + " that changed the design", 4);
            end(s.point, blamed);
        }
        if (const std::string words = modules_grown_words(s.grown, 4); !words.empty()) {
            add("      grew: ", 4), add(words, 0);
            end(s.point, blamed);
        }
        if (one) continue;
        const size_t shown = std::min<size_t>(may.size(), 8);
        if (may.empty()) {
            add("      no commit since changed the design: the tools, or their seed, did", 4);
            end(s.point);
            continue;
        }
        add("      one of " + std::to_string(may.size()) + " (build one between to narrow it):", 4);
        end(s.point);
        for (size_t i = 0; i < shown; ++i) {
            const std::string& hash = s.suspects[may[i]];
            const HistoryCommit* c = known(hash);
            add("        ", 0);
            add(hash.empty() ? "not committed yet" : short_hash(hash), 3);
            if (c) add(" " + cut(c->subject, 60), 0), add("  " + c->author + ", " + day(c->at), 4);
            end(s.point, hash);
        }
        if (may.size() > shown) add("        " + std::to_string(may.size() - shown) + " more", 4), end(s.point);
    }
    if (t.points.empty()) return out;

    // The commits, the newest first: a column a metric, each number and its change.
    end();
    struct Cell {
        std::string value, change;
        u8 style = 0;
    };
    std::vector<std::vector<Cell>> cells(t.points.size());
    std::vector<size_t> vw(t.metrics.size(), 0), cw(t.metrics.size(), 0);
    for (size_t p = 0; p < t.points.size(); ++p)
        for (size_t m = 0; m < t.metrics.size(); ++m) {
            const TrendPoint& x = t.points[p];
            Cell c;
            c.value = std::isnan(x.value[m]) ? "\xC2\xB7" : t.metrics[m].resource ? use_words(x.value[m]) : t.metrics[m].unit == "ns" ? signed_number(x.value[m], 3) : number(x.value[m], t.metrics[m].unit == "MHz" ? 1 : 3);
            const double was = x.before.empty() ? kNoValue : t.points[x.before[0]].value[m];
            if (!std::isnan(was) && !std::isnan(x.value[m]) && was != x.value[m]) {
                const double by = x.value[m] - was;
                c.change = t.metrics[m].resource ? use_change(by) : signed_number(by, t.metrics[m].unit == "MHz" ? 1 : 3);
                c.style = trend_worse(t.metrics[m], was, x.value[m]) ? 2 : trend_worse(t.metrics[m], x.value[m], was) ? 1 : 4;
            }
            vw[m] = std::max(vw[m], width(c.value)), cw[m] = std::max(cw[m], width(c.change));
            cells[p].push_back(std::move(c));
        }
    std::string head = "commit    date        ";
    for (size_t m = 0; m < t.metrics.size(); ++m) {
        std::string n = cut(t.metrics[m].name + (t.metrics[m].unit.empty() ? "" : " (" + t.metrics[m].unit + ")"), 22);
        const size_t w = vw[m] + (cw[m] ? cw[m] + 1 : 0);
        if (width(n) > w) vw[m] += width(n) - w;
        head += n + std::string(std::max(width(n), w) - width(n) + 3, ' ');
    }
    add(head, 4);
    end();
    for (size_t p = t.points.size(); p-- > 0;) {
        const TrendPoint& x = t.points[p];
        add(x.commit.empty() ? "now     " : short_hash(x.commit), 3);
        add("  " + day(x.at) + "  ", 4);
        for (size_t m = 0; m < t.metrics.size(); ++m) {
            const Cell& c = cells[p][m];
            add(std::string(vw[m] - width(c.value), ' ') + c.value, 0);
            if (cw[m]) add(" ", 0), add(c.change + std::string(cw[m] - width(c.change), ' '), c.style);
            add("   ", 0);
        }
        add(cut(x.subject, 60), x.commit.empty() ? 4 : 0);
        end(static_cast<u32>(p), x.commit);
        if (p < grown.size() && !grown[p].empty()) {
            add("          grew: " + grown[p], 4);
            end(static_cast<u32>(p), x.commit);
        }
    }
    return out;
}

// ---------------------------------------------------------------- all of it read

std::vector<FpgaRun> fpga_runs_settled(StateDb& db, const GitRunner& git, std::vector<HistoryCommit>* history) {
    std::vector<FpgaRun> runs = fpga_runs_of(db);
    if (!git) return runs;
    std::vector<std::string> also;
    for (const FpgaRun& r : runs) {
        const std::string& c = r.commit.empty() ? r.sources.base : r.commit;
        if (!c.empty() && std::ranges::find(also, c) == also.end()) also.push_back(c);
    }
    *history = history_read(git, also);
    // (The newest of those with no commit yet: older ones were looked for before.)
    size_t asked = 0;
    for (size_t i = runs.size(); i-- > 0 && asked < 60;) {
        FpgaRun& r = runs[i];
        if (!r.commit.empty() || !r.sources.known) continue;
        ++asked;
        const std::string c = source_state_commit(r.sources, *history, git);
        if (c.empty()) continue;
        r.commit = c;
        (void)fpga_run_settled(db, r.id, c);  // (found again next time, if it could not be kept)
    }
    return runs;
}

std::string fpga_run_where(const FpgaRun& r, const std::vector<HistoryCommit>& history) {
    const std::string& c = r.commit.empty() ? r.sources.base : r.commit;
    if (c.empty() || (r.commit.empty() && !r.sources.known)) {
        const std::time_t t = static_cast<std::time_t>(r.at);
        char b[32];
        std::strftime(b, sizeof b, "%b %e %H:%M", std::localtime(&t));
        return b;
    }
    if (r.commit.empty()) return short_hash(c) + " and changes not committed";
    const auto it = std::ranges::find(history, c, &HistoryCommit::hash);
    return short_hash(c) + (it == history.end() ? "" : " " + cut(it->subject, 60));
}

TrendRead fpga_trend_read(StateDb& db, const GitRunner& git, const std::string& task) {
    TrendRead out;
    const std::vector<FpgaRun> runs = fpga_runs_settled(db, git, &out.history);
    for (size_t i = runs.size(); i-- > 0;)
        if (std::ranges::find(out.tasks, runs[i].task) == out.tasks.end()) out.tasks.push_back(runs[i].task);
    if (out.tasks.empty()) return out.why = "No FPGA build kept yet: run its synthesis or place and route from the Build tab, and each is kept at its commit", out;
    if (!git) return out.why = "No trend by commit: the project is in no git repository here, or git is not installed", out;
    std::string head;
    if (git({"rev-parse", "--verify", "HEAD"}, {}, &head) != 0) return out.why = "No trend by commit: nothing is committed yet", out;
    head = std::string(str_trim(head));
    FpgaTrend& t = out.trend = fpga_trend(std::ranges::find(out.tasks, task) != out.tasks.end() ? task : out.tasks[0], runs, out.history, head);

    // The modules that grew, at the points shown and in each step.
    std::map<i64, ModuleUse> kept;
    auto modules = [&](i64 run) -> const ModuleUse& {
        const auto it = kept.find(run);
        if (it != kept.end()) return it->second;
        ModuleUse& m = kept[run];
        if (run && !fpga_run_modules(db, run, &m)) m = {};
        return m;
    };
    auto grew = [&](u32 point, u32 from, UseKind kind) {
        const ModuleUse &now = modules(t.points[point].run), &before = modules(t.points[from].run);
        return now.empty() || before.empty() || now.by_type != before.by_type ? std::vector<ModuleGrowth>{} : modules_grown(now, before, kind);
    };
    out.grown.resize(t.points.size());
    for (size_t p = t.points.size() > 60 ? t.points.size() - 60 : 0; p < t.points.size(); ++p) {
        const TrendPoint& x = t.points[p];
        if (x.before.empty()) continue;
        for (size_t m = 0; m < t.metrics.size() && out.grown[p].empty(); ++m) {
            if (!t.metrics[m].resource || !trend_worse(t.metrics[m], t.points[x.before[0]].value[m], x.value[m])) continue;
            const std::string words = modules_grown_words(grew(static_cast<u32>(p), x.before[0], t.metrics[m].kind), 3);
            if (!words.empty()) out.grown[p] = t.metrics[m].name + " in " + words;
        }
        while (kept.size() > 8) kept.erase(kept.begin());  // (large designs' are)
    }
    for (TrendStep& s : t.worse) {
        if (t.metrics[s.metric].resource) s.grown = grew(s.point, s.from, t.metrics[s.metric].kind);
        if (s.suspects.size() > 1) trend_suspects(&s, commits_files(git, {s.suspects.begin(), s.suspects.begin() + static_cast<std::ptrdiff_t>(std::min<size_t>(s.suspects.size(), 2000))}));
    }
    return out;
}

}  // namespace blit
