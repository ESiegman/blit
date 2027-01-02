// Whether a number measured at two commits has changed (numberchange.hpp).
#include "numberchange.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

namespace blit {

namespace {

constexpr double kSure = 0.05;        // the U test's p under which two sides' runs differ
constexpr double kMatters = 0.02;     // a difference of runs smaller than this is not called one, however sure
constexpr double kLeastBand = 0.01;   // and of means, whatever their errors
constexpr size_t kMostSamples = 1000;

double mean_of(const std::vector<double>& v) {
    double s = 0;
    for (const double x : v) s += x;
    return v.empty() ? 0 : s / static_cast<double>(v.size());
}

// How many milliseconds one of a time's unit is (0: no time).
double in_ms(std::string_view unit) { return unit == "s" ? 1000 : unit == "ms" ? 1 : unit == "us" ? 1e-3 : unit == "ns" ? 1e-6 : 0; }

bool is_time(std::string_view unit) { return in_ms(unit) > 0; }

// A name with no task before it ("synth: WNS").
std::string_view last_part(std::string_view name) {
    const size_t at = name.rfind(": ");
    return at == std::string_view::npos ? name : name.substr(at + 2);
}

// The kinds of numbers: the first row that a number is of has its rule.
struct Row {
    bool (*is)(std::string_view name, std::string_view unit);
    NumberRule rule;
    bool ms = false;  // (`least` is in milliseconds, whatever unit the time is in)
};
constexpr BetterWay kLess = BetterWay::kLess, kMore = BetterWay::kMore;
const Row kRules[] = {
    // An FPGA's slack: 0.05 ns, and always when timing was met and no longer is.
    {[](std::string_view n, std::string_view u) { return u == "ns" && (last_part(n) == "WNS" || last_part(n) == "WHS"); }, {.better = kMore, .least = 0.05, .zero = true}},
    // A benchmark whose tool gave one number and no spread: 2%.
    {[](std::string_view n, std::string_view) { return n.starts_with("bench: "); }, {.better = kLess, .part = 0.02, .band = true}},
    // Any other time was taken once, of a busy machine (a build's, a file's compile): 1.3 times as long, and 200 ms.
    {[](std::string_view, std::string_view u) { return is_time(u); }, {.better = kLess, .part = 0.3, .least = 200}, true},
    {[](std::string_view, std::string_view u) { return u == "MHz"; }, {.better = kMore, .part = 0.02}},
    {[](std::string_view, std::string_view u) { return u == "W"; }, {.better = kLess, .part = 0.02}},
    {[](std::string_view, std::string_view u) { return u == "J"; }, {.better = kLess, .part = 0.05}},
    // The share of the lines that ran: a tenth of a point (a test that waits runs a line more some days).
    {[](std::string_view n, std::string_view u) { return n.starts_with("line coverage") && u == "%"; }, {.better = kMore, .least = 0.1}},
    // What a build makes, and says, is the same each time: any difference.
    {[](std::string_view, std::string_view u) { return u == "B"; }, {.better = kLess}},
    {[](std::string_view n, std::string_view u) { return u.empty() && (n.starts_with("warnings: ") || n.starts_with("errors: ")); }, {.better = kLess}},
    // An FPGA's resources: 2%, and at least one.
    {[](std::string_view, std::string_view u) { return u.empty(); }, {.better = kLess, .part = 0.02, .one = 1}},
};

NumberVerdict went(bool up, BetterWay better) {
    if (better == BetterWay::kNeither) return NumberVerdict::kChanged;
    return up == (better == BetterWay::kMore) ? NumberVerdict::kBetter : NumberVerdict::kWorse;
}

// Whether a number with no spread has changed by its limit.
bool past(double before, double now, const NumberRule& r) {
    const double by = now > before ? now - before : before - now;
    if (by <= 0) return false;
    if (r.band) return before != 0 && std::fabs((now - before) / before) > r.part;
    const double good = std::fabs(r.better == BetterWay::kLess ? std::min(before, now) : r.better == BetterWay::kMore ? std::max(before, now) : before);
    if (by < r.one && good >= r.one) return false;
    return by >= r.part * good && by >= r.least;
}

}  // namespace

NumberRule number_rule(std::string_view name, std::string_view unit) {
    for (const Row& k : kRules)
        if (k.is(name, unit)) {
            NumberRule r = k.rule;
            if (k.ms) r.least /= in_ms(unit);
            return r;
        }
    return {};  // (any difference, neither way the better)
}

NumberChange number_change(const Measured& before, const Measured& now, const NumberRule& rule, bool together) {
    NumberChange c;
    if (!std::isfinite(before.value) || !std::isfinite(now.value)) return c.verdict = NumberVerdict::kUnknown, c;
    if (rule.zero && (before.value >= 0) != (now.value >= 0)) return c.verdict = went(now.value > before.value, rule.better), c;
    if (before.samples.size() >= kEnoughRuns && now.samples.size() >= kEnoughRuns) {
        const std::vector<double> a = samples_kept(before.samples), b = samples_kept(now.samples);
        const double was = median_of(a);
        c.p = mann_whitney_p(b, a);
        // (At another time the whole machine may be slower, all the runs with it, which the test takes for the number's doing.)
        c.band = together ? kMatters : std::max({kMatters, 2 * usual_spread(a), 2 * usual_spread(b)});
        const double ratio = was > 0 ? median_of(b) / was : 1;
        if (c.p < kSure && std::fabs(ratio - 1) >= c.band) c.verdict = went(ratio > 1, rule.better);
        return c;
    }
    // (The mean of a few runs is what their error is of.)
    const auto mean = [](const Measured& m) { return m.samples.empty() ? m.value : mean_of(m.samples); };
    const auto error = [](const Measured& m) { return m.error >= 0 ? m.error : standard_error(m.samples); };
    const double was = mean(before), is = mean(now), ea = error(before), eb = error(now);
    if (ea >= 0 && eb >= 0 && was > 0) {
        c.band = std::max(kLeastBand, 2.0 * std::sqrt(ea * ea + eb * eb) / was);
        if (std::fabs((is - was) / was) > c.band) c.verdict = went(is > was, rule.better);
        return c;
    }
    if (rule.band) c.band = rule.part;
    if (past(was, is, rule)) c.verdict = went(is > was, rule.better);
    return c;
}

std::vector<double> samples_kept(std::vector<double> samples) {
    if (samples.size() <= kMostSamples) return samples;
    std::ranges::sort(samples);
    std::vector<double> out;
    out.reserve(kMostSamples);
    for (size_t i = 0; i < kMostSamples; ++i) out.push_back(samples[i * (samples.size() - 1) / (kMostSamples - 1)]);
    return out;
}

double median_of(std::vector<double> v) {
    if (v.empty()) return 0;
    std::ranges::sort(v);
    const size_t n = v.size();
    return n % 2 ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) / 2;
}

