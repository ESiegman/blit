#include "runningjobs.hpp"

#include <algorithm>
#include <cstdio>
#include <utility>

namespace blit {

namespace {
constexpr u64 kSecond = 1'000'000'000ull;
constexpr u64 kNoteNs = 20 * kSecond;  // (a note no work is known of)
constexpr std::string_view kDots = "\xE2\x80\xA6";
}  // namespace

RunningJobs::RunningJobs(std::function<u64()> clock) : clock_(clock ? std::move(clock) : [] { return now_ns(); }) {}

RunningJobs::Row* RunningJobs::find(u64 id) {
    const auto it = std::ranges::find(rows_, id, &Row::id);
    return id && it != rows_.end() ? &*it : nullptr;
}

u64 RunningJobs::add(Row row) {
    row.id = ++last_, row.since = clock_();
    changed_ = changed_ || !row.facts.quiet;
    rows_.push_back(std::move(row));
    return last_;
}

void RunningJobs::drop(const std::function<bool(const Row&)>& which) {
    std::erase_if(rows_, [&](const Row& r) {
        if (!which(r)) return false;
        changed_ = changed_ || !r.facts.quiet;
        return true;
    });
}

u64 RunningJobs::begin(JobFacts facts, const char* wait) {
    if (wait) facts.waits.emplace_back(wait);
    drop([&](const Row& r) {
        return (!facts.key.empty() && r.facts.key == facts.key) || (r.sort == Row::kNote && !facts.note.empty() && r.facts.note == facts.note);
    });
    return add({.facts = std::move(facts)});
}

void RunningJobs::end(u64 id) {
    drop([&](const Row& r) { return r.id == id; });
}

void RunningJobs::set_stop(u64 id, std::function<void()> stop) {
    if (Row* const r = find(id)) r->facts.stop = std::move(stop);
}

bool RunningJobs::stop(u64 id) {
    sweep();
    const Row* const r = find(id);
    if (!r) return false;
    // (Copies: what stops may leave the list as it is asked to.)
    std::vector<std::function<void()>> stops;
    if (r->sort == Row::kNote) {
        for (const Row& w : rows_)
            if (w.under == id && !w.over) stops.push_back(w.facts.stop);
    } else {
        stops.push_back(r->facts.stop);
    }
    if (stops.empty() || std::ranges::any_of(stops, [](const auto& s) { return !s; })) return false;
    for (const std::function<void()>& s : stops) s();
    changed_ = true;
    return true;
}

// ---------------------------------------------------------------- work with no name of its own, and notes

void RunningJobs::turn() { turn_ = ++turns_, under_ = 0; }

u64 RunningJobs::work(const std::string& what, std::vector<std::string> waits, std::function<void()> stop) {
    Row r;
    r.sort = Row::kWork;
    r.turn = turn_, r.under = find(under_) ? under_ : 0;
    r.facts.name = what, r.facts.stop = std::move(stop), r.facts.quiet = true;
    r.facts.waits = std::move(waits);
    return add(std::move(r));
}

void RunningJobs::work_over(u64 id, const std::function<void()>& then) {
    Row* const r = find(id);
    if (r) r->over = true;
    const u64 turn = std::exchange(turn_, r ? r->turn : turn_), under = std::exchange(under_, r ? r->under : under_);
    if (then) then();
    turn_ = turn, under_ = under;
    end(id);
}

bool RunningJobs::held(const Row& note) const {
    return std::ranges::any_of(rows_, [&](const Row& w) { return w.under == note.id && !w.over; });
}

void RunningJobs::note(const std::string& text) {
    for (const Row& r : rows_)
        if (r.sort != Row::kNote && r.facts.note == text) return;  // (a row of its own says it)
    // (Said again: the newest, with the work it had.)
    if (const auto it = std::ranges::find_if(rows_, [&](const Row& r) { return r.sort == Row::kNote && r.facts.note == text; }); it != rows_.end()) {
        std::rotate(it, it + 1, rows_.end());
        if (!held(rows_.back())) rows_.back().since = clock_();
        under_ = rows_.back().id;
    } else {
        Row n;
        n.sort = Row::kNote;
        n.facts.note = n.facts.name = text;
        if (text.ends_with(kDots)) n.facts.name.resize(text.size() - kDots.size());  // (that it goes on is said by where it is shown)
        under_ = add(std::move(n));
    }
    for (Row& w : rows_)
        if (w.sort == Row::kWork && !w.under && w.turn == turn_) w.under = under_;
    changed_ = true;
}

void RunningJobs::note_off(const std::function<bool(const std::string&)>& which) {
    drop([&](const Row& r) { return r.sort == Row::kNote && which(r.facts.note); });
}

void RunningJobs::said_other() {
    drop([&](const Row& r) { return r.sort == Row::kNote && !held(r); });
}

// ---------------------------------------------------------------- work that is asked after

void RunningJobs::follow(const std::vector<std::string>& words) {
    drop([&](const Row& r) { return r.sort == Row::kWord && std::ranges::find(words, r.facts.name) == words.end(); });
    for (const std::string& w : words) {
        if (std::ranges::any_of(rows_, [&](const Row& r) { return r.sort == Row::kWord && r.facts.name == w; })) continue;
        Row r;
        r.sort = Row::kWord;
        r.facts.name = w, r.facts.waits = {w}, r.facts.quiet = true;
        add(std::move(r));
    }
}

bool RunningJobs::has(const std::string& key) {
    sweep();
    return std::ranges::any_of(rows_, [&](const Row& r) { return r.facts.key == key; });
}

// ---------------------------------------------------------------- the list

void RunningJobs::sweep() {
    const u64 now = clock_();
    drop([&](const Row& r) {
        if (r.sort == Row::kNote) return now - r.since >= kNoteNs && !held(r);
        return r.facts.live && !r.facts.live();
    });
}

std::vector<RunningJob> RunningJobs::list() {
    sweep();
    std::vector<RunningJob> out;
    for (size_t i = rows_.size(); i-- > 0;) {
        const Row& r = rows_[i];
        if (r.over) continue;
        bool can_stop = r.facts.stop != nullptr;
        if (r.sort == Row::kNote) {
            can_stop = held(r) && std::ranges::all_of(rows_, [&](const Row& w) { return w.under != r.id || w.over || w.facts.stop; });
        } else if (r.sort == Row::kWork) {
            if (r.under && std::ranges::any_of(rows_, [&](const Row& n) { return n.id == r.under; })) continue;  // (its note says it)
        } else if (r.sort == Row::kWord) {  // (unless another row says what it is)
            if (std::ranges::any_of(rows_, [&](const Row& o) { return o.sort != Row::kWord && !o.over && (o.facts.key == r.facts.name || std::ranges::find(o.facts.waits, r.facts.name) != o.facts.waits.end()); })) continue;
        }
        out.push_back({r.id, r.facts.name, r.facts.kind, r.facts.machine, r.facts.progress ? r.facts.progress() : std::string(), r.since, can_stop, r.facts.quiet});
    }
    return out;
}

std::vector<std::string> RunningJobs::waits() {
    sweep();
    std::vector<std::string> out;
    for (const Row& r : rows_)
        for (const std::string& w : r.facts.waits)
            if (!r.over && std::ranges::find(out, w) == out.end()) out.push_back(w);
    return out;
}

bool RunningJobs::changed() { return std::exchange(changed_, false); }

int RunningJobs::tick_ms() {
    const u64 now = clock_();
    int next = -1;
    for (const Row& r : rows_)
        if (!r.facts.quiet) {
            const int ms = static_cast<int>((kSecond - (now - r.since) % kSecond) / 1'000'000) + 1;
            next = next < 0 ? ms : std::min(next, ms);
        }
    return next;
}

RunningJobs& running_jobs() {
    static RunningJobs& all = *new RunningJobs;  // (kept to the end: what it was told refers to what may go before it)
    return all;
}

std::string running_time(u64 ns) {
    const unsigned long long s = ns / kSecond;
    char out[32];
    if (s >= 3600) std::snprintf(out, sizeof out, "%llu:%02llu:%02llu", s / 3600, s / 60 % 60, s % 60);
    else std::snprintf(out, sizeof out, "%llu:%02llu", s / 60, s % 60);
    return out;
}

std::string running_line(const RunningJob& job, u64 now) {
    std::string out = job.name;
    if (!job.machine.empty()) out += " on " + job.machine;
    out += " (" + running_time(now > job.since_ns ? now - job.since_ns : 0) + ")";  // (before how far it is, which may be long, and cut)
    return job.progress.empty() ? out : out + ": " + job.progress;
}

}  // namespace blit
