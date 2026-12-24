// A note's live results read, and kept beside the notes (noteresultread.hpp).
#include "noteresultread.hpp"

#include <sys/stat.h>

#include <algorithm>
#include <climits>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <unistd.h>

#include "blitstate.hpp"
#include "chart.hpp"
#include "csv.hpp"
#include "fpgahistory.hpp"
#include "fsio.hpp"
#include "noteresultdraw.hpp"
#include "provlog.hpp"
#include "remote.hpp"
#include "runfeed.hpp"
#include "sizemap.hpp"
#include "statedb.hpp"
#include "strutil.hpp"
#include "testtally.hpp"
#include "wave.hpp"
#include "wavedump.hpp"
#include "wavemodel.hpp"
#include "waveview.hpp"

namespace blit {

namespace {

constexpr u64 kMostKept = 16u << 20;     // what is kept of a result
constexpr u64 kMostTable = 128u << 20;   // a data file
constexpr u64 kMostPicture = 32u << 20;  // a picture
constexpr size_t kMostPoints = 1000;     // of a series, drawn
constexpr size_t kMostSeries = 8;        // plotted where none is named
constexpr size_t kMostRows = 8;          // of a dump's signals where none is named
constexpr u64 kMostChanges = 600;        // of a signal, drawn one by one

std::string number(double v, int digits) {
    char b[64];
    std::snprintf(b, sizeof b, "%.*f", digits, v);
    return b;
}
std::string figure(double v) {
    char b[40];
    std::snprintf(b, sizeof b, "%.9g", v);
    return b;
}
std::string took(double s) {
    char b[48];
    if (s < 60) return number(s, 1) + " s";
    std::snprintf(b, sizeof b, s < 3600 ? "%d m %02d s" : "%d h %02d m", static_cast<int>(s) / (s < 3600 ? 60 : 3600), s < 3600 ? static_cast<int>(s) % 60 : static_cast<int>(s) / 60 % 60);
    return b;
}
std::string day(i64 at) {
    char b[48];
    const std::time_t t = at;
    std::tm tm{};
    ::localtime_r(&t, &tm);
    return std::string(b, std::strftime(b, sizeof b, "%b %e %Y, %H:%M:%S", &tm));
}

// A project's state.db, if it has one (it is not made for the asking).
std::shared_ptr<StateDb> state_of(const std::string& project) {
    if (is_remote(project) || fs_kind(project_state(project, "state.db")) != 1) return nullptr;
    return project_state_db(project);
}

// ---------------------------------------------------------------- runs

// What a kind of run has to say: those there are, the newest first, and one
// of them read (`at` 0: the newest). None: *why.
struct RunKind {
    const char* none;  // "has no build kept"
    std::vector<NoteResultRun> (*runs)(StateDb&, const std::string& task);
    std::optional<NoteResult> (*read)(StateDb&, const std::string& task, i64 at);
};

// "Build firmware", and a task called "Build all" by its name alone.
std::string named(const char* what, const std::string& name) {
    const std::string word = str_lower(what);
    return str_lower(name).contains(std::string_view(word).substr(0, word.ends_with('s') ? word.size() - 1 : word.size())) ? name : std::string(what) + " " + name;
}

void from_run(const FeedRun& r, NoteResult* out) {
    out->how = r.status == 0 ? '+' : '-';
    out->at = r.ended, out->commit = r.commit, out->branch = r.branch;
}

std::vector<NoteResultRun> feed_runs(StateDb& db, const char* kind, const std::string& task) {
    std::vector<NoteResultRun> out;
    for (const FeedRun& r : feed_recent(db, 2000))
        if (r.kind == kind && !r.stopped && (task.empty() || r.name == task))
            out.push_back({r.ended, day(r.ended) + ": " + r.summary + ", " + took(r.seconds) + (task.empty() ? ", " + r.name : std::string()) + (r.commit.empty() ? "" : ", commit " + r.commit.substr(0, 10))});
    return out;
}

std::optional<NoteResult> build_read(StateDb& db, const std::string& task, i64 at) {
    const std::optional<FeedRun> r = feed_last(db, "build", task, at);
    if (!r) return std::nullopt;
    NoteResult out;
    out.title = named("Build", r->name);
    from_run(*r, &out);
    out.said = r->summary + ", " + took(r->seconds);
    // (Its sizes, against the build of the same task before it.)
    const std::optional<FeedRun> was = feed_last(db, "build", r->name, 0, r->id);
    const std::vector<FeedMetric> before = was ? feed_sizes_of(db, *was) : std::vector<FeedMetric>();
    for (const FeedMetric& m : feed_sizes_of(db, *r)) {
        std::string value = size_words(static_cast<u64>(std::max(0.0, m.value)));
        if (const auto b = std::ranges::find(before, m.name, &FeedMetric::name); b != before.end() && b->value != m.value) {
            const double by = m.value - b->value;
            value += std::string(" (") + (by > 0 ? "+" : "\xE2\x88\x92") + size_words(static_cast<u64>(std::fabs(by))) + ")";
        }
        const size_t colon = m.name.find(": ");
        out.facts.emplace_back(m.name.starts_with("program size: ") || m.name.starts_with("size: ") ? m.name.substr(colon + 2) : m.name, value);
    }
    return out;
}

std::optional<NoteResult> test_read(StateDb& db, const std::string& task, i64 at) {
    const std::optional<FeedRun> r = feed_last(db, "test", task, at);
    if (!r) return std::nullopt;
    NoteResult out;
    out.title = named("Tests", r->name);
    from_run(*r, &out);
    TestTally t = test_tally(r->log);
    out.said = (t.runner ? test_tally_text(t) : r->summary) + ", " + took(r->seconds);
    out.list = std::move(t.names);
    return out;
}

std::vector<FpgaRun> timed_runs(StateDb& db, const std::string& task) {
    std::vector<FpgaRun> runs = fpga_runs_of(db);
    std::erase_if(runs, [&](const FpgaRun& r) {
        return (!task.empty() && r.task != task) || std::ranges::none_of(r.numbers, [](const FeedMetric& m) { return m.unit == "ns" || m.unit == "MHz"; });
    });
    std::ranges::reverse(runs);
    return runs;
}

NoteResult timing_of(const FpgaRun& r) {
    NoteResult out;
    out.title = named("Timing", r.task);
    out.at = r.at, out.commit = r.commit.empty() ? r.sources.base : r.commit;
    double worst = 0;
    bool slack = false;
    for (const FeedMetric& m : r.numbers) {
        if (m.unit == "ns") {
            worst = slack ? std::min(worst, m.value) : m.value, slack = true;
            out.facts.emplace_back(m.name == "WNS" ? "Worst setup slack" : m.name == "WHS" ? "Worst hold slack" : m.name, (m.value > 0 ? "+" : "") + number(m.value, 3) + " ns");
        } else if (m.unit == "MHz") {
            out.facts.emplace_back(m.name.starts_with("Fmax ") ? "Fastest clock, " + m.name.substr(5) : m.name, number(m.value, 1) + " MHz");
        }
    }
    if (slack) out.how = worst >= 0 ? '+' : '-', out.said = worst >= 0 ? "met" : "not met, by " + number(-worst, 3) + " ns";
    return out;
}

constexpr RunKind kRunKinds[] = {
    {"no build", [](StateDb& db, const std::string& task) { return feed_runs(db, "build", task); }, build_read},
    {"no test run", [](StateDb& db, const std::string& task) { return feed_runs(db, "test", task); }, test_read},
    {"no FPGA build with its timing",
     [](StateDb& db, const std::string& task) {
         std::vector<NoteResultRun> out;
         for (const FpgaRun& r : timed_runs(db, task)) {
             const NoteResult t = timing_of(r);
             out.push_back({r.at, day(r.at) + ": " + (t.said.empty() ? r.task : t.said) + (t.commit.empty() ? "" : ", commit " + t.commit.substr(0, 10))});
         }
         return out;
     },
     [](StateDb& db, const std::string& task, i64 at) -> std::optional<NoteResult> {
         for (const FpgaRun& r : timed_runs(db, task))
             if (!at || r.at == at) return timing_of(r);
         return std::nullopt;
     }},
};
const RunKind* run_kind(NoteResultAsk::Kind k) { return k <= NoteResultAsk::kTiming ? &kRunKinds[k] : nullptr; }

// ---------------------------------------------------------------- files

struct Written {
    i64 at = 0;
    std::string stamp;
};
std::optional<Written> written(const std::string& path) {
    struct stat st{};
    if (is_remote(path) || ::stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) return std::nullopt;
#ifdef __APPLE__
    const i64 fine = st.st_mtimespec.tv_nsec;
#else
    const i64 fine = st.st_mtim.tv_nsec;
#endif
    return Written{static_cast<i64>(st.st_mtime), std::to_string(st.st_mtime) + "." + std::to_string(fine) + " " + std::to_string(st.st_size)};
}

// The project a file is in: the nearest folder over it that blit has kept runs of ("": none).
std::string project_over(const std::string& path) {
    for (std::string dir(path_dir(path)); dir.size() > 1; dir = std::string(path_dir(dir)))
        if (fs_kind(project_state(dir, "state.db")) == 1) return dir;
    return {};
}

// The run that wrote a file as it is now, by the provenance log.
void made_by(const std::string& path, NoteResult* r) {
    const std::string project = project_over(path);
    const std::shared_ptr<StateDb> db = project.empty() ? nullptr : state_of(project);
    if (!db) return;
    (void)db->query("SELECT line FROM runs ORDER BY id DESC LIMIT 200", {}, [&](const StateRow& row) {
        for (const ProvRun& p : prov_runs_read(row[0].text() + "\n")) {
            if (std::ranges::find(p.written, path, &ProvFile::path) == p.written.end()) continue;
            if (r->at >= p.started - 1 && r->at <= p.ended + 1) r->made_by = p.name.empty() ? p.cmd.substr(0, 80) : p.name, r->commit = p.commit;
            return false;  // (the last that wrote it: any before wrote something else)
        }
        return true;
    });
}

struct Table {
    std::vector<std::string> names;
    std::vector<std::vector<double>> cols;  // (NaN: no number)
};
bool table_read(const std::string& path, Table* out, std::string* why, std::stop_token stop) {
    std::string text;
    if (!fs_read_whole(path, &text, why, kMostTable, stop)) return false;
    char apart = 0;
    size_t n = 0;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        const std::string_view l = str_trim_right(std::string_view(text).substr(at, nl - at), "\r");
        at = nl + 1;
        if (str_trim(l).empty() || l.starts_with('#')) continue;
        if (!apart) apart = l.contains(',') ? ',' : l.contains('\t') ? '\t' : l.contains(';') ? ';' : ',';
        std::vector<std::string> cells;
        if (apart == ',') cells = csv_fields(l);
        else
            for (const std::string_view c : str_split(l, apart)) cells.emplace_back(c);
        const auto value = [](const std::string& c) {
            const std::string_view s = str_trim(c);
            double v = 0;
            const char* const from = s.data() + (s.starts_with('+') ? 1 : 0);
            const auto r = std::from_chars(from, s.data() + s.size(), v);
            return r.ec == std::errc() && r.ptr == s.data() + s.size() && !s.empty() ? v : std::nan("");
        };
        if (out->names.empty()) {
            const bool head = std::ranges::any_of(cells, [&](const std::string& c) { return std::isnan(value(c)) && !str_trim(c).empty(); });
            for (size_t k = 0; k < cells.size(); ++k) out->names.push_back(head ? std::string(str_trim(cells[k])) : "column " + std::to_string(k + 1));
            out->cols.resize(cells.size());
            if (head) continue;
        }
        for (size_t k = 0; k < out->cols.size(); ++k) out->cols[k].push_back(k < cells.size() ? value(cells[k]) : std::nan(""));
        if (++n % 4096 == 0 && stop.stop_requested()) return *why = "stopped", false;
    }
    if (out->names.empty() || out->cols[0].empty()) return *why = "there are no rows in it", false;
    return true;
}

// Points few enough to draw: the lowest and the highest of each stretch where
// x never goes back, else every nth.
void thinned(const std::vector<double>& x, const std::vector<double>& y, bool rising, ChartSeries* s) {
    std::vector<size_t> keep;
    for (size_t k = 0; k < y.size(); ++k)
        if (std::isfinite(y[k]) && std::isfinite(x[k])) keep.push_back(k);
    if (keep.size() > kMostPoints) {
        std::vector<size_t> some;
        const size_t parts = rising ? kMostPoints / 2 : kMostPoints;
        for (size_t p = 0; p < parts; ++p) {
            const auto from = keep.begin() + static_cast<std::ptrdiff_t>(keep.size() * p / parts), to = keep.begin() + static_cast<std::ptrdiff_t>(keep.size() * (p + 1) / parts);
            if (!rising) {
                some.push_back(*from);
                continue;
            }
            const auto [lo, hi] = std::minmax_element(from, to, [&](size_t a, size_t b) { return y[a] < y[b]; });
            some.push_back(std::min(*lo, *hi));
            if (*lo != *hi) some.push_back(std::max(*lo, *hi));
        }
        keep = std::move(some);
    }
    for (const size_t k : keep) s->x.push_back(x[k]), s->y.push_back(y[k]);
}

bool plot_read(const NoteResultAsk& a, const std::string& path, NoteResult* out, std::string* why, std::stop_token stop) {
    Table t;
    if (!table_read(path, &t, why, stop)) return false;
    const auto column = [&](const std::string& name) { return static_cast<size_t>(std::ranges::find(t.names, name) - t.names.begin()); };
    const auto numbers = [&](size_t k) { return std::ranges::any_of(t.cols[k], [](double v) { return std::isfinite(v); }); };
    const auto rising = [&](size_t k) {
        double last = -INFINITY;
        for (const double v : t.cols[k]) {
            if (!std::isfinite(v) || v < last) return false;
            last = v;
        }
        return true;
    };
    std::vector<size_t> ys;
    for (const std::string& y : a.y) {
        const size_t k = column(y);
        if (k >= t.names.size()) return *why = "there is no column \"" + y + "\" in it", false;
        if (!numbers(k)) return *why = "the column \"" + y + "\" has no numbers", false;
        ys.push_back(k);
    }
    size_t x = t.names.size();
    if (!a.x.empty() && !(a.x == "row" && column(a.x) >= t.names.size())) {  // ("row": along the rows' places)
        x = column(a.x);
        if (x >= t.names.size()) return *why = "there is no column \"" + a.x + "\" in it", false;
        if (!numbers(x)) return *why = "the column \"" + a.x + "\" has no numbers", false;
    } else if (a.x.empty() && std::ranges::find(ys, size_t{0}) == ys.end() && rising(0) && t.names.size() > 1) {
        x = 0;
    }
    if (ys.empty())
        for (size_t k = 0; k < t.names.size() && ys.size() < kMostSeries; ++k)
            if (k != x && numbers(k)) ys.push_back(k);
    if (ys.empty()) return *why = "no column of it has numbers to plot", false;
    std::vector<double> rows;
    if (x >= t.names.size())
        for (size_t k = 0; k < t.cols[0].size(); ++k) rows.push_back(static_cast<double>(k + 1));
    const std::vector<double>& xs = x < t.names.size() ? t.cols[x] : rows;
    const bool on = x >= t.names.size() || rising(x);
    Chart c;
    c.x.title = x < t.names.size() ? t.names[x] : "row";
    if (ys.size() == 1) c.y.title = t.names[ys[0]];
    std::string said;
    for (const size_t k : ys) {
        ChartSeries s;
        s.name = t.names[k];
        s.kind = a.points ? ChartSeries::kMarkers : ChartSeries::kLine;
        thinned(xs, t.cols[k], on, &s);
        c.series.push_back(std::move(s));
        said += (said.empty() ? "" : ", ") + t.names[k];
    }
    out->said = said + " over " + c.x.title + ", " + std::to_string(t.cols[0].size()) + (t.cols[0].size() == 1 ? " row" : " rows");
    out->picture = note_plot_text(c);
    return true;
}

// A signal as a block names it, found in a dump: "tb.count", a bit of it
// "tb.count[3]", how it is written after it in brackets.
struct Signal {
    u32 var = 0;
    WaveFormat f;
    bool curve = false;
    std::string name;
};
bool signal_read(const Wave& w, const std::string& said, Signal* out, std::string* why) {
    std::string_view name = str_trim(said), how;
    i64 var = w.find(name);
    if (var < 0 && name.ends_with(')') && name.contains(" (")) {
        const size_t open = name.rfind(" (");
        how = name.substr(open + 2, name.size() - open - 3);
        name = str_trim(name.substr(0, open));
        var = w.find(name);
    }
    out->name = std::string(name);
    i64 bit = -1;
    if (var < 0 && name.ends_with(']') && name.contains('[')) {
        const size_t open = name.rfind('[');
        const std::string_view digits = name.substr(open + 1, name.size() - open - 2);
        const auto r = std::from_chars(digits.data(), digits.data() + digits.size(), bit);
        if (r.ec == std::errc() && r.ptr == digits.data() + digits.size()) var = w.find(name.substr(0, open));
    }
    if (var < 0) return *why = "there is no signal " + std::string(name) + " in it", false;
    out->var = static_cast<u32>(var);
    const WaveVar& v = w.vars[out->var];
    const Lane& lane = w.lanes[v.lane];
    if (lane.kind() == LaneKind::kEvent) return *why = std::string(name) + " is an event: it has no value to draw", false;
    out->f.radix = wave_radix_default(v);
    if (v.names && v.names <= w.names.size()) {
        auto e = std::make_shared<WaveEnum>();
        e->names = w.names[v.names - 1];
        std::ranges::sort(e->names);
        out->f.radix = WaveRadix::kEnum, out->f.names = std::move(e);
    }
    if (bit >= 0) {
        const i64 low = v.ranged ? std::min(v.msb, v.lsb) : 0;
        if (bit < low || bit - low >= static_cast<i64>(lane.width())) return *why = "there is no signal " + std::string(name) + " in it", false;
        out->f.bit = static_cast<i32>(bit - low);
    }
    out->curve = lane.kind() == LaneKind::kReal;
    for (const std::string_view word : str_split(how, ',')) {
        const std::string_view h = str_trim(word);
        std::string no;
        if (h.empty()) continue;
        if (h == "curve") {
            if (!wave_plottable(lane)) return *why = std::string(name) + " cannot be drawn as a curve: it has no numbers", false;
            out->curve = true;
        } else if (WaveRadix r{}; h != "fixed" && h != "enum" && wave_radix_parse(h, &r)) {
            out->f.radix = r;
        } else if (h != "enum" && !wave_format_named(h, lane.width(), &out->f, &no)) {
            return *why = no, false;
        }
    }
    return true;
}

NoteWaveRow row_of(const Wave& w, const Signal& s, u64 from, u64 to) {
    const Lane& lane = w.lanes[w.vars[s.var].lane];
    NoteWaveRow row;
    row.name = s.name;
    const bool one = lane.kind() == LaneKind::kBits && (lane.width() == 1 || s.f.bit >= 0);
    row.kind = one ? NoteWaveRow::kBit : s.curve ? NoteWaveRow::kNumbers : NoteWaveRow::kValues;
    const auto value = [&](u64 i) {
        std::string v;
        double n = 0;
        if (s.curve && wave_number(lane, i, s.f, &n)) return figure(n);
        wave_value(lane, i, s.f, &v);
        return v == kNoteWaveBusy ? std::string("\"~\"") : v;
    };
    const auto add = [&](u64 t, std::string v) {
        if (row.changes.empty() || row.changes.back().second != v) row.changes.emplace_back(t, std::move(v));
    };
    u64 i = lane.at(from);
    if (i == ~0ull) add(from, "x"), i = 0;
    else add(from, value(i++));
    const u64 end = lane.count_before(to);
    if (end <= i || end - i <= kMostChanges) {
        for (; i < end; ++i) add(lane.time(i), value(i));
        return row;
    }
    // (Too many to tell apart: a stretch with more than two is said to be busy.)
    const u64 parts = kMostChanges / 2;
    for (u64 p = 0; p < parts; ++p) {
        const auto at = [&](u64 k) { return from + static_cast<u64>(static_cast<double>(to - from) * static_cast<double>(k) / static_cast<double>(parts)); };
        const u64 a = lane.count_before(at(p)), b = std::min(end, lane.count_before(at(p + 1)));
        if (b > a + 2 && row.kind != NoteWaveRow::kNumbers) {
            add(at(p), kNoteWaveBusy);
        } else {
            if (row.changes.back().second == kNoteWaveBusy && a > 0) add(at(p), value(a - 1));
            if (b > a + 2) {  // (a curve: its lowest and highest there)
                u64 lo = a, hi = a;
                double l = INFINITY, h = -INFINITY, n = 0;
                for (u64 k = a; k < b; ++k)
                    if (wave_number(lane, k, s.f, &n)) n < l ? void((l = n, lo = k)) : void(), n > h ? void((h = n, hi = k)) : void();
                add(lane.time(std::min(lo, hi)), value(std::min(lo, hi))), add(lane.time(std::max(lo, hi)), value(std::max(lo, hi)));
            } else {
                for (u64 k = a; k < b; ++k) add(lane.time(k), value(k));
            }
        }
    }
    return row;
}

bool waves_read(const NoteResultAsk& a, const std::string& path, NoteResult* out, std::string* why, std::stop_token stop) {
    const std::shared_ptr<const Wave> wave = wave_dump_read(path, stop, why);
    if (!wave) return false;
    const std::shared_lock lock(wave->mu);
    const Wave& w = *wave;
    NoteWaves shown;
    shown.from = w.start, shown.to = std::max(w.end, w.start + 1);
    shown.unit_mult = w.unit_mult, shown.unit_exp = w.unit_exp, shown.samples = w.samples;
    if (!a.from.empty() && !note_wave_time_read(w, a.from, &shown.from)) return *why = "from: \"" + a.from + "\" is no time of it (as 100 ns)", false;
    if (!a.to.empty() && !note_wave_time_read(w, a.to, &shown.to)) return *why = "to: \"" + a.to + "\" is no time of it (as 240 ns)", false;
    if (shown.to <= shown.from) return *why = "to: is not after from:", false;
    if (shown.from >= std::max(w.end, w.start + 1)) return *why = "it ends at " + w.time_text(w.end) + ", before " + a.from, false;
    std::vector<Signal> signals;
    for (const std::string& s : a.signals)
        if (Signal g; signal_read(w, s, &g, why)) signals.push_back(std::move(g));
        else return false;
    if (a.signals.empty()) {
        std::vector<WaveSignal> first;
        for (const WaveItem& it : wave_default_items(w))
            if (it.group) first.insert(first.end(), it.members.begin(), it.members.end());
            else first.push_back(it.sig);
        for (const WaveSignal& s : first)
            if (Signal g; signals.size() < kMostRows && signal_read(w, w.path(s.var), &g, why)) signals.push_back(std::move(g));
    }
    if (signals.empty()) return *why = "no signals in it", false;
    // (The scopes they are all in, named once: "tb.dut".)
    std::string scope = signals[0].name.substr(0, signals[0].name.rfind('.') == std::string::npos ? 0 : signals[0].name.rfind('.') + 1);
    for (const Signal& s : signals)
        while (!s.name.starts_with(scope)) scope.resize(scope.size() < 2 || scope.rfind('.', scope.size() - 2) == std::string::npos ? 0 : scope.rfind('.', scope.size() - 2) + 1);
    for (Signal& s : signals) {
        s.name.erase(0, scope.size());
        shown.rows.push_back(row_of(w, s, shown.from, shown.to));
    }
    out->said = w.time_text(shown.from) + " to " + w.time_text(shown.to) + (scope.empty() ? std::string() : ", in " + scope.substr(0, scope.size() - 1));
    out->picture = note_waves_text(shown);
    return true;
}

// ---------------------------------------------------------------- kept

std::string kept_path(const NoteResultAsk& a, const std::string& notes) { return note_results_folder(notes) + "/" + note_result_key(a) + ".json"; }

bool kept_read(const std::string& path, NoteResult* out) {
    std::string text;
    return fs_kind(path) == 1 && fs_read(path, &text, kMostKept) && note_result_parse(text, out);
}

// `picture`: its picture's bytes, where it has a file of its own.
void kept_write(const std::string& path, NoteResult* r, const std::string& picture, std::string_view ending) {
    NoteResult was;
    const bool had = kept_read(path, &was);
    const std::string folder(path_dir(path)), stem(path_base(path).substr(0, path_base(path).size() - 5));
    std::string why;
    if (!fs_mkdirs(folder, &why)) return;
    if (!picture.empty()) {
        // (A name of its own for each: a picture on show is known by its name.)
        u64 h = 0xcbf29ce484222325ull;
        for (const char c : picture) h = (h ^ static_cast<u8>(c)) * 0x100000001b3ull;
        r->file = stem + "-" + hex_u64(h, 16).substr(2, 8) + std::string(ending);
        if (fs_kind(folder + "/" + r->file) != 1 && !fs_write(folder + "/" + r->file, picture, &why)) return;
    }
    const std::string text = note_result_json(*r);
    if (had && note_result_json(was) == text) return;
    if (!fs_write(path, text, &why)) return;
    if (had && !was.file.empty() && was.file != r->file) (void)::unlink((folder + "/" + was.file).c_str());
}

// The result as it is now, here. `kept`: what was kept of it, which a file
// with the same time and size is known to give again.
std::optional<NoteResult> read_now(const NoteResultAsk& a, const NoteResult* kept, std::string* picture, i64* newest, std::string* why, std::stop_token stop) {
    const std::string at = note_result_path(a.target);
    if (is_remote(at)) return *why = "it is on another machine, which a note does not ask", std::nullopt;
    if (!at.starts_with('/')) return *why = "a whole path is wanted, or one from ~/", std::nullopt;
    if (const RunKind* const kind = run_kind(a.kind)) {
        if (fs_kind(at) != 2) return *why = "the project's folder is not on this machine", std::nullopt;
        const std::shared_ptr<StateDb> db = state_of(at);
        const std::string none = std::string("this machine has ") + kind->none + " of it" + (a.task.empty() ? "" : " named \"" + a.task + "\"");
        if (!db) return *why = none, std::nullopt;
        std::optional<NoteResult> r = kind->read(*db, a.task, 0);
        if (!r) return *why = none, std::nullopt;
        *newest = r->at;
        if (a.run && r->at != a.run) r = kind->read(*db, a.task, a.run);
        if (!r) *why = "that run is no longer kept on this machine";
        return r;
    }
    const std::optional<Written> file = written(at);
    if (!file) return *why = "the file is not on this machine", std::nullopt;
    *newest = file->at;
    if (a.run && file->at != a.run) return *why = "the file has been written again since", std::nullopt;
    NoteResult r;
    if (kept && kept->stamp == file->stamp) {
        r = *kept;
        if (r.made_by.empty()) made_by(at, &r);
        return r;
    }
    r.at = file->at, r.stamp = file->stamp;
    r.title = std::string(path_base(at));
    if (a.kind == NoteResultAsk::kPlot && note_result_picture(at)) {
        if (!fs_read_whole(at, picture, why, kMostPicture, stop)) return std::nullopt;
        if (picture->empty()) return *why = "the file is empty", std::nullopt;
    } else if (!(a.kind == NoteResultAsk::kPlot ? plot_read(a, at, &r, why, stop) : waves_read(a, at, &r, why, stop))) {
        return std::nullopt;
    }
    made_by(at, &r);
    return r;
}

// Whether what is asked for is not to be read, for the folder the note is in.
// (Links in the folder followed: one of them out of it is no way round.)
bool shut_out(const NoteResultAsk& a, const NoteResultHome& notes) {
    if (notes.shut.empty()) return false;
    char at[PATH_MAX], top[PATH_MAX];
    return !::realpath(note_result_path(a.target).c_str(), at) || !::realpath(notes.folder.c_str(), top) || !(std::string(at) + "/").starts_with(std::string(top) + "/");
}

}  // namespace

