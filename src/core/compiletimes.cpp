// Compile times kept at each commit, and what has grown (compiletimes.hpp).
#include <algorithm>
#include <map>

#include "compiletimes.hpp"
#include "numberchange.hpp"
#include "statedb.hpp"

namespace blit {

namespace {

double real_of(const StateValue& v) { return v.kind == StateValue::kReal ? v.r : static_cast<double>(v.integer()); }

// Where a series steps up for good: the place from which every value is
// `worse` than the median of those before it and clear of their highest,
// the biggest step if there are several. 0: nowhere.
template <class Worse>
size_t step_up(const std::vector<double>& v, const Worse& worse) {
    size_t best = 0;
    double most = 0;
    for (size_t k = 1; k < v.size(); ++k) {
        const auto split = v.begin() + static_cast<std::ptrdiff_t>(k);
        const double before = median_of({v.begin(), split}), low = *std::min_element(split, v.end()), high = *std::max_element(v.begin(), split);
        if (before <= 0 || !worse(before, low) || low < 1.1 * high) continue;
        if (low / before > most) most = low / before, best = k;
    }
    return best;
}

}  // namespace

bool compile_times_add(StateDb& db, const GitHead& head, i64 at, const std::string& dir, const std::vector<std::pair<std::string, double>>& ms, std::string* why) {
    if (head.commit.empty() || ms.empty()) return true;
    std::vector<StateRow> rows;
    rows.reserve(ms.size());
    for (const auto& [out, t] : ms) rows.push_back({StateValue(head.commit), StateValue(at), StateValue(dir), StateValue(out), StateValue(t)});
    return db.transaction([&] { return db.exec_each("INSERT OR REPLACE INTO compile_times(commit_id, at, dir, output, ms) VALUES (?, ?, ?, ?, ?)", rows, why); }, why);
}

std::vector<CompileTime> compile_times_of(StateDb& db, const std::string& dir) {
    std::vector<CompileTime> out;
    (void)db.query("SELECT output, commit_id, at, ms FROM compile_times WHERE dir = ? ORDER BY at, id", {StateValue(dir)}, [&](const StateRow& row) {
        out.push_back({row[0].text(), row[1].text(), row[2].integer(), real_of(row[3])});
        return true;
    });
    return out;
}

std::map<std::string, double> compile_times_usual(const std::vector<CompileTime>& kept) {
    std::map<std::string, std::vector<double>> files;  // (oldest first, as they are kept)
    for (const CompileTime& t : kept)
        if (t.ms > 0) files[t.out].push_back(t.ms);
    std::map<std::string, double> out;
    for (auto& [file, v] : files) {
        if (v.size() > 5) v.erase(v.begin(), v.end() - 5);
        out[file] = median_of(std::move(v));
    }
    return out;
}

CompileGrowth compile_growth(const std::vector<CompileTime>& kept) {
    CompileGrowth g;
    // (A file's step is told by the rule of every number kept by commit: by
    // how many times as long alone at first, as the machine's own pace is
    // in the times yet, then as the machine is now.)
    const NumberRule rule = number_rule("compile time", "ms");
    NumberRule times = rule;
    times.least = 0;
    const auto worse = [](double before, double now, const NumberRule& by) { return number_change({before}, {now}, by).verdict == NumberVerdict::kWorse; };
    constexpr size_t kEnough = 5;  // files: fewer say nothing of the machine
    // The commits, in the order they were last built at.
    std::map<std::string, i64> last;
    for (const CompileTime& t : kept) last[t.commit] = std::max(last[t.commit], t.at);
    std::vector<std::pair<i64, std::string>> order;
    for (const auto& [c, at] : last) order.emplace_back(at, c);
    std::ranges::sort(order);
    g.commits = order.size();
    if (order.size() < 2) return g;
    std::map<std::string, size_t> place;
    for (size_t i = 0; i < order.size(); ++i) place[order[i].second] = i;
    std::map<std::string, std::map<size_t, double>> files;  // output -> (the commit's place, ms)
    for (const CompileTime& t : kept)
        if (t.ms > 0) files[t.out][place[t.commit]] = t.ms;

    // How fast the machine (or every file alike) was at each commit: the
    // median of its files' times against their own medians.
    std::vector<std::vector<double>> against(order.size());
    for (const auto& [out, at] : files) {
        std::vector<double> v;
        for (const auto& [c, ms] : at) v.push_back(ms);
        const double mid = median_of(v);
        if (at.size() > 1 && mid >= 20)
            for (const auto& [c, ms] : at) against[c].push_back(ms / mid);
    }
    std::vector<double> factor(order.size(), 1), known;
    std::vector<size_t> known_at;
    for (size_t i = 0; i < order.size(); ++i)
        if (against[i].size() >= kEnough) factor[i] = median_of(against[i]), known.push_back(factor[i]), known_at.push_back(i);
    if (const size_t k = step_up(known, [](double before, double now) { return now >= 1.2 * before; })) {
        g.all = known.back() / median_of({known.begin(), known.begin() + static_cast<std::ptrdiff_t>(k)});
        g.all_commit = order[known_at[k]].second, g.all_at = order[known_at[k]].first;
    }

    for (const auto& [out, at] : files) {
        std::vector<double> v;
        std::vector<size_t> where;
        for (const auto& [c, ms] : at) v.push_back(ms / factor[c]), where.push_back(c);
        const size_t k = step_up(v, [&](double before, double now) { return worse(before, now, times); });
        if (!k) continue;
        CompileGrowth::File f{out, median_of({v.begin(), v.begin() + static_cast<std::ptrdiff_t>(k)}) * factor[where.back()], v.back() * factor[where.back()], order[where[k]].second, order[where[k]].first};
        if (worse(f.before, f.now, rule)) g.files.push_back(std::move(f));
    }
    std::ranges::stable_sort(g.files, [](const CompileGrowth::File& a, const CompileGrowth::File& b) { return a.now - a.before > b.now - b.before; });
    return g;
}

}  // namespace blit