double usual_spread(const std::vector<double>& samples) {
    const double m = median_of(samples);
    std::vector<double> away;
    for (const double t : samples) away.push_back(std::fabs(t - m));
    return m > 0 ? 1.4826 * median_of(std::move(away)) / m : 0;
}

double standard_error(const std::vector<double>& samples) {
    if (samples.size() < 2) return -1;
    const double m = mean_of(samples), n = static_cast<double>(samples.size());
    double squares = 0;
    for (const double x : samples) squares += (x - m) * (x - m);
    return std::sqrt(squares / (n - 1)) / std::sqrt(n);
}

double mann_whitney_p(const std::vector<double>& a, const std::vector<double>& b) {
    const size_t n1 = a.size(), n2 = b.size();
    if (n1 == 0 || n2 == 0) return 1;
    std::vector<std::pair<double, int>> all;
    for (const double x : a) all.push_back({x, 0});
    for (const double x : b) all.push_back({x, 1});
    std::ranges::sort(all);
    // (ranks, the tied ones their mean; and the ties' correction)
    double r1 = 0, ties = 0;
    for (size_t i = 0; i < all.size();) {
        size_t j = i;
        while (j < all.size() && all[j].first == all[i].first) ++j;
        const double rank = (static_cast<double>(i + 1) + static_cast<double>(j)) / 2.0;
        for (size_t k = i; k < j; ++k)
            if (all[k].second == 0) r1 += rank;
        const double t = static_cast<double>(j - i);
        ties += t * t * t - t;
        i = j;
    }
    const double u1 = r1 - static_cast<double>(n1 * (n1 + 1)) / 2.0;
    const double N = static_cast<double>(n1 + n2);
    const double mu = static_cast<double>(n1 * n2) / 2.0;
    const double sigma = std::sqrt(static_cast<double>(n1 * n2) / 12.0 * ((N + 1) - ties / (N * (N - 1))));
    if (sigma <= 0) return 1;
    const double z = (std::abs(u1 - mu) - 0.5) / sigma;  // (with continuity's correction)
    return std::erfc(std::max(0.0, z) / std::sqrt(2.0));
}

}  // namespace blit