NoteResultHome note_result_home_of(const NoteFolders& folders, std::string_view place) {
    if (!folders.size()) return {};
    const NoteFolder& f = folders.all()[folders.of(place)];
    NoteResultHome out(f.path);
    if (!f.links) out.shut = f.name + " may not show what is outside it";
    return out;
}

std::string note_results_folder(const std::string& notes) { return notes + "/attachments/results"; }

std::string note_result_path(const std::string& path) {
    if (path == "~" || path.starts_with("~/"))
        if (const char* home = std::getenv("HOME")) return home + path.substr(1);
    return path;
}

std::string note_result_home(const std::string& path) {
    const char* const home = std::getenv("HOME");
    return home && *home && path.starts_with(std::string(home) + "/") ? "~" + path.substr(std::string_view(home).size()) : path;
}

bool note_result_picture(std::string_view path) {
    const std::string s = str_lower(path);
    return std::ranges::any_of(std::initializer_list<std::string_view>{".png", ".jpg", ".jpeg", ".gif", ".svg", ".webp"}, [&](std::string_view e) { return s.ends_with(e); });
}

NoteResultShown note_result_get(const std::string& block, const NoteResultHome& notes, bool keep, std::stop_token stop) {
    NoteResultShown s;
    if (!note_result_ask(block, &s.ask, &s.why)) return s.how = NoteResultShown::kWrong, s;
    const std::string path = kept_path(s.ask, notes.folder), folder = note_results_folder(notes.folder);
    const auto shown = [&](NoteResultShown::How how, NoteResult r) {
        if (!r.file.empty()) s.picture = folder + "/" + r.file;
        s.how = how, s.result = std::move(r);
        return s;
    };
    // (A run it is frozen at does not change: once kept, it is what is kept.)
    NoteResult kept, now;
    const bool has = kept_read(path, &kept);
    if (!kept.file.empty() && fs_kind(folder + "/" + kept.file) != 1) kept.stamp.clear();  // (its picture has not come with it: read again)
    if (shut_out(s.ask, notes)) {
        if (has && (!s.ask.run || kept.at == s.ask.run)) return s.why = notes.shut, shown(s.ask.run ? NoteResultShown::kFrozen : NoteResultShown::kSaved, std::move(kept));
        return s.why = "no copy of it is saved with these notes, and " + notes.shut, s.how = NoteResultShown::kNone, s;
    }
    std::string picture;
    i64 newest = 0;
    if (s.ask.run && has && kept.at == s.ask.run) {
        std::string no;
        const std::string at = note_result_path(s.ask.target);
        if (const RunKind* const kind = run_kind(s.ask.kind)) {
            if (const std::shared_ptr<StateDb> db = state_of(at))
                if (const std::vector<NoteResultRun> runs = kind->runs(*db, s.ask.task); !runs.empty()) newest = runs[0].at;
        } else if (const std::optional<Written> file = written(at)) {
            newest = file->at;
        }
        s.newer = newest > s.ask.run ? newest : 0;
        return shown(NoteResultShown::kFrozen, std::move(kept));
    }
    // (Frozen just now: the newest's copy may be that very run.)
    NoteResult followed;
    NoteResultAsk following = s.ask;
    following.run = 0;
    const bool had = s.ask.run && kept_read(kept_path(following, notes.folder), &followed);
    std::optional<NoteResult> r = read_now(s.ask, s.ask.run ? had ? &followed : nullptr : has ? &kept : nullptr, &picture, &newest, &s.why, stop);
    if (stop.stop_requested()) return s.how = NoteResultShown::kReading, s;
    if (!r && had && followed.at == s.ask.run) r = followed;
    if (r && has && kept.at > r->at) {  // (another machine's, newer than any here)
        s.why = "this machine's newest is older, of " + day(r->at);
        return shown(NoteResultShown::kSaved, std::move(kept));
    }
    if (!r) return has ? shown(NoteResultShown::kSaved, std::move(kept)) : (s.how = NoteResultShown::kNone, s);
    if (s.ask.run && picture.empty() && !r->file.empty()) {  // (the followed one's picture: a copy of its own)
        std::string why;
        (void)fs_read_whole(folder + "/" + r->file, &picture, &why, kMostPicture, stop);
    }
    const std::string of = picture.empty() ? std::string() : r->file.empty() ? s.ask.target : r->file;
    if (keep) kept_write(path, &*r, picture, picture.empty() ? "" : str_lower(of.substr(of.rfind('.'))));
    s.why.clear();
    if (s.ask.run) s.newer = newest > s.ask.run ? newest : 0;
    return shown(s.ask.run ? NoteResultShown::kFrozen : NoteResultShown::kLive, std::move(*r));
}

std::vector<NoteResultRun> note_result_runs(const std::string& block, const NoteResultHome& notes) {
    NoteResultAsk a;
    std::string why;
    std::vector<NoteResultRun> out;
    if (!note_result_ask(block, &a, &why)) return out;
    const std::string at = note_result_path(a.target);
    if (shut_out(a, notes)) {
    } else if (const RunKind* const kind = run_kind(a.kind)) {
        if (const std::shared_ptr<StateDb> db = state_of(at)) out = kind->runs(*db, a.task);
    } else if (const std::optional<Written> file = written(at)) {
        out.push_back({file->at, day(file->at) + ", as the file is now"});
    }
    // (And what is kept, where that is none of those.)
    a.run = 0;
    if (NoteResult kept; kept_read(kept_path(a, notes.folder), &kept) && std::ranges::find(out, kept.at, &NoteResultRun::at) == out.end()) out.push_back({kept.at, day(kept.at) + ": " + kept.said + " (the copy saved with the notes)"});
    return out;
}

std::vector<std::string> note_result_watched(const std::string& block, const NoteResultHome& notes) {
    NoteResultAsk a;
    std::string why;
    if (!note_result_ask(block, &a, &why)) return {};
    std::vector<std::string> out{note_results_folder(notes.folder)};
    const std::string at = note_result_path(a.target);
    if (shut_out(a, notes) || is_remote(at) || !at.starts_with('/')) return out;
    // (The folder: a database's changes are first in a file beside it.)
    const auto state = [&](const std::string& project) { out.emplace_back(path_dir(project_state(project, "state.db"))); };
    if (run_kind(a.kind)) {
        state(at);
    } else {
        out.push_back(at);
        if (const std::string project = project_over(at); !project.empty()) state(project);
    }
    return out;
}

std::vector<NoteResultFound> note_results_of(const std::string& project) {
    std::vector<NoteResultFound> out;
    const std::shared_ptr<StateDb> db = state_of(project);
    if (!db) return out;
    const std::string target = note_result_home(project);
    const auto add = [&](NoteResultAsk::Kind kind, const std::string& task, const std::string& said) {
        for (const NoteResultFound& f : out)
            if (f.ask.kind == kind && f.ask.task == task) return;
        NoteResultFound f;
        f.ask.kind = kind, f.ask.target = target, f.ask.task = task, f.said = said;
        out.push_back(std::move(f));
    };
    for (const FeedRun& r : feed_recent(*db, 2000))
        if (!r.stopped && !r.name.empty() && (r.kind == "build" || r.kind == "test"))
            add(r.kind == "build" ? NoteResultAsk::kBuild : NoteResultAsk::kTest, r.name, r.summary + ", " + day(r.ended));
    for (const FpgaRun& r : timed_runs(*db, {})) add(NoteResultAsk::kTiming, r.task, timing_of(r).said + ", " + day(r.at));
    return out;
}

std::string note_wave_time(const Wave& w, u64 t) {
    std::string s = w.time_text(t);
    u64 back = 0;
    return note_wave_time_read(w, s, &back) && back == t ? s : std::to_string(t);
}

bool note_wave_time_read(const Wave& w, std::string_view s, u64* out) {
    static constexpr std::pair<std::string_view, i32> kUnits[] = {{"fs", -15}, {"ps", -12}, {"ns", -9}, {"us", -6}, {"\xC2\xB5s", -6}, {"ms", -3}, {"s", 0}};
    s = str_trim(s);
    u64 digits = 0;
    u32 frac = 0;
    bool point = false, any = false;
    size_t k = 0;
    for (; k < s.size(); ++k) {
        if (s[k] == '.' && !point) {
            point = true;
        } else if (s[k] >= '0' && s[k] <= '9') {
            if (digits > (~0ull - 9) / 10) return false;
            digits = digits * 10 + static_cast<u64>(s[k] - '0'), frac += point, any = true;
        } else {
            break;
        }
    }
    if (!any) return false;
    const std::string_view unit = str_trim(s.substr(k));
    if (unit.empty()) return w.time_of(digits, frac, false, 1, 0, out);
    for (const auto& [name, exp] : kUnits)
        if (unit == name) return w.time_of(digits, frac, true, 1, exp, out);
    return false;
}

}  // namespace blit
